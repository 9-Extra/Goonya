#include "Pipeline.h"
#include "core/RefCount.h"
#include "core/cgmath/matrix.h"
#include "core/cgmath/transform.h"
#include "core/cgmath/vector.h"
#include "core/clock/GameClock.h"
#include "core/log/Log.h"
#include "function/renderer/Material.h"
#include "function/renderer/Mesh.h"
#include "function/renderer/PipelineLayout.h"
#include "function/renderer/RPriority.h"
#include "function/renderer/RScene.h"
#include "function/renderer/Renderer.h"
#include "function/renderer/SkinningMesh.h"
#include "function/renderer/UberShader.h"
#include "imgui.h"
#include "platform/graphics/Graphics.h"
#include "platform/graphics/opengl/GLBuffer.h"
#include "platform/graphics/opengl/GLMesh.h"
#include "platform/graphics/opengl/GLRenderTarget.h"
#include "platform/graphics/opengl/GLShader.h"
#include "platform/graphics/opengl/GLTexture.h"
#include "resource/ResMng.h"
#include "runtime/GAssert.h"
#include "runtime/GoonyaException.h"

#include <cstddef>
#include <cstdint>
#include <exception>
#include <misc/cpp/imgui_stdlib.h>
#include <ranges>
#include <span>
#include <tuple>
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

// NOLINTNEXTLINE(cppcoreguidelines-pro-type-member-init)
struct DrawInstance {
    RenderPriority priority;
    GLShader *shader;
    Mesh *mesh;
    Material *material; // 为了额外资源，比如纹理

    GLBuffer *per_object_uniform;
    SubMesh submesh;
};

