#include "ShaderLoader.h"

#include "core/as_u8string.h"
#include "core/log/Log.h"
#include "platform/graphics/ShaderContract.h"
#include "function/renderer/RenderPriority.h"
#include "function/renderer/shader/ShaderTag.h"
#include "function/renderer/shader/UberShader.h"
#include "platform/graphics/PipelineSetting.h"
#include "platform/read_file.h"
#include "resource/ResMng.h"
#include "resource/loader/MaterialParameterParser.h"
#include "resource/loader/ShaderSourceUtilities.h"
#include "runtime/GAssert.h"
#include "runtime/GoonyaException.h"

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <format>
#include <regex>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Goonya {

enum class Section {
    None = 0,
    Common = 1,
    Vertex = 2,
    Frag = 3,

    MAX
};

class ShaderParser {
private:
    ShaderIncludeExpander include_expander;
    std::filesystem::path main_path;

    std::string_view g_shader_source;
    std::string expanded_source; // #include展开后的完整源码

    UberShaderDesc desc;

    // 正在解析的Pass
    struct PassSource final {
        ShaderTagId tag = INVALIED_SHADER_TAG;
        std::string sections_code[std::to_underlying(Section::MAX)];
        Section current_section = Section::None;
        const char *current_section_begin = nullptr;

        PipelineSetting pipeline_setting;
        RenderPriority render_priority = RenderPriority::OPAQUE;
        std::vector<std::string> global_variant_keys;
        std::vector<std::vector<std::string>> local_variant_keys;
        std::vector<TextureDecl> textures;
        std::vector<ImageDecl> images;
    };

    std::optional<PassSource> current_pass;
    std::vector<PassSource> parsed_passes;
    std::unordered_set<ShaderTagId> pass_tags;

    // 共享逻辑声明的类型/默认资源，用于校验跨Pass的同名声明
    std::unordered_map<std::string, TextureType, StringHash, StringEqual> shared_texture_types;
    std::unordered_map<std::string, std::string, StringHash, StringEqual> shared_texture_sampler_types;
    std::unordered_map<std::string, std::string, StringHash, StringEqual> shared_texture_keys;
    std::unordered_map<std::string, TextureType, StringHash, StringEqual> shared_image_types;
    std::unordered_map<std::string, std::string, StringHash, StringEqual> shared_image_glsl_types;

    static std::string &get_section(PassSource &pass, Section section) noexcept {
        return pass.sections_code[std::to_underlying(section)];
    }

    static void append_source(PassSource &pass, Section section, std::string_view source) {
        GN_ASSERT(section != Section::None);
        get_section(pass, section).append(source);
    }

    static void switch_section(PassSource &pass, Section new_section, const char *end_pos) {
        if (pass.current_section != Section::None && pass.current_section_begin != end_pos) {
            append_source(pass, pass.current_section, std::string_view(pass.current_section_begin, end_pos));
        }
        pass.current_section = new_section;
        pass.current_section_begin = end_pos;
    }

    static void skip(PassSource &pass, std::string_view view) { skip(pass, view.data(), view.data() + view.size()); }

    static void skip(PassSource &pass, const char *start_pos, const char *end_pos) {
        if (pass.current_section != Section::None && pass.current_section_begin != start_pos) {
            append_source(pass, pass.current_section, std::string_view(pass.current_section_begin, start_pos));
        }
        pass.current_section_begin = end_pos;
    }

    const MaterialParameterDecl *find_parameter(std::string_view name) const {
        auto iter = std::find_if(desc.parameters.begin(), desc.parameters.end(),
                                 [name](const MaterialParameterDecl &decl) { return decl.name == name; });
        return iter == desc.parameters.end() ? nullptr : &*iter;
    }

    // 检测标识符是否在文件/当前Pass中已声明，glsl要求所有的uniform不能重名，
    // 包括per_material里面的参数、材质纹理和图像
    bool is_declared_name(std::string_view name) const {
        if (find_engine_texture(name) != nullptr) {
            return true;
        }
        if (find_parameter(name) != nullptr) {
            return true;
        }
        if (!current_pass.has_value()) {
            return false;
        }
        for (const TextureDecl &texture : current_pass->textures) {
            if (texture.name == name) {
                return true;
            }
        }
        // NOLINTNEXTLINE(readability-use-anyofallof)
        for (const ImageDecl &image : current_pass->images) {
            if (image.name == name) {
                return true;
            }
        }
        return false;
    }

