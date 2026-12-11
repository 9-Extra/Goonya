#include "Material.h"

#include "core/RefCount.h"
#include "platform/graphics/Graphics.h"
#include "runtime/GoonyaException.h"

#include <format>
#include <utility>

namespace Goonya {

void MaterialPassVariant::bind_resources() const {
    resources.shader->bind_draw();
    resources.bind_resources();
}

Material::Material(UberShader *uber_shader) : ShaderMaterialState(uber_shader), uber_shader(uber_shader) {}

bool Material::set_local_variant_key(const std::string &key) {
    bool recognized = false;
    for (const auto &[tag, pass] : uber_shader->get_passes()) {
        if (!pass.has_local_variant_key(key)) {
            continue;
        }
        recognized = true;
        pass.set_local_variant_key(local_variant_codes[tag], key);
    }
    return recognized;
}

bool Material::remove_local_variant_key(const std::string &key) {
    bool recognized = false;
    for (const auto &[tag, pass] : uber_shader->get_passes()) {
        if (!pass.has_local_variant_key(key)) {
            continue;
        }
        recognized = true;
        pass.reset_local_variant_key(local_variant_codes[tag], key);
    }
    return recognized;
}

Ref<Material> Material::clone() const noexcept {
    Ref<Material> c = create_ref<Material>(uber_shader);
    c->local_variant_codes = local_variant_codes;
    c->parameters = parameters;
    c->textures = textures;
    c->images = images;
    c->external_buffers = external_buffers;

    c->render_setting = render_setting;
    c->render_priority = render_priority;
    return c;
}

std::optional<MaterialPassVariant> Material::query_pass(ShaderTagId tag) const {
    const ShaderPass *pass = uber_shader->find_pass(tag);
    if (pass == nullptr) {
        return std::nullopt;
    }

    update_parameter();

    MaterialPassVariant result;
    result.material = this;
    result.pass = pass;
    // 排序优先级取当前查询Pass的值，材质级override优先
    result.render_priority = render_priority.value_or(pass->get_render_priority());

    result.resources.per_material_uniform = per_material;

    // 局部码只在该Pass的变体空间解释，全局码自动取当前全局状态
    result.resources.shader = pass->query_variant(get_local_variant_code(tag));

    for (const auto &[name, info] : pass->get_texture_units()) {
        Ref<GLTexture> texture;
        if (auto iter = textures.find(name); iter != textures.end()) {
            texture = iter->second;
        }
        if (!texture) {
            texture = uber_shader->get_default_texture(name);
        }
        result.resources.textures.push_back(TextureBinding{.texture = std::move(texture), .unit = info.unit});
    }

    for (const auto &[name, info] : pass->get_image_units()) {
        auto iter = images.find(name);
        if (iter == images.end() || !iter->second.image) {
            // 图像未绑定是不允许的，它没有默认
            throw RuntimeError(std::format("着色器\"{}\"的Pass\"{}\"中图像\"{}\"未绑定", uber_shader->get_name(),
                                           SHADER_TAGS.get_name(tag), name));
        }
        const ImageBindingInfo &image = iter->second;
        result.resources.images.push_back(ImageBinding{.image = image.image,
                                                       .unit = info.unit,
                                                       .mipmap_level = image.mipmap_level,
                                                       .layered = image.layered,
                                                       .layer = image.layer,
                                                       .gl_access = info.gl_access,
                                                       .gl_type = info.gl_type});
    }

    // 按此Pass的绑定表解析外部缓冲区，未在此Pass声明的缓冲区被忽略
    for (const auto &[name, buffer] : external_buffers) {
        if (!buffer) {
            continue;
        }
        const std::optional<std::tuple<uint32_t, BufferBindingType>> info = pass->get_uniform_info(name);
        if (!info) {
            continue;
        }
        const auto [binding, type] = *info;
        if (type == BufferBindingType::UNIFORM) {
            result.resources.uniform_buffers.push_back(BufferBinding{.buffer = buffer, .binding = binding});
        } else {
            result.resources.shader_storage_buffers.push_back(BufferBinding{.buffer = buffer, .binding = binding});
        }
    }

    return result;
}

void Material::bind(ShaderTagId tag) const {
    std::optional<MaterialPassVariant> variant = query_pass(tag);
    if (!variant.has_value()) {
        throw RuntimeError(std::format("材质使用的元着色器\"{}\"没有Pass\"{}\"", uber_shader->get_name(),
                                       SHADER_TAGS.get_name(tag)));
    }
    GL.set_pipeline_state(variant->pass->get_pipeline_setting());
    variant->bind_resources();
}

} // namespace Goonya
