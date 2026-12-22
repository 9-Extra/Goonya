#pragma once

#include "matrix.h"     // IWYU pragma: export
#include "quaternion.h" // IWYU pragma: export
#include "vector.h"     // IWYU pragma: export
#include <numbers>

constexpr float to_radian(float angle) { return angle / 180.0f * std::numbers::pi_v<float>; }