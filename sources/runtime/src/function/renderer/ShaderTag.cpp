#include "ShaderTag.h"
#include "runtime/GoonyaException.h"

namespace Goonya {

ShaderTagRegistry SHADER_TAGS;

ShaderTagId ShaderTagRegistry::register_or_get(std::string_view tag_name) {
    if (auto iter = id_map.find(tag_name); iter != id_map.end()) {
        return iter->second;
    }
    if (tag_name.empty()) {
        throw RuntimeError("不能使用空字符串作为标签");
    }

    ShaderTagId id = (ShaderTagId)tag_names.size();
    tag_names.emplace_back(tag_name);

    id_map.emplace(tag_name, id);

    return id;
}

} // namespace Goonya