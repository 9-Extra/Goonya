#ifndef COMMON_HEAD
#define COMMON_HEAD

#include "engine_contract.glsl"

#define PI 3.1415926535897932384626433832795

#ifndef COMPUTE_SHADER
#ifndef VS_OUT_PS_IN
#if defined(VERTEX_SHADER)
# define VS_OUT_PS_IN out
#elif defined(FRAGMENT_SHADER)
# define VS_OUT_PS_IN in
#endif
#endif // VS_OUT_PS_IN
#endif

// --------------------常用函数-----------------------
vec3 safe_normalize(vec3 n) {
    float lensq = max(dot(n, n), 0.0000001);
    return n * inversesqrt(lensq);
}

vec3 safe_normalize_fallback(vec3 n, vec3 fallback) {
    float lensq = dot(n, n);
    return lensq > 1e-8 ? n * inversesqrt(lensq) : fallback;
}

vec4 safe_normalize(vec4 n) {
    float lensq = max(dot(n, n), 0.0000001);
    return n * inversesqrt(lensq);
}

vec4 safe_normalize_fallback(vec4 n, vec4 fallback) {
    float lensq = dot(n, n);
    return lensq > 1e-8 ? n * inversesqrt(lensq) : fallback;
}

float smooth_step(float value, float left, float right) {
    float t = clamp((value - left) / max(right - left, 0.0000001), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

struct LightInfo {
    vec3 L; // 光方向
    float shadow_occlusion; // 阴影遮挡率，没有阴影时固定为 1 （无遮挡）
    vec3 radiance; // 按物理计算这个点上光的亮度
};

LightInfo parse_light_info(uint index, vec3 pos) {
    LightInfo info;
    info.L = vec3(0, 1, 0);
    info.shadow_occlusion = 1;
    info.radiance = vec3(0);

    vec3 light_pos = light_list[index].position;
    uint type = light_list[index].type;
    vec3 direction = light_list[index].direction;
    float cos_outer = light_list[index].outer_range;
    vec3 intensity = light_list[index].intensity;
    float cos_inner = light_list[index].inner_range;
    int shadow_index = light_list[index].shadow_texture_index;
    mat4 shadow_view_projection = light_list[index].view_projection_matrix_shadow;

    if (type == DIRECTION) {
        info.L = -direction;

        if (shadow_index != -1) {
            vec4 clip_pos = vec4(pos, 1) * shadow_view_projection;
            vec2 clip_uv = clip_pos.xy / clip_pos.w;
            float depth_z = (clip_pos.z / clip_pos.w + 1) / 2; // 从Opengl裁剪空间[-1, 1]映射到深度[0, 1]
            float shadow_depth = texture(shadow_depth_2d, vec3((clip_uv + 1) / 2, shadow_index)).x;
            if (shadow_depth < depth_z - SHADOW_BIAS) {
                info.shadow_occlusion = 0; // 被遮挡
            }
        }

        info.radiance = intensity;
    } else if (type == POINT) {
        vec3 d = light_pos - pos;
        info.L = safe_normalize(d); 
        float attenuation = 1 / max(dot(d, d), 0.0001); // 反平方光衰

        if (shadow_index != -1) {
            vec3 view = pos - light_pos;
            float shadow_depth = texture(shadow_depth_cube, vec4(normalize(view), shadow_index)).x;
            // depth = (-(z * (near_z + far_z) + 2 * far_z * near_z) / (z * (far_z - near_z)) + 1) / 2
            // m22 = -(near_z + far_z) / (far_z - near_z)
            // m32 = -2 * far_z * near_z / (far_z - near_z)
            float z = view.z;
            float depth_z = (-shadow_view_projection[2][2] - shadow_view_projection[3][3] / z + 1) / 2;
            if (shadow_depth < depth_z - SHADOW_BIAS) {
                info.shadow_occlusion = 0; // 被遮挡
            }
        }

        info.radiance = intensity * attenuation * info.shadow_occlusion;
    } else if (type == SPOT) {
        vec3 d = light_pos - pos;
        info.L = safe_normalize(d);
        float attenuation = 1 / max(dot(d, d), 0.0001); // 反平方光衰
        // 内锥全亮，外锥归零，中间平滑过渡
        float spot = smooth_step(dot(direction, -info.L), cos_outer, cos_inner);

        if (shadow_index != -1) {
            vec4 clip_pos = vec4(pos, 1) * shadow_view_projection;
            vec2 shadow_uv = (clip_pos.xy / clip_pos.w + 1) / 2;
            float depth_z = (clip_pos.z / clip_pos.w + 1) / 2; // 从Opengl裁剪空间[-1, 1]映射到深度[0, 1]
            float shadow_depth = texture(shadow_depth_2d, vec3(shadow_uv, shadow_index)).x;
            if (shadow_depth < depth_z - SHADOW_BIAS) {
                info.shadow_occlusion = 0; // 被遮挡
            }
        }
        const vec3 shadow_color = vec3(0, 0, 0);
        info.radiance = intensity * attenuation * spot * mix(shadow_color, vec3(1), info.shadow_occlusion);
    }
    return info;
};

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