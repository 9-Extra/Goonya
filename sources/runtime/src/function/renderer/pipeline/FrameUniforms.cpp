#include "FrameUniforms.h"

#include "RenderContext.h"
#include "core/clock/GameClock.h"
#include "core/log/Log.h"
#include "function/renderer/scene/RScene.h"
#include "platform/graphics/ShaderContract.h"
#include "runtime/GAssert.h"

#include <algorithm>
#include <chrono>
#include <ranges>

namespace Goonya {

Ref<GLBuffer> create_per_frame_uniform(const RenderContext &context, const SparseSet<RLight> &lights) {
    Ref<GLBuffer> per_frame_uniform =
        create_ref<GLBuffer>(BufferType::MODIFIABLE, sizeof(PerFrameData)); // 用于一般渲染每帧变化的数据

    StructBufferAccessor<PerFrameData> data(per_frame_uniform, BufferMapOption::WRITE_DISCARD);
    // 视图矩阵
    data->view_matrix = context.view_matrix.transpose();
    // 视图矩阵的逆矩阵
    data->view_matrix_inv = context.view_matrix_inv.transpose();
    data->projection_matrix = context.projection_matrix.transpose();
    // 透视投影矩阵
    data->view_projection_matrix = context.view_projection_matrix.transpose();
    // 相机位置
    data->camera_position = context.camera_position;
    // 雾参数
    GN_ASSERT(context.env->fog_density >= 0.0f);
    data->fog_density = context.env->fog_density;
    data->fog_min_distance = context.env->fog_min_distance;
    data->time = std::chrono::duration_cast<std::chrono::duration<float, std::milli>>(GAME_CLOCK.total()).count();
    data->screen_size = {(float)context.viewport.width, (float)context.viewport.height};
    // 灯光参数
    for (size_t i : std::views::iota(0, 9)) {
        data->sky_sh_coeff[i] = Vector4f{context.env->sky_sh_coeff[i], 0};
    }
    uint32_t count = static_cast<uint32_t>(std::min<size_t>(lights.size(), LIGHT_MAX));
    for (const auto &[i, l] : std::views::enumerate(lights)) {
        if (i >= LIGHT_MAX) {
            LOG_WARN("光源数量({})超出上限({})", lights.size(), LIGHT_MAX);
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

    return per_frame_uniform;
}

} // namespace Goonya
