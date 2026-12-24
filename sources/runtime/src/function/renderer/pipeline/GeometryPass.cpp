#include "GeometryPass.h"

#include "PassExecution.h"
#include "function/renderer/material/Material.h"
#include "platform/graphics/Graphics.h"
#include "platform/graphics/ShaderContract.h"
#include "platform/graphics/opengl/GLRenderTarget.h"
#include "imgui.h"
#include "runtime/GoonyaException.h"

namespace Goonya {

GeometryPass::GeometryPass() : pass_tag(SHADER_TAGS.register_or_get("LIGHT")) {}

void GeometryPass::draw(const RenderContext &context, std::span<const CullInstance> visible_instances,
                        const Material &fallback_material) const {
    GL.push_debug_group_label("Draw Geometry");
    ImGui::BulletText("Visible Instances: %zu", visible_instances.size());
    context.targets->color->bind_draw();

    // 引擎纹理：深度纹理在draw_depth中填写，此时已经可以读取
    GL.bind_engine_texture(EngineTexture::CAMERA_DEPTH, context.targets->depth_prepass->get_depth_texture());

    // 缺少LIGHT Pass的材质回退到默认材质
    std::optional<MaterialPassVariant> fallback = fallback_material.query_pass(pass_tag);
    if (!fallback.has_value()) {
        throw RuntimeError("默认材质缺少LIGHT Pass");
    }

    draw_pass_with_tag(visible_instances, pass_tag, &*fallback,
                       [](const MaterialRenderSetting &render_setting) {
                           DrawPipelineState state;
                           state.render_priority = render_setting.render_priority;
                           if (render_setting.double_sided) {
                               state.pipeline_setting.cull_mode = CullFaceMode::DISABLE;
                           }
                           return state;
                       });

    GL.pop_debug_group_label();
}

} // namespace Goonya
