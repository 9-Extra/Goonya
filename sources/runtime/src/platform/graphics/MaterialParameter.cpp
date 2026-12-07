#include "MaterialParameter.h"

#include "runtime/GAssert.h"
#include "runtime/GoonyaException.h"

#include <format>
#include <type_traits>
#include <variant>

namespace Goonya {

MaterialParameter make_material_parameter(std::string_view glsl_type_name) {
    if (glsl_type_name == "int") {
        return int{};
    }
    if (glsl_type_name == "float") {
        return float{};
    }
    if (glsl_type_name == "vec2") {
        return Vector2f{};
    }
    if (glsl_type_name == "vec3") {
        return Vector3f{};
    }
    if (glsl_type_name == "vec4") {
        return Vector4f{};
    }
    if (glsl_type_name == "mat4") {
        return Matrix4f{};
    }
    throw RuntimeError(std::format("不支持的材质参数类型\"{}\"", glsl_type_name));
}

std::string_view get_type_name_glsl(const MaterialParameter &p) noexcept {
    return std::visit(
        [](const auto &v) -> std::string_view {
            using T = std::decay_t<decltype(v)>;
            if constexpr (std::is_same_v<T, int>) {
                return "int";
            } else if constexpr (std::is_same_v<T, float>) {
                return "float";
            } else if constexpr (std::is_same_v<T, Vector2f>) {
                return "vec2";
            } else if constexpr (std::is_same_v<T, Vector3f>) {
                return "vec3";
            } else if constexpr (std::is_same_v<T, Vector4f>) {
                return "vec4";
            } else if constexpr (std::is_same_v<T, Matrix4f>) {
                return "mat4";
            } else {
                return "";
            }
        },
        p);
}

Std140Layout get_std140_layout(const MaterialParameter &p) noexcept {
    return std::visit(
        [](const auto &v) -> Std140Layout {
            using T = std::decay_t<decltype(v)>;
            if constexpr (std::is_same_v<T, int> || std::is_same_v<T, float>) {
                return {4, 4};
            } else if constexpr (std::is_same_v<T, Vector2f>) {
                return {8, 8};
            } else if constexpr (std::is_same_v<T, Vector3f>) {
                // std140中vec3的基对齐是16，但只占12字节
                return {12, 16};
            } else if constexpr (std::is_same_v<T, Vector4f>) {
                return {16, 16};
            } else if constexpr (std::is_same_v<T, Matrix4f>) {
                return {64, 16};
            } else {
                return {0, 1};
            }
        },
        p);
}

static constexpr uint32_t align_up(uint32_t value, uint32_t alignment) noexcept {
    return (value + alignment - 1) / alignment * alignment;
}

MaterialParameterBlockInfo build_material_parameter_block(const std::vector<MaterialParameterDecl> &decls) {
    MaterialParameterBlockInfo block;
    uint32_t offset = 0;
    for (const MaterialParameterDecl &decl : decls) {
        const Std140Layout layout = get_std140_layout(decl.default_value);
        GN_ASSERT_MSG(layout.size != 0 && layout.alignment != 0, "材质参数\"{}\"没有有效的std140布局", decl.name);
        offset = align_up(offset, layout.alignment);
        block.fields.emplace(decl.name, MaterialParameterInfo{decl.default_value, offset});
        offset += layout.size;
    }
    block.total_size = align_up(offset, 16);
    return block;
}

} // namespace Goonya
