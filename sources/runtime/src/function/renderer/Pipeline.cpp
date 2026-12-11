#include "Pipeline.h"
#include "core/RefCount.h"
#include "core/cgmath/matrix.h"
#include "core/cgmath/transform.h"
#include "core/cgmath/vector.h"
#include "core/clock/GameClock.h"
#include "core/log/Log.h"
#include "function/renderer/ComputeMaterial.h"
#include "function/renderer/Material.h"
#include "function/renderer/Mesh.h"
#include "function/renderer/PipelineLayout.h"
#include "function/renderer/RScene.h"
#include "function/renderer/Renderer.h"
#include "function/renderer/SkinningMesh.h"
#include "function/renderer/UberShader.h"
#include "imgui.h"
#include "platform/graphics/Graphics.h"
#include "platform/graphics/opengl/GLBuffer.h"
#include "platform/graphics/opengl/GLMesh.h"
#include "platform/graphics/opengl/GLRenderTarget.h"
#include "platform/graphics/opengl/GLTexture.h"
#include "resource/ResMng.h"
#include "runtime/GAssert.h"
#include "runtime/GoonyaException.h"
#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <limits>
#include <misc/cpp/imgui_stdlib.h>
#include <optional>
#include <ranges>
#include <span>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Goonya {

/**
 * @brief 从矩阵重建视锥体
 *
 * @param mat 任意可以投影到OpenGL裁剪空间的矩阵（乘在右边的版本，Y轴翻转没有实际影响）
 * @return 视锥体的6个平面，法线向视椎体内，没有归一化
 */
std::array<Plane, 6> create_frustum_planes(const Matrix4f &mat) noexcept {
    Matrix4f col = mat.transpose();

    Plane p0 = Plane{col[3] + col[0]};
    Plane p1 = Plane{col[3] - col[0]};
    Plane p2 = Plane{col[3] + col[1]};
    Plane p3 = Plane{col[3] - col[1]};
    Plane p4 = Plane{col[3] + col[2]};
    Plane p5 = Plane{col[3] - col[2]};

    return {p0, p1, p2, p3, p4, p5};
}

/**
 * @brief 判断AABB和视锥体（6个平面）是否相交
 *
 * @param frustum 视锥体的6个平面，法线向视椎体内
 * @param aabb 包围盒
 */
bool intersect_frustum_aabb(const std::array<Plane, 6> &frustum, const BoundingBox &aabb) noexcept {
    // 计算AABB的中心点和半长（半宽高）
    Vector3f center = aabb.center();
    Vector3f extents = aabb.max - center; // 一半长度

    // 对每个视锥体平面进行测试
    for (int i = 0; i < 6; i++) {
        const Plane &p = frustum[i];

        Vector3f extent_distance = p.normal * extents;
        float r = std::abs(extent_distance.x) + std::abs(extent_distance.y) + std::abs(extent_distance.z);

        // 计算中心点到平面的距离
        float distance = p.normal.dot(center) + p.d;

        // distance < 0说明中心点在视椎体外
        // 而distance + r < 0说明AABB所有顶点中最靠近平面内部的顶点也在视椎体外，可以剔除
        // 如果使用distance - r < 0，则只会保留整个包围盒都在视锥体内部的物体
        if (distance + r < 0) {
            return false;
        }
    }

    // 如果所有平面测试都通过，则AABB与视锥体相交或在其内部
    return true;
}

// -------------------------Pipeline-----------------------------

// 一次draw call所需的底层渲染状态
// NOLINTNEXTLINE(cppcoreguidelines-pro-type-member-init)
struct DrawInstance {
    RenderPriority render_priority;
    GLShader *shader;
    // 同一材质的实例共享这份资源绑定，指针同时作为材质身份
    const ResolvedShaderResources *resources;

    GLBuffer *per_object_uniform;
    Mesh *mesh;
    SubMesh submesh;
    // 已按材质渲染设置翻译好的管线状态
    PipelineSetting pipeline_setting;
};

