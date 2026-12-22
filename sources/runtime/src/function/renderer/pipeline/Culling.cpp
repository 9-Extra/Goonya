#include "Culling.h"

#include "../scene/RScene.h"
#include "function/renderer/material/Material.h"

#include <cmath>

namespace Goonya {

std::array<Plane, 6> create_frustum_planes(const Matrix4f &mat) noexcept {
    Matrix4f col = mat.transpose();

    Plane p0 = Plane{col[3] + col[0]};
    Plane p1 = Plane{col[3] - col[0]};
    Plane p2 = Plane{col[3] + col[1]};
    Plane p3 = Plane{col[3] - col[1]};
    Plane p4 = Plane{col[3] + col[2]};
    Plane p5 = Plane{col[3] - col[2]};

    return {p0, p1, p2, p3, p4, p5};
}

bool intersect_frustum_aabb(const std::array<Plane, 6> &frustum, const BoundingBox &aabb) noexcept {
    // 计算AABB的中心点和半长（半宽高）
    Vector3f center = aabb.center();
    Vector3f extents = aabb.max - center; // 一半长度

    // 对每个视锥体平面进行测试
    for (int i = 0; i < 6; i++) {
        const Plane &p = frustum[i];

        Vector3f extent_distance = p.normal * extents;
        float r = std::abs(extent_distance.x) + std::abs(extent_distance.y) + std::abs(extent_distance.z);

        // 计算中心点到平面的距离
        float distance = p.normal.dot(center) + p.d;

        // distance < 0说明中心点在视椎体外
        // 而distance + r < 0说明AABB所有顶点中最靠近平面内部的顶点也在视椎体外，可以剔除
        // 如果使用distance - r < 0，则只会保留整个包围盒都在视锥体内部的物体
        if (distance + r < 0) {
            return false;
        }
    }

    // 所有平面测试都通过，说明AABB与视锥体相交或在其内部
    return true;
}

std::vector<CullInstance> cull(RScene &scene, Vector3f camera_pos, Matrix4f view_projection_matrix,
                               const Ref<Material> &default_material) {
    std::vector<CullInstance> visible_instances;

    const std::array<Plane, 6> worldspace_frustum = create_frustum_planes(view_projection_matrix);

    for (auto &&instance : scene.instances) {
        if (!intersect_frustum_aabb(worldspace_frustum, instance.transformed_bbox)) {
            continue; // 不在视椎体内部
        }
        const Material *material = instance.material ? instance.material.get() : default_material.get();
        if (!material) {
            continue; // 没有材质且没有默认材质
        }

        visible_instances.emplace_back(
            CullInstance{.mesh = instance.mesh.get(),
                         .material = material,
                         .submesh = instance.submesh,
                         .per_object_uniform = instance.per_object_uniform.get(),
                         .distance_to_camera = (instance.position - camera_pos).length(),
                         .is_skin = instance.is_skin});
    }
    return visible_instances;
}

} // namespace Goonya
