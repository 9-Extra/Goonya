#include "ShaderLoader.h"

#include "core/as_u8string.h"
#include "core/log/Log.h"
#include "core/path_formatter.h"
#include "function/renderer/PipelineLayout.h"
#include "function/renderer/RPriority.h"
#include "function/renderer/UberShader.h"
#include "platform/graphics/PipelineSetting.h"
#include "platform/graphics/opengl/GLShader.h"
#include "platform/read_file.h"
#include "resource/ResMng.h"
#include "resource/loader/MaterialParameterParser.h"
#include "runtime/GAssert.h"
#include "runtime/GoonyaException.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <filesystem>
#include <format>
#include <iterator>
#include <optional>
#include <regex>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Goonya {

enum class Section {
    None = 0,
    Common = 1,
    Vertex = 2,
    Frag = 3,
    Compute = 4,

    MAX
};

// #image指令的access参数：r / w / rw
static uint32_t parse_image_access(std::string_view access) noexcept {
    if (access == "r") {
        return GL_READ_ONLY;
    }
    if (access == "w") {
        return GL_WRITE_ONLY;
    }
    if (access == "rw") {
        return GL_READ_WRITE;
    }
    return 0;
}

static std::optional<TextureType> texture_dimension_from_name(std::string_view dimension) noexcept {
    static const std::unordered_map<std::string_view, TextureType> DIMENSION_MAP = {
        {"1D", TextureType::TEXTURE_1D},
        {"2D", TextureType::TEXTURE_2D},
        {"3D", TextureType::TEXTURE_3D},
        {"Cube", TextureType::TEXTURE_CUBEMAP},
        {"1DArray", TextureType::TEXTURE_1D_ARRAY},
        {"2DArray", TextureType::TEXTURE_2D_ARRAY},
        {"CubeArray", TextureType::TEXTURE_CUBEMAP_ARRAY},
    };
    auto iter = DIMENSION_MAP.find(dimension);
    if (iter == DIMENSION_MAP.end()) {
        return std::nullopt;
    }
    return iter->second;
}

// 解析形如sampler2D / isampler2DArray / samplerCubeShadow的GLSL采样器类型
static std::optional<TextureType> parse_sampler_type(std::string_view type) noexcept {
    constexpr std::string_view PREFIX = "sampler";
    std::string_view rest = type;
    if (rest.size() > PREFIX.size() && (rest.front() == 'i' || rest.front() == 'u') &&
        rest.substr(1).starts_with(PREFIX)) {
        rest.remove_prefix(1);
    }
    if (!rest.starts_with(PREFIX)) {
        return std::nullopt;
    }
    rest.remove_prefix(PREFIX.size());
    if (rest.ends_with("Shadow")) {
        rest.remove_suffix(6);
    }
    return texture_dimension_from_name(rest);
}

// 解析形如image2D / uimageCube的GLSL图像类型
static std::optional<TextureType> parse_image_type(std::string_view type) noexcept {
    constexpr std::string_view PREFIX = "image";
    std::string_view rest = type;
    // image本身以i开头，只有iimage/uimage才是整数图像
    if (rest.size() > PREFIX.size() && (rest.front() == 'i' || rest.front() == 'u') &&
        rest.substr(1).starts_with(PREFIX)) {
        rest.remove_prefix(1);
    }
    if (!rest.starts_with(PREFIX)) {
        return std::nullopt;
    }
    rest.remove_prefix(PREFIX.size());
    return texture_dimension_from_name(rest);
}