namespace {

// 绘制单元排序：先按优先级，再按着色器、网格、材质和子网格分组
struct DrawInstanceLess final {
    bool operator()(const DrawInstance &a, const DrawInstance &b) const {
        return std::tie(a.render_priority, a.shader, a.resources, a.mesh, a.submesh.start_index) <
               std::tie(b.render_priority, b.shader, b.resources, b.mesh, b.submesh.start_index);
    }
};

/**
 * @brief 查询材质在指定Pass下的变体
 * @throw RuntimeError 材质使用的元着色器没有该Pass
 */
MaterialPassVariant query_pass_or_throw(const Material &material, ShaderTagId tag) {
    std::optional<MaterialPassVariant> variant = material.query_pass(tag);
    if (!variant.has_value()) {
        throw RuntimeError(std::format("材质使用的元着色器\"{}\"没有Pass\"{}\"",
                                       material.get_uber_shader()->get_name(), SHADER_TAGS.get_name(tag)));
    }
    return std::move(*variant);
}

// 应用Pass默认管线状态，并绑定着色器与材质资源
void bind_pass(const MaterialPassVariant &variant) {
    GL.set_pipeline_state(variant.pass->get_pipeline_setting());
    variant.resources.shader->bind_draw();
    variant.resources.bind_resources();
}

/**
 * @brief 为一组可见实例构建绘制单元并执行绘制
 * @param pass_tag 本次绘制的Pass
 * @param fallback 材质缺少该Pass时使用的变体；传nullptr表示跳过这些实例
 * @param less 绘制排序方法
 */
template <typename Less>
    requires std::invocable<Less, const DrawInstance &, const DrawInstance &>
void draw_pass(const std::vector<CullInstance> &visible_instances, ShaderTagId pass_tag,
               MaterialPassVariant *fallback, Less less) {
    // 每个材质只查询一次Pass，实例共享同一份变体
    std::unordered_map<const Material *, std::optional<MaterialPassVariant>> material_variants;
    material_variants.reserve(visible_instances.size());

    std::vector<DrawInstance> draw_instances;
    draw_instances.reserve(visible_instances.size());
    for (const CullInstance &instance : visible_instances) {
        auto [iter, inserted] = material_variants.try_emplace(instance.material);
        if (inserted) {
            iter->second = instance.material->query_pass(pass_tag);
        }
        MaterialPassVariant *variant = iter->second.has_value() ? &*iter->second : fallback;
        if (variant == nullptr) {
            // 材质没有该Pass且未提供回退，跳过这个实例
            continue;
        }

        // 双面材质禁用面剔除，法线翻转由着色器负责
        const bool double_sided = instance.material->get_render_setting().double_sided;
        PipelineSetting setting = variant->pass->get_pipeline_setting();
        if (double_sided) {
            setting.cull_mode = CullFaceMode::DISABLE;
        }

        draw_instances.emplace_back(DrawInstance{
            .render_priority = variant->render_priority,
            .shader = variant->resources.shader.get(),
            .resources = &variant->resources,
            .per_object_uniform = instance.per_object_uniform,
            .mesh = instance.mesh,
            .submesh = instance.submesh,
            .pipeline_setting = setting,
        });
    }

    std::ranges::sort(draw_instances, less);

    GLShader *last_shader = nullptr;
    Mesh *last_mesh = nullptr;
    const ResolvedShaderResources *last_resources = nullptr;
    std::optional<PipelineSetting> last_pipeline_setting;

    for (const DrawInstance &instance : draw_instances) {
        if (last_shader != instance.shader) {
            instance.shader->bind_draw();
            last_shader = instance.shader;
        }

        if (last_mesh != instance.mesh) {
            instance.mesh->bind();
            last_mesh = instance.mesh;
        }

        if (!last_pipeline_setting.has_value() || *last_pipeline_setting != instance.pipeline_setting) {
            GL.set_pipeline_state(instance.pipeline_setting);
            last_pipeline_setting = instance.pipeline_setting;
        }

        if (last_resources != instance.resources) {
            instance.resources->bind_resources();
            last_resources = instance.resources;
        }

        instance.per_object_uniform->bind_uniform(PER_OBJECT_UNIFORM_BINDING);
        GL.draw_submesh(instance.submesh);
    }
}

} // namespace

