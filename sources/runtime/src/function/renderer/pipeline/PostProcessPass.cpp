#include "PostProcessPass.h"

#include "PassExecution.h"
#include "function/renderer/mesh/Mesh.h"
#include "function/renderer/shader/UberShader.h"
#include "platform/graphics/Graphics.h"
#include "resource/ResMng.h"
#include "runtime/GoonyaException.h"

#include <algorithm>
#include <tuple>

namespace Goonya {

PostProcessPass::PostProcessPass()
    : pass_tag(SHADER_TAGS.register_or_get("POST_PROCESS")),
      material(create_ref<Material>(resources.load_resource<UberShader>("shaders/post_process/basic.gshader"))),
      gaussian_blur_horizontal(
          create_ref<Material>(resources.load_resource<UberShader>("shaders/post_process/guass.gshader"))),
      bright_extract_material(
          create_ref<Material>(resources.load_resource<UberShader>("shaders/post_process/extract_bright.gshader"))) {
    if (!material) {
        throw RuntimeError("无法加载后处理着色器");
    }
    if (!gaussian_blur_horizontal) {
        throw RuntimeError("无法加载高斯模糊着色器");
    }
    if (!bright_extract_material) {
        throw RuntimeError("无法加载亮度提取着色器");
    }

    gaussian_blur_horizontal->set_local_variant_key("HORIZONTAL");
    gaussian_blur_vertical = gaussian_blur_horizontal->clone();
    gaussian_blur_vertical->set_local_variant_key("VERTICAL");
}

void PostProcessPass::draw(const RenderContext &context, RenderTargetPool &pool, const Mesh &empty_mesh) {
    GL.push_debug_group_label("Draw Postprocess");
    ViewTargets &targets = *context.targets;
    auto [width, height] = targets.color->get_size();

    if (context.draw_bloom) {
        // 用于bloom的渲染缓冲只需要一半大小。两张都是同一帧内取的，
        // 池子不会把同一块目标发放两次，所以一定拿到互不相同的两张
        const RenderTargetDesc bloom_desc{
            .size = std::tuple<uint32_t, uint32_t>{std::max(1u, width / 2), std::max(1u, height / 2)},
            .color_format = TextureStorageFormat::RGB_f16};
        for (auto &target : targets.bloom) {
            target = pool.acquire_transient(bloom_desc);
        }

        screen_paint(targets.bloom[0], targets.color, *bright_extract_material, empty_mesh);
        screen_paint(targets.bloom[1], targets.bloom[0], *gaussian_blur_horizontal, empty_mesh);
        screen_paint(targets.bloom[0], targets.bloom[1], *gaussian_blur_vertical, empty_mesh);

        material->set_local_variant_key("BLOOM");
        material->set_texture("bloom", targets.bloom[0]->get_color_texture(0));
    } else {
        material->remove_local_variant_key("BLOOM");
    }

    // 直接写进相机帧目标
    screen_paint(context.frame_target, targets.color, *material, empty_mesh, context.viewport);

    GL.pop_debug_group_label();
}

void PostProcessPass::screen_paint(const Ref<GLFrameBuffer> &dst, const Ref<GLFrameBuffer> &src, Material &material,
                                   const Mesh &empty_mesh, std::optional<Viewport> viewport) {
    dst->bind_draw();
    material.set_texture("source", src->get_color_texture(0));
    const MaterialPassVariant variant = query_pass_or_throw(material, pass_tag);
    PipelineSetting setting;
    setting.depth_test = DepthTestMode::DISABLE;
    setting.cull_mode = CullFaceMode::DISABLE;
    bind_pass(variant, setting);
    empty_mesh.bind();
    if (!viewport.has_value()) {
        auto [w, h] = dst->get_size();
        viewport = Viewport{0, 0, w, h};
    }
    GL.set_viewport(*viewport);
    GL.draw_vertices(Topology::TRIANGLE, 0, 6);
}

} // namespace Goonya
