#pragma once

#include <cstdint>

namespace Goonya {

enum class FrontFace : uint8_t {
    CLOCK_WISE = 0, // 顺时针，我真的会记错
    CW = 0, // 顺时针
    COUNTER_CLOCK_WISE = 1, // 逆时针
    CCW = 1, // 逆时针
    MAX_
};

enum class CullFaceMode : uint8_t {
    BACK = 0,
    FRONT,
    FRONT_AND_BACK,
    DISABLE,

    MAX_
};

enum class DepthTestMode : uint8_t {
    LESS = 0,
    LESS_EQUAL,
    GREATER,
    GREATER_EQUAL,
    EQUAL,
    NOT_EQUAL,
    NEVER,
    ALWAYS,
    DISABLE,

    MAX_
};

enum class BlendOp : uint8_t {
    ADD,
    SUB,
    REV_SUB,
    MIN,
    MAX,

    MAX_
};

enum class BlendFactor : uint8_t {
    ZERO,
    ONE,

    SRC_COLOR,
    DST_COLOR,
    ONE_MINUS_SRC_COLOR,
    ONE_MINUS_DST_COLOR,

    SRC_ALPHA,
    DST_ALPHA,
    ONE_MINUS_SRC_ALPHA,
    ONE_MINUS_DST_ALPHA,

    MAX_
};

struct PipelineSetting {
    DepthTestMode depth_test : 4 = DepthTestMode::LESS;
    CullFaceMode cull_mode : 3 = CullFaceMode::BACK;
    FrontFace front_face: 1 = FrontFace::CCW; // 要求网格为顺时针，但是渲染时常常翻转，因此默认逆时针

    bool write_red : 1 = true;
    bool write_green : 1 = true;
    bool write_blue : 1 = true;
    bool write_alpha : 1 = true;
    bool write_depth : 1 = true;
    bool write_stencil : 1 = true;

    bool is_blend_enable : 1 = false;
    BlendOp blendop_color : 4 = BlendOp::ADD;
    BlendOp blendop_alpha : 4 = BlendOp::ADD;
    BlendFactor src_color_factor : 4 = BlendFactor::SRC_ALPHA;
    BlendFactor dst_color_factor : 4 = BlendFactor::ONE_MINUS_SRC_ALPHA;
    BlendFactor src_alpha_factor : 4 = BlendFactor::ONE;
    BlendFactor dst_alpha_factor : 4 = BlendFactor::ZERO;

    bool operator==(const PipelineSetting &) const = default;
};

/*
传统的Alpha混合，输出颜色与缓冲区颜色以alpha线性插值，alpha值直接输出
is_blend_enable = true;
blendop_color = BlendOp::ADD;
blendop_alpha = BlendOp::ADD;
src_color_factor = BlendFactor::SRC_ALPHA;
dst_color_factor = BlendFactor::ONE_MINUS_SRC_ALPHA;
src_alpha_factor = BlendFactor::ONE;
dst_alpha_factor = BlendFactor::ZERO;

如果alpha值也需要进行混合，则新alpha = src_alpha + (1 - src_alpha) * old_alpha
dst_alpha_factor = BlendFactor::ONE_MINUS_SRC_ALPHA;
可以模拟多层有色玻璃的效果，还需要从远到近渲染
*/

} // namespace Goonya
