#pragma once

#include "resource/Loader.h"

namespace Goonya {

class MateriaLoader : public ResourceLoader {
public:
    MateriaLoader() : ResourceLoader({".gmat"}) {}

protected:
    Ref<Resource> load(const std::filesystem::path &path) override;
};

} // namespace Goonya