// #image指令的format参数，使用GLSL图像格式限定符的名称，为了保证硬件寻址效率所以不支持3通道rgb格式，气笑了
// deepseek神力
static uint32_t parse_image_format(std::string_view format) noexcept {
    static const std::unordered_map<std::string_view, uint32_t> FORMAT_MAP = {
        {"rgba32f", GL_RGBA32F},
        {"rgba16f", GL_RGBA16F},
        {"rg32f", GL_RG32F},
        {"rg16f", GL_RG16F},
        {"r11f_g11f_b10f", GL_R11F_G11F_B10F},
        {"r32f", GL_R32F},
        {"r16f", GL_R16F},
        {"rgba16", GL_RGBA16},
        {"rgb10_a2", GL_RGB10_A2},
        {"rgba8", GL_RGBA8},
        {"rg16", GL_RG16},
        {"rg8", GL_RG8},
        {"r16", GL_R16},
        {"r8", GL_R8},
        {"rgba16_snorm", GL_RGBA16_SNORM},
        {"rgba8_snorm", GL_RGBA8_SNORM},
        {"rg16_snorm", GL_RG16_SNORM},
        {"rg8_snorm", GL_RG8_SNORM},
        {"r16_snorm", GL_R16_SNORM},
        {"r8_snorm", GL_R8_SNORM},
        {"rgba32i", GL_RGBA32I},
        {"rgba16i", GL_RGBA16I},
        {"rgba8i", GL_RGBA8I},
        {"rg32i", GL_RG32I},
        {"rg16i", GL_RG16I},
        {"rg8i", GL_RG8I},
        {"r32i", GL_R32I},
        {"r16i", GL_R16I},
        {"r8i", GL_R8I},
        {"rgba32ui", GL_RGBA32UI},
        {"rgba16ui", GL_RGBA16UI},
        {"rgb10_a2ui", GL_RGB10_A2UI},
        {"rgba8ui", GL_RGBA8UI},
        {"rg32ui", GL_RG32UI},
        {"rg16ui", GL_RG16UI},
        {"rg8ui", GL_RG8UI},
        {"r32ui", GL_R32UI},
        {"r16ui", GL_R16UI},
        {"r8ui", GL_R8UI},
    };
    if (auto iter = FORMAT_MAP.find(format); iter != FORMAT_MAP.end()) {
        return iter->second;
    }
    return 0;
}

class ShaderParser {
private:
    static constexpr size_t MAX_INCLUDE_DEPTH = 64;

    // 主着色器所在目录 -> 项目根目录
    std::array<std::filesystem::path, 2> include_paths;
    std::filesystem::path main_path;

    std::string_view g_shader_source;
    std::string expanded_source; // #include展开后的完整源码
    std::string sections_code[std::to_underlying(Section::MAX)];
    std::vector<std::filesystem::path> include_stack; // 当前递归包含链，用于检测循环依赖

    UberShaderDesc desc;

    Section current_section = Section::None;
    const char *current_section_begin = nullptr;

    std::string &get_section(Section section) noexcept { return sections_code[std::to_underlying(section)]; }

