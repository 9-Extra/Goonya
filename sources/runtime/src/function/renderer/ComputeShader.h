#pragma once

#include "core/RefCount.h"
#include "core/hash_helper.h"
#include "function/renderer/ShaderMaterialState.h"
#include "function/renderer/ShaderResourceBinding.h"
#include "function/renderer/ShaderVariant.h"
#include "platform/graphics/MaterialParameter.h"
#include "platform/graphics/opengl/GLShader.h"
#include "platform/graphics/opengl/GLTexture.h"
#include "resource/Resource.h"
#include "runtime/GoonyaException.h"

#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace Goonya {

struct ComputeShaderDesc final {
    std::string name;

    // 已包含生成代码和#pragma GYA_INJECT的计算着色器源码
    std::string cs_src;

    // 材质参数声明，决定per_material的std140布局
    std::vector<MaterialParameterDecl> parameters;
    // 按#texture/#image指令出现顺序保存，绑定单元按此顺序自动分配
    std::vector<TextureDecl> textures;
    std::vector<ImageDecl> images;

    std::vector<std::string> global_variant_keys;
    std::vector<std::vector<std::string>> local_variant_keys;
};

/**
 * @brief 计算着色器资源：单份计算源码、变体空间、材质参数和资源绑定布局
 *
 * 没有Pass、管线状态和渲染优先级等图形概念。
 */
class ComputeShader final : public Resource, public ShaderMaterialInfo {
private:
    std::string display_name;
    std::string cs_src;

    MaterialParameterBlockInfo material_parameters;
    std::unordered_map<std::string, Ref<GLTexture>, StringHash, StringEqual> default_textures;
    std::unordered_map<std::string, TextureType, StringHash, StringEqual> texture_types;
    std::unordered_map<std::string, TextureType, StringHash, StringEqual> image_types;

    std::unordered_map<std::string, TextureParameterInfo, StringHash, StringEqual> texture_units;
    std::unordered_map<std::string, ImageParameterInfo, StringHash, StringEqual> image_units;
    std::unordered_map<std::string, std::tuple<uint32_t, BufferBindingType>, StringHash, StringEqual>
        uniform_binding_info;

    ShaderVariantSpace variant_space;

    // 此计算着色器的变体缓存，键为完整变体码
    mutable std::unordered_map<VariantCodeSet, Ref<GLShader>> shaders;

    Ref<GLShader> compile_variant(const std::vector<std::string> &variant_keys) const;
    // 显式指定完整变体码，仅用于加载时编译零变体做绑定反射
    Ref<GLShader> query_variant_exact(VariantCodeSet variant_code) const;

public:
    explicit ComputeShader(ComputeShaderDesc &&desc);
    ComputeShader(const ComputeShader &) = delete;
    ComputeShader(ComputeShader &&) = delete;

    std::string_view get_name() const noexcept override { return display_name; }
    const MaterialParameterBlockInfo &per_material_block() const noexcept override { return material_parameters; }

    // 局部码只在此计算着色器的变体空间解释，全局码自动取当前全局状态
    Ref<GLShader> query_variant(VariantCode local_code) const;

    uint32_t get_variant_count() const noexcept { return variant_space.get_variant_count(); }
    bool has_local_variant_key(std::string_view key) const noexcept {
        return variant_space.has_local_variant_key(key);
    }
    bool set_local_variant_key(VariantCode &local_code, std::string_view key) const noexcept {
        return variant_space.set_local_variant_key(local_code, key);
    }
    bool reset_local_variant_key(VariantCode &local_code, std::string_view key) const noexcept {
        return variant_space.reset_local_variant_key(local_code, key);
    }

    const std::unordered_map<std::string, TextureParameterInfo, StringHash, StringEqual> &
    get_texture_units() const noexcept {
        return texture_units;
    }
    const std::unordered_map<std::string, ImageParameterInfo, StringHash, StringEqual> &
    get_image_units() const noexcept {
        return image_units;
    }
    const std::unordered_map<std::string, std::tuple<uint32_t, BufferBindingType>, StringHash, StringEqual> &
    get_uniform_binding_info() const noexcept {
        return uniform_binding_info;
    }
    std::optional<std::tuple<uint32_t, BufferBindingType>>
    get_uniform_info(std::string_view uniform_name) const noexcept {
        auto iter = uniform_binding_info.find(uniform_name);
        if (iter == uniform_binding_info.end()) {
            return std::nullopt;
        }
        return iter->second;
    }

    std::optional<TextureType> get_texture_type(std::string_view name) const noexcept override {
        if (auto iter = texture_types.find(name); iter != texture_types.end()) {
            return iter->second;
        }
        return std::nullopt;
    }
    std::optional<TextureType> get_image_type(std::string_view name) const noexcept override {
        if (auto iter = image_types.find(name); iter != image_types.end()) {
            return iter->second;
        }
        return std::nullopt;
    }
    bool has_uniform(std::string_view name) const noexcept override { return uniform_binding_info.contains(name); }
    Ref<GLTexture> get_default_texture(std::string_view name) const {
        if (auto iter = default_textures.find(name); iter != default_textures.end()) {
            return iter->second;
        } else {
            throw RuntimeError(std::format("纹理\"{}\"没有默认纹理", name));
        }
    }
};

} // namespace Goonya
