#pragma once

#include "core/cgmath/matrix.h"
#include "core/cgmath/vector.h"
#include "platform/graphics/opengl/GLRenderTarget.h"

namespace Goonya {

class RScene;
struct REnvironment;

// 引擎进入渲染模块的参数，由Renderer在帧边界填写
struct RenderConfig final {
    bool draw_bloom = true;
    bool skinning_on_gpu = true;
};

/**
 * @brief 一个相机这一帧用到的渲染目标
 *
 * 全部是从RenderTargetPool取得的临时资源，尺寸等于相机rect的像素尺寸，
 * 所以后处理天然只作用于此相机绘制的部分。生命周期就是这一次render_camera调用。
 */
struct ViewTargets final {
    Ref<GLFrameBuffer> color;         // 颜色+深度模板附件，几何/天空盒的绘制目标
    Ref<GLFrameBuffer> depth_prepass; // 只含可采样深度纹理，供深度预处理和着色器读取
    Ref<GLFrameBuffer> bloom[2];      // 半分辨率的辉光链
};

/**
 * @brief Pipeline传给各个Pass的共享帧数据
 *
 * 由Pipeline在render_camera中组装，Pass只读；不包含Pipeline自身。
 */
struct RenderContext final {
    RScene *scene = nullptr;
    REnvironment *env = nullptr;

    ViewTargets *targets = nullptr;
    Ref<GLFrameBuffer> frame_target; // 相机最终需要合成到的帧目标
    Viewport viewport{};             // 本相机在frame_target中的落点

    float aspect_ratio = 1.0f;
    Vector3f camera_position;
    Matrix4f view_matrix = Matrix4f::identity();
    Matrix4f view_matrix_inv = Matrix4f::identity();
    Matrix4f projection_matrix = Matrix4f::identity();
    Matrix4f view_projection_matrix = Matrix4f::identity();

    bool draw_bloom = true;
    bool skinning_on_gpu = true;
};

} // namespace Goonya
