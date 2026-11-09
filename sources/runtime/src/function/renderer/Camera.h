#pragma once

#include "core/cgmath/matrix.h"
#include "core/cgmath/transform.h"
#include "core/cgmath/vector.h"
#include "function/renderer/Renderer.h"
#include "platform/graphics/Graphics.h"
#include "platform/graphics/opengl/GLRenderTarget.h"
#include "runtime/GAssert.h"

namespace Goonya {

enum class CameraType {
    Perspective,
    Orthographic,
};

class RCamera final {
public:
    Transform transform;

    CameraType type = CameraType::Perspective;
    float fov = 90.0f;
    float scale = 100.0f;
    float near_plane = 0.1f;
    float far_plane = 1000.0f;
    Vector4f rect = Vector4f(0.0f, 0.0f, 1.0f, 1.0f); // 屏幕上的矩形区域，默认全屏，最后两个参数是宽和高

private:
    bool _is_actived = false;      // 由引擎每帧自动调用并绘制，否则只被手动调用绘制
    RScene *owner_scene; // 对持有此Camera的Scene的反向引用，必然非NULL

public:
    explicit RCamera(RScene *scene) : owner_scene(scene) { GN_ASSERT(scene); }

    ~RCamera() { deactive(); }
    bool is_actived() const noexcept { return _is_actived; }
    void active() noexcept {
        if (!_is_actived) {
            _is_actived = true;
            renderer.active_cameras.push_back(this);
        }
    }
    void deactive() noexcept {
        if (_is_actived) {
            _is_actived = false;
            std::erase(renderer.active_cameras, this);
        }
    }

    RScene* get_scene() const noexcept {
        return owner_scene;
    }

    Matrix4f get_projection_matrix(float aspect_ratio) const noexcept {
        if (type == CameraType::Perspective) {
            return GL.compute_perspective_matrix(aspect_ratio, fov, near_plane, far_plane);
        } else {
            return GL.compute_orthographic_matrix(aspect_ratio, scale, near_plane, far_plane);
        }
    }

    Matrix4f get_view_matrix() const noexcept {
        return Matrix4f::identity().translate(-transform.position).rotate(transform.rotation.conjugate());
    }
    Matrix4f get_view_matrix_inversed() const noexcept {
        return Matrix4f::identity().rotate(transform.rotation).translate(transform.position);
    }

    Matrix4f get_skybox_view_matrix() const noexcept {
        return Matrix4f::identity().rotate(transform.rotation.conjugate());
    }
};

} // namespace Goonya