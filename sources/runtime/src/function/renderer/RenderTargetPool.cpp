#include "RenderTargetPool.h"
#include "core/log/Log.h"
#include "runtime/GAssert.h"
#include "runtime/GoonyaException.h"

#include <format>
#include <iterator>
#include <rfl/enums.hpp>
#include <utility>

namespace Goonya {

namespace {

// 每种纹理格式每像素占用的字节数（对齐后的存储大小）
uint64_t format_byte_size(TextureStorageFormat format) noexcept {
    switch (format) {
    case TextureStorageFormat::UNKNOWN:
        return 0;
    case TextureStorageFormat::RGBA_f32:
    case TextureStorageFormat::RGBA_i32:
    case TextureStorageFormat::RGBA_u32:
        return 16;
    case TextureStorageFormat::RGBA_f16:
    case TextureStorageFormat::RGBA_i16:
    case TextureStorageFormat::RGBA_u16:
        return 8;
    case TextureStorageFormat::RGBA_f8:
    case TextureStorageFormat::RGBA_i8:
    case TextureStorageFormat::RGBA_u8:
        return 4;
    case TextureStorageFormat::RGB_f32:
    case TextureStorageFormat::RGB_i32:
    case TextureStorageFormat::RGB_u32:
        return 12;
    case TextureStorageFormat::RGB_f16:
    case TextureStorageFormat::RGB_i16:
    case TextureStorageFormat::RGB_u16:
        return 6;
    case TextureStorageFormat::RGB_f8:
    case TextureStorageFormat::RGB_i8:
    case TextureStorageFormat::RGB_u8:
        return 3;
    case TextureStorageFormat::RG_f32:
    case TextureStorageFormat::RG_i32:
    case TextureStorageFormat::RG_u32:
        return 8;
    case TextureStorageFormat::RG_f16:
    case TextureStorageFormat::RG_i16:
    case TextureStorageFormat::RG_u16:
        return 4;
    case TextureStorageFormat::RG_f8:
    case TextureStorageFormat::RG_i8:
    case TextureStorageFormat::RG_u8:
        return 2;
    case TextureStorageFormat::R_f32:
    case TextureStorageFormat::R_i32:
    case TextureStorageFormat::R_u32:
        return 4;
    case TextureStorageFormat::R_f16:
    case TextureStorageFormat::R_i16:
    case TextureStorageFormat::R_u16:
        return 2;
    case TextureStorageFormat::R_f8:
    case TextureStorageFormat::R_i8:
    case TextureStorageFormat::R_u8:
        return 1;
    case TextureStorageFormat::DEPTH_16:
        return 2;
    case TextureStorageFormat::DEPTH_24:
    case TextureStorageFormat::DEPTH_32:
    case TextureStorageFormat::DEPTH_f32:
        return 4;
    case TextureStorageFormat::STENCIL_1:
    case TextureStorageFormat::STENCIL_4:
    case TextureStorageFormat::STENCIL_8:
        return 1;
    case TextureStorageFormat::STENCIL_16:
        return 2;
    case TextureStorageFormat::DEPTH_24_STENCIL_8:
        return 4;
    case TextureStorageFormat::DEPTH_f32_STENCIL_8:
        return 8;
    }
    std::unreachable();
}

// 深度/模板是否是组合格式，决定attach到哪个附着点
bool is_combined_depth_stencil(TextureStorageFormat format) noexcept {
    return format == TextureStorageFormat::DEPTH_24_STENCIL_8 ||
           format == TextureStorageFormat::DEPTH_f32_STENCIL_8;
}

} // namespace

uint64_t RenderTargetDesc::byte_size() const noexcept {
    const uint64_t pixels = uint64_t(std::get<0>(size)) * uint64_t(std::get<1>(size));
    uint64_t bytes = pixels * format_byte_size(color_format);
    // renderbuffer和纹理的存储大小是一样的
    bytes += pixels * format_byte_size(depth_format);
    return bytes;
}

std::string RenderTargetDesc::to_string() const {
    auto [width, height] = size;
    std::string result = std::format("{}x{}", width, height);
    if (color_format != TextureStorageFormat::UNKNOWN) {
        std::format_to(std::back_inserter(result), " {}", rfl::enum_to_string(color_format));
    }
    if (depth_format != TextureStorageFormat::UNKNOWN) {
        std::format_to(std::back_inserter(result), " {}{}", rfl::enum_to_string(depth_format),
                       depth_is_texture ? "(tex)" : "(rb)");
    }
    return result;
}

Ref<GLFrameBuffer> create_render_target(const RenderTargetDesc &desc) {
    auto [width, height] = desc.size;
    GN_ASSERT_MSG(width != 0 && height != 0, "渲染目标的尺寸不能为0");
    if (desc.color_format == TextureStorageFormat::UNKNOWN && desc.depth_format == TextureStorageFormat::UNKNOWN) {
        throw RuntimeError("渲染目标至少需要一个颜色或深度附件");
    }

    Ref<GLFrameBuffer> target = create_ref<GLFrameBuffer>(desc.size);

    if (desc.color_format != TextureStorageFormat::UNKNOWN) {
        Ref<GLTexture> color_texture =
            create_ref<GLTexture>(TextureType::TEXTURE_2D, desc.color_format, Vector3i(width, height, 1), 1);
        // 池里的颜色目标统一用CLAMP+BILINEAR：半分辨率的辉光链会采样到边界之外，
        // 而1:1采样的后处理用双线性也不会失真，所以不需要再为它单独开一个字段
        color_texture->set_warp_mode(TextureWarpMode::CLAMP);
        color_texture->set_filter_mode(TextureFilterMode::BILINEAR);
        target->attach_color_texture(0, color_texture);
    }

    if (desc.depth_format != TextureStorageFormat::UNKNOWN) {
        const bool combined = is_combined_depth_stencil(desc.depth_format);
        if (desc.depth_is_texture) {
            Ref<GLTexture> depth_texture =
                create_ref<GLTexture>(TextureType::TEXTURE_2D, desc.depth_format, Vector3i(width, height, 1), 1);
            if (combined) {
                target->set_depth_stencil_texture(depth_texture);
            } else {
                target->set_depth_texture(depth_texture);
            }
        } else if (combined) {
            target->set_depth_stencil_renderbuffer(desc.depth_format);
        } else {
            target->set_depth_renderbuffer(desc.depth_format);
        }
    }

    GN_ASSERT(target->check_status());
    // 给GL对象起个名字，抓帧时能直接在调试器里认出来这是哪块池化目标
    target->set_debug_label(desc.to_string());
    return target;
}

void RenderTargetPool::begin_frame() {
    ++frame;
    // 释放长时间没被取用的资源
    std::erase_if(entries, [this](const RenderTargetPoolEntry &entry) {
        return frame - entry.last_used_frame > RENDER_TARGET_CACHE_FRAMES;
    });
}

Ref<GLFrameBuffer> RenderTargetPool::acquire_transient(const RenderTargetDesc &desc) {
    for (auto &entry : entries) {
        // 同一帧内不重复发放
        if (entry.desc != desc || entry.last_used_frame == frame) {
            continue;
        }
#ifndef NDEBUG
        // 调试时用引用计数进行检查
        if (entry.target->get_ref_count() > 1) {
            LOG_WARN("池化的渲染目标\"{}\"在帧外仍被持有，违反约定", desc.to_string());
        }
#endif
        entry.last_used_frame = frame;
        return entry.target;
    }

    entries.push_back(RenderTargetPoolEntry{
        .desc = desc,
        .target = create_render_target(desc),
        .last_used_frame = frame,
    });
    return entries.back().target;
}

uint64_t RenderTargetPool::get_total_bytes() const noexcept {
    uint64_t total = 0;
    for (const auto &entry : entries) {
        total += entry.desc.byte_size();
    }
    return total;
}

} // namespace Goonya
