#pragma once

#include "core/cgmath/cgmath.h"
#include "core/cgmath/matrix.h"
#include "core/cgmath/vector.h"
#include "core/sparse_set.h"
#include "platform/graphics/ShaderContract.h"
#include "function/renderer/scene/RScene.h"
#include "function/world/GObject.h"
#include "function/world/World.h"

namespace Goonya {
// 光源组件
class CpntLight : public Component {
private:
    LightType type;
    float inner_angle; // 内锥全锥角（度）
    float outer_angle; // 外锥全锥角（度）
    Vector3f color;
    float intensity;

    RScene *scene = nullptr;
    Handle<RLight> h_light;

public:
    CpntLight(LightType type, float inner_angle, float outer_angle, Vector3f color, float intensity)
        : type(type), inner_angle(inner_angle), outer_angle(outer_angle), color(color), intensity(intensity) {}

    static CpntLight create_directional_light(Vector3f color, float intensity) {
        return {LightType::DIRECTION, 0, 0, color, intensity};
    }
    static CpntLight create_point_light(Vector3f color, float intensity) {
        return {LightType::POINT, 0, 0, color, intensity};
    }
    static CpntLight create_spot_light(Vector3f color, float intensity, float outer_angle = 60,
                                       float inner_angle = 0) {
        return {LightType::SPOT, inner_angle, outer_angle, color, intensity};
    }

    std::unique_ptr<Component> clone() const override {
        return std::make_unique<CpntLight>(type, inner_angle, outer_angle, color, intensity);
    }

    void on_register() override {
        GN_ASSERT(get_owner() != nullptr);
        scene = get_owner()->get_world()->get_scene();
        h_light = scene->add_light();

        scene->set_light_type(h_light, type);
        if (type == LightType::SPOT) {
            scene->set_light_cone_angles(h_light, inner_angle, outer_angle);
        }
        scene->set_light_linear_color(h_light, color, intensity);

        Matrix4f model_matrix = get_owner()->get_world_model_matrix();
        scene->set_light_position(h_light, model_matrix.resolve_position());
        scene->set_light_direction(h_light, (Vector4f{FORWARD, 0} * model_matrix).get_xyz().normalize());
    }

    void on_unregister() override {
        scene->drop_light(h_light);
        scene = nullptr;
    }

    void on_update(ComponentUpdateFlag flag) override {
        if (contain(flag, ComponentUpdateFlag::TRANSFORM)) {
            Matrix4f model_matrix = get_owner()->get_world_model_matrix();
            scene->set_light_position(h_light, model_matrix.resolve_position());
            scene->set_light_direction(h_light, (Vector4f{FORWARD, 0} * model_matrix).get_xyz().normalize());
        }
    }
};
} // namespace Goonya
