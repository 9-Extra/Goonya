#include "ComputeMaterial.h"

#include "core/RefCount.h"

#include <format>
#include <utility>

namespace Goonya {

ComputeMaterial::ComputeMaterial(ComputeShader *compute_shader)
    : ShaderMaterialState(compute_shader), compute_shader(compute_shader) {}

Ref<ComputeMaterial> ComputeMaterial::clone() const noexcept {
    Ref<ComputeMaterial> c = create_ref<ComputeMaterial>(compute_shader);
    c->local_variant_code = local_variant_code;

    c->parameters = parameters;
    c->textures = textures;
    c->images = images;
    c->external_buffers = external_buffers;
    return c;
}

ResolvedShaderResources ComputeMaterial::query_resources() const {
    update_parameter();

    ResolvedShaderResources result;
    result.shader = compute_shader->query_variant(local_variant_code);
    result.per_material_uniform = per_material;

    for (const auto &[name, info] : compute_shader->get_texture_units()) {
        Ref<GLTexture> texture;
        if (auto iter = textures.find(name); iter != textures.end()) {
            texture = iter->second;
        }
        if (!texture) {
            texture = compute_shader->get_default_texture(name);
        }
        result.textures.push_back(TextureBinding{.texture = std::move(texture), .unit = info.unit});
    }

    for (const auto &[name, info] : compute_shader->get_image_units()) {
        auto iter = images.find(name);
        if (iter == images.end() || !iter->second.image) {
            // 图像未绑定是不允许的，它没有默认
            throw RuntimeError(
                std::format("计算着色器\"{}\"中图像\"{}\"未绑定", compute_shader->get_name(), name));
        }
        const ImageBindingInfo &image = iter->second;
        result.images.push_back(ImageBinding{.image = image.image,
                                             .unit = info.unit,
                                             .mipmap_level = image.mipmap_level,
                                             .layered = image.layered,
                                             .layer = image.layer,
                                             .gl_access = info.gl_access,
                                             .gl_type = info.gl_type});
    }

    for (const auto &[name, buffer] : external_buffers) {
        if (!buffer) {
            continue;
        }
        const std::optional<std::tuple<uint32_t, BufferBindingType>> info = compute_shader->get_uniform_info(name);
        if (!info) {
            continue;
        }
        const auto [binding, type] = *info;
        if (type == BufferBindingType::UNIFORM) {
            result.uniform_buffers.push_back(BufferBinding{.buffer = buffer, .binding = binding});
        } else {
            result.shader_storage_buffers.push_back(BufferBinding{.buffer = buffer, .binding = binding});
        }
    }

    return result;
}

void ComputeMaterial::dispatch_compute(uint32_t num_groups_x, uint32_t num_groups_y, uint32_t num_groups_z) const {
    ResolvedShaderResources resources = query_resources();
    resources.bind_resources();
    resources.shader->dispatch_compute(num_groups_x, num_groups_y, num_groups_z);
}

void ComputeMaterial::dispatch_extent(uint32_t work_x, uint32_t work_y, uint32_t work_z) const {
    ResolvedShaderResources resources = query_resources();
    // 计算着色器需要保证work_group_size不为0
    const auto [x, y, z] = resources.shader->get_work_group_size();
    // 向上取整，work为0时组数也为0
    resources.bind_resources();
    resources.shader->dispatch_compute((work_x + x - 1) / x, (work_y + y - 1) / y, (work_z + z - 1) / z);
}

} // namespace Goonya
