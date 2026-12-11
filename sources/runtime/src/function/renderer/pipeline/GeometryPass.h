#pragma once

#include "Culling.h"
#include "RenderContext.h"
#include "function/renderer/shader/ShaderTag.h"

#include <span>

namespace Goonya {

class Material;

/**
 * @brief 几何Pass：用各材质自己的LIGHT Pass绘制可见实例，缺少时回退到默认材质
 */
class GeometryPass final {
public:
    GeometryPass();

    void draw(const RenderContext &context, std::span<const CullInstance> visible_instances,
              const Material &fallback_material) const;

private:
    ShaderTagId pass_tag;
};

} // namespace Goonya
