#pragma once
#include <array>
#include <algorithm>
#include <cmath>
#include <optional>

namespace ysm {

inline std::array<double, 3> nativeAnimationPosition(std::array<double, 3> const& authored) {
    return authored;
}

inline double sourcePlayerRenderYOffset(bool crouching, bool worldBody) {

    return worldBody ? 0.01 - (crouching ? 0.125 : 0.0) : 0.0;
}

struct ProjectileBlockContact {
    bool embedded = false;
    std::array<double, 3> position{};
};
inline bool projectileReachedBlock(bool nativeGround, std::optional<ProjectileBlockContact> const& contact,
    std::array<double, 3> const& renderedPosition) {
    if (!nativeGround || !contact) return nativeGround;
    if (!contact->embedded) return false;
    for (std::size_t axis = 0; axis < renderedPosition.size(); ++axis)
        if (!(std::abs(renderedPosition[axis] - contact->position[axis]) <= 1.0 / 4096.0)) return false;
    return true;
}

struct ProjectileRenderRotation { double yaw, pitch; };
inline ProjectileRenderRotation nativeProjectileRotation(double previousYaw, double yaw,
    double previousPitch, double pitch, double partialTick, double renderBodyYaw) {
    auto alpha = std::isfinite(partialTick) ? std::clamp(partialTick, 0.0, 1.0) : 0.0;
    auto interpolatedYaw = previousYaw + (yaw - previousYaw) * alpha;
    auto interpolatedPitch = previousPitch + (pitch - previousPitch) * alpha;

    return {-interpolatedYaw - renderBodyYaw - 90.0, interpolatedPitch};
}
}
