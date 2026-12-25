#include "EnvironmentPrefilter.h"

#include "function/renderer/material/ComputeMaterial.h"
#include "function/renderer/shader/ComputeShader.h"
#include "platform/graphics/Graphics.h"
#include "platform/graphics/opengl/GLTexture.h"
#include "resource/ResMng.h"

namespace Goonya {

void prefilter_environment_map(GLTexture &env_map) {
    if (env_map.get_mipmap_levels() == 1) return;

    auto [w, h, d] = env_map.get_shape();
    Ref<ComputeMaterial> shader =
        create_ref<ComputeMaterial>(resources.load_resource<ComputeShader>("shaders/compute/split_sum_prefilter_env.cshader"));
    // 引擎纹理：预滤波计算以自己作为输入，单元0..7由引擎负责绑定
    shader->set_texture("envmap", &env_map);
    for (uint32_t level = 1; level < env_map.get_mipmap_levels(); level++) {
        shader->set_image("output_image", &env_map, level, true);
        shader->set_param("level", float(level));
        // 一个工作组处理6个面
        shader->dispatch_extent(w, h, 6);
        w /= 2;
        h /= 2;
    }
    glMemoryBarrier(GL_TEXTURE_UPDATE_BARRIER_BIT | GL_SHADER_IMAGE_ACCESS_BARRIER_BIT); // todo：封装
}

} // namespace Goonya
