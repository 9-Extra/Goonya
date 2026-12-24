#include "ShadowPass.h"
#include "core/cgmath/matrix.h"
#include "function/renderer/pipeline/PassExecution.h"
#include "platform/graphics/PipelineSetting.h"
#include "rfl/enums.hpp"
#include <optional>
#include <ranges>

namespace Goonya {

// NOLINTNEXTLINE(readability-make-member-function-const)
void ShadowPass::draw(const RenderContext &context) {
    GL.push_debug_group_label("Draw Shadow");
    for (const auto &[i, light] : std::views::enumerate(context.scene->lights)) {
        if (light.shadow_texture_index == -1) {
            continue;
        }
        GL.push_debug_group_label(std::format("Light {}：{}", i, rfl::enum_to_string(light.type)));
        switch (light.type) {
        case LightType::DIRECTION:
        case LightType::SPOT: {
            const Matrix4f view_projection = light.shadow_view_matrix * light.shadow_projection_matrix;
            std::vector<CullInstance> visible_instances =
                cull(*context.scene, light.position, view_projection, nullptr);
            auto per_view = create_per_view_uniform(context, light.position, light.shadow_view_matrix,
                                                    light.shadow_projection_matrix);
            per_view->bind_uniform(PER_VIEW_UNIFORM_BINDING);
            std::tuple<uint32_t, uint32_t> size{context.shadow_2d->get_shape().x, context.shadow_2d->get_shape().y};
            Ref<GLFrameBuffer> rt = create_ref<GLFrameBuffer>(size);
            rt->set_depth_texture_layer(context.shadow_2d, light.shadow_texture_index);
            rt->bind_draw();

            GL.set_viewport(Viewport(0, 0, context.shadow_2d->get_shape().x, context.shadow_2d->get_shape().y));
            GL.set_clear_parameter({}, 1.0f);
            GL.clear(false, true, false);

            draw_pass(
                visible_instances,
                [shadow_pass_tag = this->shadow_pass_tag,
                 depth_pass_tag = this->depth_pass_tag](const Material *material) {
                    // 先找阴影pass，如果没有就用深度pass
                    auto variant = material->query_pass(shadow_pass_tag);
                    if (!variant) {
                        variant = material->query_pass(depth_pass_tag);
                    }
                    return variant;
                },
                [](const ShaderPass *pass, const MaterialRenderSetting &render_setting) {
                    // 现在这是混乱的，一个pass的管线设置既可以在着色器内配置，又可以在pass定义中修改
                    // 计划后续改为使用MaterialRenderSetting + pass内定义，不再在着色器内定义
                    PipelineSetting setting = pass->get_pipeline_setting();

                    // 覆盖来自着色器的设置
                    setting.write_depth = true;
                    setting.write_red = false;
                    setting.write_green = false;
                    setting.write_blue = false;
                    setting.write_alpha = false;

                    const bool double_sided = render_setting.double_sided;
                    if (double_sided) {
                        setting.cull_mode = CullFaceMode::DISABLE;
                    }
                    return setting;
                });
            break;
        }
        case LightType::POINT: {
            // PX NX PY NY PZ NZ
            // CubeMap纹理方向记法：假想站在立方体中心，向四面八方观察立方体，Z取从里往外的方向，但是X取从外往里的方向，Y则是倒过来的（也就是说XY和直觉是相反的）
            // Y轴的翻转在透视投影矩阵中处理了，Z轴本来是对的，因此还需要额外额外在X轴上翻转
            // 所以即使NZ的映射因为世界空间和相机空间相同理论上是单位矩阵，X向量却是(-1, 0, 0)
            // 注意整个计算下来一共翻转了两次，顶点环绕顺序又变成正的了，和其它Pass的情况不同
            Matrix3f view_matrix_six[6]{
                {0, 0, -1, 0, 1, 0, -1, 0, 0}, {0, 0, 1, 0, 1, 0, 1, 0, 0},  {1, 0, 0, 0, 0, -1, 0, -1, 0},
                {1, 0, 0, 0, 0, 1, 0, 1, 0},   {1, 0, 0, 0, 1, 0, 0, 0, -1}, {-1, 0, 0, 0, 1, 0, 0, 0, 1},
            };
            for (uint32_t i = 0; i < 6; i++) {
                const Matrix4f view_matrix =
                    Matrix4f::identity().translate(-light.position) * Matrix4f(view_matrix_six[i]);
                const Matrix4f view_projection = view_matrix * light.shadow_projection_matrix;
                std::vector<CullInstance> visible_instances =
                    cull(*context.scene, light.position, view_projection, nullptr);
                auto per_view =
                    create_per_view_uniform(context, light.position, view_matrix, light.shadow_projection_matrix);
                per_view->bind_uniform(PER_VIEW_UNIFORM_BINDING);
                std::tuple<uint32_t, uint32_t> size{context.shadow_cube->get_shape().x,
                                                    context.shadow_cube->get_shape().y};
                Ref<GLFrameBuffer> rt = create_ref<GLFrameBuffer>(size);
                rt->set_depth_texture_layer(context.shadow_cube, light.shadow_texture_index * 6 + i);
                rt->bind_draw();

                GL.set_viewport(Viewport(0, 0, context.shadow_cube->get_shape().x, context.shadow_cube->get_shape().y));
                GL.set_clear_parameter({}, 1.0f);
                GL.clear(false, true, false);

                draw_pass(
                    visible_instances,
                    [shadow_pass_tag = this->shadow_pass_tag,
                     depth_pass_tag = this->depth_pass_tag](const Material *material) {
                        // 先找阴影pass，如果没有就用深度pass
                        auto variant = material->query_pass(shadow_pass_tag);
                        if (!variant) {
                            variant = material->query_pass(depth_pass_tag);
                        }
                        return variant;
                    },
                    [](const ShaderPass *pass, const MaterialRenderSetting &render_setting) {
                        // 现在这是混乱的，一个pass的管线设置既可以在着色器内配置，又可以在pass定义中修改
                        // 计划后续改为使用MaterialRenderSetting + pass内定义，不再在着色器内定义
                        PipelineSetting setting = pass->get_pipeline_setting();

                        // 因为翻转了两次，最终结果为与网格定义保持一致
                        setting.front_face = FrontFace::CW;
                        // 覆盖来自着色器的设置
                        setting.write_depth = true;
                        setting.write_red = false;
                        setting.write_green = false;
                        setting.write_blue = false;
                        setting.write_alpha = false;

                        const bool double_sided = render_setting.double_sided;
                        if (double_sided) {
                            setting.cull_mode = CullFaceMode::DISABLE;
                        }
                        return setting;
                    });
            }
            break;
        }
        }
        GL.pop_debug_group_label();
    }
    GL.pop_debug_group_label();
}
} // namespace Goonya