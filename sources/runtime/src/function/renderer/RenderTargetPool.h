#pragma once

#include "core/RefCount.h"
#include "platform/graphics/opengl/GLRenderTarget.h"
#include "platform/graphics/opengl/GLTexture.h"

#include <cstdint>
#include <string>
#include <tuple>
#include <vector>

namespace Goonya {

/**
 * @brief 池化的渲染目标的描述
 *
 * 只有描述完全相同的目标才能互相顶替，所以字段必须涵盖所有影响"这块目标能不能拿来用"的属性。
 * 以后增加能让目标产生差异的属性（多颜色附件、mipmap层数、cube/array等）时必须同步加到这里。
 */
struct RenderTargetDesc final {
    std::tuple<uint32_t, uint32_t> size{0, 0};
    TextureStorageFormat color_format = TextureStorageFormat::UNKNOWN; // UNKNOWN表示没有颜色附件
    TextureStorageFormat depth_format = TextureStorageFormat::UNKNOWN; // UNKNOWN表示没有深度/模板附件
    // 深度是否需要被着色器采样：需要就得用纹理，只做深度测试用renderbuffer更省
    bool depth_is_texture = true;

    bool operator==(const RenderTargetDesc &other) const noexcept = default;

    // 一块目标占用的显存字节数
    uint64_t byte_size() const noexcept;

    std::string to_string() const;
};

struct RenderTargetPoolEntry final {
    RenderTargetDesc desc;
    Ref<GLFrameBuffer> target;
    uint64_t last_used_frame = 0;
};

/**
 * @brief 按描述创建一块渲染目标，和手动创建的一样
 * @note 和资源池没有关系
 */
Ref<GLFrameBuffer> create_render_target(const RenderTargetDesc &desc);

/**
 * @brief 渲染目标资源池，缓存临时渲染目标避免反复创建
 *
 * 同一个资源在一帧内只发放一次，临时资源不能跨帧使用或者存到其它地方
 * 资源连续RENDER_TARGET_CACHE_FRAMES帧没被取用就会被释放
 * 只能在渲染线程用
 */
class RenderTargetPool final {
public:
    // 资源闲置多少帧后释放
    static constexpr uint64_t RENDER_TARGET_CACHE_FRAMES = 3;

    // 开新帧时调用，释放闲置过久的目标
    void begin_frame();

    // 取得一块符合描述的临时目标，池里没有可用的就新建
    Ref<GLFrameBuffer> acquire_transient(const RenderTargetDesc &desc);

    const std::vector<RenderTargetPoolEntry> &get_entries() const noexcept { return entries; }

    /**
     * @brief 估计池内资源占用的显存
     */
    uint64_t get_total_bytes() const noexcept;

private:
    std::vector<RenderTargetPoolEntry> entries;
    uint64_t frame = 0;
};

} // namespace Goonya
