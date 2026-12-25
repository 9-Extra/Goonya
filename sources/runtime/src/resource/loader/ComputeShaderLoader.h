#pragma once

#include "resource/Loader.h"

namespace Goonya {

class ComputeShaderLoader final : public ResourceLoader {
public:
    ComputeShaderLoader() : ResourceLoader({".cshader"}) {}

    Ref<Resource> load(const std::filesystem::path &path) override;
};

} // namespace Goonya
