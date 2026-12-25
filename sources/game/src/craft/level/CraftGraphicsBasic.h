#pragma once

#include "core/cgmath/vector.h"

#include <cstdint>
#include <string_view>

namespace Craft {

struct alignas(16) TerrainPerSurface { // NOLINT
    alignas(16) uint32_t basecolor_id;
    alignas(16) Goonya::Vector3f tint_color;
    alignas(16) Goonya::Vector3f normal;
};

struct PointLight {
    alignas(16) Goonya::Vector3f position;
    alignas(16) Goonya::Vector3f intensity;
};

constexpr std::string_view TERRAIN_SHADER_NAME = "shaders/craft/terrain/terrain.gshader";

} // namespace Craft
