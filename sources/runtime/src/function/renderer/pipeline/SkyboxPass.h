#pragma once

#include "RenderContext.h"
#include "function/renderer/material/Material.h"
#include "function/renderer/shader/ShaderTag.h"

namespace Goonya {

class Mesh;

/**
 * @brief 天空盒Pass：用全屏立方体的顶点编号在着色器里生成天空盒几何
 */
class SkyboxPass final {
public:
    SkyboxPass();

    void draw(const RenderContext &context, const Mesh &empty_mesh);

private:
    ShaderTagId pass_tag;
    Ref<Material> material;
};

} // namespace Goonya
