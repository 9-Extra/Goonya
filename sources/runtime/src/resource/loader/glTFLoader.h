#pragma once

#include "resource/Loader.h"
#include "resource/Resource.h"

#include <filesystem>

namespace Goonya {

class GlTFLoader : public ResourceLoader {
public:
    GlTFLoader() : ResourceLoader({".gltf"}) {}

protected:
    Ref<Resource> load(const std::filesystem::path &path) override;
};

} // namespace Goonya
