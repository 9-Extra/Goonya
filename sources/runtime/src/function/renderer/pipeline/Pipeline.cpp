#include "Pipeline.h"

#include "FrameUniforms.h"
#include "SkyLighting.h"
#include "core/log/Log.h"
#include "function/renderer/shader/ComputeShader.h"
#include "imgui.h"
#include "platform/graphics/Graphics.h"
#include "platform/graphics/ShaderContract.h"
#include "platform/graphics/opengl/GLBuffer.h"
#include "platform/graphics/opengl/GLRenderTarget.h"
#include "resource/ResMng.h"
#include "runtime/GAssert.h"
#include "runtime/GoonyaException.h"

#include <format>
#include <limits>
#include <ranges>
#include <tuple>

namespace Goonya {

Pipeline::Pipeline() {
    // 没有环境覆盖相机时的兜底：无雾、无天空盒、无预过滤环境贴图
    default_environment.is_infinite = true;
    default_environment.fog_density = 0.0f;
    default_environment.fog_min_distance = 0.0f;

    brdf_lut = resources.load_resource<GLTexture>("buildin:brdf_lut");
    if (!brdf_lut) {
        throw RuntimeError("无法加载BRDF LUT");
    }
    {
        Ref<ComputeShader> compute_shader = resources.load_resource<ComputeShader>("shaders/compute/sh_integral");
        if (!compute_shader) {
            throw RuntimeError("加载球谐系数计算着色器失败");
        }
        sh_coeff_material = create_ref<ComputeMaterial>(compute_shader);
    }

    default_material = resources.load_resource<Material>("materials/default");
    if (!default_material) {
        throw RuntimeError("无法加载默认材质");
    }

    empty_mesh = create_ref<Mesh>();
    empty_mesh->set_empty(); // 只有VAO，几何由着色器用gl_VertexID生成
}

void Pipeline::render(std::span<RScene *const> scenes, const RenderConfig &config) {
    // 增加内部帧号，释放过时资源
    render_target_pool.begin_frame();

    ImGui::Begin("Rendering");

    Ref<RenderTarget> screen = GL.get_rendertarget_screen();
    auto [w, h] = screen->get_size();
    if (w == 0 || h == 0) {
        // 窗口最小化时没有可绘制区域
        ImGui::End();
        return;
    }

    // 所有相机的输出都合成到它上面，最后一次性翻转绘制到屏幕。
    // 它跨帧存活并且present时还要读，所以不进池子
    if (!frame_target || frame_target->get_size() != std::make_tuple(w, h)) {
        frame_target =
            create_render_target({.size = std::make_tuple(w, h), .color_format = TextureStorageFormat::RGB_f16});
        frame_target->set_debug_label("frame_target");
    }

    // todo: 根据相机的清除参数/环境来清除
    frame_target->bind_draw();
    GL.set_clear_parameter(Color{0.0f, 0.0f, 0.0f, 1.0f});
    GL.clear(true, false, false);

    bool has_rendered_camera = false;
    // 遍历并渲染所有激活的相机
    for (auto [camera_index, scene] : std::views::enumerate(scenes)) {
        GN_ASSERT(scene);
        for (RCamera *camera : scene->cameras) {
            GN_ASSERT(camera);
            if (!camera->is_actived()) {
                continue; // 没有被激活的相机只由使用者手动绘制
            }
            ImGui::SeparatorText(std::format("Camera {}", camera_index++).c_str());
            render_camera(camera, frame_target, config);
            has_rendered_camera = true;
        }
    }

    if (has_rendered_camera) {
        // 将帧目标的内容绘制到屏幕，因为在绘制时Y轴是倒的，所以这里需要翻转Y轴
        frame_target->blit(screen, 0, 0, w, h, 0, h, w, 0, true, false, false);
    } else {
        LOG_ERROR("没有激活的相机！");
    }

    debug_overlay.draw(*empty_mesh);

    // 渲染目标池的统计
    if (ImGui::CollapsingHeader("渲染目标池")) {
        constexpr double MIB = 1024.0 * 1024.0;
        ImGui::Text("条目: %zu，合计: %.2f MiB", render_target_pool.get_entries().size(),
                    double(render_target_pool.get_total_bytes()) / MIB);
        for (const auto &entry : render_target_pool.get_entries()) {
            ImGui::Text("  %s  %.2f MiB", entry.desc.to_string().c_str(), double(entry.desc.byte_size()) / MIB);
        }
    }

    ImGui::End();
}

void Pipeline::render_camera(RCamera *camera, const Ref<GLFrameBuffer> &target, const RenderConfig &config) {
    auto [target_w, target_h] = target->get_size();

    const Viewport viewport{.x = (int32_t)(camera->rect.x * target_w),
                            .y = (int32_t)(camera->rect.y * target_h),
                            .width = (uint32_t)(camera->rect.z * target_w),
                            .height = (uint32_t)(camera->rect.w * target_h)};
    if (viewport.width == 0 || viewport.height == 0) {
        LOG_WARN("相机的rect面积为0，跳过绘制");
        return;
    }

    ViewTargets targets{
        .color = render_target_pool.acquire_transient({.size = std::make_tuple(viewport.width, viewport.height),
                                                       .color_format = TextureStorageFormat::RGB_f16,
                                                       .depth_format = TextureStorageFormat::DEPTH_24_STENCIL_8,
                                                       .depth_is_texture = false}),
        .depth_prepass = render_target_pool.acquire_transient({.size = std::make_tuple(viewport.width, viewport.height),
                                                               .color_format = TextureStorageFormat::UNKNOWN,
                                                               .depth_format = TextureStorageFormat::DEPTH_24_STENCIL_8,
                                                               .depth_is_texture = true}),
    };

    // 本相机的所有绘制都发生在它私有的渲染目标上（与rect等大），
    // 所以后处理天然只作用于这个相机画出来的内容
    GL.set_viewport(Viewport{0, 0, viewport.width, viewport.height});
    targets.color->bind_draw();

    // 清除旧画面，todo: 根据相机的清除参数来清除
    GL.set_clear_parameter(Color{0.0f, 0.0f, 0.0f, 1.0f});
    GL.clear(true, true, true);

    RScene *scene = camera->get_scene();

    // 寻找包含且最小，接近中心的天空盒
    REnvironment *env = nullptr;
    float min_distance = std::numeric_limits<float>::infinity();
    for (auto &&s : scene->environments) {
        if (!s.is_infinite && !s.aabb.contains(camera->transform.position)) {
            continue;
        }
        float d =
            s.is_infinite ? std::numeric_limits<float>::max() : (s.aabb.center() - camera->transform.position).square();
        if (d < min_distance) {
            env = &s;
            min_distance = d;
        }
    }
    if (env == nullptr) {
        env = &default_environment; // 回退默认天空盒
    }

    update_environment_sh(*env, *sh_coeff_material);

    const float ratio = float(viewport.width) / float(viewport.height);
    const Matrix4f view_matrix = camera->get_view_matrix();
    const Matrix4f projection_matrix = camera->get_projection_matrix(ratio);
    const Matrix4f view_projection_matrix = view_matrix * projection_matrix;

    RenderContext context{
        .scene = scene,
        .env = env,
        .targets = &targets,
        .frame_target = target,
        .viewport = viewport,
        .aspect_ratio = ratio,
        .camera_position = camera->transform.position,
        .view_matrix = view_matrix,
        .view_matrix_inv = camera->get_view_matrix_inversed(),
        .projection_matrix = projection_matrix,
        .view_projection_matrix = view_projection_matrix,
        .draw_bloom = config.draw_bloom,
        .skinning_on_gpu = config.skinning_on_gpu,
    };

    Ref<GLBuffer> per_frame_uniform = create_per_frame_uniform(context, scene->lights);
    per_frame_uniform->bind_uniform(PER_FRAME_UNIFORM_BINDING);

    // 引擎纹理：保留单元只由引擎写，所以每个相机/环境只需要绑定一次，材质绑定不会覆盖它们
    GL.bind_engine_texture(EngineTexture::BRDF_LUT, brdf_lut);
    GL.bind_engine_texture(EngineTexture::PREFILTERED_ENVMAP, env->environment_map);
    GL.bind_engine_texture(EngineTexture::SKYBOX_TEXTURE, env->skybox);

    std::vector<CullInstance> visible_instances = cull(context);

    skinning_pass.draw(context, visible_instances);
    depth_pass.draw(context, visible_instances);
    geometry_pass.draw(context, visible_instances, *default_material);
    skybox_pass.draw(context, *empty_mesh);
    post_process_pass.draw(context, render_target_pool, *empty_mesh);
}

std::vector<CullInstance> Pipeline::cull(const RenderContext &context) {
    std::vector<CullInstance> visible_instances;

    const std::array<Plane, 6> worldspace_frustum = create_frustum_planes(context.view_projection_matrix);

    for (auto &&instance : context.scene->instances) {
        if (!intersect_frustum_aabb(worldspace_frustum, instance.transformed_bbox)) {
            continue; // 不在视椎体内部
        }

        visible_instances.emplace_back(CullInstance{.mesh = instance.mesh.get(),
                                                    .material = instance.material ? instance.material.get()
                                                                                  : default_material.get(),
                                                    .submesh = instance.submesh,
                                                    .per_object_uniform = instance.per_object_uniform.get(),
                                                    .distance_to_camera =
                                                        (instance.position - context.camera_position).length(),
                                                    .is_skin = instance.is_skin});
    }
    return visible_instances;
}

} // namespace Goonya
