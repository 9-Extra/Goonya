#pragma once

#include "core/RefCount.h"
#include "platform/graphics/opengl/GLBuffer.h"
#include "platform/graphics/opengl/GLShader.h"
#include "platform/graphics/opengl/GLTexture.h"

#include <cstdint>
#include <string>
#include <vector>

namespace Goonya {

// 材质纹理的声明信息，来自#texture指令
struct TextureDecl {
    std::string name;
    std::string sampler_type; // GLSL采样器类型，如sampler2D
    TextureType texture_type = TextureType::UNKNOWN;
    Ref<GLTexture> default_texture;
};

// 着色器中图像变量的声明信息，来自#image指令
struct ImageDecl {
    std::string name;
    std::string image_type; // GLSL图像类型，如imageCube
    std::string format;     // GLSL格式限定符，如rgba16f
    TextureType texture_type = TextureType::UNKNOWN;
    uint32_t gl_access = 0; // GL_READ_ONLY / GL_WRITE_ONLY / GL_READ_WRITE
    uint32_t gl_type = 0;   // 着色器要求的图像格式，如GL_RGBA32F
};

struct ImageBindingInfo {
    Ref<GLTexture> image; // 为空表示未绑定
    uint32_t mipmap_level = 0;
    bool layered = false;
    uint32_t layer = 0;
};

// 已解析到具体单元/binding的资源
struct TextureBinding final {
    Ref<GLTexture> texture;
    uint32_t unit = 0;
};

struct ImageBinding final {
    Ref<GLTexture> image;
    uint32_t unit = 0;
    uint32_t mipmap_level = 0;
    bool layered = false;
    uint32_t layer = 0;
    uint32_t gl_access = 0;
    uint32_t gl_type = 0;
};

struct BufferBinding final {
    Ref<GLBuffer> buffer;
    uint32_t binding = 0;
};

/**
 * @brief 一次着色器查询的全部资源绑定结果
 *
 * 图形Pass和计算着色器都使用同一套解析结果，但解析时的绑定布局来源不同。
 */
struct ResolvedShaderResources {
    Ref<GLShader> shader;
    Ref<GLBuffer> per_material_uniform;
    std::vector<TextureBinding> textures;
    std::vector<ImageBinding> images;
    std::vector<BufferBinding> uniform_buffers;
    std::vector<BufferBinding> shader_storage_buffers;

    // 绑定材质UBO和资源，不设置管线状态，也不改变当前着色器程序
    void bind_resources() const;
};

} // namespace Goonya
