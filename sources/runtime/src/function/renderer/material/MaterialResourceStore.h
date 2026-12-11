#pragma once

#include "core/hash_helper.h"
#include "function/renderer/shader/ShaderResourceBinding.h"
#include "platform/graphics/MaterialParameter.h"
#include "platform/graphics/opengl/GLBuffer.h"
#include "platform/graphics/opengl/GLTexture.h"

#include <string>
#include <string_view>
#include <unordered_map>

namespace Goonya {

/**
 * @brief 材质持有的参数值、纹理、图像和外部缓冲区
 *
 * 图形材质和计算材质共用这份存储，差异只在于布局来自哪个着色器、以及各自如何查询变体
 * 数据在CPU保存一份，布局由TShader（实际是UberShader*或者ComputeShader*）的材质声明提供
 */
template <typename TShader>
class MaterialResourceStore {
protected:
    TShader *const shader; // 指向元着色器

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

    explicit MaterialResourceStore(TShader *shader);

    void update_parameter() const;

public:
    ~MaterialResourceStore() = default;

    void set_param(const std::string &name, const MaterialParameter &value);

    MaterialParameter get_param(const std::string &name) const noexcept;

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