    void append_source(Section section, std::string_view source) {
        GN_ASSERT(section != Section::None);
        get_section(section).append(source);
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

    // 检测标识符是否出现过，glsl要求所有的uniform不能重名，包括per_materai里面和纹理名字
    bool is_declared_name(std::string_view name) const {
        if (find_engine_texture(name) != nullptr) {
            return true;
        }
        for (const TextureDecl &texture : desc.textures) {
            if (texture.name == name) {
                return true;
            }
        }
        for (const ImageDecl &image : desc.images) {
            if (image.name == name) {
                return true;
            }
        }
        return std::any_of(desc.parameters.begin(), desc.parameters.end(),
                           [name](const MaterialParameterDecl &decl) { return decl.name == name; });
    }

    static std::filesystem::path normalize_path(const std::filesystem::path &path) {
        std::error_code ec;
        std::filesystem::path result = std::filesystem::weakly_canonical(path, ec);
        return ec ? path.lexically_normal() : result;
    }

    // 展开一段源码中的全部#include指令，返回替换后的源码
    std::string expand_include_directives(std::string_view source, const std::filesystem::path &source_file) {
        if (source.empty()) {
            return {};
        }
        // #include "path" 或 #include <path>
        static const std::regex pat = std::regex(R"----(#\s*include\s*("([^"\r\n]+)"|<([^>\r\n]+)>))----");
        using RegexIter = std::regex_iterator<std::string_view::const_iterator>;

        std::string result;
        result.reserve(source.size());
        std::string_view::const_iterator cursor = source.begin();
        for (RegexIter it(source.begin(), source.end(), pat); it != RegexIter(); ++it) {
            const auto &match = *it;
            const bool angle_bracket = !match[2].matched;
            const auto &path_match = match[angle_bracket ? 3 : 2];
            const std::filesystem::path include_file =
                resolve_include_file(std::string_view(path_match.first, path_match.second), angle_bracket, source_file);

            result.append(cursor, match[0].first);
            result += load_include_file(include_file, source_file);
            cursor = match[0].second;
        }
        result.append(cursor, source.end());
        return result;
    }

    // 按搜索顺序查找#include对应的文件，找不到则报错
    std::filesystem::path resolve_include_file(std::string_view requested_utf8, bool angle_bracket,
                                               const std::filesystem::path &source_file) const {
        const std::filesystem::path requested = as_u8string_view(requested_utf8);

        // 搜索顺序："" 先搜索包含者目录，再搜索主着色器目录和项目根目录；<> 只搜索后两者
        const std::filesystem::path including_dir = source_file.parent_path();
        std::vector<const std::filesystem::path *> search_paths;

        // 以防止重复的方式将路径追加到search_paths
        auto add_search_path = [&search_paths](const std::filesystem::path &path) {
            auto same_path = [&path](const std::filesystem::path *exist) { return *exist == path; };
            if (std::none_of(search_paths.begin(), search_paths.end(), same_path)) {
                search_paths.push_back(&path);
            }
        };
        if (!angle_bracket) {
            // 对于非<>优先自身目录
            add_search_path(including_dir);
        }
        for (const std::filesystem::path &parent : include_paths) {
            add_search_path(parent);
        }

        // 搜索目标文件
        for (const std::filesystem::path *parent : search_paths) {
            std::error_code ec;
            std::filesystem::path candidate = *parent / requested;
            if (std::filesystem::is_regular_file(candidate, ec)) {
                return candidate;
            }
        }

        std::string err_info = std::format("找不到包含文件\"{}\"（{}）", requested.string(), source_file.string());
        for (const std::filesystem::path *parent : search_paths) {
            std::format_to(std::back_inserter(err_info), "\n    搜索路径: {}", (*parent / requested).string());
        }
        throw RuntimeError(err_info);
    }

    // 读取并递归展开一个被包含文件，返回展开后的内容
    std::string load_include_file(const std::filesystem::path &include_file, const std::filesystem::path &source_file) {
        // 循环依赖检测，使用归一化路径检测当前文件是否已经在包含链上
        const std::filesystem::path canonical = normalize_path(include_file);
        if (auto iter = std::find(include_stack.begin(), include_stack.end(), canonical); iter != include_stack.end()) {
            std::string chain;
            for (auto it = iter; it != include_stack.end(); ++it) {
                std::format_to(std::back_inserter(chain), "{} -> ", it->string());
            }
            chain += canonical.string();
            throw RuntimeError(std::format("#include循环依赖（{}）: {}", source_file.string(), chain));
        }
        if (include_stack.size() >= MAX_INCLUDE_DEPTH) {
            throw RuntimeError(std::format("#include嵌套超过{}层（{}）", MAX_INCLUDE_DEPTH, source_file.string()));
        }

        std::string source = read_whole_file(include_file);
        include_stack.push_back(canonical);
        std::string expanded = expand_include_directives(source, include_file);
        include_stack.pop_back();
        return expanded;
    }

    // 解析除了#include以外的其它指令，拼接出不同段的着色器源码
    void parse_source(std::string_view source) {
        static const std::regex pat = std::regex("#\\s*(.+?)\\s+(.+?)\\s*(//.*?|/\\*.*?|)[\r\n]");
        using RegexIter = std::regex_iterator<std::string_view::const_iterator>;
        using Match = std::match_results<std::string_view::const_iterator>;
        for (RegexIter it(source.begin(), source.end(), pat); it != RegexIter(); ++it) {
            const std::string_view full_match = std::string_view((*it)[0].first, (*it)[0].second);
            const std::string_view instruction = std::string_view((*it)[1].first, (*it)[1].second);
            const std::string_view content = std::string_view((*it)[2].first, (*it)[2].second);
            // LOG_TRACE("解析指令#{} {}", instruction, content);
            if (instruction == "name") {
                skip(full_match);
                desc.name = content;
            } else if (instruction == "category") {
                skip(full_match);
                // #category compute
                if (content == "compute") {
                    desc.category = ShaderCategory::COMPUTE;
                } else if (content == "graphics") {
                    desc.category = ShaderCategory::GRAPHICS;
                } else {
                    LOG_ERROR("未知的着色器类型: {}", content);
                }
            } else if (instruction == "texture") {
                skip(full_match);
                // #texture basecolor_texture: sampler2D = "buildin:missing_texture"
                const std::regex pat = std::regex(R"----(^(\w+)\s*:\s*([iu]?sampler\w+)\s*=\s*"([^"]+)")----");
                Match match;
                if (std::regex_match(content.begin(), content.end(), match, pat)) {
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
                        throw RuntimeError(std::format(
                            "纹理\"{}\"的采样器类型{}与默认纹理\"{}\"的类型不一致", texture_key, sampler_type,
                            resource_key));
                    }

                    desc.textures.push_back(TextureDecl{
                        .name = std::string(texture_key),
                        .sampler_type = std::string(sampler_type),
                        .texture_type = *texture_type,
                        .default_texture = std::move(default_texture),
                    });
                } else {
                    LOG_ERROR("纹理指令#texture格式错误: {}", content);
                }
            } else if (instruction == "image") {
                skip(full_match);
                // #image output_image: imageCube access="w" format="rgba16f"
                // access: r只读 / w只写 / rw读写；format使用GLSL图像格式限定符的名称
                // 图像的访问模式和格式无法通过OpenGL反射获取，必须在这里声明
                const std::regex pat =
                    std::regex(R"----(^(\w+)\s*:\s*([iu]?image\w+)\s+access\s*=\s*"(\w+)"\s+format\s*=\s*"([^"]+)")----");
                Match match;
                if (std::regex_match(content.begin(), content.end(), match, pat)) {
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

                    uint32_t gl_access = parse_image_access(access);
                    uint32_t gl_type = parse_image_format(format);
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
                } else {
                    LOG_ERROR("图像指令#image格式错误: {}", content);
                }
            } else if (instruction == "setting") {
                skip(full_match);
                // #setting cull_mode="off"
                const std::regex pat = std::regex(R"----(^(\w+)\s*=\s*"(\w+)")----");
                Match match;
                if (std::regex_match(content.begin(), content.end(), match, pat)) {
                    const std::string_view setting_key = std::string_view(match[1].first, match[1].second);
                    const std::string_view setting_value = std::string_view(match[2].first, match[2].second);
                    if (setting_key == "cull_mode") {
                        if (setting_value == "off") {
                            desc.pipeline_setting.cull_mode = CullFaceMode::DISABLE;
                        } else if (setting_value == "front") {
                            desc.pipeline_setting.cull_mode = CullFaceMode::FRONT;
                        } else if (setting_value == "back") {
                            desc.pipeline_setting.cull_mode = CullFaceMode::BACK;
                        } else {
                            LOG_ERROR("未知的cull_mode: {}", setting_key);
                        }
                    }
                    if (setting_key == "depth_test") {
                        if (setting_value == "off") {
                            desc.pipeline_setting.depth_test = DepthTestMode::DISABLE;
                        } else if (setting_value == "less") {
                            desc.pipeline_setting.depth_test = DepthTestMode::LESS;
                        } else if (setting_value == "less_equal") {
                            desc.pipeline_setting.depth_test = DepthTestMode::LESS_EQUAL;
                        } else if (setting_value == "greater") {
                            desc.pipeline_setting.depth_test = DepthTestMode::GREATER;
                        } else if (setting_value == "greater_equal") {
                            desc.pipeline_setting.depth_test = DepthTestMode::GREATER_EQUAL;
                        } else if (setting_value == "equal") {
                            desc.pipeline_setting.depth_test = DepthTestMode::EQUAL;
                        } else if (setting_value == "not_equal") {
                            desc.pipeline_setting.depth_test = DepthTestMode::NOT_EQUAL;
                        } else if (setting_value == "never") {
                            desc.pipeline_setting.depth_test = DepthTestMode::NEVER;
                        } else if (setting_value == "always") {
                            desc.pipeline_setting.depth_test = DepthTestMode::ALWAYS;
                        } else {
                            LOG_ERROR("未知的depth_test模式: {}", setting_key);
                        }
                    }

                    if (setting_key == "render_priority") {
                        std::underlying_type_t<RenderPriority> p;
                        if (std::from_chars(setting_value.data(), setting_value.data() + setting_value.size(), p).ec ==
                            std::errc{}) {
                            desc.render_priority = RenderPriority(p);
                        } else {
                            LOG_ERROR("无法解析priority的值: {}", setting_key);
                        }
                    }

                    if (setting_key == "write_mask") {
                        desc.pipeline_setting.write_red = false;
                        desc.pipeline_setting.write_green = false;
                        desc.pipeline_setting.write_blue = false;
                        desc.pipeline_setting.write_alpha = false;
                        desc.pipeline_setting.write_stencil = false;
                        desc.pipeline_setting.write_depth = false;
                        for (char c : setting_value) {
                            switch (c) {
                            case 'r':
                                desc.pipeline_setting.write_red = true;
                                break;
                            case 'g':
                                desc.pipeline_setting.write_green = true;
                                break;
                            case 'b':
                                desc.pipeline_setting.write_blue = true;
                                break;
                            case 'a':
                                desc.pipeline_setting.write_alpha = true;
                                break;
                            case 'd':
                                desc.pipeline_setting.write_depth = true;
                                break;
                            case 's':
                                desc.pipeline_setting.write_stencil = true;
                                break;
                            case '0':
                                break;
                            default:
                                LOG_ERROR("未知的write_mask字符: {}", c);
                                break;
                            }
                        }
                    }
                } else {
                    LOG_ERROR("渲染管线设置指令#setting格式错误: {}", content);
                }
            } else if (instruction == "param") {
                skip(full_match);
                // #param color_permutation: vec3 = {1, 1, 1}
                // #param roughness_factor: float = 1
                // #param roughness_factor: float          // 不写默认值时全为0
                const std::regex pat = std::regex(R"----(^(\w+)\s*:\s*(\w+)\s*(?:=\s*(.*?)\s*)?$)----");
                Match match;
                if (std::regex_match(content.begin(), content.end(), match, pat)) {
                    const std::string_view param_name = std::string_view(match[1].first, match[1].second);
                    const std::string_view type_name = std::string_view(match[2].first, match[2].second);
                    const std::string_view value_string =
                        match[3].matched ? std::string_view(match[3].first, match[3].second) : std::string_view{};
                    if (is_declared_name(param_name)) {
                        throw RuntimeError(std::format("参数指令#param的名称\"{}\"与已有声明重复", param_name));
                    }
                    const MaterialParameter prototype = make_material_parameter(type_name);
                    desc.parameters.push_back(MaterialParameterDecl{
                        .name = std::string(param_name),
                        .default_value = parse_material_parameter_values(prototype, value_string),
                    });
                } else {
                    throw RuntimeError(std::format("参数指令#param格式错误: {}", content));
                }
            } else if (instruction == "local_variant") {
                skip(full_match);
                // #local_variant _ USE_NORMAL
                const std::regex pat = std::regex(R"----(\w+)----");
                std::vector<std::string> local_variant_keys;
                for (RegexIter it(content.begin(), content.end(), pat); it != RegexIter(); ++it) {
                    const std::string_view key = std::string_view((*it)[0].first, (*it)[0].second);
                    if (key != "_") {
                        local_variant_keys.emplace_back(key);
                    } else {
                        local_variant_keys.emplace_back("");
                    }
                }
                desc.local_variant_keys.emplace_back(std::move(local_variant_keys));
            } else if (instruction == "global_variant") {
                skip(full_match);
                // #global_variant WWWWW
                desc.global_variant_keys.emplace_back(content);
            } else if (instruction == "section") {
                if (content == "common") {
                    switch_section(Section::Common, full_match.data());
                } else if (content == "vertex") {
                    switch_section(Section::Vertex, full_match.data());
                } else if (content == "fragment") {
                    switch_section(Section::Frag, full_match.data());
                } else if (content == "compute") {
                    switch_section(Section::Compute, full_match.data());
                } else if (content == "end") {
                    if (current_section == Section::None) {
                        LOG_ERROR("段落结束指令#end不能在段落外部使用");
                    }
                    switch_section(Section::None, full_match.data());
                } else {
                    LOG_ERROR("未知着色器段落#section: {}", content);
                    switch_section(Section::None, full_match.data());
                }
                skip(full_match);
            } else if (instruction == "include") {
                // 走到这里说明指令格式错误
                throw RuntimeError(std::format("包含指令#include格式错误: {}", content));
            } else {
                // 其他指令，比如#version是glsl原本的东西
                if (current_section == Section::None) {
                    LOG_ERROR("未知指令\"{} {}\"，GLSL原指令只能在段落内部使用", instruction, content);
                } else {
                    switch_section(current_section, full_match.data() + full_match.size());
                }
            }
        }

        // 将文件所有剩余内容添加到当前段落，段落为None则会跳过
        switch_section(current_section, source.data() + source.size());
    }

    void parse() {
        // 先展开#include（替换#include指令本身），得到一个不含#include的版本，再按行解析其它#指令
        expanded_source = expand_include_directives(g_shader_source, main_path);
        parse_source(expanded_source);
    }

    std::string generate_material_uniform_block(const MaterialParameterBlockInfo &block) const {
        if (desc.parameters.empty()) {
            return ""; // 空的uniform block会导致错误，没有材质参数时就不生成
        }
        std::string result;
        auto out = std::back_inserter(result);
        std::format_to(out, "layout(std140, binding = {}) uniform per_material {{\n", PER_MATERIAL_UNIFORM_BINDING);

        for (const MaterialParameterDecl &decl : desc.parameters) {
            const auto iter = block.fields.find(decl.name);
            GN_ASSERT_MSG(iter != block.fields.end(), "材质参数\"{}\"没有计算布局", decl.name);
            const std::string_view type_name = get_type_name_glsl(decl.default_value);
            GN_ASSERT_MSG(!type_name.empty(), "无效的材质参数类型\"{}\"", decl.name);
            std::format_to(out, "\tlayout(offset = {}) {} {};\n", iter->second.offset, type_name, decl.name);
        }

        std::format_to(out, "}};\n");

        return result;
    }

    std::string generate_texture_declarations() const {
        std::string result;
        auto out = std::back_inserter(result);
        for (size_t i = 0; i < desc.textures.size(); ++i) {
            const TextureDecl &texture = desc.textures[i];
            std::format_to(out, "layout(binding = {}) uniform {} {};\n", MATERIAL_TEXTURE_UNIT_BEGIN + i,
                           texture.sampler_type, texture.name);
        }
        return result;
    }

    std::string generate_image_declarations() const {
        std::string result;
        auto out = std::back_inserter(result);
        for (size_t i = 0; i < desc.images.size(); ++i) {
            const ImageDecl &image = desc.images[i];
            std::string_view access_qualifier;
            if (image.gl_access == GL_READ_ONLY) {
                access_qualifier = "readonly ";
            } else if (image.gl_access == GL_WRITE_ONLY) {
                access_qualifier = "writeonly ";
            }
            std::format_to(out, "layout({}, binding = {}) restrict {}uniform {} {};\n", image.format,
                           MATERIAL_IMAGE_UNIT_BEGIN + i, access_qualifier, image.image_type, image.name);
        }
        return result;
    }

public:
    explicit ShaderParser(std::string_view g_shader_source, const std::filesystem::path &shader_path,
                          const std::filesystem::path &root_path)
        : include_paths{shader_path.parent_path(), root_path}, main_path(shader_path),
          g_shader_source(g_shader_source) {
        include_stack.push_back(normalize_path(main_path));
    }

    UberShaderDesc get_desc() {
        desc.category = ShaderCategory::GRAPHICS; // 默认为光栅化管线

        parse();

        // 材质参数块和纹理/图像声明加入到Common段落前方
        const MaterialParameterBlockInfo material_block = build_material_parameter_block(desc.parameters);
        get_section(Section::Common) = generate_material_uniform_block(material_block) +
                                       generate_texture_declarations() + generate_image_declarations() +
                                       sections_code[std::to_underlying(Section::Common)];

        if (desc.category == ShaderCategory::GRAPHICS) {
            if (!get_section(Section::Compute).empty()) {
                LOG_WARN("光栅化着色器内包含计算着色器块，内容被丢弃");
            }
            desc.vs_src =
                std::format("{}\n{}\n{}\n{}", "#version 440 core\n#define VERTEX_SHADER\n#pragma GYA_INJECT\n",
                            get_section(Section::Common), get_section(Section::Vertex), R"(void main() {vert();})");

            desc.ps_src =
                std::format("{}\n{}\n{}\n{}", "#version 440 core\n#define FRAGMENT_SHADER\n#pragma GYA_INJECT\n",
                            get_section(Section::Common), get_section(Section::Frag), R"(void main() {frag();})");
        } else if (desc.category == ShaderCategory::COMPUTE) {
            if (!get_section(Section::Vertex).empty()) {
                LOG_WARN("计算着色器内包含顶点着色器块，内容被丢弃");
            }
            if (!get_section(Section::Frag).empty()) {
                LOG_WARN("计算着色器内包含像素着色器块，内容被丢弃");
            }
            desc.vs_src = std::format("{}\n{}\n{}\n", "#version 440 core\n#define COMPUTE_SHADER\n#pragma GYA_INJECT\n",
                                      get_section(Section::Common), get_section(Section::Compute));
        } else {
            throw RuntimeError("未知的着色器种类");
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
