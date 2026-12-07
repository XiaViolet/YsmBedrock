#pragma once

#include "ModelLocalization.h"
#include "ui/UiPaint.h"
#include "ui/UiPalette.h"
#include "ui/UiRouter.h"
#include "ui/UiScene.h"
#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ysm::ui {
struct Builder {
    Painter& painter;
    UiScene& scene;
    std::vector<Hit>& hits;
    std::vector<Range>& ranges;
    UiSnapshot const& data;
    std::string& focus;
    float mouseX = -1, mouseY = -1;

    std::string tr(char const* zh, char const* en) const { return uiText(data.locale, zh, en); }
    std::string local(std::string const& key, std::string fallback = {}) const {
        return localizedModelText(data.language, data.locale, key, std::move(fallback));
    }
    bool hovered(UiRect r) const { return r.contains(mouseX, mouseY); }
    void hit(UiRect r, std::string id) { hits.push_back({r, std::move(id)}); }

    void image(std::shared_ptr<TextureImage const> const& texture, UiRect r, std::array<float, 4> uv) {
        if (!texture || r.w <= 0 || r.h <= 0) return;
        UiPaint paint{r, 0xffffffff, {}, 1, false};
        paint.image = texture;
        paint.uv = uv;
        painter.push(std::move(paint));
    }
    void focusRing(UiRect r, std::string const& id, float radius = 0) {
        if (focus == id) painter.border({r.x - 2, r.y - 2, r.w + 4, r.h + 4}, teal, 0x00247968, radius + 2, 1);
    }
    void button(UiRect r, std::string label, std::string id, bool active = false, bool primary = false,
                std::string icon = {}) {
        bool hover = r.contains(mouseX, mouseY);
        auto fill = primary ? teal : active ? wash : hover ? 0xffeaf0e7 : white;
        focusRing(r, id);
        painter.border(r, active ? 0xffa9cdbc : edge, fill, 6, primary ? 0.f : 1.f);
        auto color = primary ? onAccent : active ? teal : ink;
        if (!icon.empty()) painter.icon(icon, r.x + 9, r.y + (r.h - 18) / 2, 18, color);
        painter.text(r.x + (icon.empty() ? 10 : 32), r.y + (r.h - 13) / 2, r.w - (icon.empty() ? 20 : 42), label,
                     color, .95f);
        hit(r, std::move(id));
    }
    void iconButton(UiRect r, std::string icon, std::string id, bool active = false) {
        bool hover = r.contains(mouseX, mouseY);
        focusRing(r, id, r.h / 2);
        painter.border(r, active ? 0xffbdd8c9 : hover ? 0xffc8d7c9 : edge, active ? wash : white, r.h / 2);
        auto size = std::clamp(std::min(r.w, r.h) - 8.f, 12.f, 20.f);
        painter.icon(icon, r.x + (r.w - size) / 2, r.y + (r.h - size) / 2, size, active ? teal : ink);
        hit(r, std::move(id));
    }
    void toggle(UiRect r, std::string id, bool on, std::optional<UiRect> row = {}) {
        focusRing(r, id, r.h / 2);
        painter.box(r, on ? teal : 0xffd8e0d5, r.h / 2);
        painter.circle(r.x + (on ? r.w - r.h / 2 : r.h / 2), r.y + r.h / 2, r.h / 2 - 3, on ? onAccent : white);
        hit(row.value_or(r), std::move(id));
    }
    void slider(UiRect r, std::string route, double minimum, double maximum, double step, bool setting = false) {
        auto v = setting ? data.settings.value(route, 0.0) : data.values.value(route, 0.0);
        auto value = maximum > minimum ? std::clamp((v - minimum) / (maximum - minimum), 0.0, 1.0) : 0;
        auto id = "range:" + route;
        focusRing(r, id);
        painter.box({r.x, r.y + r.h / 2 - 2, r.w, 4}, edge, 2);
        painter.box({r.x, r.y + r.h / 2 - 2, static_cast<float>(r.w * value), 4}, teal, 2);
        painter.circle(r.x + static_cast<float>(r.w * value), r.y + r.h / 2, 7, 0x20243e37);
        painter.circle(r.x + static_cast<float>(r.w * value), r.y + r.h / 2 - 1, 5, white);
        painter.circle(r.x + static_cast<float>(r.w * value), r.y + r.h / 2 - 1, 3, teal);
        hit(r, id);
        ranges.push_back({r, id, std::move(route), minimum, maximum, step, setting});
    }
    void chip(float x, float y, std::string label, std::uint32_t fill = wash, std::uint32_t color = teal,
              float cw = 64) {
        painter.box({x, y, cw, 21}, fill, 10);
        painter.text(x, y + 5, cw, label, color, .8f, true);
    }
    void hint(float x, float y, std::string key, std::string label, float kw = 23) {
        painter.border({x, y, kw, 20}, edge, white, 4);
        painter.text(x, y + 6, kw, key, muted, .72f, true);
        painter.text(x + kw + 7, y + 6, 90, label, muted, .78f);
    }
    void pager(std::size_t& current, std::size_t total, float x, float y, float w) {
        total = std::max<std::size_t>(1, total);
        current %= total;
        iconButton({x, y, 29, 27}, "prev", "prev");
        iconButton({x + w - 29, y, 29, 27}, "next", "next");
        painter.text(x + 38, y + 9, w - 76, std::to_string(current + 1) + " / " + std::to_string(total), muted, .82f,
                     true);
    }

    void control(UiRect r, std::string label, std::string id, bool active = false) {
        bool hover = r.contains(mouseX, mouseY);
        focusRing(r, id);
        painter.border(r, active ? 0xff90cbb8 : edge, active ? wash : hover ? soft : white, 7);
        if (label == "−" || label == "+" || label == "‹" || label == "›") {
            auto size = std::min(18.f, r.h - 4.f);
            painter.icon(label == "−" ? "minus" : label == "+" ? "plus" : label == "‹" ? "prev" : "next",
                         r.x + (r.w - size) / 2, r.y + (r.h - size) / 2, size, active ? teal : ink);
        } else {
            painter.text(r.x + 3, r.y + (r.h - 14) / 2, r.w - 6, label, active ? teal : ink, 1, true);
        }
        hit(r, std::move(id));
    }

    void navItem(UiRect r, std::string label, std::string id, std::string icon, bool active) {
        bool hover = r.contains(mouseX, mouseY);
        focusRing(r, id);
        if (active || hover) painter.box(r, active ? wash : 0xffe7eddf, 7);
        if (active) painter.box({r.x, r.y + 10, 3, 17}, teal, 1.5f);
        painter.icon(icon, r.x + 12, r.y + 9, 19, active ? teal : muted);
        painter.text(r.x + 40, r.y + 11, 76, label, active ? teal : ink, 1);
        hit(r, std::move(id));
    }
};
}
