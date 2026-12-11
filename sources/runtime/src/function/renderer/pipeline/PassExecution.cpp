#include "PassExecution.h"

#include "function/renderer/mesh/Mesh.h"
#include "platform/graphics/Graphics.h"
#include "platform/graphics/ShaderContract.h"
#include "runtime/GoonyaException.h"

#include <algorithm>
#include <format>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Goonya {

namespace {

// 一次draw call所需的底层渲染状态
// NOLINTNEXTLINE(cppcoreguidelines-pro-type-member-init)
struct DrawInstance {
    RenderPriority render_priority;
    GLShader *shader;
    // 同一材质的实例共享这份资源绑定，指针同时作为材质身份
    const ResolvedShaderResources *resources;

    GLBuffer *per_object_uniform;
    Mesh *mesh;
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

MaterialPassVariant query_pass_or_throw(const Material &material, ShaderTagId tag) {
    std::optional<MaterialPassVariant> variant = material.query_pass(tag);
    if (!variant.has_value()) {
        throw RuntimeError(std::format("材质使用的元着色器\"{}\"没有Pass\"{}\"",
                                       material.get_uber_shader()->get_name(), SHADER_TAGS.get_name(tag)));
    }
    return std::move(*variant);
}

void bind_pass(const MaterialPassVariant &variant) {
    GL.set_pipeline_state(variant.pass->get_pipeline_setting());
    variant.resources.shader->bind_draw();
    variant.resources.bind_resources();
}

void draw_pass(std::span<const CullInstance> visible_instances, ShaderTagId pass_tag, MaterialPassVariant *fallback) {
    // 每个材质只查询一次Pass，实例共享同一份变体
    std::unordered_map<const Material *, std::optional<MaterialPassVariant>> material_variants;
    material_variants.reserve(visible_instances.size());

    std::vector<DrawInstance> draw_instances;
    draw_instances.reserve(visible_instances.size());
    for (const CullInstance &instance : visible_instances) {
        auto [iter, inserted] = material_variants.try_emplace(instance.material);
        if (inserted) {
            iter->second = instance.material->query_pass(pass_tag);
        }
        MaterialPassVariant *variant = iter->second.has_value() ? &*iter->second : fallback;
        if (variant == nullptr) {
            // 材质没有该Pass且未提供回退，跳过这个实例
            continue;
        }

        // 双面材质禁用面剔除，法线翻转由着色器负责
        const bool double_sided = instance.material->get_render_setting().double_sided;
        PipelineSetting setting = variant->pass->get_pipeline_setting();
        if (double_sided) {
            setting.cull_mode = CullFaceMode::DISABLE;
        }

        draw_instances.emplace_back(DrawInstance{
            .render_priority = variant->render_priority,
            .shader = variant->resources.shader.get(),
            .resources = &variant->resources,
            .per_object_uniform = instance.per_object_uniform,
            .mesh = instance.mesh,
            .submesh = instance.submesh,
            .pipeline_setting = setting,
        });
    }

    std::ranges::sort(draw_instances, DrawInstanceLess{});

    GLShader *last_shader = nullptr;
    Mesh *last_mesh = nullptr;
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

} // namespace Goonya
