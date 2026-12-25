#pragma once

#include "function/world/GObject.h"
#include "resource/Resource.h"
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace Goonya {

struct Scene : public Resource {
    std::string name;
    std::vector<std::shared_ptr<GObject>> nodes; // 根节点可能不止一个
};

Ref<Scene> load_scene_from_json(const std::filesystem::path &path);

} // namespace Goonya
