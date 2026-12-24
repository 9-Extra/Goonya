#pragma once

#include "Culling.h"
#include "function/renderer/RenderPriority.h"
#include "function/renderer/material/Material.h"
#include "function/renderer/mesh/Mesh.h"
#include "function/renderer/shader/ShaderTag.h"
#include "platform/graphics/PipelineSetting.h"
#include "platform/graphics/ShaderContract.h"

#include <optional>
#include <span>
#include <utility>

namespace Goonya {

// Pass策略函数的计算结果：一次绘制使用的管线状态与排序优先级
struct DrawPipelineState final {
    PipelineSetting pipeline_setting;
    RenderPriority render_priority = RenderPriority::OPAQUE;
};

namespace {
// 一次draw call所需的底层渲染状态
// NOLINTNEXTLINE(cppcoreguidelines-pro-type-member-init)
struct DrawInstance {
    RenderPriority render_priority;
    GLShader *shader;
    // 同一材质的实例共享这份资源绑定，指针同时作为材质身份
    const ResolvedShaderResources *resources;

    const GLBuffer *per_object_uniform;
    const Mesh *mesh;
    SubMesh submesh;
    PipelineSetting pipeline_setting;
};

// 绘制单元排序：先按优先级，再按着色器、网格、材质和子网格分组
struct DrawInstanceLess final {
    bool operator()(const DrawInstance &a, const DrawInstance &b) const {
        return std::tie(a.render_priority, a.shader, a.resources, a.mesh, a.submesh.start_index) <
               std::tie(b.render_priority, b.shader, b.resources, b.mesh, b.submesh.start_index);
    }
};

} // namespace

/**
 * @brief 查询材质在指定Pass下的变体
 * @throw RuntimeError 材质使用的元着色器没有该Pass
 */
MaterialPassVariant query_pass_or_throw(const Material &material, ShaderTagId tag);

// 应用Pass给定的管线状态，并绑定着色器与材质资源
void bind_pass(const MaterialPassVariant &variant, const PipelineSetting &setting);

/**
 * @brief 为可见实例执行绘制
 * @param selector 接收实例的材质const Material *，返回该Pass选择的实际通道变体std::optional<MaterialPassVariant>，std::null_opt会被跳过
 * @param provider 接收材质的渲染设置const MaterialRenderSetting &，返回该Pass修改后的管线状态与优先级DrawPipelineState
 */
template<typename PassSelector, typename PipelineSettingProvider>
void draw_pass(std::span<const CullInstance> visible_instances, PassSelector selector, PipelineSettingProvider provider) {
    struct MaterialCacheEntry final {
        std::optional<MaterialPassVariant> variant;
        DrawPipelineState pipeline_state;
    };

    // 每个材质只查询一次Pass并计算一次管线状态，实例共享结果
    std::unordered_map<const Material *, MaterialCacheEntry> material_cache;
    material_cache.reserve(visible_instances.size());

    std::vector<DrawInstance> draw_instances;
    draw_instances.reserve(visible_instances.size());
    for (const CullInstance &instance : visible_instances) {
        auto [iter, inserted] = material_cache.try_emplace(instance.material);
        auto& [variant, pipeline_state] = iter->second;
        if (inserted) {
            // 从实例材质查询通道变体，具体的ShaderTag和回退策略由Pass定义
            variant = selector(instance.material);
            if (variant) {
                // 根据实际使用的材质（Pass可能覆盖实例材质）的渲染设置，计算最终使用的管线状态
                // 具体计算方法由Pass定义
                pipeline_state = provider(variant->material->get_render_setting());
            }
        }
        if (!variant) {
            // 材质没有该Pass，跳过这个实例
            continue;
        }

        draw_instances.emplace_back(DrawInstance{
            .render_priority = pipeline_state.render_priority,
            .shader = variant->resources.shader.get(),
            .resources = &variant->resources,
            .per_object_uniform = instance.per_object_uniform,
            .mesh = instance.mesh,
            .submesh = instance.submesh,
            .pipeline_setting = pipeline_state.pipeline_setting,
        });
    }

    std::ranges::sort(draw_instances, DrawInstanceLess{});

    const GLShader *last_shader = nullptr;
    const Mesh *last_mesh = nullptr;
    const ResolvedShaderResources *last_resources = nullptr;
    std::optional<PipelineSetting> last_pipeline_setting;

    for (const DrawInstance &instance : draw_instances) {
        if (last_shader != instance.shader) {
            instance.shader->bind_draw();
            last_shader = instance.shader;
        }

        if (last_mesh != instance.mesh) {
            instance.mesh->bind();
            last_mesh = instance.mesh;
        }

        if (!last_pipeline_setting.has_value() || *last_pipeline_setting != instance.pipeline_setting) {
            GL.set_pipeline_state(instance.pipeline_setting);
            last_pipeline_setting = instance.pipeline_setting;
        }

        if (last_resources != instance.resources) {
            instance.resources->bind_resources();
            last_resources = instance.resources;
        }

        instance.per_object_uniform->bind_uniform(PER_OBJECT_UNIFORM_BINDING);
        GL.draw_submesh(instance.submesh);
    }
}

/**
 * @brief 按Pass标签查询材质变体并绘制，材质缺少该Pass时使用fallback
 * @param fallback 材质缺少该Pass时使用的变体；传nullptr表示跳过这些实例
 */
template<typename PipelineSettingProvider>
void draw_pass_with_tag(std::span<const CullInstance> visible_instances, ShaderTagId pass_tag,
                        MaterialPassVariant *fallback, PipelineSettingProvider provider) {
    draw_pass(
        visible_instances,
        [pass_tag, fallback](const Material *material) {
            auto variant = material->query_pass(pass_tag);
            if (!variant && fallback) {
                variant = *fallback; // 这里必须拷贝
            }
            return variant;
        },
        std::move(provider));
}

} // namespace Goonya
