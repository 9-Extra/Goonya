#ifndef COMMON_HEAD
#define COMMON_HEAD

#define POINTLIGNT_MAX 8
#define PI 3.1415926535897932384626433832795

#ifndef COMPUTE_SHADER

#ifndef VS_OUT_PS_IN
#if defined(VERTEX_SHADER)
# define VS_OUT_PS_IN out
#elif defined(FRAGMENT_SHADER)
# define VS_OUT_PS_IN in
#endif
#endif // VS_OUT_PS_IN

struct PointLight{
    vec3 position;
    vec3 intensity;
};

// --------------------顶点属性-------------------------
layout (location = 0) in vec3 position;
layout (location = 1) in vec3 normal;
layout (location = 2) in vec4 tangent;
layout (location = 3) in vec3 color;
layout (location = 4) in vec2 uv;

// --------------------Uniform块-----------------------

layout(binding = 0, std140) uniform per_frame
{
    mat4 view_matrix; //16 * 4
    mat4 view_matrix_inv;
    mat4 perspective_matrix;
    mat4 view_perspective_matrix; //16 * 4
    vec4 sky_sh_coeff[9]; // 3 * 4 + 4
    vec3 camera_position;
    float fog_min_distance;
    float fog_density;
    float time;
    vec2 screen_size;
    uint pointlight_num; // 4
    PointLight pointlight_list[POINTLIGNT_MAX];
};

layout(binding = 1) uniform per_object
{
    mat4 model_matrix;
    mat3 normal_matrix;
};

// --------------------引擎纹理-----------------------
/*
引擎纹理由引擎在渲染每一趟时自动绑定，纹理单元0..7为引擎保留，着色器使用即可
*/
layout(binding = 0) uniform sampler2D brdf_lut;
layout(binding = 1) uniform samplerCube prefiltered_envmap;
layout(binding = 2) uniform samplerCube skybox_specular_texture;
layout(binding = 3) uniform sampler2D camera_depth;

#endif // not defined COMPUTE_SHADER

// --------------------常用函数-----------------------

// 重建原始的天空光照，但是会很模糊
vec3 reconstruct_skybox(vec4 sh_coeff[9], vec3 d) {
    float x = d.x, y = d.y, z = d.z;

    vec3 sum = vec3(0);
    sum += sh_coeff[0].xyz * sqrt(1 / (4 * PI));
    sum += sh_coeff[1].xyz * sqrt(3 / (4 * PI)) * y;
    sum += sh_coeff[2].xyz * sqrt(3 / (4 * PI)) * z;
    sum += sh_coeff[3].xyz * sqrt(3 / (4 * PI)) * x;
    sum += sh_coeff[4].xyz * sqrt(15 / (4 * PI)) * x * y;
    sum += sh_coeff[5].xyz * sqrt(15 / (4 * PI)) * y * z;
    sum += sh_coeff[6].xyz * sqrt(5 / (4 * PI)) * (3 * z * z - 1) / 2;
    sum += sh_coeff[7].xyz * sqrt(15 / (4 * PI)) * x * z;
    sum += sh_coeff[8].xyz * sqrt(15 / (4 * PI)) * (x * x - y * y) / 2;

    return sum;
}

// 重建天空光照在对应方向上半球面的积分，用于漫反射
vec3 reconstruct_semisphere_irradiance(vec4 sh_coeff[9], vec3 d) {
    float x = d.x, y = d.y, z = d.z;

    // 半球面卷积核max(d * l, 0) （带余弦权重）在球谐基下的系数
    float a0 = 2 * PI / 2;
    float a1 = 2 * PI / 3;
    float a2 = 2 * PI / 8;

    // 根据卷积定理，半球面积分在频域只需要一次额外的乘法
    vec3 sum = vec3(0);
    sum += sh_coeff[0].xyz * sqrt(1 / (4 * PI)) * a0;
    sum += sh_coeff[1].xyz * sqrt(3 / (4 * PI)) * y * a1;
    sum += sh_coeff[2].xyz * sqrt(3 / (4 * PI)) * z * a1;
    sum += sh_coeff[3].xyz * sqrt(3 / (4 * PI)) * x * a1;
    sum += sh_coeff[4].xyz * sqrt(15 / (4 * PI)) * x * y * a2;
    sum += sh_coeff[5].xyz * sqrt(15 / (4 * PI)) * y * z * a2;
    sum += sh_coeff[6].xyz * sqrt(5 / (4 * PI)) * (3 * z * z - 1) / 2 * a2;
    sum += sh_coeff[7].xyz * sqrt(15 / (4 * PI)) * x * z * a2;
    sum += sh_coeff[8].xyz * sqrt(15 / (4 * PI)) * (x * x - y * y) / 2 * a2;

    return sum;
}


#endif // COMMON_HEAD