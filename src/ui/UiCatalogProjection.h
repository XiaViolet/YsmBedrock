#pragma once

namespace ysm::ui::catalogProjection {

inline constexpr unsigned cardWidth = 52;
inline constexpr unsigned cardHeight = 90;
inline constexpr unsigned nameSpace = 20;
inline constexpr unsigned clipHeight = cardHeight - nameSpace;
inline constexpr double anchorX = cardWidth / 2.0;
inline constexpr double anchorY = cardHeight / 2.0 + 20.0;
inline constexpr double pixelsPerBlock = 30.0;
inline constexpr double modelUnitsPerBlock = 16.0;

constexpr double yOffset(bool fixedRotation) { return fixedRotation ? 5.5 : 0.0; }
constexpr double pitch(bool fixedRotation) { return fixedRotation ? 0.0 : -10.0; }
constexpr double bodyYaw(bool fixedRotation) { return fixedRotation ? 180.0 : 200.0; }
}
