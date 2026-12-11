#pragma once

#include "function/renderer/shader/ShaderResourceBinding.h"
#include "platform/graphics/MaterialParameter.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <generator>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Goonya {

std::string_view trim(std::string_view text) noexcept;

// 去掉指令内容尾部的行注释，避免正则把注释留在参数里
std::string_view strip_line_comment(std::string_view content) noexcept;

// #image指令的access参数：r / w / rw
uint32_t parse_image_access(std::string_view access) noexcept;
// 解析形如sampler2D / isampler2DArray / samplerCubeShadow的GLSL采样器类型
std::optional<TextureType> parse_sampler_type(std::string_view type) noexcept;
// 解析形如image2D / uimageCube的GLSL图像类型
std::optional<TextureType> parse_image_type(std::string_view type) noexcept;
// #image指令的format参数，使用GLSL图像格式限定符的名称
uint32_t parse_image_format(std::string_view format) noexcept;

// 解析#local_variant的内容，下划线表示该组默认（空定义）
std::vector<std::string> parse_local_variant_keys(std::string_view content);

// 递归展开#include，包含路径为主着色器目录和项目根目录
class ShaderIncludeExpander final {
private:
    static constexpr size_t MAX_INCLUDE_DEPTH = 64;

    std::array<std::filesystem::path, 2> include_paths;
    std::filesystem::path main_path;
    std::vector<std::filesystem::path> include_stack;

    static std::filesystem::path normalize_path(const std::filesystem::path &path);
    std::filesystem::path resolve_include_file(std::string_view requested_utf8, bool angle_bracket,
                                               const std::filesystem::path &source_file) const;
    std::string load_include_file(const std::filesystem::path &include_file,
                                  const std::filesystem::path &source_file);

public:
    ShaderIncludeExpander(const std::filesystem::path &shader_path, const std::filesystem::path &root_path);

    std::string expand(std::string_view source, const std::filesystem::path &source_file);
};

struct ShaderInstruction final {
    std::string_view full_match;
    std::string_view name;
    std::string_view content; // 已去掉行注释并trim
};

/**
 * @brief 遍历源码中的所有#指令（#include应在调用前展开）
 *
 * 产出的ShaderInstruction中的string_view指向source，调用方需保证source在遍历期间存活。
 */
std::generator<ShaderInstruction> shader_instructions(std::string_view source);

// 生成per_material的std140 uniform block声明
std::string generate_material_uniform_block(const std::vector<MaterialParameterDecl> &parameters);
// 生成#texture声明的采样器，绑定单元按声明顺序分配
std::string generate_texture_declarations(const std::vector<TextureDecl> &textures);
// 生成#image声明的图像，绑定单元按声明顺序分配
std::string generate_image_declarations(const std::vector<ImageDecl> &images);

} // namespace Goonya
