#name sh_integral
#category compute

#texture skybox_texture="buildin:missing_texture_cube"

#section compute

#include "shaders/common.glsl"

#define SAMPLE_COUNT 1024
#define WG_SIZE 128 // 确保 SAMPLE_COUNT 整除 WG_SIZE

// workgroup必须为(1，1，1)
layout(local_size_x = WG_SIZE) in; // 每个线程循环8次，整个工作组计算1024个样本
shared vec3 shared_sum[WG_SIZE]; // 缓存每个线程的结果 

layout(binding = 8) uniform samplerCube skybox_texture;
layout(binding = 8, std430) restrict writeonly buffer out_result_buffer{
    vec4 out_sh_coeff[9]; // 应该是vec3，但规避对齐问题
};

/*

球谐函数前3阶：(x * x + y * y + z * z = 1)
0阶
Y_0_0 = sqrt(1 / (4 * PI))
1阶
Y_1_-1 = sqrt(3 / (4 * PI)) * y
Y_1_0 = sqrt(3 / (4 * PI)) * z
Y_1_1 = sqrt(3 / (4 * PI)) * x
2阶
Y_2_-2 = sqrt(15 / (4 * PI)) * x * y
Y_2_-1 = sqrt(15 / (4 * PI)) * y * z
Y_2_0 = sqrt(5 / (4 * PI)) * (z * z -  1 / 2 * x * x - 1 / 2 * y * y) 
Y_2_1 = sqrt(15 / (4 * PI)) * x * z 
Y_2_2 = sqrt(15 / (4 * PI)) * (1 / 2 * x * x - 1 / 2 * y * y)

*/

// 取(u_1, u_2)
vec2 hammersley2d(uint i, uint N) {
    // 将i的二进制位反转，映射到[0,1)
    float phi = float(bitfieldReverse(i)) * 2.3283064365386963e-10f; // 1/(2^32)
    return fract(vec2(float(i)/float(N), phi));
}

// 球面上均匀采样
vec3 sample_sphere(uint index) {
    vec2 u = hammersley2d(index, SAMPLE_COUNT);
    float theta = u.x * PI * 2; // [0, 2 * PI]
    float z = 2 * u.y - 1; // [-1, 1] (z == sin(rho))
    float r = sqrt(max(0, 1 - z * z)); // max防止 NaN

    float x = cos(theta) * r;
    float y = sin(theta) * r;

    return vec3(x, y, z);
}

void compute_lut(uint index, out vec3 sh_coeff[9]) {
    vec3 h = sample_sphere(index);
    float x = h.x, y = h.y, z = h.z;
    
    vec3 light = textureLod(skybox_texture, h, 0).rgb;

    sh_coeff[0] = light * sqrt(1 / (4 * PI));
    sh_coeff[1] = light * sqrt(3 / (4 * PI)) * y;
    sh_coeff[2] = light * sqrt(3 / (4 * PI)) * z;
    sh_coeff[3] = light * sqrt(3 / (4 * PI)) * x;
    sh_coeff[4] = light * sqrt(15 / (4 * PI)) * x * y;
    sh_coeff[5] = light * sqrt(15 / (4 * PI)) * y * z;
    sh_coeff[6] = light * sqrt(5 / (4 * PI)) * (3 * z * z - 1) / 2;
    sh_coeff[7] = light * sqrt(15 / (4 * PI)) * x * z;
    sh_coeff[8] = light * sqrt(15 / (4 * PI)) * (x * x - y * y) / 2;
}

void main() {
    vec3 acc[9];
    for (uint j = 0;j < 9;j++){
        acc[j] = vec3(0);
    }

    const uint loop_time = SAMPLE_COUNT / WG_SIZE;

    for(uint i = 0; i < loop_time;i++){
        uint index = i * gl_WorkGroupSize.x + gl_LocalInvocationID.x; // 0 - SAMPLE_COUNT
        vec3 coeff[9];
        compute_lut(index, coeff);

        for (uint j = 0;j < 9;j++){
            acc[j] += coeff[j];
        }
    }

    // 一个系数一个系数算，防止需要9倍共享内存
    for(uint j = 0;j < 9;j++) {    
        // 将每个线程计算的结果存入共享内存
        shared_sum[gl_LocalInvocationID.x] = acc[j];
        barrier();

        // 开始规约
        for(uint stride = gl_WorkGroupSize.x >> 1; stride > 0; stride = stride >> 1) {
            if (gl_LocalInvocationID.x < stride) {
                shared_sum[gl_LocalInvocationID.x] += shared_sum[gl_LocalInvocationID.x + stride];
            }
            barrier();
        }

        // 所有结果求和落入shared_sum[0]，由线程0完成最后的结果写入
        if (gl_LocalInvocationID.x == 0) {
            // 最后乘以 4 * PI是因为，球面采样的pdf是 1 / (4 * PI)，按蒙特卡洛积分的规则需要除以它
            // 或者理解为，球的表面积是4 * PI而不是 1，之前算得的是函数在球面上的平均值，
            vec3 sh = shared_sum[0] / SAMPLE_COUNT * 4 * PI;
            out_sh_coeff[j] = vec4(sh, 0);    
        }
    }
}
