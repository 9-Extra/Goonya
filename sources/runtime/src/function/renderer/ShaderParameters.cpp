#include "ShaderParameters.h"
#include "core/RefCount.h"

#include "UberShader.h"
#include "platform/graphics/MaterialParameter.h"
#include "platform/graphics/opengl/GLBuffer.h"
#include "platform/graphics/opengl/GLShader.h"
#include "runtime/GAssert.h"
#include "runtime/GoonyaException.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <ranges>
#include <rfl/enums.hpp>
#include <type_traits>
#include <utility>
#include <variant>

namespace Goonya {

void ShaderParameters::bind_external_resources() const {
    for (const auto &[name, info] : uber_shader->get_texture_units()) {
        if (auto iter = textures.find(name); iter != textures.end() && iter->second) {
            iter->second->bind_texture(info.unit); // 绑定材质设定的纹理
        } else {
            // 绑定默认纹理
            uber_shader->get_default_texture(name)->bind_texture(info.unit);
        }
    }
    for (const auto &[name, info] : uber_shader->get_image_units()) {
        auto iter = images.find(name);
        if (iter == images.end() || !iter->second.image) {
            // 图像未绑定是不允许的，它没有默认
            throw RuntimeError(std::format("着色器\"{}\"中图像\"{}\"未绑定", uber_shader->get_name(), name));
        }
        const ImageBindingInfo &image = iter->second;
        image.image->bind_image(info.unit, image.mipmap_level, image.layered, image.layer, info.gl_access,
                                info.gl_type);
    }
    // 绑定其他buffer
    for (const auto &[binding, buffer] : std::views::enumerate(uniform_buffers)) {
        if (buffer) {
            buffer->bind_uniform((uint32_t)binding);
        }
    }
    for (const auto &[binding, buffer] : std::views::enumerate(shader_storage_buffers)) {
        if (buffer) {
            buffer->bind_storage((uint32_t)binding);
        }
    }
}

void ShaderParameters::set_texture(std::string_view name, const Ref<GLTexture> &texture) {
    if (find_engine_texture(name) != nullptr) {
        throw RuntimeError(std::format("纹理\"{}\"是引擎纹理，引擎纹理由引擎绑定，不能用材质设置", name));
    }
    auto iter = uber_shader->get_texture_units().find(name);
    if (iter == uber_shader->get_texture_units().end()) {
        // 允许设置不存在的纹理，会被忽略
        return;
    }
    // 传空表示使用着色器的默认纹理，textures中允许出现空的元素
    if (texture && texture->get_type() != iter->second.type) {
        throw RuntimeError(std::format("纹理\"{}\"在着色器中为{}类型，实际绑定了{}类型", name,
                                       rfl::enum_to_string(iter->second.type),
                                       rfl::enum_to_string(texture->get_type())));
    }
    textures[std::string(name)] = texture;
}

void ShaderParameters::set_param(const std::string &name, const MaterialParameter &value) {
    // 一般的材质属性
    const auto &fields = uber_shader->per_material_block().fields;
    const auto field_iter = fields.find(name);
    if (field_iter == fields.end()) {
        throw RuntimeError(std::format("材质参数\"{}\"不存在于着色器\"{}\"", name, uber_shader->get_name()));
    }
    if (field_iter->second.type_and_default_value.index() != value.index()) {
        throw RuntimeError(std::format("材质参数\"{}\"的类型与着色器中的声明不一致", name));
    }
    if (auto iter = parameters.find(name); iter != parameters.end()) {
        if (iter->second != value) {
            iter->second = value;
            is_parameters_dirty = true;
        }
    } else {
        parameters.emplace(name, value);
        is_parameters_dirty = true;
    }
}

void ShaderParameters::set_external_buffer(const std::string &name, const Ref<GLBuffer> &buffer) {
    auto info = uber_shader->get_uniform_info(name);
    if (info.has_value()) {
        auto [binding, type] = info.value();
        switch (type) {
        case BufferBindingType::UNIFORM: {
            if (uniform_buffers.size() <= binding) {
                uniform_buffers.resize(binding + 1);
            }
            uniform_buffers[binding] = buffer;
            break;
        }
        case BufferBindingType::SHADER_STORAGE:
            if (shader_storage_buffers.size() <= binding) {
                shader_storage_buffers.resize(binding + 1);
            }
            shader_storage_buffers[binding] = buffer;
            break;
        }
    } else {
        LOG_WARN("缓冲区\"{}\"不存在于元着色器\"{}\"，可能是被优化了？", name, uber_shader->get_name());
    }
}

void ShaderParameters::set_image(std::string_view name, const Ref<GLTexture> &texture, uint32_t mipmap_level,
                                 bool layered, uint32_t layer) {
    // texture slot可能被优化掉了
    // 传空表示不绑定图像，bind时会因为图像未绑定而报错
    auto iter = uber_shader->get_image_units().find(name);
    if (iter == uber_shader->get_image_units().end()) {
        throw RuntimeError(std::format("图形\"{}\"不存在", name));
    }
    if (!texture) {
        this->images.erase(std::string(name));
        return;
    }

    GN_ASSERT(iter->second.gl_access != 0 && iter->second.gl_type != 0);
    if (texture->get_type() != iter->second.type) {
        throw RuntimeError(std::format("图像\"{}\"在着色器中为{}类型，实际绑定了{}类型", name,
                                       rfl::enum_to_string(iter->second.type),
                                       rfl::enum_to_string(texture->get_type())));
    }
    if (mipmap_level >= texture->get_mipmap_levels()) {
        throw RuntimeError(std::format("图像\"{}\"的mipmap_level {}超过上限{}", name, mipmap_level,
                                       texture->get_mipmap_levels() - 1));
    }
    const auto layer_count = texture->get_layer_count();
    if (!layered && layer >= (uint32_t)layer_count) {
        throw RuntimeError(std::format("图像\"{}\"的layer {}超过上限{}", name, layer, layer_count - 1));
    }

    this->images[std::string(name)] = {
        .image = texture,
        .mipmap_level = mipmap_level,
        .layered = layered,
        .layer = layer,
    };
}

ShaderParameters::ShaderParameters(UberShader *uber_shader)
    : uber_shader(uber_shader), local_variant_code(0),
      current_variant_code(uber_shader->get_effective_global_key_code(), local_variant_code) {
    if (!uber_shader) {
        throw RuntimeError("无效元着色器，可能元着色器加载时失败了");
    }
    shader = uber_shader->query_variant(current_variant_code); // 保证shader总不是空的

    // 创建此材质的ConstantBuffer
    per_material = create_ref<GLBuffer>(BufferType::MODIFIABLE, uber_shader->per_material_block().total_size);
    is_parameters_dirty = true;
};

Ref<ShaderParameters> ShaderParameters::clone() const noexcept {
    Ref<ShaderParameters> c = Ref<ShaderParameters>{new ShaderParameters{uber_shader}};
    c->local_variant_code = local_variant_code;

    c->parameters = parameters;
    c->textures = textures;
    c->images = images;
    c->uniform_buffers = uniform_buffers;
    c->shader_storage_buffers = shader_storage_buffers;

    return c;
}

void ShaderParameters::update_shader_variant() const {
    VariantCodeSet code{uber_shader->get_effective_global_key_code(), local_variant_code};
    if (current_variant_code != code) [[unlikely]] {
        shader = uber_shader->query_variant(code);
        current_variant_code = code;
    }
}

static void write_material_parameter(std::byte *dst, const MaterialParameter &value) {
    std::visit(
        [dst](const auto &arg) {
            using T = std::decay_t<decltype(arg)>;
            if constexpr (!std::is_same_v<T, std::monostate>) {
                std::memcpy(dst, &arg, sizeof(arg));
            }
        },
        value);
}

void ShaderParameters::update_parameter() const {
    if (!is_parameters_dirty) return;
    is_parameters_dirty = false;

    {
        const auto &fields = uber_shader->per_material_block().fields;
        // 所有的参数都写一遍
        std::byte *base_ptr = per_material->map(BufferMapOption::WRITE_DISCARD);
        for (const auto &[name, field_info] : fields) {
            const MaterialParameter &param =
                parameters.contains(name) ? parameters.at(name) : field_info.type_and_default_value;
            GN_ASSERT(param.index() == field_info.type_and_default_value.index()); // 保证类型一致
            write_material_parameter(base_ptr + field_info.offset, param);
        }
        per_material->unmap();
    }
}

} // namespace Goonya
