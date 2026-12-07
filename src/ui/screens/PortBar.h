#pragma once

#include "ui/UiMetrics.h"

namespace ysm::ui::other_settings {
inline constexpr float width = 432.f;
inline constexpr float height = 156.f;
inline constexpr float viewportInset = 8.f;

inline Metrics measure(float viewW, float viewH, float mouseX, float mouseY, int scalePercent) {
    Metrics result;
    if (!std::isfinite(viewW) || !std::isfinite(viewH) || viewW <= 0.f || viewH <= 0.f) return result;

    float const inset = std::min(viewportInset, std::min(viewW, viewH) / 8.f);
    float const requested = static_cast<float>(std::clamp(scalePercent, uiScaleMin, uiScaleMax)) / 100.f;
    result.scale = std::min({requested, (viewW - 2.f * inset) / width, (viewH - 2.f * inset) / height});
    if (!(result.scale > 0.f)) return result;
    result.ox = (viewW - designWidth * result.scale) / 2.f;
    result.oy = (viewH - designHeight * result.scale) / 2.f;
    result.mouseX = (mouseX - result.ox) / result.scale;
    result.mouseY = (mouseY - result.oy) / result.scale;
    result.valid = true;
    return result;
}
}