Pipeline::Pipeline() {
    // 没有环境覆盖相机时的兜底：无雾、无天空盒、无预过滤环境贴图
    default_environment.is_infinite = true;
    default_environment.fog_density = 0.0f;
    default_environment.fog_min_distance = 0.0f;

    skybox_mesh = resources.load_resource<Mesh>("buildin:skybox_cube");
    skybox_material = create_ref<Material>(resources.load_resource<UberShader>("shaders/skybox/skybox"));

    if (!skybox_mesh) {
        throw RuntimeError("无法加载天空盒模型");
    }

    default_material = resources.load_resource<Material>("materials/default");
    if (!default_material) {
        throw RuntimeError("无法加载默认材质");
    }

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
    {
        auto uber = resources.load_resource<UberShader>("shaders/depth/depth");
        if (!uber) {
            throw RuntimeError("加载深度着色器失败");
        }
        depth_material = create_ref<Material>(uber);
    }

    // -----------------蒙皮----------------
    {
        auto compute_shader = resources.load_resource<ComputeShader>("shaders/compute/skinning");
        if (!compute_shader) {
            throw RuntimeError("加载蒙皮计算着色器失败");
        }
        skinning_material = create_ref<ComputeMaterial>(compute_shader);
    }
    // ---------------后处理-------------------
    Ref<UberShader> postprocess_shader = resources.load_resource<UberShader>("shaders/post_process/basic");
    if (!postprocess_shader) {
        throw RuntimeError("无法加载后处理着色器");
    }
    postprocess_material = create_ref<Material>(postprocess_shader.get());

    postprocess_quad_mesh = create_ref<Mesh>();
    postprocess_quad_mesh->set_empty(); // 空的网格体

    guassian_blur_material_horizontal =
        create_ref<Material>(resources.load_resource<UberShader>("shaders/post_process/guass"));
    if (!guassian_blur_material_horizontal) {
        throw RuntimeError("无法加载高斯模糊着色器");
    }
    guassian_blur_material_horizontal->set_local_variant_key("HORIZONTAL");
    guassian_blur_material_vertical = guassian_blur_material_horizontal->clone();
    guassian_blur_material_vertical->set_local_variant_key("VERTICAL");

    bright_extract_material =
        create_ref<Material>(resources.load_resource<UberShader>("shaders/post_process/extract_bright"));
    if (!bright_extract_material) {
        throw RuntimeError("无法加载亮度提取着色器");
    }

    texture_display_material =
        create_ref<Material>(resources.load_resource<UberShader>("shaders/post_process/texture_to_screen"));
}

