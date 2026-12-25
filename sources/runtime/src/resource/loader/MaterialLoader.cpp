#include "MaterialLoader.h"

#include "core/RefCount.h"
#include "core/as_u8string.h"
#include "core/log/Log.h"
#include "core/path_formatter.h"
#include "function/renderer/material/Material.h"
#include "function/renderer/shader/UberShader.h"
#include "resource/ResMng.h"
#include "resource/loader/MaterialParameterParser.h"
#include "runtime/GoonyaException.h"

#include <format>
#include <fstream>

namespace Goonya {

Ref<Resource> MateriaLoader::load(const std::filesystem::path &path) {
    std::ifstream file(path, std::ios::binary | std::ios::in);
    if (!file.is_open()) {
        throw RuntimeError(std::format("打开材质文件\"{}\"失败", path));
    }

    Json::Value material_desc;
    if (!Json::parseFromStream(Json::CharReaderBuilder(), file, &material_desc, nullptr)) {
        throw RuntimeError(std::format("解析材质文件\"{}\"失败", path));
    }

    if (!material_desc.isMember("uber_shader")) {
        throw RuntimeError("材质uber_shader字段缺失");
    }
    const std::string shader_name = material_desc["uber_shader"].asString();
    Ref<UberShader> shader = resources.load_resource<UberShader>(shader_name);
    if (!shader) {
        throw RuntimeError(std::format("元着色器{}加载失败", shader_name));
    }

    const std::string name{as_string_view(path.stem().u8string())};

    // 初始化材质
    Ref<Material> mat = create_ref<Material>(shader.get());

    // 变体
    for (const auto &variant_key : material_desc["variant_keys"]) {
        bool success = mat->set_local_variant_key(variant_key.asString());
        if (!success) {
            LOG_WARN("材质\"{}\"使用的着色器\"{}\"中不存在变体键\"{}\"", name, shader_name, variant_key.asString());
        }
    }

    // 材质渲染设置：只表达资产语义，具体管线状态由各Pass决定
    MaterialRenderSetting render_setting;
    const Json::Value &config = material_desc["config"];
    if (const Json::Value &double_sided = config["double_sided"]) {
        render_setting.double_sided = double_sided.asBool();
    }
    if (const Json::Value &render_priority = config["render_priority"]) {
        render_setting.render_priority = static_cast<RenderPriority>(render_priority.asUInt());
    }
    mat->set_render_setting(render_setting);

    // 材质参数，类型由着色器声明决定
    for (auto param_iter = material_desc["parameters"].begin(); param_iter != material_desc["parameters"].end();
         ++param_iter) {
        const std::string &param_name = param_iter.name();
        const auto &fields = shader->per_material_block().fields;
        const auto field_iter = fields.find(param_name);
        if (field_iter == fields.end()) {
            throw RuntimeError(std::format("材质\"{}\"设置了着色器\"{}\"中不存在的参数\"{}\"", name, shader_name,
                                           param_name));
        }
        mat->set_param(param_name, parse_material_parameter_values(
                                       field_iter->second.type_and_default_value, param_iter->asString()));
    }

    // 纹理
    for (auto sampler_iter = material_desc["samplers"].begin(); sampler_iter != material_desc["samplers"].end();
         ++sampler_iter) {
        const std::string &name = sampler_iter.name();
        const std::string &texture = sampler_iter->asString();
        mat->set_texture(name, resources.load_resource<GLTexture>(texture));
    }

    return mat;
}

} // namespace Goonya
