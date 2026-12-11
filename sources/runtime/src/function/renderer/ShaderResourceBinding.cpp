#include "ShaderResourceBinding.h"

#include "function/renderer/PipelineLayout.h"

namespace Goonya {

void ResolvedShaderResources::bind_resources() const {
    // 绑定所有变体共享的材质uniform buffer
    if (per_material_uniform && per_material_uniform->get_size() != 0) {
        per_material_uniform->bind_uniform(PER_MATERIAL_UNIFORM_BINDING);
    }
    for (const TextureBinding &binding : textures) {
        binding.texture->bind_texture(binding.unit);
    }
    for (const ImageBinding &binding : images) {
        binding.image->bind_image(binding.unit, binding.mipmap_level, binding.layered, binding.layer,
                                  binding.gl_access, binding.gl_type);
    }
    for (const BufferBinding &binding : uniform_buffers) {
        binding.buffer->bind_uniform(binding.binding);
    }
    for (const BufferBinding &binding : shader_storage_buffers) {
        binding.buffer->bind_storage(binding.binding);
    }
}

} // namespace Goonya
