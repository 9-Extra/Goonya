#include "SkyboxPass.h"

#include "PassExecution.h"
#include "function/renderer/mesh/Mesh.h"
#include "function/renderer/scene/RScene.h"
#include "function/renderer/shader/UberShader.h"
#include "platform/graphics/Graphics.h"
#include "platform/graphics/ShaderContract.h"
#include "platform/graphics/opengl/GLBuffer.h"
#include "resource/ResMng.h"

#include <span>

namespace Goonya {

SkyboxPass::SkyboxPass()
    : pass_tag(SHADER_TAGS.register_or_get("SKYBOX")),
      material(create_ref<Material>(resources.load_resource<UberShader>("shaders/skybox/skybox.gshader"))) {}

void SkyboxPass::draw(const RenderContext &context, const Mesh &empty_mesh) {
    if (context.env->skybox == nullptr) {
        return;
    }
    GL.push_debug_group_label("Draw Skybox");

    context.targets->color->bind_draw();

    Matrix4f view_matrix_only_rotation = Matrix4f(context.camera->get_view_matrix().to_matrix3());
    Matrix4f skybox_view_projection_matrix = (view_matrix_only_rotation * context.camera->get_projection_matrix(context.aspect_ratio)).transpose();
    Ref<GLBuffer> skybox_per_pass =
        create_ref<GLBuffer>(BufferType::DEVICE_ONLY, std::as_bytes(std::span(&skybox_view_projection_matrix, 1)));
    skybox_per_pass->bind_uniform(PER_PASS_UNIFORM_BINDING);
    // 绑定天空盒材质
    material->set_param("color_permutation", context.env->skybox_permutation);
    const MaterialPassVariant skybox_variant = query_pass_or_throw(*material, pass_tag);
    PipelineSetting setting;
    setting.depth_test = DepthTestMode::LESS_EQUAL;
    setting.cull_mode = CullFaceMode::DISABLE;
    bind_pass(skybox_variant, setting);
    empty_mesh.bind();
    // 立方体的顶点数和索引表与着色器中的编码一致
    GL.draw_vertices(Topology::TRIANGLE, 0, 36);

    GL.pop_debug_group_label();
}

} // namespace Goonya
