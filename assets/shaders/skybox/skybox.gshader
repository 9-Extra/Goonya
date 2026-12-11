#name skybox

#pass SKYBOX

#setting depth_test="less_equal"
#setting cull_mode="off"

#param color_permutation: vec3 = {1, 1, 1}

#section common
#include "shaders/common.glsl"

VS_OUT_PS_IN VS_OUT
{
    vec3 cube_map_texcoords;
} vs_out;

#section vertex

layout(binding = 2, std140) uniform per_pass
{
    mat4 skybox_perspective_matrix; //16 * 4
};

// 立方体直接编码进着色器
const vec3 cube_corners[8] = vec3[8](
    vec3(-1.0f, -1.0f, -1.0f), vec3(1.0f, -1.0f, -1.0f), vec3(1.0f, 1.0f, -1.0f), vec3(-1.0f, 1.0f, -1.0f),
    vec3(-1.0f, -1.0f, 1.0f), vec3(1.0f, -1.0f, 1.0f), vec3(1.0f, 1.0f, 1.0f), vec3(-1.0f, 1.0f, 1.0f)
);

const uint cube_indices[36] = uint[36](
    1, 0, 3, 3, 2, 1, 3, 7, 6, 6, 2, 3, 7, 3, 0, 0, 4, 7,
    2, 6, 5, 5, 1, 2, 4, 5, 6, 6, 7, 4, 5, 4, 0, 0, 1, 5
);

void vert() {
    vec3 cube_position = cube_corners[cube_indices[gl_VertexID]];
    vs_out.cube_map_texcoords = cube_position;
    vec4 pos = vec4(cube_position, 1.0f) * skybox_perspective_matrix;
    gl_Position = pos.xyww;// 相当于z = w， 欺骗一下深度测试 https://www.jianshu.com/p/ad691b3ea9d5
}

#section fragment

layout(location = 0) out vec4 out_color;

void frag() {
    vec3 result_color = texture(skybox_specular_texture, vs_out.cube_map_texcoords).xyz * color_permutation;
    out_color = vec4(result_color, 1.0f);
}