    PassSource &require_current_pass(std::string_view instruction) {
        if (!current_pass.has_value()) {
            throw RuntimeError(std::format("指令#{}必须出现在Pass内部（#pass之后）", instruction));
        }
        return *current_pass;
    }

    void start_pass(std::string_view content) {
        const std::string_view tag_name = trim(content);
        if (tag_name.empty()) {
            throw RuntimeError("#pass指令缺少标签名");
        }
        static const std::regex tag_pattern = std::regex(R"----(^\w+$)----");
        if (!std::regex_match(tag_name.begin(), tag_name.end(), tag_pattern)) {
            throw RuntimeError(std::format("#pass的标签名\"{}\"无效，只能包含字母、数字和下划线", tag_name));
        }

        const ShaderTagId tag = SHADER_TAGS.register_or_get(tag_name);
        if (pass_tags.contains(tag)) {
            throw RuntimeError(std::format("Pass\"{}\"重复定义", tag_name));
        }
        pass_tags.emplace(tag);

        current_pass.emplace();
        current_pass->tag = tag;
        current_pass->current_section = Section::None;
        current_pass->current_section_begin = nullptr;
    }

    void finish_pass(const char *end_pos) {
        GN_ASSERT(current_pass.has_value());
        // 按结束边界收尾当前段落，再归档当前Pass
        switch_section(*current_pass, Section::None, end_pos);
        parsed_passes.push_back(std::move(*current_pass));
        current_pass.reset();
    }

    void parse_texture(std::string_view content) {
        PassSource &pass = require_current_pass("texture");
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
        if (shared_image_types.contains(texture_key)) {
            throw RuntimeError(std::format("纹理指令#texture的名称\"{}\"与已有图像声明重复", texture_key));
        }

        Ref<GLTexture> default_texture = resources.load_resource<GLTexture>(resource_key);
        if (!default_texture) {
            throw RuntimeError(std::format("纹理\"{}\"的默认纹理\"{}\"加载失败", texture_key, resource_key));
        }
        if (default_texture->get_type() != *texture_type) {
            throw RuntimeError(std::format("纹理\"{}\"的采样器类型{}与默认纹理\"{}\"的类型不一致", texture_key,
                                           sampler_type, resource_key));
        }

        // 同名声明可以出现在多个Pass中，但类型和默认资源必须一致
        if (auto iter = shared_texture_types.find(texture_key); iter != shared_texture_types.end()) {
            if (iter->second != *texture_type ||
                shared_texture_sampler_types.find(texture_key)->second != sampler_type ||
                shared_texture_keys.find(texture_key)->second != resource_key) {
                throw RuntimeError(std::format("纹理\"{}\"在各Pass中的声明类型或默认资源不一致", texture_key));
            }
        } else {
            shared_texture_types.emplace(std::string(texture_key), *texture_type);
            shared_texture_sampler_types.emplace(std::string(texture_key), std::string(sampler_type));
            shared_texture_keys.emplace(std::string(texture_key), std::string(resource_key));
            desc.textures.push_back(TextureDecl{
                .name = std::string(texture_key),
                .sampler_type = std::string(sampler_type),
                .texture_type = *texture_type,
                .default_texture = default_texture,
            });
        }

        pass.textures.push_back(TextureDecl{
            .name = std::string(texture_key),
            .sampler_type = std::string(sampler_type),
            .texture_type = *texture_type,
            .default_texture = std::move(default_texture),
        });
    }

