#pragma once

#include "RenderContext.h"
#include "function/renderer/pipeline/FrameUniforms.h"
#include "function/renderer/shader/ShaderTag.h"

namespace Goonya {

/**
 * @brief 阴影Pass：为每盏需要阴影的灯填充阴影深度纹理
 */
class ShadowPass final {
public:
    ShadowPass() = default;

    // NOLINTNEXTLINE(readability-make-member-function-const)
    void draw(const RenderContext &context);

private:
    ShaderTagId shadow_pass_tag = SHADER_TAGS.register_or_get("SHADOW");
    ShaderTagId depth_pass_tag = SHADER_TAGS.register_or_get("DEPTH");
};

} // namespace Goonya
