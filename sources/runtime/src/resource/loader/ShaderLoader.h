#pragma once

#include "resource/Loader.h"

namespace Goonya {

class ShaderLoader final : public ResourceLoader {
public:
    ShaderLoader() : ResourceLoader({".gshader"}) {}

    Ref<Resource> load(const std::filesystem::path &path) override;
};

} // namespace Goonya
