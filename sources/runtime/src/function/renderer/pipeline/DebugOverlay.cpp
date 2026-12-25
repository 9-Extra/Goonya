#include "DebugOverlay.h"

#include "PassExecution.h"
#include "function/renderer/mesh/Mesh.h"
#include "function/renderer/shader/UberShader.h"
#include "imgui.h"
#include "misc/cpp/imgui_stdlib.h"
#include "platform/graphics/Graphics.h"
#include "platform/graphics/opengl/GLRenderTarget.h"
#include "platform/graphics/opengl/GLTexture.h"
#include "resource/ResMng.h"
#include "runtime/GoonyaException.h"

namespace Goonya {

DebugOverlay::DebugOverlay()
    : pass_tag(SHADER_TAGS.register_or_get("POST_PROCESS")),
      texture_display_material(
          create_ref<Material>(resources.load_resource<UberShader>("shaders/post_process/texture_to_screen.gshader"))) {}

void DebugOverlay::draw(const Mesh &empty_mesh) {
    draw_texture_preview(empty_mesh);
}

void DebugOverlay::draw_texture_preview(const Mesh &empty_mesh) {
    Ref<GLTexture> t;
    if (ImGui::Begin("Display Texture", &window_open)) {
        ImGui::Checkbox("显示纹理", &show_texture);
        ImGui::InputText("资源键", &show_texture_key);
        if (show_texture && !show_texture_key.empty()) {
            try {
                t = resources.load_resource<GLTexture>(show_texture_key);
                ImGui::NewLine();
            } catch (const std::exception &) {
                ImGui::TextUnformatted("资源未找到");
            }
        } else {
            ImGui::TextUnformatted("OK");
        }
        float max_mipmap = 0;
        if (t) {
            max_mipmap = (float)t->get_mipmap_levels();
        }
        ImGui::SliderFloat("Mipmap层级 ", &show_texture_mipmap_level, 0, max_mipmap);
        ImGui::SliderFloat2("位置", show_texture_position.v, 0, 1);
        ImGui::SliderFloat2("大小", show_texture_size.v, 0, 1);

        // 开始显示图像
        if (t) {
            Ref<RenderTarget> screen = GL.get_rendertarget_screen();
            screen->bind_draw();

            auto [rw, rh] = screen->get_size();
            float ratio = float(rw) / rh;
            auto [w, h, d] = t->get_shape();
            // 保证图像在定义的空间内部尽可能大且不形变，居中对齐
            if (t->get_type() == TextureType::TEXTURE_2D) {
                ratio = float(w) / h / ratio;
                Vector2f pos;
                Vector2f size;
                if (ratio > float(show_texture_size.x) / show_texture_size.y) {
                    // 太胖
                    size = {show_texture_size.x, show_texture_size.x / ratio};
                    pos = {show_texture_position.x, show_texture_position.y};
                } else {
                    // 太高
                    size = {show_texture_size.y * ratio, show_texture_size.y};
                    pos = {show_texture_position.x, show_texture_position.y};
                }
                Vector4f xywh{pos.x, pos.y, size.x, size.y};
                texture_display_material->set_param("xywh", xywh);
                texture_display_material->set_param("mipmap_level", show_texture_mipmap_level);
                texture_display_material->set_texture("source", t);
                const MaterialPassVariant variant = query_pass_or_throw(*texture_display_material, pass_tag);
                PipelineSetting setting;
                setting.depth_test = DepthTestMode::DISABLE;
                setting.cull_mode = CullFaceMode::DISABLE;
                bind_pass(variant, setting);
                empty_mesh.bind();
                GL.set_viewport(Viewport{0, 0, rw, rh});
                GL.draw_vertices(Topology::TRIANGLE, 0, 6);
            } else {
                ImGui::TextUnformatted("不支持此类型");
            }
        }
    }
    ImGui::End();
}

} // namespace Goonya
