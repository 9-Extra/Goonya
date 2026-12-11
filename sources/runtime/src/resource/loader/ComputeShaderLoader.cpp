#include "ComputeShaderLoader.h"

#include "core/as_u8string.h"
#include "function/renderer/shader/ComputeShader.h"
#include "platform/graphics/ShaderContract.h"
#include "platform/read_file.h"
#include "resource/ResMng.h"
#include "resource/loader/MaterialParameterParser.h"
#include "resource/loader/ShaderSourceUtilities.h"
#include "runtime/GAssert.h"
#include "runtime/GoonyaException.h"

#include <algorithm>
#include <array>
#include <format>
#include <regex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Goonya {

class ComputeShaderParser {
private:
    enum class Section {
        None = 0,
        Common = 1,
        Compute = 2,

        MAX
    };

    ShaderIncludeExpander include_expander;
    std::filesystem::path main_path;

    std::string_view g_shader_source;
    std::string expanded_source; // #include展开后的完整源码

    ComputeShaderDesc desc;

    std::array<std::string, std::to_underlying(Section::MAX)> sections_code;
    Section current_section = Section::None;
    const char *current_section_begin = nullptr;

    static std::string &get_section(std::array<std::string, std::to_underlying(Section::MAX)> &sections,
                                    Section section) noexcept {
        return sections[std::to_underlying(section)];
    }

    void append_source(Section section, std::string_view source) {
        GN_ASSERT(section != Section::None);
        get_section(sections_code, section).append(source);
    }

    void switch_section(Section new_section, const char *end_pos) {
        if (current_section != Section::None && current_section_begin != end_pos) {
            append_source(current_section, std::string_view(current_section_begin, end_pos));
        }
        current_section = new_section;
        current_section_begin = end_pos;
    }

    void skip(std::string_view view) { skip(view.data(), view.data() + view.size()); }

    void skip(const char *start_pos, const char *end_pos) {
        if (current_section != Section::None && current_section_begin != start_pos) {
            append_source(current_section, std::string_view(current_section_begin, start_pos));
        }
        current_section_begin = end_pos;
    }

    const MaterialParameterDecl *find_parameter(std::string_view name) const {
        auto iter = std::find_if(desc.parameters.begin(), desc.parameters.end(),
                                 [name](const MaterialParameterDecl &decl) { return decl.name == name; });
        return iter == desc.parameters.end() ? nullptr : &*iter;
    }

    bool has_texture(std::string_view name) const {
        return std::any_of(desc.textures.begin(), desc.textures.end(),
                           [name](const TextureDecl &texture) { return texture.name == name; });
    }

    bool has_image(std::string_view name) const {
        return std::any_of(desc.images.begin(), desc.images.end(),
                           [name](const ImageDecl &image) { return image.name == name; });
    }

    bool is_declared_name(std::string_view name) const {
        return find_engine_texture(name) != nullptr || find_parameter(name) != nullptr || has_texture(name) ||
               has_image(name);
    }

