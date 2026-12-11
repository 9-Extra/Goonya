#pragma once

#include "core/cgmath/aabb.h"
#include "core/cgmath/matrix.h"
#include "core/cgmath/transform.h"
#include "core/cgmath/vector.h"
#include "platform/graphics/opengl/GLMesh.h"

#include <array>

namespace Goonya {

class Mesh;
class Material;
class GLBuffer;

// 一次可见性剔除后得到的绘制单元
struct CullInstance final {
    Mesh *mesh;
    Material *material;
    SubMesh submesh;
    GLBuffer *per_object_uniform;
    float distance_to_camera;
    bool is_skin;
};

/**
 * @brief 从矩阵重建视锥体
 *
 * @param mat 任意可以投影到OpenGL裁剪空间的矩阵（乘在右边的版本，Y轴翻转没有实际影响）
 * @return 视锥体的6个平面，法线向视椎体内，没有归一化
 */
std::array<Plane, 6> create_frustum_planes(const Matrix4f &mat) noexcept;

/**
 * @brief 判断AABB和视锥体（6个平面）是否相交
 *
 * @param frustum 视锥体的6个平面，法线向视椎体内
 * @param aabb 包围盒
 */
bool intersect_frustum_aabb(const std::array<Plane, 6> &frustum, const BoundingBox &aabb) noexcept;

} // namespace Goonya
