#include "DepthPass.h"

#include "PassExecution.h"
#include "function/renderer/shader/UberShader.h"
#include "platform/graphics/Graphics.h"
#include "resource/ResMng.h"
#include "runtime/GoonyaException.h"

namespace Goonya {

DepthPass::DepthPass()
    : material(create_ref<Material>(resources.load_resource<UberShader>("shaders/depth/depth.gshader"))) {
    if (!material) {
        throw RuntimeError("加载深度着色器失败");
    }
}

void DepthPass::draw(const RenderContext &context, std::span<const CullInstance> visible_instances) const {
    GL.push_debug_group_label("Draw Depth");
    context.targets->depth_prepass->bind_draw();
    GL.clear(false, true, false);

    // 没有自定义DEPTH Pass的材质显式回退到共用深度材质
    std::optional<MaterialPassVariant> fallback = material->query_pass(pass_tag);
    if (!fallback.has_value()) {
        throw RuntimeError("加载默认深度材质失败");
    }

    draw_pass_with_tag(visible_instances, pass_tag, &*fallback,
                       [](const MaterialRenderSetting &render_setting) {
                           DrawPipelineState state;
                           state.pipeline_setting.depth_test = DepthTestMode::LESS_EQUAL;
                           state.pipeline_setting.write_red = false;
                           state.pipeline_setting.write_green = false;
                           state.pipeline_setting.write_blue = false;
                           state.pipeline_setting.write_alpha = false;
                           state.pipeline_setting.write_stencil = false;
                           if (render_setting.double_sided) {
                               state.pipeline_setting.cull_mode = CullFaceMode::DISABLE;
                           }
                           return state;
                       });

    GL.pop_debug_group_label();
}

} // namespace Goonya