void Pipeline::render() {
    // 增加内部帧好，释放过时资源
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
    for (auto [camera_index, scene] : std::views::enumerate(renderer.scenes)) {
        GN_ASSERT(scene);
        for (RCamera *camera : scene->cameras) {
            GN_ASSERT(camera);
            if (!camera->is_actived()) {
                continue; // 没有被激活的相机只由使用者手动绘制
            }
            ImGui::SeparatorText(std::format("Camera {}", camera_index++).c_str());
            render_camera(camera, frame_target);
            has_rendered_camera = true;
        }
    }

    if (has_rendered_camera) {
        // 将帧目标的内容绘制到屏幕，因为在绘制时Y轴是倒的，所以这里需要翻转Y轴
        frame_target->blit(screen, 0, 0, w, h, 0, h, w, 0, true, false, false);
    } else {
        LOG_ERROR("没有激活的相机！");
    }

    draw_texture_preview();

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

void Pipeline::render_camera(RCamera *camera, const Ref<GLFrameBuffer> &target) {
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

    if (!env->is_sky_sh_coeff_updated) {
        if (env->environment_map) {
            // 使用环境光纹理则计算球谐系数
            struct ResultBuffer { // 和着色器保持一致
                Vector4f out_sh_coeff[9];
            };
            Ref<GLBuffer> coeff_buffer = create_ref<GLBuffer>(BufferType::READBACK, sizeof(ResultBuffer));
            sh_coeff_material->set_external_buffer("out_result_buffer", coeff_buffer);
            sh_coeff_material->set_texture("skybox_texture", env->environment_map);
            sh_coeff_material->dispatch_compute(1, 1, 1);
            glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);
            {
                StructBufferAccessor<ResultBuffer> reader(coeff_buffer, BufferMapOption::READ_ONLY);
                for (size_t i : std::views::iota(0, 9)) {
                    env->sky_sh_coeff[i] = reader->out_sh_coeff[i].get_xyz();
                }
            }
        } else {
            // 使用固定的球谐系数，等同于完全均匀的常数环境光
            env->sky_sh_coeff[0] = Vector3f{0.1f, 0.1f, 0.1f};
            for (size_t i : std::views::iota(1, 9)) {
                env->sky_sh_coeff[i] = Vector3f{};
            }
        }
        env->is_sky_sh_coeff_updated = true;
    }

    const float ratio = float(viewport.width) / float(viewport.height);
    const Matrix4f view_matrix = camera->get_view_matrix();
    const Matrix4f projection_matrix = camera->get_projection_matrix(ratio);
    const Matrix4f view_projection_matrix = view_matrix * projection_matrix;
    Vector3f camera_pos = camera->transform.position;

    ViewInfo view_info{
        .targets = &targets,
        .frame_target = target,
        .viewport = viewport,
        .aspect_ratio = ratio,
        .env = env,
        .scene = scene,
        .camera_position = camera->transform.position,
        .view_matrix = view_matrix,
        .projection_matrix = projection_matrix,
        .view_projection_matrix = view_projection_matrix,
    };

    Ref<GLBuffer> per_frame_uniform =
        create_ref<GLBuffer>(BufferType::MODIFIABLE, sizeof(PerFrameData)); // 用于一般渲染每帧变化的数据

    {
        // 填充per_frame uniform数据
        StructBufferAccessor<PerFrameData> data(per_frame_uniform, BufferMapOption::WRITE_DISCARD);
        // 视图矩阵
        data->view_matrix = view_matrix.transpose();
        // 视图矩阵的逆矩阵
        data->view_matrix_inv = camera->get_view_matrix_inversed().transpose();
        data->projection_matrix = projection_matrix.transpose();
        // 透视投影矩阵
        data->view_projection_matrix = view_projection_matrix.transpose();
        // 相机位置
        data->camera_position = camera_pos;
        // 雾参数
        GN_ASSERT(env->fog_density >= 0.0f);
        data->fog_density = env->fog_density;
        data->fog_min_distance = env->fog_min_distance;
        data->time = std::chrono::duration_cast<std::chrono::duration<float, std::milli>>(GAME_CLOCK.total()).count();
        data->screen_size = {(float)viewport.width, (float)viewport.height};
        // 灯光参数
        for (size_t i : std::views::iota(0, 9)) {
            data->sky_sh_coeff[i] = Vector4f{env->sky_sh_coeff[i], 0};
        }
        uint32_t count = static_cast<uint32_t>(std::min<size_t>(scene->lights.size(), LIGHT_MAX));
        for (const auto &[i, l] : std::views::enumerate(scene->lights)) {
            if (i >= LIGHT_MAX) {
                LOG_WARN("光源数量({})超出上限({})", scene->lights.size(), LIGHT_MAX);
                break;
            }
            GN_ASSERT_MSG(is_nearly_equal(l.direction.square(), 1.0f), "光的方向没有归一化");
            data->light_list[i].position = l.position;
            data->light_list[i].type = std::to_underlying(l.type);
            data->light_list[i].direction = l.direction;
            data->light_list[i].outer_range = l.outer_range;
            data->light_list[i].intensity = l.linear_color * l.intensity;
            data->light_list[i].inner_range = l.inner_range;
        }
        data->light_num = count;
        // 填充结束
    }
    // 绑定per_frame uniform buffer
    per_frame_uniform->bind_uniform(PER_FRAME_UNIFORM_BINDING);

    // 引擎纹理：保留单元只由引擎写，所以每个相机/环境只需要绑定一次，材质绑定不会覆盖它们
    GL.bind_engine_texture(EngineTexture::BRDF_LUT, brdf_lut);
    GL.bind_engine_texture(EngineTexture::PREFILTERED_ENVMAP, env->environment_map);
    GL.bind_engine_texture(EngineTexture::SKYBOX_TEXTURE, env->skybox);

    std::vector<CullInstance> visible_instances = cull(view_info);

    compute_skinning(view_info, visible_instances);

    draw_depth(view_info, visible_instances);

    draw_geometry(view_info, visible_instances);

    draw_skybox(view_info);

    draw_postprocess(view_info);
}

// NOLINTNEXTLINE(readability-convert-member-functions-to-static)
std::vector<CullInstance> Pipeline::cull(ViewInfo &camera_info) {

    std::vector<CullInstance> visible_instances;

    const std::array<Plane, 6> worldspace_frustum = create_frustum_planes(camera_info.view_projection_matrix);

    for (auto &&instance : camera_info.scene->instances) {
        if (!intersect_frustum_aabb(worldspace_frustum, instance.transformed_bbox)) {
            continue; // 不在视椎体内部
        }

        visible_instances.emplace_back(
            CullInstance{.mesh = instance.mesh.get(),
                         .material = instance.material ? instance.material.get() : default_material.get(),
                         .submesh = instance.submesh,
                         .per_object_uniform = instance.per_object_uniform.get(),
                         .distance_to_camera = (instance.position - camera_info.camera_position).length(),
                         .is_skin = instance.is_skin});
    }
    return visible_instances;
}

