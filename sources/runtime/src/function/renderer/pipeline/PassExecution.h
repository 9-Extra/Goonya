#pragma once

#include "Culling.h"
#include "function/renderer/material/Material.h"
#include "function/renderer/shader/ShaderTag.h"

#include <span>

namespace Goonya {

/**
 * @brief 查询材质在指定Pass下的变体
 * @throw RuntimeError 材质使用的元着色器没有该Pass
 */
MaterialPassVariant query_pass_or_throw(const Material &material, ShaderTagId tag);

// 应用Pass默认管线状态，并绑定着色器与材质资源
void bind_pass(const MaterialPassVariant &variant);

/**
 * @brief 为一组可见实例构建绘制单元并执行绘制
 * @param visible_instances 剔除后的可见实例
 * @param pass_tag 本次绘制的Pass
 * @param fallback 材质缺少该Pass时使用的变体；传nullptr表示跳过这些实例
 */
void draw_pass(std::span<const CullInstance> visible_instances, ShaderTagId pass_tag, MaterialPassVariant *fallback);

} // namespace Goonya
