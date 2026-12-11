#pragma once

#include "Culling.h"
#include "RenderContext.h"
#include "function/renderer/material/ComputeMaterial.h"

#include <span>

namespace Goonya {

/**
 * @brief 蒙皮Pass：按当前配置走GPU计算着色器或CPU顶点计算
 */
class SkinningPass final {
public:
    SkinningPass();

    void draw(const RenderContext &context, std::span<const CullInstance> visible_instances);

private:
    Ref<ComputeMaterial> material;
};

} // namespace Goonya