    void parse_image(std::string_view content) {
        PassSource &pass = require_current_pass("image");
        // #image output_image: imageCube access="w" format="rgba16f"
        // access: r只读 / w只写 / rw读写；format使用GLSL图像格式限定符的名称
        // 图像的访问模式和格式无法通过OpenGL反射获取，必须在这里声明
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
        if (shared_texture_types.contains(image_name)) {
            throw RuntimeError(std::format("图像指令#image的名称\"{}\"与已有纹理声明重复", image_name));
        }

        const uint32_t gl_access = parse_image_access(access);
        const uint32_t gl_type = parse_image_format(format);
        if (gl_access == 0) {
            throw RuntimeError(std::format("图像指令#image的access值无效: {}（仅支持r/w/rw）", access));
        }
        if (gl_type == 0) {
            throw RuntimeError(std::format("图像指令#image的format值无效: {}", format));
        }

        // 同名图像可以出现在多个Pass中，类型必须一致；访问模式和格式可以按Pass不同
        if (auto iter = shared_image_types.find(image_name); iter != shared_image_types.end()) {
            if (iter->second != *texture_type || shared_image_glsl_types.find(image_name)->second != image_type) {
                throw RuntimeError(std::format("图像\"{}\"在各Pass中的声明类型不一致", image_name));
            }
        } else {
            shared_image_types.emplace(std::string(image_name), *texture_type);
            shared_image_glsl_types.emplace(std::string(image_name), std::string(image_type));
            desc.images.push_back(ImageDecl{
                .name = std::string(image_name),
                .image_type = std::string(image_type),
                .format = std::string(format),
                .texture_type = *texture_type,
                .gl_access = gl_access,
                .gl_type = gl_type,
            });
        }

        pass.images.push_back(ImageDecl{
            .name = std::string(image_name),
            .image_type = std::string(image_type),
            .format = std::string(format),
            .texture_type = *texture_type,
            .gl_access = gl_access,
            .gl_type = gl_type,
        });
    }

    void parse_setting(std::string_view content) {
        PassSource &pass = require_current_pass("setting");
        // #setting cull_mode="off"
        static const std::regex pat = std::regex(R"----(^(\w+)\s*=\s*"(\w+)")----");
        std::match_results<std::string_view::const_iterator> match;
        if (!std::regex_match(content.begin(), content.end(), match, pat)) {
            throw RuntimeError(std::format("渲染管线设置指令#setting格式错误: {}", content));
        }
        const std::string_view setting_key = std::string_view(match[1].first, match[1].second);
        const std::string_view setting_value = std::string_view(match[2].first, match[2].second);

        if (setting_key == "cull_mode") {
            if (setting_value == "off") {
                pass.pipeline_setting.cull_mode = CullFaceMode::DISABLE;
            } else if (setting_value == "front") {
                pass.pipeline_setting.cull_mode = CullFaceMode::FRONT;
            } else if (setting_value == "back") {
                pass.pipeline_setting.cull_mode = CullFaceMode::BACK;
            } else {
                LOG_ERROR("未知的cull_mode: {}", setting_value);
            }
        }
        if (setting_key == "depth_test") {
            if (setting_value == "off") {
                pass.pipeline_setting.depth_test = DepthTestMode::DISABLE;
            } else if (setting_value == "less") {
                pass.pipeline_setting.depth_test = DepthTestMode::LESS;
            } else if (setting_value == "less_equal") {
                pass.pipeline_setting.depth_test = DepthTestMode::LESS_EQUAL;
            } else if (setting_value == "greater") {
                pass.pipeline_setting.depth_test = DepthTestMode::GREATER;
            } else if (setting_value == "greater_equal") {
                pass.pipeline_setting.depth_test = DepthTestMode::GREATER_EQUAL;
            } else if (setting_value == "equal") {
                pass.pipeline_setting.depth_test = DepthTestMode::EQUAL;
            } else if (setting_value == "not_equal") {
                pass.pipeline_setting.depth_test = DepthTestMode::NOT_EQUAL;
            } else if (setting_value == "never") {
                pass.pipeline_setting.depth_test = DepthTestMode::NEVER;
            } else if (setting_value == "always") {
                pass.pipeline_setting.depth_test = DepthTestMode::ALWAYS;
            } else {
                LOG_ERROR("未知的depth_test模式: {}", setting_value);
            }
        }

        if (setting_key == "render_priority") {
            std::underlying_type_t<RenderPriority> p;
            if (std::from_chars(setting_value.data(), setting_value.data() + setting_value.size(), p).ec ==
                std::errc{}) {
                pass.render_priority = RenderPriority(p);
            } else {
                LOG_ERROR("无法解析render_priority的值: {}", setting_value);
            }
        }

        if (setting_key == "write_mask") {
            pass.pipeline_setting.write_red = false;
            pass.pipeline_setting.write_green = false;
            pass.pipeline_setting.write_blue = false;
            pass.pipeline_setting.write_alpha = false;
            pass.pipeline_setting.write_stencil = false;
            pass.pipeline_setting.write_depth = false;
            for (char c : setting_value) {
                switch (c) {
                case 'r':
                    pass.pipeline_setting.write_red = true;
                    break;
                case 'g':
                    pass.pipeline_setting.write_green = true;
                    break;
                case 'b':
                    pass.pipeline_setting.write_blue = true;
                    break;
                case 'a':
                    pass.pipeline_setting.write_alpha = true;
                    break;
                case 'd':
                    pass.pipeline_setting.write_depth = true;
                    break;
                case 's':
                    pass.pipeline_setting.write_stencil = true;
                    break;
                case '0':
                    break;
                default:
                    LOG_ERROR("未知的write_mask字符: {}", c);
                    break;
                }
            }
        }
    }

