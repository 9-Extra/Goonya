#name depth

#pass DEPTH

#param color_permutation: vec3 = {1, 1, 1}

#section common
#include "shaders/common.glsl"

#section vertex

void vert()
{
    gl_Position = vec4(position.xyz, 1.0f) * model_matrix * view_projection_matrix;
}

#section fragment

void frag() {
    // noop
}

#endpass
