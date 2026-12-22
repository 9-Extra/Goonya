#include "PassExecution.h"

#include "platform/graphics/Graphics.h"
#include "runtime/GoonyaException.h"

#include <format>
#include <utility>

namespace Goonya {

MaterialPassVariant query_pass_or_throw(const Material &material, ShaderTagId tag) {
    std::optional<MaterialPassVariant> variant = material.query_pass(tag);
    if (!variant.has_value()) {
        throw RuntimeError(std::format("材质使用的元着色器\"{}\"没有Pass\"{}\"", material.get_uber_shader()->get_name(),
                                       SHADER_TAGS.get_name(tag)));
    }
    return std::move(*variant);
}

void bind_pass(const MaterialPassVariant &variant) {
    GL.set_pipeline_state(variant.pass->get_pipeline_setting());
    variant.resources.shader->bind_draw();
    variant.resources.bind_resources();
}

void draw_pass_with_tag(std::span<const CullInstance> visible_instances, ShaderTagId pass_tag,
                        MaterialPassVariant *fallback) {
    draw_pass(
        visible_instances,
        [pass_tag, fallback](const Material *material) {
            auto variant = material->query_pass(pass_tag);
            if (!variant && fallback) {
                variant = *fallback; // 这里必须拷贝
            }
            return variant;
        },
        [](const ShaderPass *pass, const MaterialRenderSetting &render_setting) {
            const bool double_sided = render_setting.double_sided;
            PipelineSetting setting = pass->get_pipeline_setting();
            if (double_sided) {
                setting.cull_mode = CullFaceMode::DISABLE;
            }
            return setting;
        });
}

} // namespace Goonya