    void parse_param(std::string_view content) {
        // #param color_permutation: vec3 = {1, 1, 1}
        // #param roughness_factor: float = 1
        // #param roughness_factor: float          // 不写默认值时全为0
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
        // per_material会生成到每个Pass，因此参数名不能与任意Pass的资源声明重名
        if (shared_texture_types.contains(param_name) || shared_image_types.contains(param_name)) {
            throw RuntimeError(std::format("参数指令#param的名称\"{}\"与已有资源声明重复", param_name));
        }

        const MaterialParameter prototype = make_material_parameter(type_name); // 先取得类型
        const MaterialParameter default_value =
            parse_material_parameter_values(prototype, value_string); // 知道了类型才能解析默认值

        if (const MaterialParameterDecl *existing = find_parameter(param_name); existing != nullptr) {
            // 同名参数可以出现在多个Pass中，但类型和默认值必须一致
            if (existing->default_value.index() != default_value.index() || existing->default_value != default_value) {
                throw RuntimeError(std::format("参数\"{}\"在各Pass中的类型或默认值不一致", param_name));
            }
        } else {
            desc.parameters.push_back(MaterialParameterDecl{
                .name = std::string(param_name),
                .default_value = default_value,
            });
        }
    }

    void parse_local_variant(std::string_view content) {
        PassSource &pass = require_current_pass("local_variant");
        // #local_variant _ USE_NORMAL
        pass.local_variant_keys.emplace_back(parse_local_variant_keys(content));
    }

    void parse_global_variant(std::string_view content) {
        PassSource &pass = require_current_pass("global_variant");
        // #global_variant WWWWW
        pass.global_variant_keys.emplace_back(content);
    }

    void parse_source(std::string_view source) {
        for (const ShaderInstruction &ins : shader_instructions(source)) {
            const std::string_view full_match = ins.full_match;
            const std::string_view instruction = ins.name;
            const std::string_view content = ins.content;

            if (instruction == "name") {
                if (current_pass.has_value()) {
                    throw RuntimeError("#name只能出现在文件作用域");
                }
                if (content.empty()) {
                    throw RuntimeError("#name指令缺少着色器名称");
                }
                desc.name = content;
            } else if (instruction == "pass") {
                // 与#section类似，新的#pass自动以指令起点为边界结束上一个Pass
                if (current_pass.has_value()) {
                    finish_pass(full_match.data());
                }
                start_pass(content);
            } else if (instruction == "endpass") {
                if (!current_pass.has_value()) {
                    throw RuntimeError("Pass结束指令#endpass不能在Pass外部使用");
                }
                finish_pass(full_match.data());
            } else if (instruction == "texture") {
                PassSource &pass = require_current_pass("texture");
                skip(pass, full_match);
                parse_texture(content);
            } else if (instruction == "image") {
                PassSource &pass = require_current_pass("image");
                skip(pass, full_match);
                parse_image(content);
            } else if (instruction == "setting") {
                PassSource &pass = require_current_pass("setting");
                skip(pass, full_match);
                parse_setting(content);
            } else if (instruction == "param") {
                // param可以写在任何地方，因为都会汇总到同一个材质参数块
                parse_param(content);
            } else if (instruction == "local_variant") {
                PassSource &pass = require_current_pass("local_variant");
                skip(pass, full_match);
                parse_local_variant(content);
            } else if (instruction == "global_variant") {
                PassSource &pass = require_current_pass("global_variant");
                skip(pass, full_match);
                parse_global_variant(content);
            } else if (instruction == "section") {
                PassSource &pass = require_current_pass("section");
                Section new_section = Section::None;
                if (content == "common") {
                    new_section = Section::Common;
                } else if (content == "vertex") {
                    new_section = Section::Vertex;
                } else if (content == "fragment") {
                    new_section = Section::Frag;
                } else if (content == "end") {
                    if (pass.current_section == Section::None) {
                        throw RuntimeError("段落结束指令#end不能在段落外部使用");
                    }
                } else {
                    throw RuntimeError(std::format("未知着色器段落#section: {}", content));
                }
                // switch_section先从上一段收尾，再以指令起点作为新段起点，最后由skip去掉指令本身
                switch_section(pass, new_section, full_match.data());
                skip(pass, full_match);
            } else if (instruction == "include") {
                // 走到这里说明指令格式错误
                throw RuntimeError(std::format("包含指令#include格式错误: {}", content));
            } else if (instruction == "category") {
                throw RuntimeError("图形着色器不支持#category，计算着色器请使用.cshader");
            } else {
                // 其他指令，比如#version是glsl原本的东西
                if (!current_pass.has_value()) {
                    throw RuntimeError(
                        std::format("未知指令\"{} {}\"，GLSL原指令只能在Pass内部使用", instruction, content));
                }
                if (current_pass->current_section == Section::None) {
                    throw RuntimeError(
                        std::format("未知指令\"{} {}\"，GLSL原指令只能在段落内部使用", instruction, content));
                }
                // 段落内的GLSL指令保持原样
            }
        }

        if (current_pass.has_value()) {
            // 最后一个Pass可以省略#endpass，以源码末尾作为结束边界
            finish_pass(source.data() + source.size());
        }
    }

