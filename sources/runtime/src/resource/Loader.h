#pragma once

#include "resource/Resource.h"
#include <filesystem>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

namespace Goonya {

class ResourceLoader {
public:
    ResourceLoader(std::initializer_list<std::string_view> supported_extensions) {
        this->supported_extensions.reserve(supported_extensions.size());
        for (auto ext : supported_extensions) {
            this->supported_extensions.emplace_back(ext);
        }
    }
    ResourceLoader(const ResourceLoader &) = delete;
    virtual ~ResourceLoader() = default;

protected:
    friend class RenderResource;
    std::vector<std::string> supported_extensions;

    virtual Ref<Resource> load(const std::filesystem::path &path) = 0;
};

void register_all_loaders();

} // namespace Goonya
