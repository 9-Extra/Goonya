#pragma once

#include "RenderContext.h"
#include "function/renderer/material/Material.h"
#include "function/renderer/shader/ShaderTag.h"
#include "platform/graphics/RenderTargetPool.h"

#include <optional>

namespace Goonya {

class Mesh;

/**
 * @brief 后处理Pass：辉光链 + 最终合成到相机帧目标
 */
class PostProcessPass final {
public:
    PostProcessPass();

    void draw(const RenderContext &context, RenderTargetPool &pool, const Mesh &empty_mesh);

private:
    ShaderTagId pass_tag;
    Ref<Material> material;
    Ref<Material> gaussian_blur_horizontal;
    Ref<Material> gaussian_blur_vertical;
    Ref<Material> bright_extract_material;

    /**
     * @brief 用一个材质把src的颜色纹理画到dst上
     * @param viewport 在dst上的落点，为空时铺满dst
     * @note 材质必须有名为"source"的纹理参数
     */
    void screen_paint(const Ref<GLFrameBuffer> &dst, const Ref<GLFrameBuffer> &src, Material &material,
                      const Mesh &empty_mesh, std::optional<Viewport> viewport = std::nullopt);
};

} // namespace Goonya
