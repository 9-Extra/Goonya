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

void bind_pass(const MaterialPassVariant &variant, const PipelineSetting &setting) {
    GL.set_pipeline_state(setting);
    variant.resources.shader->bind_draw();
    variant.resources.bind_resources();
}

} // namespace Goonya
