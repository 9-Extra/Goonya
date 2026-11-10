#include "GLRenderTarget.h"
#include "core/RefCount.h"
#include "core/log/Log.h"
#include "platform/graphics/opengl/GLTexture.h"
#include "runtime/GAssert.h"

#include <spdlog/details/circular_q.h>
#include <variant>

namespace Goonya {

// ------------------------------RenderTarget------------------------------------
void RenderTarget::blit(Ref<RenderTarget> target, int32_t src_x, int32_t src_y, int32_t src_x1, int32_t src_y1,
                        int32_t dst_x, int32_t dst_y, int32_t dst_x1, int32_t dst_y1, bool color, bool depth,
                        bool stencil, bool linear_filter) {
    GN_ASSERT(target);
    GLbitfield mask = 0;
    if (color) {
        mask |= GL_COLOR_BUFFER_BIT;
    }
    if (depth) {
        mask |= GL_DEPTH_BUFFER_BIT;
    }
    if (stencil) {
        mask |= GL_STENCIL_BUFFER_BIT;
    }
    glBlitNamedFramebuffer(get_id(), target->get_id(), src_x, src_y, src_x1, src_y1, dst_x, dst_y, dst_x1, dst_y1, mask,
                           linear_filter ? GL_LINEAR : GL_NEAREST);
}

// --------------------------GLRenderTargetScreen------------------------------------
void GLRenderTargetScreen::bind_draw() const { glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0); };
void GLRenderTargetScreen::bind_read() const { glBindFramebuffer(GL_READ_FRAMEBUFFER, 0); };

// --------------------------GLFrameBuffer------------------------------------

GLFrameBuffer::GLFrameBuffer(std::tuple<uint32_t, uint32_t> size) : size(size) { glCreateFramebuffers(1, &id); }

void GLFrameBuffer::bind_read() const {
    glBindFramebuffer(GL_READ_FRAMEBUFFER, id);
    update_drawbuffers();
}
// 忽略glDrawBuffers的再次重定向，在绑定时直接将所有关联的颜色缓冲按照attachment用作渲染目标
void GLFrameBuffer::bind_draw() const {
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, id);
    update_drawbuffers();
}

// 在不指定layer的情况下，如果Texture有多层（比如CubeMap有6层），就会形成多层帧缓冲，可用于多层渲染
void GLFrameBuffer::attach_color_texture(uint32_t location, Ref<GLTexture> texture, int32_t level) {
    GN_ASSERT(texture);
    glNamedFramebufferTexture(id, GL_COLOR_ATTACHMENT0 + location, ((GLTexture *)texture.get())->get_id(), level);
    attached_color_texture[location] = texture;
}
void GLFrameBuffer::attach_color_texture_layer(uint32_t location, Ref<GLTexture> texture, int32_t layer,
                                               int32_t level) {
    GN_ASSERT(texture);
    glNamedFramebufferTextureLayer(id, GL_COLOR_ATTACHMENT0 + location, ((GLTexture *)texture.get())->get_id(), level,
                                   layer);
    attached_color_texture[location] = texture;
}

void GLFrameBuffer::detach_color_texture(uint32_t location) noexcept {
    glNamedFramebufferTexture(id, GL_COLOR_ATTACHMENT0 + location, 0, 0);
    attached_color_texture[location] = std::monostate();
};

void GLFrameBuffer::set_color_renderbuffer(uint32_t location, TextureStorageFormat format) {
    Ref<GLRenderBuffer> renderbuffer = create_ref<GLRenderBuffer>(size, format);
    glNamedFramebufferRenderbuffer(id, GL_COLOR_ATTACHMENT0 + location, GL_RENDERBUFFER, renderbuffer->get_id());
    attached_color_texture[location] = renderbuffer;
}
// 反正renderbuffer不能读，所有直接在内部创建，内部使用。如果要读则使用Texture
void GLFrameBuffer::set_depth_texture(Ref<GLTexture> texture, int32_t level) {
    glNamedFramebufferTexture(id, GL_DEPTH_ATTACHMENT, ((GLTexture *)texture.get())->get_id(), level);
    depth_buffer = texture;
}
void GLFrameBuffer::set_depth_texture_layer(Ref<GLTexture> texture, int32_t layer, int32_t level) {
    glNamedFramebufferTextureLayer(id, GL_DEPTH_ATTACHMENT, ((GLTexture *)texture.get())->get_id(), level, layer);
    depth_buffer = texture;
}
void GLFrameBuffer::set_depth_renderbuffer(TextureStorageFormat format) {
    GN_ASSERT(size != std::make_tuple(0, 0));
    Ref<GLRenderBuffer> renderbuffer = create_ref<GLRenderBuffer>(size, format);
    glNamedFramebufferRenderbuffer(id, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, renderbuffer->get_id());
    depth_buffer = renderbuffer;
}

