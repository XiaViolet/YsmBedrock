#pragma once

#include <algorithm>
#include <cmath>

namespace ysm::ui {

inline constexpr float designWidth = 920.f;
inline constexpr float designHeight = 540.f;

inline constexpr float panelWidth = 420.f;

inline constexpr float contentX = 171.f;
inline constexpr float contentTop = 96.f;
inline constexpr float contentWidth = 725.f;

inline constexpr float listWidth = 453.f;

inline constexpr float wheelCenterX = 425.f;
inline constexpr float wheelCenterY = 268.f;
inline constexpr float wheelRadius = 160.f;
inline constexpr float wheelPanelX = 602.f;
inline constexpr float wheelPanelWidth = 313.f;

inline constexpr int uiScaleDefault = 100;
inline constexpr int uiScaleMin = 50;
inline constexpr int uiScaleMax = 150;

inline int& uiScalePercent() {
    static int percent = uiScaleDefault;
    return percent;
}
inline int uiScale() { return std::clamp(uiScalePercent(), uiScaleMin, uiScaleMax); }
inline void setUiScale(int percent) { uiScalePercent() = std::clamp(percent, uiScaleMin, uiScaleMax); }

struct Metrics {
    float scale = 0;
    float ox = 0, oy = 0;
    float mouseX = -1, mouseY = -1;
    bool valid = false;
};

inline float designScale(float width, float height) {
    if (!std::isfinite(width) || !std::isfinite(height) || width <= 0.f || height <= 0.f) return 0.f;
    float const canvasFit = std::min({1.f, width / designWidth, height / designHeight});
    float const requested = canvasFit * static_cast<float>(uiScale()) / 100.f;

    float const panelFit = width / panelWidth;
    return std::min(requested, panelFit);
}

inline Metrics measure(float width, float height, float hotbarTop, float mouseX, float mouseY) {
    (void)hotbarTop;
    Metrics metrics;
    metrics.scale = designScale(width, height);
    if (metrics.scale <= 0.f) return metrics;

    metrics.ox = (width - designWidth * metrics.scale) / 2.f;
    metrics.oy = (height - designHeight * metrics.scale) / 2.f;
    metrics.mouseX = (mouseX - metrics.ox) / metrics.scale;
    metrics.mouseY = (mouseY - metrics.oy) / metrics.scale;
    metrics.valid = true;
    return metrics;
}
}
