#pragma once

#include "Material.h"
#include "ShaderTag.h"
#include "platform/graphics/RenderTargetPool.h"
#include "core/cgmath/matrix.h"
#include "core/cgmath/vector.h"
#include "function/renderer/Camera.h"
#include "function/renderer/ComputeMaterial.h"
#include "function/renderer/RScene.h"
#include "platform/graphics/opengl/GLMesh.h"
#include "platform/graphics/opengl/GLRenderTarget.h"
#include "platform/graphics/opengl/GLTexture.h"
#include "resource/Resource.h"

#include <optional>
#include <vector>

namespace Goonya {

// NOLINTNEXTLINE(cppcoreguidelines-pro-type-member-init)
struct CullInstance {
    Mesh *mesh;
    Material *material;
    SubMesh submesh;
    GLBuffer *per_object_uniform;
    float distance_to_camera;
    bool is_skin;
};

class Pipeline {
private:
    /**
     * @brief 一个相机这一帧用到的渲染目标，全部是从RenderTargetPool取得的临时资源
     *
     * 尺寸等于相机rect的像素尺寸，所以后处理天然只作用于此相机绘制的部分。
     * 生命周期就是这一次render_camera调用，结束后自动还给池子。
     */
    struct ViewTargets {
        Ref<GLFrameBuffer> color;         // 颜色+深度模板附件，几何/天空盒的绘制目标
        Ref<GLFrameBuffer> depth_prepass; // 只含可采样深度纹理，供深度预处理和着色器读取
        Ref<GLFrameBuffer> bloom[2];      // 半分辨率的辉光链
    };

    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-member-init)
    struct ViewInfo {
        ViewTargets *targets;            // 本相机私有的绘制目标
        Ref<GLFrameBuffer> frame_target; // 相机最终需要合成到的帧目标
        Viewport viewport;               // 本相机在frame_target中的落点

        float aspect_ratio;
        REnvironment *env;
        RScene *scene;

        // 冗余，但防止重复计算
        Vector3f camera_position; // 用于计算距离
        Matrix4f view_matrix;
        Matrix4f projection_matrix;
        Matrix4f view_projection_matrix;
    };

    ShaderTagId light_pass_tag = SHADER_TAGS.register_or_get("LIGHT");
    ShaderTagId depth_pass_tag = SHADER_TAGS.register_or_get("DEPTH");
    ShaderTagId skybox_pass_tag = SHADER_TAGS.register_or_get("SKYBOX");
    ShaderTagId post_process_pass_tag = SHADER_TAGS.register_or_get("POST_PROCESS");

    RenderTargetPool render_target_pool;

    // 与屏幕等大，每帧开始时清空一次，所有激活的相机依次把自己的rect合成到它上面。
    // 跨帧存活并且present时还要读，所以不进池子
    Ref<GLFrameBuffer> frame_target;

    // 没有环境覆盖相机时使用的兜底环境（无雾、无天空盒、默认环境光）
    REnvironment default_environment;

    Ref<Material> skybox_material;
    Ref<Material> default_material;

    Ref<Material> depth_material;

    // 整个引擎共用的BRDF LUT
    Ref<GLTexture> brdf_lut;
    
    Ref<ComputeMaterial> sh_coeff_material;
    Ref<ComputeMaterial> skinning_material;

    // 空的VAO，供顶点由着色器根据gl_VertexID生成的绘制使用
    Ref<Mesh> empty_mesh;
    Ref<Material> postprocess_material;

    Ref<Material> guassian_blur_material_horizontal;
    Ref<Material> guassian_blur_material_vertical;
    Ref<Material> bright_extract_material;

    bool texture_preview_windows_open = true;
    bool show_texture = true;
    float show_texture_mipmap_level = 0;
    Vector2f show_texture_position{0.75, 0.75};
    Vector2f show_texture_size{0.25, 0.25};
    AssetKey show_texture_key = "buildin:white";
    Ref<Material> texture_display_material;

public:
    Pipeline();
    virtual ~Pipeline() = default;

    virtual void render();

private:
    void render_camera(RCamera *camera, const Ref<GLFrameBuffer> &target);

    std::vector<CullInstance> cull(ViewInfo &camera_info);

    void compute_skinning(ViewInfo &camera_info, std::vector<CullInstance> &visible_instances);

    void draw_depth(ViewInfo &camera_info, std::vector<CullInstance> &visible_instances);
    void draw_geometry(ViewInfo &camera_info, std::vector<CullInstance> &visible_instances);
    void draw_skybox(ViewInfo &camera_info);
    void draw_postprocess(ViewInfo &camera_info);

    // 把一个指定纹理画在屏幕上方便查看
    void draw_texture_preview();

    /**
     * @brief 用一个材质把src的颜色纹理画到dst上
     * @param viewport 在dst上的落点，为空时铺满dst
     * @note 材质必须有名为"source"的纹理参数
     */
    void screen_paint(const Ref<GLFrameBuffer> &dst, const Ref<GLFrameBuffer> &src, Ref<Material> material,
                      std::optional<Viewport> viewport = std::nullopt);
};

} // namespace Goonya