// NOLINTNEXTLINE(readability-convert-member-functions-to-static)
void Pipeline::compute_skinning(ViewInfo &camera_info, std::vector<CullInstance> &visible_instances) {
    GL.push_debug_group_label("Compute Skin");
    for (auto &instance : visible_instances) {
        if (!instance.is_skin) {
            continue;
        }
        GN_ASSERT(dynamic_cast<SkinningMesh *>(instance.mesh)); // 必然是SkinningMesh*
        SkinningMesh *mesh = (SkinningMesh *)instance.mesh;
        if (mesh->last_mesh_update_frame >= mesh->last_pose_matrix_update_frame) {
            continue;
        }
        mesh->last_mesh_update_frame = mesh->last_pose_matrix_update_frame;

        if (renderer.skinning_on_gpu) {
            GN_ASSERT_MSG(mesh->pose_matrix_buffer, "蒙皮的姿态矩阵未初始化");
            skinning_material->set_external_buffer("vertex_mesh_buffer", mesh->get_mesh_buffer());
            skinning_material->set_external_buffer("joint_weight", mesh->get_skin_buffer());
            skinning_material->set_external_buffer("pose_matrix_buffer", mesh->pose_matrix_buffer);
            skinning_material->set_external_buffer("out_vertex_mesh_buffer", mesh->get_blended_mesh_buffer());
            skinning_material->dispatch_extent((uint32_t)mesh->get_vertex_count(), 1, 1);
        } else {
            const std::vector<std::array<Matrix4f, 2>> &pose_matrix = mesh->pose_matrix_buffer_cpu;
            GN_ASSERT_MSG(!pose_matrix.empty(), "蒙皮的姿态矩阵未初始化");
            const std::vector<SkinVertex> &joint_weight = *mesh->get_skin_data();
            std::span<const SkinMeshVertex> mesh_data = mesh->get_mesh_buffer_data();

            std::vector<SkinMeshVertex> blended_mesh_data(mesh->get_vertex_count(), SkinMeshVertex{});
            for (size_t k : std::views::iota(size_t(0), mesh->get_vertex_count())) {
                SkinMeshVertex v;
                auto [joint, weight] = joint_weight[k];
                Vector3f tangent;
                for (size_t i : std::views::iota(0, 4)) {
                    if (weight[i] == 0) {
                        continue;
                    }
                    const std::array<Matrix4f, 2> &p = pose_matrix[joint[i]];
                    v.position += (Vector4f{mesh_data[k].position, 1.0f} * p[0]).get_xyz() * weight[i];
                    v.normal += (Vector4f{mesh_data[k].normal, 0.0f} * p[1]).get_xyz() * weight[i];
                    tangent += (Vector4f{mesh_data[k].tangent.get_xyz(), 0.0f} * p[0]).get_xyz() * weight[i];
                }
                v.normal = v.normal.normalize();
                v.tangent = Vector4f{tangent.normalize(), mesh_data[k].tangent.w};
                blended_mesh_data[k] = v;
            }

            mesh->write_skinned_vertices(blended_mesh_data);
        }
    }

    if (renderer.skinning_on_gpu) {
        glMemoryBarrier(GL_VERTEX_ATTRIB_ARRAY_BARRIER_BIT); // todo：封装
    }
    GL.pop_debug_group_label();
}

// NOLINTNEXTLINE(readability-convert-member-functions-to-static)
void Pipeline::draw_depth(ViewInfo &camera_info, std::vector<CullInstance> &visible_instances) {
    GL.push_debug_group_label("Draw Depth");
    camera_info.targets->depth_prepass->bind_draw();
    GL.clear(false, true, false);

    // 没有自定义DEPTH Pass的材质显式回退到共用深度材质
    std::optional<MaterialPassVariant> fallback = depth_material->query_pass(depth_pass_tag);
    if (!fallback.has_value()) {
        throw RuntimeError("加载默认深度材质失败");
    }

    draw_pass(visible_instances, depth_pass_tag, &*fallback, DrawInstanceLess{});

    GL.pop_debug_group_label();
}

// NOLINTNEXTLINE(readability-convert-member-functions-to-static, readability-make-member-function-const)
void Pipeline::draw_geometry(ViewInfo &camera_info, std::vector<CullInstance> &visible_instances) {
    GL.push_debug_group_label("Draw Geometry");
    ImGui::BulletText("Visible Instances: %zu", visible_instances.size());
    camera_info.targets->color->bind_draw();

    // 引擎纹理：深度纹理在draw_depth中填写，此时已经可以读取
    GL.bind_engine_texture(EngineTexture::CAMERA_DEPTH, camera_info.targets->depth_prepass->get_depth_texture());

    // 缺少LIGHT Pass的材质回退到默认材质
    std::optional<MaterialPassVariant> default_variant = default_material->query_pass(light_pass_tag);
    if (!default_variant.has_value()) {
        throw RuntimeError("默认材质缺少LIGHT Pass");
    }

    draw_pass(visible_instances, light_pass_tag, &*default_variant, DrawInstanceLess{});

    GL.pop_debug_group_label();
}

