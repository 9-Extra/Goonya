#include "ShaderSourceUtilities.h"

#include "core/as_u8string.h"
#include "function/renderer/PipelineLayout.h"
#include "platform/read_file.h"
#include "runtime/GAssert.h"
#include "runtime/GoonyaException.h"

#include <algorithm>
#include <format>
#include <iterator>
#include <regex>
#include <system_error>
#include <unordered_map>

namespace Goonya {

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

uint32_t parse_image_access(std::string_view access) noexcept {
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

std::optional<TextureType> parse_sampler_type(std::string_view type) noexcept {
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

std::optional<TextureType> parse_image_type(std::string_view type) noexcept {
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

uint32_t parse_image_format(std::string_view format) noexcept {
    // 使用GLSL图像格式限定符的名称，为了保证硬件寻址效率所以不支持3通道rgb格式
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

std::string_view trim(std::string_view text) noexcept {
    const size_t begin = text.find_first_not_of(" \t\r\n");
    if (begin == std::string_view::npos) {
        return {};
    }
    const size_t end = text.find_last_not_of(" \t\r\n");
    return text.substr(begin, end - begin + 1);
}

std::string_view strip_line_comment(std::string_view content) noexcept {
    if (const size_t pos = content.find("//"); pos != std::string_view::npos) {
        content = content.substr(0, pos);
    }
    return trim(content);
}

std::generator<ShaderInstruction> shader_instructions(std::string_view source) {
    static const std::regex pattern = std::regex(
        R"----(#\s*(\w+)(?:[ \t]+([^\r\n]*?))?[ \t]*(?://[^\r\n]*|/\*[^\r\n]*?\*/)?[ \t]*(?:\r?\n|$))----");
    using RegexIter = std::regex_iterator<std::string_view::const_iterator>;
    using Match = std::match_results<std::string_view::const_iterator>;
    for (RegexIter it(source.begin(), source.end(), pattern); it != RegexIter(); ++it) {
        const Match &match = *it;
        ShaderInstruction instruction;
        instruction.full_match = std::string_view(match[0].first, match[0].second);
        instruction.name = std::string_view(match[1].first, match[1].second);
        instruction.content = match[2].matched
                                  ? strip_line_comment(std::string_view(match[2].first, match[2].second))
                                  : std::string_view{};
        co_yield instruction;
    }
}

std::vector<std::string> parse_local_variant_keys(std::string_view content) {
    // #local_variant _ USE_NORMAL
    static const std::regex pattern = std::regex(R"----(\w+)----");
    using RegexIter = std::regex_iterator<std::string_view::const_iterator>;
    std::vector<std::string> local_variant_keys;
    for (RegexIter it(content.begin(), content.end(), pattern); it != RegexIter(); ++it) {
        const std::string_view key = std::string_view((*it)[0].first, (*it)[0].second);
        if (key != "_") {
            local_variant_keys.emplace_back(key);
        } else {
            local_variant_keys.emplace_back("");
        }
    }
    if (local_variant_keys.size() < 2) {
        throw RuntimeError("每个#local_variant组至少有2个成员");
    }
    return local_variant_keys;
}

std::filesystem::path ShaderIncludeExpander::normalize_path(const std::filesystem::path &path) {
    std::error_code ec;
    std::filesystem::path result = std::filesystem::weakly_canonical(path, ec);
    return ec ? path.lexically_normal() : result;
}

ShaderIncludeExpander::ShaderIncludeExpander(const std::filesystem::path &shader_path,
                                             const std::filesystem::path &root_path)
    : include_paths{shader_path.parent_path(), root_path}, main_path(shader_path) {
    include_stack.push_back(normalize_path(main_path));
}

std::string ShaderIncludeExpander::expand(std::string_view source, const std::filesystem::path &source_file) {
    if (source.empty()) {
        return {};
    }
    // #include "path" 或 #include <path>
    static const std::regex pattern = std::regex(R"----(#\s*include\s*("([^"\r\n]+)"|<([^>\r\n]+)>))----");
    using RegexIter = std::regex_iterator<std::string_view::const_iterator>;

    std::string result;
    result.reserve(source.size());
    std::string_view::const_iterator cursor = source.begin();
    for (RegexIter it(source.begin(), source.end(), pattern); it != RegexIter(); ++it) {
        const auto &match = *it;
        const bool angle_bracket = !match[2].matched;
        const auto &path_match = match[angle_bracket ? 3 : 2];
        const std::filesystem::path include_file = resolve_include_file(
            std::string_view(path_match.first, path_match.second), angle_bracket, source_file);

        result.append(cursor, match[0].first);
        result += load_include_file(include_file, source_file);
        cursor = match[0].second;
    }
    result.append(cursor, source.end());
    return result;
}

std::filesystem::path ShaderIncludeExpander::resolve_include_file(std::string_view requested_utf8, bool angle_bracket,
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

std::string ShaderIncludeExpander::load_include_file(const std::filesystem::path &include_file,
                                                     const std::filesystem::path &source_file) {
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
    std::string expanded = expand(source, include_file);
    include_stack.pop_back();
    return expanded;
}

std::string generate_material_uniform_block(const std::vector<MaterialParameterDecl> &parameters) {
    if (parameters.empty()) {
        return ""; // 空的uniform block会导致错误，没有材质参数时就不生成
    }
    std::string result;
    auto out = std::back_inserter(result);
    std::format_to(out, "layout(std140, binding = {}) uniform per_material {{\n", PER_MATERIAL_UNIFORM_BINDING);

    for (const MaterialParameterDecl &decl : parameters) {
        const std::string_view type_name = get_type_name_glsl(decl.default_value);
        GN_ASSERT_MSG(!type_name.empty(), "无效的材质参数类型\"{}\"", decl.name);
        std::format_to(out, "\t{} {};\n",type_name, decl.name);
    }

    std::format_to(out, "}};\n");

    return result;
}

std::string generate_texture_declarations(const std::vector<TextureDecl> &textures) {
    std::string result;
    auto out = std::back_inserter(result);
    for (size_t i = 0; i < textures.size(); ++i) {
        const TextureDecl &texture = textures[i];
        std::format_to(out, "layout(binding = {}) uniform {} {};\n", MATERIAL_TEXTURE_UNIT_BEGIN + i,
                       texture.sampler_type, texture.name);
    }
    return result;
}

std::string generate_image_declarations(const std::vector<ImageDecl> &images) {
    std::string result;
    auto out = std::back_inserter(result);
    for (size_t i = 0; i < images.size(); ++i) {
        const ImageDecl &image = images[i];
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

} // namespace Goonya