    void parse() {
        // 先展开#include（替换#include指令本身），得到一个不含#include的版本，再按行解析其它#指令
        expanded_source = include_expander.expand(g_shader_source, main_path);
        parse_source(expanded_source);
    }

    void build_pass(PassSource &pass, std::string_view material_uniform_block) {
        GN_ASSERT(pass.tag != INVALIED_SHADER_TAG);
        const std::string_view tag_name = SHADER_TAGS.get_name(pass.tag);
        const std::string &vertex = get_section(pass, Section::Vertex);
        const std::string &frag = get_section(pass, Section::Frag);

        std::string common(material_uniform_block);
        common += generate_texture_declarations(pass.textures);
        common += generate_image_declarations(pass.images);
        common += get_section(pass, Section::Common);

        ShaderPassDesc pass_desc;
        pass_desc.tag = pass.tag;
        pass_desc.pipeline_setting = pass.pipeline_setting;
        pass_desc.render_priority = pass.render_priority;
        pass_desc.global_variant_keys = std::move(pass.global_variant_keys);
        pass_desc.local_variant_keys = std::move(pass.local_variant_keys);
        pass_desc.textures = std::move(pass.textures);
        pass_desc.images = std::move(pass.images);

        if (vertex.empty() || frag.empty()) {
            throw RuntimeError(std::format("Pass\"{}\"缺少顶点或像素着色器源码", tag_name));
        }
        pass_desc.vs_src = std::format("{}\n{}\n{}\n{}", "#version 440 core\n#define VERTEX_SHADER\n#pragma GYA_INJECT\n",
                                    common, vertex, R"(void main() {vert();})");
        pass_desc.ps_src =
            std::format("{}\n{}\n{}\n{}", "#version 440 core\n#define FRAGMENT_SHADER\n#pragma GYA_INJECT\n", common,
                        frag, R"(void main() {frag();})");

        desc.passes.push_back(std::move(pass_desc));
    }

public:
    explicit ShaderParser(std::string_view g_shader_source, const std::filesystem::path &shader_path,
                          const std::filesystem::path &root_path)
        : include_expander(shader_path, root_path), main_path(shader_path), g_shader_source(g_shader_source) {}

    UberShaderDesc get_desc() {
        parse();

        if (parsed_passes.empty()) {
            throw RuntimeError("着色器未声明任何Pass，请使用 #pass <TagName> 声明至少一个Pass");
        }

        // 生成材质参数块代码
        const std::string material_uniform_block = generate_material_uniform_block(desc.parameters);
        for (PassSource &pass : parsed_passes) {
            build_pass(pass, material_uniform_block);
        }

        return std::move(desc);
    }
};

Ref<Resource> ShaderLoader::load(std::string_view type, const std::filesystem::path &base_dir, std::string_view name,
                                 const Json::Value &content) {

    const Json::Value &shader_desc = content;

    std::filesystem::path g_shader_path = base_dir / as_u8string_view(shader_desc["source"].asString());
    std::string g_shader_source = read_whole_file(g_shader_path);

    ShaderParser parser(g_shader_source, g_shader_path, resources.get_root_dir());

    return create_ref<UberShader>(parser.get_desc());
}

} // namespace Goonya