    void parse_texture(std::string_view content) {
        // #texture basecolor_texture: sampler2D = "buildin:missing_texture"
        static const std::regex pat = std::regex(R"----(^(\w+)\s*:\s*([iu]?sampler\w+)\s*=\s*"([^"]+)")----");
        std::match_results<std::string_view::const_iterator> match;
        if (!std::regex_match(content.begin(), content.end(), match, pat)) {
            throw RuntimeError(std::format("纹理指令#texture格式错误: {}", content));
        }
        const std::string_view texture_key = std::string_view(match[1].first, match[1].second);
        const std::string_view sampler_type = std::string_view(match[2].first, match[2].second);
        const std::string_view resource_key = std::string_view(match[3].first, match[3].second);

        const std::optional<TextureType> texture_type = parse_sampler_type(sampler_type);
        if (!texture_type.has_value()) {
            throw RuntimeError(std::format("纹理指令#texture的采样器类型无效: {}", sampler_type));
        }
        if (find_engine_texture(texture_key) != nullptr) {
            throw RuntimeError(std::format("纹理\"{}\"是引擎纹理，不能通过#texture声明", texture_key));
        }
        if (is_declared_name(texture_key)) {
            throw RuntimeError(std::format("纹理指令#texture的名称\"{}\"与已有声明重复", texture_key));
        }

        Ref<GLTexture> default_texture = resources.load_resource<GLTexture>(resource_key);
        if (!default_texture) {
            throw RuntimeError(std::format("纹理\"{}\"的默认纹理\"{}\"加载失败", texture_key, resource_key));
        }
        if (default_texture->get_type() != *texture_type) {
            throw RuntimeError(std::format("纹理\"{}\"的采样器类型{}与默认纹理\"{}\"的类型不一致", texture_key,
                                           sampler_type, resource_key));
        }

        desc.textures.push_back(TextureDecl{
            .name = std::string(texture_key),
            .sampler_type = std::string(sampler_type),
            .texture_type = *texture_type,
            .default_texture = std::move(default_texture),
        });
    }

    void parse_image(std::string_view content) {
        // #image output_image: imageCube access="w" format="rgba16f"
        static const std::regex pat =
            std::regex(R"----(^(\w+)\s*:\s*([iu]?image\w+)\s+access\s*=\s*"(\w+)"\s+format\s*=\s*"([^"]+)")----");
        std::match_results<std::string_view::const_iterator> match;
        if (!std::regex_match(content.begin(), content.end(), match, pat)) {
            throw RuntimeError(std::format("图像指令#image格式错误: {}", content));
        }
        const std::string_view image_name = std::string_view(match[1].first, match[1].second);
        const std::string_view image_type = std::string_view(match[2].first, match[2].second);
        const std::string_view access = std::string_view(match[3].first, match[3].second);
        const std::string_view format = std::string_view(match[4].first, match[4].second);

        const std::optional<TextureType> texture_type = parse_image_type(image_type);
        if (!texture_type.has_value()) {
            throw RuntimeError(std::format("图像指令#image的图像类型无效: {}", image_type));
        }
        if (find_engine_texture(image_name) != nullptr) {
            throw RuntimeError(std::format("图像\"{}\"与引擎纹理重名", image_name));
        }
        if (is_declared_name(image_name)) {
            throw RuntimeError(std::format("图像指令#image的名称\"{}\"与已有声明重复", image_name));
        }

        const uint32_t gl_access = parse_image_access(access);
        const uint32_t gl_type = parse_image_format(format);
        if (gl_access == 0) {
            throw RuntimeError(std::format("图像指令#image的access值无效: {}（仅支持r/w/rw）", access));
        }
        if (gl_type == 0) {
            throw RuntimeError(std::format("图像指令#image的format值无效: {}", format));
        }

        desc.images.push_back(ImageDecl{
            .name = std::string(image_name),
            .image_type = std::string(image_type),
            .format = std::string(format),
            .texture_type = *texture_type,
            .gl_access = gl_access,
            .gl_type = gl_type,
        });
    }

    void parse_param(std::string_view content) {
        // #param level: float = 0
        static const std::regex pat = std::regex(R"----(^(\w+)\s*:\s*(\w+)\s*(?:=\s*(.*?)\s*)?$)----");
        std::match_results<std::string_view::const_iterator> match;
        if (!std::regex_match(content.begin(), content.end(), match, pat)) {
            throw RuntimeError(std::format("参数指令#param格式错误: {}", content));
        }
        const std::string_view param_name = std::string_view(match[1].first, match[1].second);
        const std::string_view type_name = std::string_view(match[2].first, match[2].second);
        const std::string_view value_string =
            match[3].matched ? std::string_view(match[3].first, match[3].second) : std::string_view{};

        if (find_engine_texture(param_name) != nullptr) {
            throw RuntimeError(std::format("参数指令#param的名称\"{}\"与引擎纹理重名", param_name));
        }
        if (has_texture(param_name) || has_image(param_name)) {
            throw RuntimeError(std::format("参数指令#param的名称\"{}\"与已有资源声明重复", param_name));
        }

        const MaterialParameter prototype = make_material_parameter(type_name); // 先取得类型
        const MaterialParameter default_value = parse_material_parameter_values(prototype, value_string); // 知道了类型才能解析默认值

        if (const MaterialParameterDecl *existing = find_parameter(param_name); existing != nullptr) {
            if (existing->default_value.index() != default_value.index() || existing->default_value != default_value) {
                throw RuntimeError(std::format("参数\"{}\"的类型或默认值不一致", param_name));
            }
        } else {
            desc.parameters.push_back(MaterialParameterDecl{
                .name = std::string(param_name),
                .default_value = default_value,
            });
        }
    }

    void parse_source(std::string_view source) {
        for (const ShaderInstruction &ins : shader_instructions(source)) {
            const std::string_view full_match = ins.full_match;
            const std::string_view instruction = ins.name;
            const std::string_view content = ins.content;

            if (instruction == "name") {
                if (content.empty()) {
                    throw RuntimeError("#name指令缺少着色器名称");
                }
                desc.name = content;
            } else if (instruction == "texture") {
                skip(full_match);
                parse_texture(content);
            } else if (instruction == "image") {
                skip(full_match);
                parse_image(content);
            } else if (instruction == "param") {
                skip(full_match);
                parse_param(content);
            } else if (instruction == "local_variant") {
                skip(full_match);
                desc.local_variant_keys.emplace_back(parse_local_variant_keys(content));
            } else if (instruction == "global_variant") {
                skip(full_match);
                desc.global_variant_keys.emplace_back(content);
            } else if (instruction == "section") {
                Section new_section = Section::None;
                if (content == "common") {
                    new_section = Section::Common;
                } else if (content == "compute") {
                    new_section = Section::Compute;
                } else if (content == "end") {
                    if (current_section == Section::None) {
                        throw RuntimeError("段落结束指令#end不能在段落外部使用");
                    }
                } else {
                    throw RuntimeError(std::format("未知计算着色器段落#section: {}", content));
                }
                switch_section(new_section, full_match.data());
                skip(full_match);
            } else if (instruction == "pass" || instruction == "endpass") {
                throw RuntimeError("计算着色器不支持Pass，请直接把源码写在#section compute中");
            } else if (instruction == "setting") {
                throw RuntimeError("计算着色器不支持渲染管线设置#setting");
            } else if (instruction == "category") {
                throw RuntimeError("计算着色器不需要#category，请直接使用.cshader");
            } else if (instruction == "include") {
                throw RuntimeError(std::format("包含指令#include格式错误: {}", content));
            } else {
                if (current_section == Section::None) {
                    throw RuntimeError(
                        std::format("未知指令\"{} {}\"，GLSL原指令只能在段落内部使用", instruction, content));
                }
                // 段落内的GLSL指令保持原样
            }
        }

        if (current_section != Section::None) {
            append_source(current_section, std::string_view(current_section_begin, source.data() + source.size()));
        }
    }

    void parse() {
        expanded_source = include_expander.expand(g_shader_source, main_path);
        parse_source(expanded_source);
    }

public:
    explicit ComputeShaderParser(std::string_view g_shader_source, const std::filesystem::path &shader_path,
                                 const std::filesystem::path &root_path)
        : include_expander(shader_path, root_path), main_path(shader_path), g_shader_source(g_shader_source) {}

    ComputeShaderDesc get_desc() {
        parse();

        if (desc.name.empty()) {
            throw RuntimeError("计算着色器缺少#name");
        }
        const std::string &compute = get_section(sections_code, Section::Compute);
        if (compute.empty()) {
            throw RuntimeError("计算着色器缺少#section compute或源码为空");
        }

        const std::string common = generate_material_uniform_block(desc.parameters) +
                                   generate_texture_declarations(desc.textures) +
                                   generate_image_declarations(desc.images) +
                                   get_section(sections_code, Section::Common);

        desc.cs_src = std::format("{}\n{}\n{}\n", "#version 440 core\n#define COMPUTE_SHADER\n#pragma GYA_INJECT\n",
                                  common, compute);

        return std::move(desc);
    }
};

Ref<Resource> ComputeShaderLoader::load(std::string_view type, const std::filesystem::path &base_dir,
                                        std::string_view name, const Json::Value &content) {
    const Json::Value &shader_desc = content;

    std::filesystem::path shader_path = base_dir / as_u8string_view(shader_desc["source"].asString());
    std::string shader_source = read_whole_file(shader_path);

    ComputeShaderParser parser(shader_source, shader_path, resources.get_root_dir());

    return create_ref<ComputeShader>(parser.get_desc());
}

} // namespace Goonya