void Pipeline::draw_skybox(ViewInfo &camera_info) {
    if (camera_info.env->skybox == nullptr) {
        return;
    }
    GL.push_debug_group_label("Draw Skybox");

    camera_info.targets->color->bind_draw();

    Matrix4f view_matrix_only_rotation = Matrix4f(camera_info.view_matrix.to_matrix3());
    Matrix4f skybox_view_perspective_matrix = (view_matrix_only_rotation * camera_info.projection_matrix).transpose();
    Ref<GLBuffer> skybox_per_pass =
        create_ref<GLBuffer>(BufferType::DEVICE_ONLY, std::as_bytes(std::span(&skybox_view_perspective_matrix, 1)));
    skybox_per_pass->bind_uniform(PER_PASS_UNIFORM_BINDING);
    // 绑定天空盒材质
    skybox_material->set_param("color_permutation", camera_info.env->skybox_permutation);
    const MaterialPassVariant skybox_variant = query_pass_or_throw(*skybox_material, skybox_pass_tag);
    bind_pass(skybox_variant);
    skybox_mesh->bind();
    GL.draw_submesh(skybox_mesh->get_submeshes().at(0));

    GL.pop_debug_group_label();
}

void Pipeline::draw_postprocess(ViewInfo &camera_info) {
    GL.push_debug_group_label("Draw Postprocess");
    ViewTargets &targets = *camera_info.targets;
    auto [width, height] = targets.color->get_size();

    if (renderer.draw_bloom) {
        // 用于bloom的渲染缓冲只需要一半大小。两张都是同一帧内取的，
        // 池子不会把同一块目标发放两次，所以一定拿到互不相同的两张
        const RenderTargetDesc bloom_desc{
            .size = std::tuple<uint32_t, uint32_t>{std::max(1u, width / 2), std::max(1u, height / 2)},
            .color_format = TextureStorageFormat::RGB_f16};
        for (auto &target : targets.bloom) {
            target = render_target_pool.acquire_transient(bloom_desc);
        }

        screen_paint(targets.bloom[0], targets.color, bright_extract_material);
        screen_paint(targets.bloom[1], targets.bloom[0], guassian_blur_material_horizontal);
        screen_paint(targets.bloom[0], targets.bloom[1], guassian_blur_material_vertical);

        postprocess_material->set_local_variant_key("BLOOM");
        postprocess_material->set_texture("bloom", targets.bloom[0]->get_color_texture(0));
    } else {
        postprocess_material->remove_local_variant_key("BLOOM");
    }

    // 直接写进相机帧目标
    screen_paint(camera_info.frame_target, targets.color, postprocess_material, camera_info.viewport);

    GL.pop_debug_group_label();
}

void Pipeline::draw_texture_preview() {
    Ref<GLTexture> t;
    if (ImGui::Begin("Display Texture", &texture_preview_windows_open)) {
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
                const MaterialPassVariant variant = query_pass_or_throw(*texture_display_material, post_process_pass_tag);
                bind_pass(variant);
                postprocess_quad_mesh->bind();
                GL.set_viewport(Viewport{0, 0, rw, rh});
                GL.draw_vertices(Topology::TRIANGLE, 0, 6);
            } else {
                ImGui::TextUnformatted("不支持此类型");
            }
        }
    }
    ImGui::End();
}

void Pipeline::screen_paint(const Ref<GLFrameBuffer> &dst, const Ref<GLFrameBuffer> &src, Ref<Material> material,
                            std::optional<Viewport> viewport) {
    dst->bind_draw();
    material->set_texture("source", src->get_color_texture(0));
    const MaterialPassVariant variant = query_pass_or_throw(*material, post_process_pass_tag);
    bind_pass(variant);
    postprocess_quad_mesh->bind();
    if (!viewport.has_value()) {
        auto [w, h] = dst->get_size();
        viewport = Viewport{0, 0, w, h};
    }
    GL.set_viewport(*viewport);
    GL.draw_vertices(Topology::TRIANGLE, 0, 6);
}

} // namespace Goonya
