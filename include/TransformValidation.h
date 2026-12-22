#pragma once

#include "Scene.h"
#include <cmath>

namespace TransformValidation {
constexpr float minScaleMagnitude = 0.0001f;
constexpr float maxCoordinateMagnitude = 100000.0f;
inline bool finiteCoordinate(float value) noexcept {
    return std::isfinite(value) && std::abs(value) <= maxCoordinateMagnitude;
}
inline bool finiteVector(Vec3 value) noexcept {
    return finiteCoordinate(value.x) && finiteCoordinate(value.y) && finiteCoordinate(value.z);
}
inline bool validScale(Vec3 value) noexcept {
    return finiteVector(value) &&
        std::abs(value.x) >= minScaleMagnitude &&
        std::abs(value.y) >= minScaleMagnitude &&
        std::abs(value.z) >= minScaleMagnitude;
}
}
