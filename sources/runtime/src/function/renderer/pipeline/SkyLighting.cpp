#include "SkyLighting.h"

#include "function/renderer/material/ComputeMaterial.h"
#include "function/renderer/scene/RScene.h"
#include "platform/graphics/Graphics.h"
#include "platform/graphics/opengl/GLBuffer.h"

#include <ranges>

namespace Goonya {

void update_environment_sh(REnvironment &env, ComputeMaterial &material) {
    if (env.is_sky_sh_coeff_updated) {
        return;
    }

    if (env.environment_map) {
        // 使用环境光纹理则计算球谐系数
        struct ResultBuffer { // 和着色器保持一致
            Vector4f out_sh_coeff[9];
        };
        Ref<GLBuffer> coeff_buffer = create_ref<GLBuffer>(BufferType::READBACK, sizeof(ResultBuffer));
        material.set_external_buffer("out_result_buffer", coeff_buffer);
        material.set_texture("skybox_texture", env.environment_map);
        material.dispatch_compute(1, 1, 1);
        glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);
        {
            StructBufferAccessor<ResultBuffer> reader(coeff_buffer, BufferMapOption::READ_ONLY);
            for (size_t i : std::views::iota(0, 9)) {
                env.sky_sh_coeff[i] = reader->out_sh_coeff[i].get_xyz();
            }
        }
    } else {
        // 使用固定的球谐系数，等同于完全均匀的常数环境光
        env.sky_sh_coeff[0] = Vector3f{0.1f, 0.1f, 0.1f};
        for (size_t i : std::views::iota(1, 9)) {
            env.sky_sh_coeff[i] = Vector3f{};
        }
    }
    env.is_sky_sh_coeff_updated = true;
}

} // namespace Goonya
