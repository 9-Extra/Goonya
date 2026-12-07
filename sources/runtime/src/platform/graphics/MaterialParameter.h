#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>
#include <vector>

#include "core/cgmath/cgmath.h"
#include "core/cgmath/matrix.h"
#include "core/cgmath/vector.h"

namespace Goonya {

using MaterialParameter = std::variant<std::monostate, int, float, Vector2f, Vector3f, Vector4f, Matrix4f>;
static_assert(std::equality_comparable<MaterialParameter>);

struct MaterialParameterDecl {
    std::string name;
    MaterialParameter default_value;
};

struct MaterialParameterInfo {
    MaterialParameter type_and_default_value;
    uint32_t offset = 0;
};

struct MaterialParameterBlockInfo {
    std::unordered_map<std::string, MaterialParameterInfo> fields; // name -> (type, default value, offset)
    uint32_t total_size = 0;
};

struct Std140Layout {
    uint32_t size = 0;
    uint32_t alignment = 1;
};

// 根据GLSL类型名生成同类型的零值，不支持的类型会抛异常
MaterialParameter make_material_parameter(std::string_view glsl_type_name);
std::string_view get_type_name_glsl(const MaterialParameter &p) noexcept;
Std140Layout get_std140_layout(const MaterialParameter &p) noexcept;

// 按声明顺序计算std140偏移，块总大小向上对齐到16字节
MaterialParameterBlockInfo build_material_parameter_block(const std::vector<MaterialParameterDecl> &decls);

} // namespace Goonya
