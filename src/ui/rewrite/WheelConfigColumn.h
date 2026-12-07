#pragma once

#include "ui/UiContext.h"

namespace ysm::ui::rewrite {
inline constexpr float wheelConfigLeft = 125.f;
inline constexpr float wheelConfigTop = -46.f;
inline constexpr float wheelConfigBottom = 110.f;

void drawWheelConfigColumn(Context& ctx);
}
