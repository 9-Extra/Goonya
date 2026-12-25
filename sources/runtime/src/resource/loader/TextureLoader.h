#pragma once

#include "resource/Loader.h"
namespace Goonya {

class TextureLoader final : public ResourceLoader {
public:
    TextureLoader() : ResourceLoader({".gtex"}) {}
    Ref<Resource> load(const std::filesystem::path &path) override;
};

} // namespace Goonya
