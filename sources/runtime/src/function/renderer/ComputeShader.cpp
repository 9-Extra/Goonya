#include "ComputeShader.h"

#include "function/renderer/PipelineLayout.h"

#include <format>
#include <utility>

namespace Goonya {

ComputeShader::ComputeShader(ComputeShaderDesc &&desc)
    : display_name(std::move(desc.name)), cs_src(std::move(desc.cs_src)),
      variant_space(std::move(desc.global_variant_keys), std::move(desc.local_variant_keys)) {

    // 纹理的默认资源和类型，材质按名称设置时据此校验
    for (auto &&texture : desc.textures) {
        if (find_engine_texture(texture.name) != nullptr) {
            throw RuntimeError(std::format("纹理\"{}\"是引擎纹理，不能通过#texture声明默认纹理", texture.name));
        }
        if (!texture.default_texture) {
            throw RuntimeError(std::format("纹理\"{}\"的默认纹理加载失败", texture.name));
        }
        default_textures.emplace(texture.name, std::move(texture.default_texture));
        texture_types.emplace(texture.name, texture.texture_type);
    }
    for (const ImageDecl &image : desc.images) {
        image_types.emplace(image.name, image.texture_type);
    }

    // 按声明顺序手动计算std140布局
    this->material_parameters = build_material_parameter_block(desc.parameters);

    // 绑定单元按声明顺序分配，与源码中生成的layout(binding = N)一致
    uint32_t next_texture_unit = MATERIAL_TEXTURE_UNIT_BEGIN;
    for (const TextureDecl &texture : desc.textures) {
        texture_units.emplace(texture.name, TextureParameterInfo{texture.texture_type, next_texture_unit++});
    }
    uint32_t next_image_unit = MATERIAL_IMAGE_UNIT_BEGIN;
    for (const ImageDecl &image : desc.images) {
        image_units.emplace(image.name,
                            ImageParameterInfo{image.texture_type, next_image_unit++, image.gl_access, image.gl_type});
    }

    // 立即编译零变体用于反射外部缓冲区绑定
    Ref<GLShader> shader = query_variant_exact(VariantCodeSet{0});

    GLShaderIntrospector introspector{shader.get()};
    this->uniform_binding_info = introspector.get_uniform_binding_info();
}

Ref<GLShader> ComputeShader::compile_variant(const std::vector<std::string> &variant_keys) const {
    return GLShader::compile_compute(shader_source_inject(cs_src, variant_keys));
}

Ref<GLShader> ComputeShader::query_variant_exact(VariantCodeSet variant_code) const {
    if (auto iter = shaders.find(variant_code); iter != shaders.end()) {
        return iter->second;
    }

    std::vector<std::string> variant_keys;
    variant_space.get_variant_key_names(variant_code.local_code, variant_keys);

    Ref<GLShader> shader = compile_variant(variant_keys);
    shaders.emplace(variant_code, shader);
    return shader;
}

Ref<GLShader> ComputeShader::query_variant(VariantCode local_code) const {
    return query_variant_exact(variant_space.make_code(local_code));
}

} // namespace Goonya
