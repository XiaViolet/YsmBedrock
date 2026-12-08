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

// Bedrock 1.26.60.05: a boat reporting yaw 0 moves east (+X), which is player/Java yaw -90.
inline constexpr float boatYawOffset = -90.f;
inline float vehicleHeading(float yaw, bool boat) {
    return boat ? yaw + boatYawOffset : yaw;
}

inline float boatHeading(float previous, float current, float alpha) {
    auto t = std::isfinite(alpha) ? std::clamp(alpha, 0.f, 1.f) : 0.f;
    return vehicleHeading(previous + std::remainder(current - previous, 360.f) * t, true);
}
inline float boatCarrierYaw(float heading, float renderBodyYaw) {
    return std::remainder(heading - renderBodyYaw, 360.f);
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