Pipeline::Pipeline() {
    skybox_mesh = resources.load_resource<Mesh>("buildin:skybox_cube");
    skybox_material = create_ref<Material>(resources.load_resource<UberShader>("shaders/skybox/skybox"));

    if (!skybox_mesh) {
        throw RuntimeError("无法加载天空盒模型");
    }

    brdf_lut = resources.load_resource<GLTexture>("buildin:brdf_lut");
    if (!brdf_lut) {
        throw RuntimeError("无法加载BRDF LUT");
    }
    {
        auto uber = resources.load_resource<UberShader>("shaders/depth/depth");
        if (!uber) {
            throw RuntimeError("无法深度着色器失败");
        }
        depth_material = create_ref<Material>(uber);
    }

    // -----------------蒙皮----------------
    {
        auto uber = resources.load_resource<UberShader>("shaders/compute/skinning");
        if (!uber) {
            throw RuntimeError("加载蒙皮计算着色器失败");
        }
        skinning_material = create_ref<ComputeMaterial>(uber);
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
    ImGui::Begin("Rendering");

    Ref<RenderTarget> screen = GL.get_rendertarget_screen();
    auto [w, h] = screen->get_size();

    Ref<GLFrameBuffer> replace_render_target; // 替换渲染目标，保证支持纹理读取以及最后的翻转
    // 建立大小相同的渲染目标
    {
        replace_render_target = create_ref<GLFrameBuffer>(std::make_tuple(w, h));
        replace_render_target->set_depth_stencil_renderbuffer(TextureStorageFormat::DEPTH_24_STENCIL_8);
        Ref<GLTexture> color_texture =
            create_ref<GLTexture>(TextureType::TEXTURE_2D, TextureStorageFormat::RGB_f16, Vector3i(w, h, 1), 1);
        replace_render_target->attach_color_texture(0, color_texture);
        GN_ASSERT(replace_render_target->check_status());
    }

    if (!renderer.active_cameras.empty()) {
        for (auto [i, camera] : std::views::enumerate(renderer.active_cameras)) {
            GN_ASSERT(camera && camera->is_actived());
            ImGui::SeparatorText(std::format("Camera {}", i).c_str());
            render_camera(camera, replace_render_target);
        }
    } else {
        LOG_ERROR("没有相机绑定到屏幕！");
    }

    draw_texture_preview();

    // 翻转并绘制到屏幕
    replace_render_target->blit(screen, 0, 0, w, h, 0, h, w, 0, true, false, false);
    ImGui::End();
}

void Pipeline::render_camera(RCamera *camera, Ref<GLFrameBuffer> &target) {
    auto [w, h] = target->get_size();
    RScene *scene = camera->get_scene();

    const Viewport viewport{.x = (int32_t)(camera->rect.x * w),
                            .y = (int32_t)(camera->rect.y * h),
                            .width = (uint32_t)(camera->rect.z * w),
                            .height = (uint32_t)(camera->rect.w * h)};
    GL.set_viewport(viewport);

    target->bind_draw();

    // 清除旧画面，todo: 根据相机的清除参数来清除
    GL.set_clear_parameter(Color{0.0f, 0.0f, 0.0f, 1.0f});
    GL.clear(true, true, true);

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

    const float ratio = float(viewport.width) / float(viewport.height);
    const Matrix4f view_matrix = camera->get_view_matrix();
    const Matrix4f projection_matrix = camera->get_projection_matrix(ratio);
    const Matrix4f view_projection_matrix = view_matrix * projection_matrix;
    Vector3f camera_pos = camera->transform.position;

    ViewInfo view_info{
        .target = target,
        .aspect_ratio = ratio,
        .env = env,
        .camera = camera,
        .scene = scene,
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
        data->perspective_matrix = projection_matrix.transpose();
        // 透视投影矩阵
        data->view_perspective_matrix = view_projection_matrix.transpose();
        // 相机位置
        data->camera_position = camera_pos;
        // 雾参数
        GN_ASSERT(env->fog_density >= 0.0f);
        data->fog_density = env->fog_density;
        data->fog_min_distance = env->fog_min_distance;
        data->time = std::chrono::duration_cast<std::chrono::duration<float, std::milli>>(GAME_CLOCK.total()).count();
        data->screen_size = {(float)viewport.width, (float)viewport.height};
        // 灯光参数
        data->ambient_light = env->ambient_light;
        if (scene->lights.size() > POINTLIGHT_MAX) {
            LOG_WARN("点光源数量({})超出上限({})", scene->lights.size(), POINTLIGHT_MAX);
        }
        uint32_t count = static_cast<uint32_t>(std::min<size_t>(scene->lights.size(), POINTLIGHT_MAX));
        for (const auto &[i, l] : std::views::enumerate(scene->lights)) {
            data->pointlight_list[i].position = l.position;
            data->pointlight_list[i].intensity = l.linear_color * l.intensity;
        }
        data->pointlight_num = count;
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

    Ref<Material> default_material = resources.load_resource<Material>("materials/default");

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
                         .distance_to_camera = (instance.position - camera_info.camera->transform.position).length(),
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
    auto [w, h] = camera_info.target->get_size();
    camera_info.depth_fbo = create_ref<GLFrameBuffer>(std::make_tuple(w, h));
    auto depth_texture =
        create_ref<GLTexture>(TextureType::TEXTURE_2D, TextureStorageFormat::DEPTH_24_STENCIL_8, Vector3i(w, h, 1), 1);
    camera_info.depth_fbo->set_depth_texture(depth_texture);
    GN_ASSERT(camera_info.depth_fbo->check_status());

    camera_info.depth_fbo->bind_draw();
    GL.clear(false, true, false);

    depth_material->bind();

    for (auto &instance : visible_instances) {
        instance.mesh->bind();
        instance.per_object_uniform->bind_uniform(PER_OBJECT_UNIFORM_BINDING);
        GL.draw_submesh(instance.submesh);
    }
    GL.pop_debug_group_label();
}
// NOLINTNEXTLINE(readability-convert-member-functions-to-static)
void Pipeline::draw_geometry(ViewInfo &camera_info, std::vector<CullInstance> &visible_instances) {
    GL.push_debug_group_label("Draw Geometry");
    ImGui::BulletText("Visible Instances: %zu", visible_instances.size());
    camera_info.target->bind_draw();

    // 引擎纹理：深度纹理在draw_depth中创建，此时已经可以读取
    GL.bind_engine_texture(EngineTexture::CAMERA_DEPTH, camera_info.depth_fbo->get_depth_texture());

    std::vector<DrawInstance> draw_instances;
    draw_instances.reserve(visible_instances.size());
    for (auto &instance : visible_instances) {
        draw_instances.emplace_back(DrawInstance{
            .priority = instance.material->get_render_priority(),
            .shader = instance.material->get_shader().get(),
            .mesh = instance.mesh,
            .material = instance.material,
            .per_object_uniform = instance.per_object_uniform,
            .submesh = instance.submesh,
        });
    }

    std::ranges::sort(draw_instances, [](const DrawInstance &a, const DrawInstance &b) {
        return std::tie(a.priority, a.shader, a.mesh, a.material) < std::tie(b.priority, b.shader, b.mesh, b.material);
    });

    GLShader *last_shader = nullptr;
    Mesh *last_mesh = nullptr;
    Material *last_material = nullptr;

    for (auto &instance : draw_instances) {
        if (last_shader != instance.shader) {
            instance.shader->bind_draw();
            last_shader = instance.shader;
        }

        if (last_mesh != instance.mesh) {
            instance.mesh->bind();
            last_mesh = instance.mesh;
        }
        if (last_material != instance.material) {
            GL.set_pipeline_state(instance.material->get_pipeline_setting());
            instance.material->get_per_material_uniform()->bind_uniform(PER_MATERIAL_UNIFORM_BINDING);
            instance.material->bind_external_resources();
            last_material = instance.material;
        }

        instance.per_object_uniform->bind_uniform(PER_OBJECT_UNIFORM_BINDING);
        GL.draw_submesh(instance.submesh);
    }
    GL.pop_debug_group_label();
}

void Pipeline::draw_skybox(ViewInfo &camera_info) {
    if (camera_info.env->skybox == nullptr) {
        return;
    }
    GL.push_debug_group_label("Draw Skybox");

    camera_info.target->bind_draw();

    Matrix4f skybox_view_perspective_matrix =
        (camera_info.camera->get_skybox_view_matrix() * camera_info.projection_matrix).transpose();
    Ref<GLBuffer> skybox_per_pass =
        create_ref<GLBuffer>(BufferType::DEVICE_ONLY, std::as_bytes(std::span(&skybox_view_perspective_matrix, 1)));
    skybox_per_pass->bind_uniform(PER_PASS_UNIFORM_BINDING);
    // 绑定天空盒材质
    skybox_material->bind();
    skybox_material->set_param("color_permutation", camera_info.env->skybox_permutation);
    skybox_mesh->bind();
    GL.draw_submesh(skybox_mesh->get_submeshes().at(0));
    
    GL.pop_debug_group_label();
}

void Pipeline::draw_postprocess(ViewInfo &camera_info) {
    GL.push_debug_group_label("Draw Postprocess");
    // 后处理
    auto [width, height] = GL.get_rendertarget_screen()->get_size();

    Ref<GLFrameBuffer> pingpong[2] = {camera_info.target, nullptr};
    // 初始化一个和pingpong[0]完全相同的渲染缓冲
    {
        pingpong[1] = create_ref<GLFrameBuffer>(std::make_tuple(width, height));
        pingpong[1]->set_depth_stencil_renderbuffer(TextureStorageFormat::DEPTH_24_STENCIL_8);
        Ref<GLTexture> color_texture = create_ref<GLTexture>(TextureType::TEXTURE_2D, TextureStorageFormat::RGB_f16,
                                                             Vector3i(width, height, 1), 1);
        pingpong[1]->attach_color_texture(0, color_texture);
        GN_ASSERT(pingpong[1]->check_status());
    }

    if (renderer.draw_bloom) {
        // 用于bloom的渲染缓冲只需要一半大小
        uint32_t bloom_w = width / 2;
        uint32_t bloom_h = height / 2;

        Ref<GLFrameBuffer> bloom_render_target[2];
        for (auto &target : bloom_render_target) {
            target = create_ref<GLFrameBuffer>(std::make_tuple(bloom_w, bloom_h));
            Ref<GLTexture> color_texture = create_ref<GLTexture>(TextureType::TEXTURE_2D, TextureStorageFormat::RGB_f16,
                                                                 Vector3i(bloom_w, bloom_h, 1), 1);
            color_texture->set_warp_mode(TextureWarpMode::CLAMP);
            color_texture->set_filter_mode(TextureFilterMode::BILINEAR);
            target->attach_color_texture(0, color_texture);
        }

        screen_paint(bloom_render_target[0], pingpong[0], bright_extract_material);
        screen_paint(bloom_render_target[1], bloom_render_target[0], guassian_blur_material_horizontal);
        screen_paint(bloom_render_target[0], bloom_render_target[1], guassian_blur_material_vertical);

        postprocess_material->set_local_variant_key("BLOOM");
        postprocess_material->set_texture("bloom", bloom_render_target[0]->get_color_texture(0));
        screen_paint(pingpong[1], pingpong[0], postprocess_material);

        // 保证最终结果在target
        pingpong[1]->blit(camera_info.target);
    } else {
        postprocess_material->remove_local_variant_key("BLOOM");
        screen_paint(pingpong[1], pingpong[0], postprocess_material);

        // 保证最终结果在target
        pingpong[1]->blit(camera_info.target);
    }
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
                texture_display_material->bind();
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

void Pipeline::screen_paint(Ref<GLFrameBuffer> dst, Ref<GLFrameBuffer> src, Ref<Material> material) {
    dst->bind_draw();
    material->set_texture("source", src->get_color_texture(0));
    material->bind();
    postprocess_quad_mesh->bind();
    auto [w, h] = dst->get_size();
    GL.set_viewport(Viewport{0, 0, w, h});
    GL.draw_vertices(Topology::TRIANGLE, 0, 6);
}

} // namespace Goonya
