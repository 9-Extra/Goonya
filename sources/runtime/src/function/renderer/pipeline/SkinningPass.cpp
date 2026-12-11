#include "SkinningPass.h"

#include "function/renderer/mesh/Mesh.h"
#include "function/renderer/mesh/SkinningMesh.h"
#include "function/renderer/shader/ComputeShader.h"
#include "platform/graphics/Graphics.h"
#include "resource/ResMng.h"
#include "runtime/GAssert.h"
#include "runtime/GoonyaException.h"

#include <array>
#include <cstdint>
#include <ranges>
#include <vector>

namespace Goonya {

SkinningPass::SkinningPass()
    : material(create_ref<ComputeMaterial>(resources.load_resource<ComputeShader>("shaders/compute/skinning"))) {
    if (!material) {
        throw RuntimeError("加载蒙皮计算着色器失败");
    }
}

void SkinningPass::draw(const RenderContext &context, std::span<const CullInstance> visible_instances) {
    GL.push_debug_group_label("Compute Skin");
    for (const CullInstance &instance : visible_instances) {
        if (!instance.is_skin) {
            continue;
        }
        GN_ASSERT(dynamic_cast<SkinningMesh *>(instance.mesh)); // 必然是SkinningMesh*
        SkinningMesh *mesh = (SkinningMesh *)instance.mesh;
        if (mesh->last_mesh_update_frame >= mesh->last_pose_matrix_update_frame) {
            continue;
        }
        mesh->last_mesh_update_frame = mesh->last_pose_matrix_update_frame;

        if (context.skinning_on_gpu) {
            GN_ASSERT_MSG(mesh->pose_matrix_buffer, "蒙皮的姿态矩阵未初始化");
            material->set_external_buffer("vertex_mesh_buffer", mesh->get_mesh_buffer());
            material->set_external_buffer("joint_weight", mesh->get_skin_buffer());
            material->set_external_buffer("pose_matrix_buffer", mesh->pose_matrix_buffer);
            material->set_external_buffer("out_vertex_mesh_buffer", mesh->get_blended_mesh_buffer());
            material->dispatch_extent((uint32_t)mesh->get_vertex_count(), 1, 1);
        } else {
            const std::vector<std::array<Matrix4f, 2>> &pose_matrix = mesh->pose_matrix_buffer_cpu;
            GN_ASSERT_MSG(!pose_matrix.empty(), "蒙皮的姿态矩阵未初始化");
            const std::vector<SkinVertex> &joint_weight = *mesh->get_skin_data();
            std::span<const SkinMeshVertex> mesh_data = mesh->get_mesh_buffer_data();

            std::vector<SkinMeshVertex> blended_mesh_data(mesh->get_vertex_count(), SkinMeshVertex{});
            for (size_t k : std::views::iota(size_t(0), mesh->get_vertex_count())) {
                SkinMeshVertex v;
                auto [joint, weight] = joint_weight[k];
                Vector3f tangent;
                for (size_t i : std::views::iota(0, 4)) {
                    if (weight[i] == 0) {
                        continue;
                    }
                    const std::array<Matrix4f, 2> &p = pose_matrix[joint[i]];
                    v.position += (Vector4f{mesh_data[k].position, 1.0f} * p[0]).get_xyz() * weight[i];
                    v.normal += (Vector4f{mesh_data[k].normal, 0.0f} * p[1]).get_xyz() * weight[i];
                    tangent += (Vector4f{mesh_data[k].tangent.get_xyz(), 0.0f} * p[0]).get_xyz() * weight[i];
                }
                v.normal = v.normal.normalize();
                v.tangent = Vector4f{tangent.normalize(), mesh_data[k].tangent.w};
                blended_mesh_data[k] = v;
            }

            mesh->write_skinned_vertices(blended_mesh_data);
        }
    }

    if (context.skinning_on_gpu) {
        glMemoryBarrier(GL_VERTEX_ATTRIB_ARRAY_BARRIER_BIT); // todo：封装
    }
    GL.pop_debug_group_label();
}

} // namespace Goonya
