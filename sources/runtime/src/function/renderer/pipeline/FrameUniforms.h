#pragma once

#include "function/renderer/scene/RScene.h"
#include "platform/graphics/opengl/GLBuffer.h"

namespace Goonya {

struct RenderContext;

/**
 * @brief 按当前帧的相机、环境和灯光填充per-frame uniform buffer
 * @param lights 本帧要上传的灯光，数量超过LIGHT_MAX时只取前LIGHT_MAX个
 */
Ref<GLBuffer> create_per_frame_uniform(const RenderContext &context, const SparseSet<RLight> &lights);

} // namespace Goonya
