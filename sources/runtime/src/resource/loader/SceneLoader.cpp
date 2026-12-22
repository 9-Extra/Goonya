#include "SceneLoader.h"

#include "function/renderer/tools/EnvironmentPrefilter.h"

#include "core/RefCount.h"
#include "core/cgmath/cgmath.h"
#include "core/cgmath/vector.h"
#include "core/format_exception.h"
#include "core/log/Log.h"
#include "core/path_formatter.h"
#include "function/components/CpntAnimation.h"
#include "function/components/CpntCamera.h"
#include "function/components/CpntLight.h"
#include "function/components/CpntMeshRender.h"
#include "function/components/CpntSkybox.h"
#include "function/renderer/material/Material.h"
#include "platform/graphics/opengl/GLTexture.h"
#include "resource/ResMng.h"
#include "runtime/GoonyaException.h"


#include "json/value.h"
#include <fstream>
#include <json/json.h>
#include <memory>
#include <string_view>
#include <vector>

namespace Goonya {
// 从json加载一个Vector3f
Vector3f load_vec3(const Json::Value &json, Vector3f default_value = {0, 0, 0}) {
    if (json.isArray()) {
        return {json.get(0u, default_value[0]).asFloat(), json.get(1u, default_value[1]).asFloat(),
                json.get(2u, default_value[2]).asFloat()};
    } else {
        return default_value;
    }
}
// 从json加载transform，对不完整或不存在的取默认值
Transform load_transform(const Json::Value &json) {
    Transform trans;
    if (json.isMember("transform")) {
        const Json::Value &t = json["transform"];
        if (t.isMember("position")) {
            trans.position = load_vec3(t["position"]);
        }
        if (t.isMember("rotation")) {
            trans.rotation = Quaternion::from_eular(load_vec3(t["rotation"]));
        }
        if (t.isMember("scale")) {
            trans.scale = load_vec3(t["scale"]);
        }
    }

    return trans;
}

BoundingBox load_bbox(const Json::Value &json) { return BoundingBox{load_vec3(json["min"]), load_vec3(json["max"])}; }

AnimationPlayMode load_animation_play_mode(const Json::Value &json) {
    const std::string &s = json.asString();
    if (s == "disable") return AnimationPlayMode::DISABLE;
    if (s == "once") return AnimationPlayMode::ONCE;
    if (s == "loop") return AnimationPlayMode::LOOP;
    if (s == "pingpong") return AnimationPlayMode::PINGPONG;
    throw RuntimeError(std::format("未知动画播放模式：{}", s));
}

// 从json加载组件
void load_component(GObject *obj, std::string_view cpnt_name, const Json::Value &cpnt_desc) {
    if (cpnt_name == "mesh_render") {
        std::unique_ptr<CpntMeshRender> cpnt_ptr = std::make_unique<CpntMeshRender>();
        if (cpnt_desc.isMember("mesh")) {
            cpnt_ptr->set_mesh(resources.load_resource<Mesh>(cpnt_desc["mesh"].asString()));
        }
        if (cpnt_desc.isMember("material")) {
            std::vector<Ref<Material>> materials;
            for (const Json::Value &material_name : cpnt_desc["material"]) {
                std::string mat_name = material_name.asString();
                materials.emplace_back(mat_name.empty() ? nullptr : resources.load_resource<Material>(mat_name));
            }
            cpnt_ptr->set_materials(std::span(materials));
        }
        obj->add_component(std::move(cpnt_ptr));
    } else if (cpnt_name == "light") {
        std::string type = cpnt_desc["type"].asString();
        if (type.empty()) {
            throw RuntimeError("光照组件需要声明光照类型");
        }
        Vector3f color = load_vec3(cpnt_desc["color"]);
        float intensity = cpnt_desc.get("factor", 1.0f).asFloat();
        if (type == "DIRECTION") {
            obj->add_component(std::make_unique<CpntLight>(CpntLight::create_directional_light(color, intensity)));
        } else if (type == "POINT") {
            obj->add_component(std::make_unique<CpntLight>(CpntLight::create_point_light(color, intensity)));
        } else if (type == "SPOT") {
            // 全锥角（度）
            float outer_angle = cpnt_desc.get("outer_angle", 60.0f).asFloat();
            float inner_angle = cpnt_desc.get("inner_angle", 0.0f).asFloat();
            obj->add_component(
                std::make_unique<CpntLight>(CpntLight::create_spot_light(color, intensity, to_radian(outer_angle), to_radian(inner_angle))));
        } else {
            throw RuntimeError(std::format("未知的光照类型\"{}\"", type));
        }
    } else if (cpnt_name == "camera") {
        bool is_main = cpnt_desc.isMember("is_main") && cpnt_desc["is_main"].asBool();
        float near_z = cpnt_desc["near_z"].asFloat();
        float far_z = cpnt_desc["far_z"].asFloat();
        float fov = cpnt_desc["fov"].asFloat();
        std::unique_ptr<CpntCamera> camera = std::make_unique<CpntCamera>(near_z, far_z, fov);
        if (is_main) {
            camera->active_camera();
        }
        obj->add_component(std::move(camera));
    } else if (cpnt_name == "sky_box") {
        Ref<GLTexture> skybox;
        if (cpnt_desc.isMember("skybox")) {
            skybox = resources.load_resource<GLTexture>(cpnt_desc["skybox"].asString());
        } else {
            throw RuntimeError("天空盒必须指定纹理");
        }

        Ref<GLTexture> env_map;
        if (cpnt_desc.isMember("env_map")) {
            env_map = resources.load_resource<GLTexture>(cpnt_desc["env_map"].asString());
        } else {
            env_map = create_ref<GLTexture>(skybox->get_type(), skybox->get_interal_format(), skybox->get_shape());
            auto [w, h, _] = skybox->get_shape();
            env_map->copy_image_from(skybox, 0, 0, Vector3i(w, h, 6));
            glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
            prefilter_environment_map(*env_map);
        }

        bool ignore_range = !(cpnt_desc.isMember("ignore_range") && !cpnt_desc["ignore_range"].asBool());
        BoundingBox bbox;
        if (cpnt_desc.isMember("bbox")) {
            bbox = load_bbox(cpnt_desc["bbox"]);
        } else if (!ignore_range) {
            throw RuntimeError("带范围的天空盒必须指定包围盒");
        }
        obj->add_component(std::make_unique<CpntSkybox>(skybox, env_map, ignore_range, bbox));
    } else if (cpnt_name == "animator") {
        if (!cpnt_desc.isMember("animation")) {
            throw RuntimeError("动画组件必须指定动画资源");
        }
        AnimationPlayMode mode = AnimationPlayMode::LOOP;
        if (cpnt_desc.isMember("mode")) {
            mode = load_animation_play_mode(cpnt_desc["mode"]);
        }
        if (cpnt_desc.isMember("reverse") && cpnt_desc["reverse"].asBool()) {
            mode = mode | AnimationPlayMode::REVERSE_FLAG;
        }
        GameClock::TimePoint start_time{}; // 相对游戏开始的秒数，缺省 0 表示立即播放
        if (cpnt_desc.isMember("start_time")) {
            start_time = GameClock::TimePoint{} + std::chrono::duration_cast<GameClock::Duration>(
                                                      std::chrono::duration<float>(cpnt_desc["start_time"].asFloat()));
        }
        Ref<Animation> animation = resources.load_resource<Animation>(cpnt_desc["animation"].asString());
        CpntAnimator *animator = obj->create_component<CpntAnimator>();
        animator->set_play_mode(mode);
        animator->set_start_time(start_time);
        animator->set_animation(animation);
    } else {
        throw RuntimeError(std::format("未知组件：{}", cpnt_name));
    }
}

// 从json递归加载节点
std::shared_ptr<GObject> load_node_from_json(const Json::Value &json) {
    const std::string &name = json.get("name", "").asString();

    std::shared_ptr<GObject> node = std::make_shared<GObject>(load_transform(json), name);

    for (const auto &cpnt_name : json["components"].getMemberNames()) {
        try {
            load_component(node.get(), cpnt_name, json["components"][cpnt_name]);
        } catch (const std::exception &e) {
            LOG_ERROR("组件\"{}\"加载失败：{}", cpnt_name, format_exception(e));
        }
    }

    for (const Json::Value &child_desc : json["children"]) {
        try {
            node->attach_child(load_node_from_json(child_desc));
        } catch (const std::exception &e) {
            LOG_ERROR("节点\"{}\"加载失败：{}", child_desc.get("name", "未命名").asString(), format_exception(e));
        }
    }

    if (json.isMember("scene")) {
        try {
            Ref<Scene> sub_scene = resources.load_resource<Scene>(json["scene"].asString());
            for (auto &&sub_node : sub_scene->nodes) {
                // 复制所有根物体及其子物体
                node->attach_child(sub_node->clone(true));
            }
        } catch (const std::exception &e) {
            LOG_ERROR("子场景\"{}\"加载失败：{}", json["scene"].asString(), format_exception(e));
        }
    }

    return node;
}

// 从json文件加载场景
Ref<Scene> load_scene_from_json(const std::filesystem::path &path) {
    Ref<Scene> scene = create_ref<Scene>();
    Json::Value json;
    {
        Json::Reader reader;
        std::ifstream file(path);
        if (!file.is_open()) {
            throw RuntimeError(std::format("打开文件\"{}\"失败", path));
        }
        reader.parse(file, json, false);
    }

    scene->name = json.get("name", "未命名").asString();
    // 加载物体：单个节点加载失败（如资产缺失）时打印警告并跳过，不中断整个场景的加载
    for (const Json::Value &node : json["nodes"]) {
        try {
            scene->nodes.emplace_back(load_node_from_json(node));
        } catch (const std::exception &e) {
            LOG_ERROR("节点\"{}\"加载失败：{}", node.get("name", "未命名").asString(), format_exception(e));
        }
    }

    return scene;
}

} // namespace Goonya
