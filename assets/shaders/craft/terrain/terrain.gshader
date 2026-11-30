#name terrain
#setting depth_test="less_equal"
#setting cull_mode="back"

#texture basecolor_texture="buildin:missing_texture"

#section common
#include "shaders/common.glsl"

VS_OUT_PS_IN VS_OUT
{
    vec3 world_position;
    vec2 tex_coords;
    flat uint object_id;
} vs_out;

#section vertex

void vert()
{
    uint object_id = gl_VertexID / 4;
    vs_out.world_position = position;
    vs_out.tex_coords = uv;
    vs_out.object_id = object_id;

    gl_Position = vec4(position, 1) * view_perspective_matrix;
}

#section fragment

struct PerSurface{
    uint basecolor_id;
    vec3 tint_color;
    vec3 normal;
};

layout(binding = 4, std430) readonly buffer per_surface{
    PerSurface surfaces[]; // 使用SSBO实现动态大小
};

layout(binding = 8) uniform sampler2DArray basecolor_texture;

layout(location = 0) out vec4 out_color;

void frag()
{
    PerSurface surface = surfaces[vs_out.object_id];
    vec4 base_color = texture(basecolor_texture, vec3(vs_out.tex_coords, surface.basecolor_id));
    float alpha = base_color.a;
    if (alpha < 0.1)
        discard; // 启用透明度测试，渲染个草方块都得要这玩意儿

    vec3 color = base_color.rgb * surface.tint_color;
    vec3 light = reconstruct_semisphere_irradiance(sky_sh_coeff, surface.normal);

    vec3 linear_color = color.rgb / PI * light;

    out_color = vec4(linear_color, 1.0f);
    // out_color = vec4(abs(surface.normal), 1);
}