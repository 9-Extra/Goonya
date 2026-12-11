#pragma once

#include "core/hash_helper.h"
#include "function/renderer/ShaderResourceBinding.h"
#include "platform/graphics/MaterialParameter.h"
#include "platform/graphics/opengl/GLBuffer.h"
#include "platform/graphics/opengl/GLTexture.h"

#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace Goonya {

/**
 * @brief 着色器向材质状态提供的只读元信息
 *
 * 图形UberShader和ComputeShader都实现此接口，材质状态据此校验参数和资源。
 */
class ShaderMaterialInfo {
public:
    virtual ~ShaderMaterialInfo() = default;

    virtual std::string_view get_name() const noexcept = 0;
    virtual const MaterialParameterBlockInfo &per_material_block() const noexcept = 0;
    virtual std::optional<TextureType> get_texture_type(std::string_view name) const noexcept = 0;
    virtual std::optional<TextureType> get_image_type(std::string_view name) const noexcept = 0;
    // 整个着色器中是否存在此uniform/storage buffer（图形着色器需检查所有Pass）
    virtual bool has_uniform(std::string_view name) const noexcept = 0;
};

/**
 * @brief 材质侧与图形/计算无关的状态：参数值、纹理、图像、外部缓冲区和材质UBO
 *
 * 数据在CPU保存一份，布局由对应的ShaderMaterialInfo提供。
 */
class ShaderMaterialState {
protected:
    const ShaderMaterialInfo *const shader_info;

    // 所有参数在内存中保存一份，所有变体共享同一布局
    std::unordered_map<std::string, MaterialParameter> parameters;
    // 材质纹理和图像，绑定时按着色器声明映射到具体单元
    std::unordered_map<std::string, Ref<GLTexture>, StringHash, StringEqual>
        textures; // 名称 -> 纹理，为空表示使用着色器的默认纹理
    std::unordered_map<std::string, ImageBindingInfo, StringHash, StringEqual>
        images; // 名称 -> 绑定，image为空表示未绑定
    std::unordered_map<std::string, Ref<GLBuffer>, StringHash, StringEqual> external_buffers;

    mutable bool is_parameters_dirty = true;

    // 设备侧，所有变体共享
    Ref<GLBuffer> per_material;

    explicit ShaderMaterialState(const ShaderMaterialInfo *shader_info);

    void update_parameter() const;

public:
    virtual ~ShaderMaterialState() = default;

    const ShaderMaterialInfo *get_shader_info() const noexcept { return shader_info; }

    void set_param(const std::string &name, const MaterialParameter &value);
    MaterialParameter get_param(const std::string &name) const noexcept {
        if (parameters.contains(name)) {
            return parameters.at(name);
        } else {
            const auto &fields = shader_info->per_material_block().fields;
            auto iter = fields.find(name);
            return iter != fields.end() ? iter->second.type_and_default_value : MaterialParameter();
        }
    }

    void set_external_buffer(const std::string &name, const Ref<GLBuffer> &buffer);

    /**
     * @brief 设置材质的纹理
     *
     * @param name 纹理名称
     * @param texture 纹理对象
     * @note 必须在绘制查询之前调用
     */
    void set_texture(std::string_view name, const Ref<GLTexture> &texture);

    /**
     * @brief 设置材质的直接图像访问
     *
     * @param name 纹理名称
     * @param texture 纹理对象
     * @note 必须在绘制查询之前调用
     */
    void set_image(std::string_view name, const Ref<GLTexture> &texture, uint32_t mipmap_level = 0,
                   bool layered = false, uint32_t layer = 0);
};

} // namespace Goonya
