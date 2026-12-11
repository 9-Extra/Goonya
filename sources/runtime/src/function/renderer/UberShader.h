#pragma once

#include "core/RefCount.h"
#include "core/hash_helper.h"
#include "function/renderer/ShaderMaterialState.h"
#include "function/renderer/ShaderResourceBinding.h"
#include "function/renderer/ShaderTag.h"
#include "function/renderer/ShaderVariant.h"
#include "function/renderer/RPriority.h"
#include "platform/graphics/PipelineSetting.h"
#include "platform/graphics/opengl/GLShader.h"
#include "platform/graphics/opengl/GLTexture.h"
#include "resource/Resource.h"
#include "runtime/GoonyaException.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace Goonya {

// 单个Pass的源码、变体、资源布局和默认管线状态
struct ShaderPassDesc final {
    ShaderTagId tag = INVALIED_SHADER_TAG;
    std::string vs_src;
    std::string ps_src;

    PipelineSetting pipeline_setting; // 此Pass默认的渲染管线设置
    RenderPriority render_priority = RenderPriority::OPAQUE;

    /**
     * 局部变体只能在对应的材质上更改，不同Pass的局部变体互相独立。
     * 全局变体由ShaderPass各自声明并取全局状态的掩码，因此不同Pass可以订阅不同的全局变体。
     * 变体不能影响材质参数对应的UniformBuffer的参数和内存布局。
     *
     * 每个外层vector是一个组，内层是组内的变体（每组中有且只有一个变体启用）
     */
    std::vector<std::string> global_variant_keys;
    std::vector<std::vector<std::string>> local_variant_keys;
    // 当前Pass实际绑定的纹理/图像，按出现顺序分配单元
    std::vector<TextureDecl> textures;
    std::vector<ImageDecl> images;
};

struct UberShaderDesc final {
    std::string name;

    // 整个UberShader共享的材质声明，所有Pass生成完全相同的per_material布局
    std::vector<MaterialParameterDecl> parameters;
    // 所有Pass声明的纹理/图像并集，同名声明必须类型及默认资源一致
    std::vector<TextureDecl> textures;
    std::vector<ImageDecl> images;

    std::vector<ShaderPassDesc> passes; // 保证不会重复
};

/**
 * @brief 一个Pass的不可变部分：源码、变体空间、绑定布局和默认管线状态
 *
 * 材质参数per_material的布局由UberShader共享，不在这里保存。
 * 变体缓存按Pass隔离，不同Pass的局部变体码只在各自的变体空间里解释。
 */
class ShaderPass final {
private:
    std::string vs_src;
    std::string ps_src;

    PipelineSetting pipeline_setting;
    RenderPriority render_priority = RenderPriority::OPAQUE;

    ShaderVariantSpace variant_space;

    std::unordered_map<std::string, std::tuple<uint32_t, BufferBindingType>, StringHash, StringEqual>
        uniform_binding_info; // 此Pass全部uniform/storage buffer的绑定点和类型
    std::unordered_map<std::string, TextureParameterInfo, StringHash, StringEqual>
        texture_units; // 此Pass的材质纹理名称、类型及单元
    std::unordered_map<std::string, ImageParameterInfo, StringHash, StringEqual>
        image_units; // 此Pass的图像名称、类型及单元

    // 此Pass的变体缓存，键为完整变体码
    mutable std::unordered_map<VariantCodeSet, Ref<GLShader>> shaders;

    Ref<GLShader> compile_variant(const std::vector<std::string> &variant_keys) const;
    // 显式指定完整变体码，仅用于加载时编译零变体做绑定反射
    Ref<GLShader> query_variant_exact(VariantCodeSet variant_code) const;

public:
    explicit ShaderPass(ShaderPassDesc &&desc);
    ShaderPass(const ShaderPass &) = delete;
    ShaderPass &operator=(const ShaderPass &) = delete;
    ShaderPass(ShaderPass &&) noexcept = default;
    ShaderPass &operator=(ShaderPass &&) noexcept = default;

    // 局部码只在此Pass的变体空间里解释，全局码自动取当前全局状态，编译结果按变体缓存
    Ref<GLShader> query_variant(VariantCode local_code) const;

    const PipelineSetting &get_pipeline_setting() const noexcept { return pipeline_setting; }
    RenderPriority get_render_priority() const noexcept { return render_priority; }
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

    const std::unordered_map<std::string, std::tuple<uint32_t, BufferBindingType>, StringHash, StringEqual> &
    get_uniform_binding_info() const noexcept {
        return uniform_binding_info;
    }
    const std::unordered_map<std::string, TextureParameterInfo, StringHash, StringEqual> &
    get_texture_units() const noexcept {
        return texture_units;
    }
    const std::unordered_map<std::string, ImageParameterInfo, StringHash, StringEqual> &
    get_image_units() const noexcept {
        return image_units;
    }
    std::optional<std::tuple<uint32_t, BufferBindingType>>
    get_uniform_info(std::string_view uniform_name) const noexcept {
        auto iter = uniform_binding_info.find(uniform_name);
        if (iter == uniform_binding_info.end()) {
            return std::nullopt;
        }
        return iter->second;
    }
};

class UberShader final : public Resource, public ShaderMaterialInfo {
protected:
    std::string display_name;

    // 默认材质参数（所有Pass共享）
    MaterialParameterBlockInfo material_parameters;
    // 纹理名称 -> 默认纹理 (来自#texture指令)，所有Pass共享逻辑值
    std::unordered_map<std::string, Ref<GLTexture>, StringHash, StringEqual> default_textures;
    // 共享资源声明的类型并集，材质按名称设置资源时据此校验
    std::unordered_map<std::string, TextureType, StringHash, StringEqual> texture_types;
    std::unordered_map<std::string, TextureType, StringHash, StringEqual> image_types;

    // 标签 -> Pass
    std::unordered_map<ShaderTagId, ShaderPass> passes;

public:
    explicit UberShader(UberShaderDesc &&desc);
    UberShader(const UberShader &) = delete;
    UberShader(UberShader &&) = delete;

    std::string_view get_name() const noexcept override { return display_name; }
    const MaterialParameterBlockInfo &per_material_block() const noexcept override { return material_parameters; }

    bool has_pass(ShaderTagId tag) const noexcept { return passes.contains(tag); }
    const ShaderPass *find_pass(ShaderTagId tag) const noexcept {
        if (auto iter = passes.find(tag); iter != passes.end()) {
            return &iter->second;
        }
        return nullptr;
    }
    const std::unordered_map<ShaderTagId, ShaderPass> &get_passes() const noexcept { return passes; }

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
    bool has_uniform(std::string_view name) const noexcept override;
    Ref<GLTexture> get_default_texture(std::string_view name) const {
        if (auto iter = default_textures.find(name); iter != default_textures.end()) {
            return iter->second;
        } else {
            throw RuntimeError(std::format("纹理\"{}\"没有默认纹理", name));
        }
    }
};

} // namespace Goonya
