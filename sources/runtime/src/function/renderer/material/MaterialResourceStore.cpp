#include "MaterialResourceStore.h"

#include "core/RefCount.h"
#include "core/log/Log.h"
#include "function/renderer/shader/ComputeShader.h"
#include "platform/graphics/ShaderContract.h"
#include "function/renderer/shader/UberShader.h"
#include "runtime/GoonyaException.h"

#include <cstring>
#include <format>
#include <rfl/enums.hpp>
#include <type_traits>
#include <variant>

namespace Goonya {

template <typename TShader>
MaterialResourceStore<TShader>::MaterialResourceStore(TShader *shader) : shader(shader) {
    if (!shader) {
        throw RuntimeError("无效着色器，可能着色器加载时失败了");
    }

    // 所有变体共享同一份材质参数布局
    per_material = create_ref<GLBuffer>(BufferType::MODIFIABLE, shader->per_material_block().total_size);
}

template <typename TShader>
void MaterialResourceStore<TShader>::set_texture(std::string_view name, const Ref<GLTexture> &texture) {
    if (find_engine_texture(name) != nullptr) {
        throw RuntimeError(std::format("纹理\"{}\"是引擎纹理，引擎纹理由引擎绑定，不能用材质设置", name));
    }
    const std::optional<TextureType> type = shader->get_texture_type(name);
    if (!type.has_value()) {
        // 允许设置不存在的纹理，会被忽略
        return;
    }
    // 传空表示使用着色器的默认纹理，textures中允许出现空的元素
    if (texture && texture->get_type() != *type) {
        throw RuntimeError(std::format("纹理\"{}\"在着色器中为{}类型，实际绑定了{}类型", name,
                                       rfl::enum_to_string(*type), rfl::enum_to_string(texture->get_type())));
    }
    textures[std::string(name)] = texture;
}

template <typename TShader>
void MaterialResourceStore<TShader>::set_param(const std::string &name, const MaterialParameter &value) {
    const auto &fields = shader->per_material_block().fields;
    const auto field_iter = fields.find(name);
    if (field_iter == fields.end()) {
        throw RuntimeError(std::format("材质参数\"{}\"不存在于着色器\"{}\"", name, shader->get_name()));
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

template <typename TShader>
MaterialParameter MaterialResourceStore<TShader>::get_param(const std::string &name) const noexcept {
    if (parameters.contains(name)) {
        return parameters.at(name);
    }
    const auto &fields = shader->per_material_block().fields;
    auto iter = fields.find(name);
    return iter != fields.end() ? iter->second.type_and_default_value : MaterialParameter();
}

template <typename TShader>
void MaterialResourceStore<TShader>::set_external_buffer(const std::string &name, const Ref<GLBuffer> &buffer) {
    if (shader->has_uniform(name)) {
        external_buffers[name] = buffer;
    } else {
        LOG_WARN("缓冲区\"{}\"不存在于着色器\"{}\"中，可能是被优化了？", name, shader->get_name());
    }
}

template <typename TShader>
void MaterialResourceStore<TShader>::set_image(std::string_view name, const Ref<GLTexture> &texture,
                                               uint32_t mipmap_level, bool layered, uint32_t layer) {
    const std::optional<TextureType> type = shader->get_image_type(name);
    if (!type.has_value()) {
        throw RuntimeError(std::format("图像\"{}\"不存在于着色器\"{}\"", name, shader->get_name()));
    }
    if (!texture) {
        this->images.erase(std::string(name));
        return;
    }

    if (texture->get_type() != *type) {
        throw RuntimeError(std::format("图像\"{}\"在着色器中为{}类型，实际绑定了{}类型", name, rfl::enum_to_string(*type),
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

template <typename TShader>
void MaterialResourceStore<TShader>::update_parameter() const {
    if (!is_parameters_dirty) return;
    is_parameters_dirty = false;

    const auto &fields = shader->per_material_block().fields;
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

template class MaterialResourceStore<UberShader>;
template class MaterialResourceStore<ComputeShader>;

} // namespace Goonya
