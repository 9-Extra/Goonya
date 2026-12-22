#pragma once

#include "Culling.h"
#include "DebugOverlay.h"
#include "DepthPass.h"
#include "GeometryPass.h"
#include "PostProcessPass.h"
#include "RenderContext.h"
#include "SkyboxPass.h"
#include "SkinningPass.h"
#include "function/renderer/material/ComputeMaterial.h"
#include "function/renderer/material/Material.h"
#include "function/renderer/mesh/Mesh.h"
#include "function/renderer/pipeline/ShadowPass.h"
#include "function/renderer/scene/RScene.h"
#include "platform/graphics/RenderTargetPool.h"
#include "platform/graphics/opengl/GLTexture.h"

#include <span>

namespace Goonya {

class RCamera;

/**
 * @brief 渲染模块的帧执行器：管理帧目标、组装RenderContext，并驱动各个Pass
 */
class Pipeline {
private:
    RenderTargetPool render_target_pool;

    // 与屏幕等大，每帧开始时清空一次，所有激活的相机依次把自己的rect合成到它上面，再blit并翻转进后缓冲
    Ref<GLFrameBuffer> frame_target;

    // 没有环境覆盖相机时使用的兜底环境（无雾、无天空盒、默认环境光）
    REnvironment default_environment;

    // 整个引擎共用的BRDF LUT
    Ref<GLTexture> brdf_lut;

    // 阴影纹理数组
    Ref<GLTexture> shadow_2d;
    Ref<GLTexture> shadow_cube;

    Ref<ComputeMaterial> sh_coeff_material;
    // 没有材质时的兜底材质，供剔除和几何Pass使用
    Ref<Material> default_material;
    // 空的VAO，供顶点由着色器根据gl_VertexID生成的绘制使用
    Ref<Mesh> empty_mesh;

    DepthPass depth_pass;
    ShadowPass shadow_pass;
    GeometryPass geometry_pass;
    SkyboxPass skybox_pass;
    SkinningPass skinning_pass;
    PostProcessPass post_process_pass;
    DebugOverlay debug_overlay;

public:
    Pipeline();
    virtual ~Pipeline() = default;

    // 引擎视角的帧入口：场景列表和帧级开关由Renderer提供
    virtual void render(std::span<RScene *const> scenes, const RenderConfig &config);

private:
    void render_camera(RCamera *camera, const Ref<GLFrameBuffer> &target, const RenderConfig &config);
};

} // namespace Goonya
