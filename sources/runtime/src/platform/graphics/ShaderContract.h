#pragma once

#include "core/cgmath/cgmath.h"
#include "core/cgmath/matrix.h"
#include "core/cgmath/vector.h"
#include "platform/graphics/opengl/GLTexture.h"

#include <array>
#include <cstdint>
#include <string_view>

namespace Goonya {

// ---------- Uniform缓冲区绑定点 ----------

constexpr uint32_t PER_FRAME_UNIFORM_BINDING = 0;
constexpr uint32_t PER_OBJECT_UNIFORM_BINDING = 1;
constexpr uint32_t PER_PASS_UNIFORM_BINDING = 2;
constexpr uint32_t PER_MATERIAL_UNIFORM_BINDING = 3;
constexpr uint32_t PER_VIEW_UNIFORM_BINDING = 4;

constexpr uint32_t BUILDIN_UNIFORM_BINDING_MAX = 8;

// ---------- 材质纹理/图像单元 ----------

// 材质纹理/图像必须分配在引擎保留区之后
constexpr uint32_t MATERIAL_TEXTURE_UNIT_BEGIN = 8;
constexpr uint32_t MATERIAL_IMAGE_UNIT_BEGIN = 2; // 图像单元0..1为引擎保留，目前没有固定的引擎图像

// ---------- 引擎纹理 ----------

/**
 * 引擎纹理
 * 纹理单元0..7为引擎保留，由渲染管线绑定，材质绑定不碰这些单元；
 * 材质自身的纹理必须分配在8及以上，随材质切换而重新绑定。
 * 着色器中的引擎纹理必须用layout(binding = N)声明为表中的单元，名字和类型都要与表一致
 */
enum class EngineTexture : uint32_t {
    BRDF_LUT = 0,
    PREFILTERED_ENVMAP = 1,
    SKYBOX_TEXTURE = 2,
    CAMERA_DEPTH = 3,
    SHADOW_DEPTH_2D = 4,
    SHADOW_DEPTH_CUBE = 5,
};

struct EngineTextureDecl final {
    std::string_view name;
    EngineTexture slot;
    TextureType type;
};

inline constexpr std::array ENGINE_TEXTURES = {
    EngineTextureDecl{"brdf_lut", EngineTexture::BRDF_LUT, TextureType::TEXTURE_2D},
    EngineTextureDecl{"prefiltered_envmap", EngineTexture::PREFILTERED_ENVMAP, TextureType::TEXTURE_CUBEMAP},
    EngineTextureDecl{"skybox_specular_texture", EngineTexture::SKYBOX_TEXTURE, TextureType::TEXTURE_CUBEMAP},
    EngineTextureDecl{"camera_depth", EngineTexture::CAMERA_DEPTH, TextureType::TEXTURE_2D},
    EngineTextureDecl{"shadow_depth_2d", EngineTexture::SHADOW_DEPTH_2D, TextureType::TEXTURE_2D_ARRAY},
    EngineTextureDecl{"shadow_depth_cube", EngineTexture::SHADOW_DEPTH_CUBE, TextureType::TEXTURE_CUBEMAP_ARRAY},
};

constexpr uint32_t engine_texture_unit(EngineTexture slot) noexcept { return std::to_underlying(slot); }

constexpr const EngineTextureDecl *find_engine_texture(std::string_view name) noexcept {
    for (const EngineTextureDecl &decl : ENGINE_TEXTURES) {
        if (decl.name == name) {
            return &decl;
        }
    }
    return nullptr;
}

// ---------- CPU侧uniform数据，布局与std140一一对应 ----------

static constexpr unsigned int LIGHT_MAX = 8;

enum class LightType : uint32_t {
    DIRECTION = 0, // 方向光
    POINT = 1, // 点光
    SPOT = 2, // 聚光
};

// NOLINTNEXTLINE(cppcoreguidelines-pro-type-member-init)
struct alignas(16) LightData final {
    Vector3f position; // 位置
    uint32_t type; // LightType
    Vector3f direction; // 方向
    float outer_range; // 聚光外锥角余弦
    Vector3f intensity; // 强度
    float inner_range; //聚光内锥角余弦

    // 阴影相关
    int32_t shadow_texture_index; // 阴影纹理在对应（由type决定）纹理数组的下标，-1表示没有阴影
    alignas(16) Matrix4f view_projection_matrix_shadow; // 阴影相机的视角 * 透视透视投影矩阵
};

struct PerFrameData final { // NOLINT：不需要初始化
    float fog_min_distance;
    float fog_density;
    float time;
    uint32_t light_num;
    Vector2f screen_size;
    alignas(16) Vector4f sky_sh_coeff[9];
    LightData light_list[LIGHT_MAX];
};

struct PerViewData final { // NOLINT：不需要初始化
    Matrix4f view_matrix;
    Matrix4f view_matrix_inv;
    Matrix4f projection_matrix;
    Matrix4f view_projection_matrix;
    alignas(16) Vector3f camera_position;
};

struct PerObjectData final {
    Matrix4f model_matrix;
    Matrix4f normal_matrix; // 内存对齐
};

static_assert(sizeof(PerObjectData) == 128, "PerObjectData 的布局必须与 per_object uniform block 一致");
} // namespace Goonya
