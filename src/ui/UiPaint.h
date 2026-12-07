#pragma once

#include "ui/UiPalette.h"
#include "ui/UiScene.h"
#include "ui/UiText.h"
#include <algorithm>
#include <cstdint>
#include <string>

namespace ysm::ui {
struct Painter {
    UiScene& scene;

    void push(UiPaint paint) { scene.paint.push_back(std::move(paint)); }
    void box(UiRect r, std::uint32_t color, float radius = 0) {
        if (r.w > 0 && r.h > 0) scene.paint.push_back({r, color, {}, 1, false, radius});
    }
    void border(UiRect r, std::uint32_t stroke, std::uint32_t fill, float radius = 7, float weight = 1) {
        box(r, stroke, radius);
        box({r.x + weight, r.y + weight, r.w - weight * 2, r.h - weight * 2}, fill, std::max(0.f, radius - weight));
    }
    void text(float x, float y, float w, std::string value, std::uint32_t color = ink, float scale = 1,
              bool center = false) {
        float estimated = 0;
        for (std::size_t i = 0; i < value.size();) {
            auto c = static_cast<unsigned char>(value[i]);
            estimated += glyphWidth(c);
            i += std::min(utf8Stride(c), value.size() - i);
        }
        if (estimated * scale > w && w > 0) scale = std::max(scale * .88f, w / estimated);
        if (estimated * scale > w && w > 0) value = fitText(value, w, scale);
        scene.paint.push_back({{x, y, w, 16 * scale}, color, std::move(value), scale, center});
    }
    void line(float x, float y, float xx, float yy, std::uint32_t color, float weight = 1.4f) {
        scene.paint.push_back({{x, y, weight, weight}, color, {}, 1, false, 0, -1, true, xx, yy});
    }
    void circle(float x, float y, float r, std::uint32_t color) { box({x - r, y - r, r * 2, r * 2}, color, r); }
    void icon(std::string const& id, float x, float y, float size, std::uint32_t color) {
        auto kind = uiIcon(id);
        if (kind == UiIcon::None || size <= 0) return;
        UiPaint paint{{x, y, size, size}, color, {}};
        paint.icon = kind;
        scene.paint.push_back(std::move(paint));
    }
};
}
