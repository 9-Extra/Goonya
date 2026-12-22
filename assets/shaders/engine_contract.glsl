#ifndef ENGINE_CONTRACT_HEAD
#define ENGINE_CONTRACT_HEAD

#define LIGHT_MAX 8

// LightType
#define DIRECTION 0 // 方向光
#define POINT 1 // 点光
#define SPOT 2 // 聚光

#define SHADOW_BIAS 0.00001

// --------------------顶点属性-------------------------
#ifndef COMPUTE_SHADER
layout (location = 0) in vec3 position;
layout (location = 1) in vec3 normal;
layout (location = 2) in vec4 tangent;
layout (location = 3) in vec3 color;
layout (location = 4) in vec2 uv;
#endif
// --------------------Uniform块-----------------------
struct Light{
    vec3 position; // 位置
    uint type; // LightType
    vec3 direction; // 方向
    float outer_range; // 聚光外锥角余弦
    vec3 intensity; // 强度
    float inner_range; //聚光内锥角余弦

    // 阴影相关
    int shadow_texture_index; // 阴影纹理在对应（由type决定）纹理数组的下标，-1表示没有阴影
    mat4 view_projection_matrix_shadow; // 阴影相机的视角 * 透视透视投影矩阵
};

layout(binding = 0, std140) uniform per_frame
{
    float fog_min_distance;
    float fog_density;
    float time;
    uint light_num;
    vec2 screen_size;
    vec4 sky_sh_coeff[9];
    Light light_list[LIGHT_MAX];
};

#ifndef COMPUTE_SHADER
layout(binding = 1, std140) uniform per_object
{
    mat4 model_matrix;
    mat3 normal_matrix;
};

// binding = 2 为 per_pass，由pass定义
// binding = 3 为 per_material，由着色器定义

layout(binding = 4, std140) uniform per_view
{
    mat4 view_matrix;
    mat4 view_matrix_inv;
    mat4 projection_matrix;
    mat4 view_projection_matrix;
    vec3 camera_position;
};
#endif

// --------------------引擎纹理-----------------------
/*
引擎纹理由引擎在渲染每一趟时自动绑定，纹理单元0..7为引擎保留，着色器使用即可
*/
layout(binding = 0) uniform sampler2D brdf_lut;
layout(binding = 1) uniform samplerCube prefiltered_envmap;
layout(binding = 2) uniform samplerCube skybox_specular_texture;
layout(binding = 3) uniform sampler2D camera_depth;
layout(binding = 4) uniform sampler2DArray shadow_depth_2d;
layout(binding = 5) uniform samplerCubeArray shadow_depth_cube;

#endif // ENGINE_CONTRACT_HEAD
