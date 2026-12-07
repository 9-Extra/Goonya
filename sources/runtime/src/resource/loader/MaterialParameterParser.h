#pragma once

#include <string_view>

#include "platform/graphics/MaterialParameter.h"

namespace Goonya {
/**
 * @brief 解析材质参数值，支持单个裸值（如"1"）或"{0, 1, 2}"，缺省的值补0
 * 会自动去掉前后的空格，空字符串也会解析为0值
 * @param prototype 参数类型，决定如何解释数值
 * @param value_string 值字符串
 * @return MaterialParameter 解析后的参数
 */
MaterialParameter parse_material_parameter_values(const MaterialParameter &prototype, std::string_view value_string);
} // namespace Goonya
