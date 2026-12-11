#include "UberShader.h"

#include "core/RefCount.h"
#include "function/renderer/PipelineLayout.h"
#include "platform/graphics/opengl/GLShader.h"
#include "runtime/GoonyaException.h"

#include <algorithm>
#include <cstdint>
#include <format>

namespace Goonya {

ShaderPass::ShaderPass(ShaderPassDesc &&desc)
    : vs_src(std::move(desc.vs_src)), ps_src(std::move(desc.ps_src)),
      pipeline_setting(desc.pipeline_setting), render_priority(desc.render_priority),
      variant_space(std::move(desc.global_variant_keys), std::move(desc.local_variant_keys)) {

    // 纹理/图像单元由此Pass的#texture/#image出现顺序自动分配，所有变体共用同一套绑定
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
    // 纹理/图像单元已由本Pass源码中的layout(binding = N)声明固定，所有变体共用同一套绑定，无需在编译时另行设置
}

Ref<GLShader> ShaderPass::compile_variant(const std::vector<std::string> &variant_keys) const {
    std::string mixed_vs = shader_source_inject(vs_src, variant_keys);
    std::string mixed_ps = shader_source_inject(ps_src, variant_keys);
    return GLShader::compile_graphics(mixed_vs, mixed_ps);
}

Ref<GLShader> ShaderPass::query_variant_exact(VariantCodeSet variant_code) const {
    if (auto iter = shaders.find(variant_code); iter != shaders.end()) {
        return iter->second;
    }

    std::vector<std::string> variant_keys;
    variant_space.get_variant_key_names(variant_code.local_code, variant_keys);

    Ref<GLShader> shader = compile_variant(variant_keys);
    shaders.emplace(variant_code, shader);
    return shader;
}

Ref<GLShader> ShaderPass::query_variant(VariantCode local_code) const {
    return query_variant_exact(variant_space.make_code(local_code));
}

UberShader::UberShader(UberShaderDesc &&desc) {
    display_name = std::move(desc.name);

    // 纹理/图像的逻辑声明在所有Pass间共享，只有实际绑定布局是每个Pass独立的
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

    // 按声明顺序手动计算std140布局，不再依赖OpenGL反射
    this->material_parameters = build_material_parameter_block(desc.parameters);

    for (ShaderPassDesc &pass_desc : desc.passes) {
        passes.emplace(pass_desc.tag, std::move(pass_desc));
    }
}

bool UberShader::has_uniform(std::string_view name) const noexcept {
    return std::any_of(passes.begin(), passes.end(), [name](const auto &entry) {
        return entry.second.get_uniform_info(name).has_value();
    });
}

} // namespace Goonya
