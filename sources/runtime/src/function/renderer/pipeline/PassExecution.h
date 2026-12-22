#pragma once

#include "Culling.h"
#include "function/renderer/material/Material.h"
#include "function/renderer/mesh/Mesh.h"
#include "function/renderer/shader/ShaderTag.h"
#include "platform/graphics/ShaderContract.h"

#include <optional>
#include <span>

namespace Goonya {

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
    // 已按材质渲染设置翻译好的管线状态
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

// 应用Pass默认管线状态，并绑定着色器与材质资源
void bind_pass(const MaterialPassVariant &variant);

template<typename PassSelector, typename PipelineSettingProvider>
void draw_pass(std::span<const CullInstance> visible_instances, PassSelector selector, PipelineSettingProvider provider) {
    // 每个材质只查询一次Pass，实例共享同一份变体
    std::unordered_map<const Material *, std::optional<MaterialPassVariant>> material_variants;
    material_variants.reserve(visible_instances.size());

    std::vector<DrawInstance> draw_instances;
    draw_instances.reserve(visible_instances.size());
    for (const CullInstance &instance : visible_instances) {
        auto [iter, inserted] = material_variants.try_emplace(instance.material);
        if (inserted) {
            iter->second = selector(instance.material);
        }
        if (!iter->second) {
            // 材质没有该Pass，跳过这个实例
            continue;
        }
        MaterialPassVariant& variant = *iter->second;

        PipelineSetting setting = provider(variant.pass, instance.material->get_render_setting());
        
        draw_instances.emplace_back(DrawInstance{
            .render_priority = variant.render_priority,
            .shader = variant.resources.shader.get(),
            .resources = &variant.resources,
            .per_object_uniform = instance.per_object_uniform,
            .mesh = instance.mesh,
            .submesh = instance.submesh,
            .pipeline_setting = setting,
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
 * @brief 为一组可见实例构建绘制单元并执行绘制
 * @param visible_instances 剔除后的可见实例
 * @param pass_tag 本次绘制的Pass
 * @param fallback 材质缺少该Pass时使用的变体；传nullptr表示跳过这些实例
 */
void draw_pass_with_tag(std::span<const CullInstance> visible_instances, ShaderTagId pass_tag,
                        MaterialPassVariant *fallback);

} // namespace Goonya
