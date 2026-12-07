#pragma once

#include "ui/UiScene.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace ysm {
struct WheelPoint {
    float x, y;
};

constexpr int wheelSteps = 12;

constexpr float wheelPi = 3.14159265f;
constexpr int wheelSectorCount = 8;
constexpr float wheelSectorSpan = 2.f * wheelPi / wheelSectorCount;
constexpr float wheelSectorGap = wheelPi / 90.f;

constexpr float wheelStartAngle(int slot) {
    return wheelSectorSpan * static_cast<float>(slot) + wheelSectorGap;
}
constexpr float wheelEndAngle(int slot) { return wheelSectorSpan * static_cast<float>(slot + 1) - wheelSectorGap; }

constexpr float wheelCenterAngle(int slot) { return wheelSectorSpan * (static_cast<float>(slot) + .5f); }

struct WheelSectorSpec {
    float start = 0.f;
    float span = wheelSectorSpan;
    float gapInner = wheelSectorGap;
    float gapOuter = wheelSectorGap;
    float innerRatio = .27f;
    float outerRatio = 1.f;
};

constexpr WheelSectorSpec legacyWheelSpec{-5.f * wheelPi / 8.f, wheelPi / 4.f, .042f, .012f, .27f, 1.f};

constexpr WheelSectorSpec javaWheelSpec(float innerRatio) {
    return WheelSectorSpec{0.f, wheelSectorSpan, wheelSectorGap, wheelSectorGap, innerRatio, 1.f};
}

struct WheelSector {
    std::array<WheelPoint, wheelSteps + 1> inner, outer;
};

inline WheelSector wheelSector(UiRect bounds, int slot, WheelSectorSpec const& spec = legacyWheelSpec) {
    WheelSector shape;
    float const halfSpan = spec.span * .5f;
    float const center = spec.start + spec.span * static_cast<float>(slot) + halfSpan;
    auto point = [&](float angle, float ratio) -> WheelPoint {

        return {bounds.x + (.5f + .5f * ratio * std::cos(angle)) * bounds.w,
                bounds.y + (.5f + .5f * ratio * std::sin(angle)) * bounds.h};
    };
    for (int n = 0; n <= wheelSteps; ++n) {
        float const t = 2.f * static_cast<float>(n) / static_cast<float>(wheelSteps) - 1.f;
        shape.inner[n] = point(center + t * (halfSpan - spec.gapInner), spec.innerRatio);
        shape.outer[n] = point(center + t * (halfSpan - spec.gapOuter), spec.outerRatio);
    }
    return shape;
}

inline WheelSector wheelSector(UiPaint const& item) {
    float const outer = std::min(item.rect.w, item.rect.h) * .5f;
    if (item.radius <= 0.f || outer <= 0.f) return wheelSector(item.rect, item.wheelSector);
    float const ratio = std::clamp(item.radius / outer, 0.f, 1.f);
    return wheelSector(item.rect, item.wheelSector, javaWheelSpec(ratio));
}

inline int wheelSlotAt(UiRect rect, float x, float y) {
    if (rect.w <= 0.f || rect.h <= 0.f) return -1;
    float angle = std::atan2((y - rect.y) / rect.h - .5f, (x - rect.x) / rect.w - .5f);
    if (angle < 0.f) angle += 2.f * wheelPi;
    float const cell = std::floor(angle / wheelSectorSpan);
    float const local = angle - cell * wheelSectorSpan;
    return local > wheelSectorGap && local < wheelSectorSpan - wheelSectorGap
               ? static_cast<int>(cell) % wheelSectorCount
               : -1;
}
}