void GLFrameBuffer::set_stencil_texture(Ref<GLTexture> texture, int32_t level) {
    GN_ASSERT(texture);
    glNamedFramebufferTexture(id, GL_STENCIL_ATTACHMENT, ((GLTexture *)texture.get())->get_id(), level);
    stencil_buffer = texture;
}
void GLFrameBuffer::set_stencil_texture_layer(Ref<GLTexture> texture, int32_t layer, int32_t level) {
    GN_ASSERT(texture);
    glNamedFramebufferTextureLayer(id, GL_STENCIL_ATTACHMENT, ((GLTexture *)texture.get())->get_id(), level, layer);
    stencil_buffer = texture;
}
void GLFrameBuffer::set_stencil_renderbuffer(TextureStorageFormat format) {
    GN_ASSERT(size != std::make_tuple(0, 0));
    Ref<GLRenderBuffer> renderbuffer = create_ref<GLRenderBuffer>(size, format);
    glNamedFramebufferRenderbuffer(id, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, renderbuffer->get_id());
    stencil_buffer = renderbuffer;
}

void GLFrameBuffer::set_depth_stencil_texture(Ref<GLTexture> texture, int32_t level) {
    GN_ASSERT(texture);
    glNamedFramebufferTexture(id, GL_DEPTH_STENCIL_ATTACHMENT, ((GLTexture *)texture.get())->get_id(), level);
    depth_buffer = texture;
    stencil_buffer = texture;
}
void GLFrameBuffer::set_depth_stencil_texture_layer(Ref<GLTexture> texture, int32_t layer, int32_t level) {
    GN_ASSERT(texture);
    glNamedFramebufferTextureLayer(id, GL_DEPTH_STENCIL_ATTACHMENT, ((GLTexture *)texture.get())->get_id(), level,
                                   layer);
    depth_buffer = texture;
    stencil_buffer = texture;
}
void GLFrameBuffer::set_depth_stencil_renderbuffer(TextureStorageFormat format) {
    GN_ASSERT(size != std::make_tuple(0, 0));
    Ref<GLRenderBuffer> renderbuffer = create_ref<GLRenderBuffer>(size, format);
    glNamedFramebufferRenderbuffer(id, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, renderbuffer->get_id());
    depth_buffer = renderbuffer;
    stencil_buffer = renderbuffer;
}

bool GLFrameBuffer::check_status() const noexcept {
    GLenum state = glCheckNamedFramebufferStatus(id, GL_DRAW_FRAMEBUFFER);
    switch (state) {
    case GL_FRAMEBUFFER_COMPLETE: {
        return true;
    };
    case GL_FRAMEBUFFER_UNDEFINED:
        LOG_ERROR("FBO状态错误：未定义");
        break;
    case GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT:
        LOG_ERROR("FBO状态错误：关联的对象被删除");
        break;
    case GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT:
        LOG_ERROR("FBO状态错误：至少关联一个对象");
        break;
    case GL_FRAMEBUFFER_INCOMPLETE_DRAW_BUFFER:
        LOG_ERROR("FBO状态错误：指定的绘制目标中存在空对象");
        break;
    case GL_FRAMEBUFFER_INCOMPLETE_READ_BUFFER:
        LOG_ERROR("FBO状态错误：指定的读取目标中存在空对象");
        break;
    case GL_FRAMEBUFFER_UNSUPPORTED:
        LOG_ERROR("FBO状态错误：包含不支持的内部格式");
        break;
    case GL_FRAMEBUFFER_INCOMPLETE_MULTISAMPLE:
        LOG_ERROR("FBO状态错误：内部对象的多重采样样本数设定不一致，或者 GL_TEXTURE_FIXED_SAMPLE_LOCATIONS设定不一致");
        break;
    case GL_FRAMEBUFFER_INCOMPLETE_LAYER_TARGETS:
        LOG_ERROR("FBO状态错误：有的对象是多层的但有的不是");
        break;
    default:
        LOG_ERROR("FBO状态错误：未知");
        break;
    }
    return false;
}

void GLFrameBuffer::set_debug_label(const std::string &name) const noexcept {
    glObjectLabel(GL_FRAMEBUFFER, id, -1, name.c_str());
}
} // namespace Goonya
