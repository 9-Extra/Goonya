#pragma once

#include "core/hash_helper.h"
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Goonya {

using ShaderTagId = uint32_t;
const ShaderTagId INVALIED_SHADER_TAG = std::numeric_limits<ShaderTagId>::max();

class ShaderTagRegistry final {
private:
    std::vector<std::string> tag_names;
    std::unordered_map<std::string, ShaderTagId, StringHash, StringEqual> id_map;

public:
    ShaderTagId get_id(std::string_view tag_name) const {
        if (auto iter = id_map.find(tag_name); iter != id_map.end()) {
            return iter->second;
        }
        return INVALIED_SHADER_TAG;
    }

    std::string_view get_name(ShaderTagId tag_id) const noexcept {
        if (tag_id < tag_names.size()) {
            return tag_names[tag_id];
        }
        return "";
    }

    bool is_valid(ShaderTagId tag_id) const noexcept { return tag_id < tag_names.size(); }

    ShaderTagId register_or_get(std::string_view tag_name);
};

extern ShaderTagRegistry SHADER_TAGS;

} // namespace Goonya