#pragma once

#include "Culling.h"
#include "RenderContext.h"
#include "function/renderer/material/Material.h"
#include "function/renderer/shader/ShaderTag.h"

#include <span>

namespace Goonya {

/**
 * @brief 深度预pass：把场景深度写入可采样的深度纹理，供几何Pass读取
 */
class DepthPass final {
public:
    DepthPass();

    void draw(const RenderContext &context, std::span<const CullInstance> visible_instances) const;

private:
    ShaderTagId pass_tag = SHADER_TAGS.register_or_get("DEPTH");
    Ref<Material> material;
};

} // namespace Goonya
