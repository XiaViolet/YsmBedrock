#pragma once

#include "ui/UiBuilder.h"
#include "ui/UiContext.h"
#include <array>
#include <cstdint>
#include <string>

namespace ysm::ui::vanilla {
inline constexpr std::uint32_t panel = 0xff222222;
inline constexpr std::uint32_t divider = 0xfff3e9e0;
inline constexpr std::uint32_t textColor = 0xfff3efe0;
inline constexpr std::uint32_t textMuted = 0xffa0a0a0;
inline constexpr std::uint32_t textShadow = 0xff3f3f3f;
inline constexpr std::uint32_t buttonFill = 0xff6b6b6b;
inline constexpr std::uint32_t buttonHover = 0xff7b7b7b;
inline constexpr std::uint32_t buttonDisabled = 0xff4a4a4a;
inline constexpr std::uint32_t bevelLight = 0xffa0a0a0;
inline constexpr std::uint32_t bevelDark = 0xff373737;
inline constexpr std::uint32_t rowFill = 0x8b000000;
inline constexpr std::uint32_t rowFillHover = 0xb0000000;
inline constexpr std::uint32_t slot = 0x8b000000;
inline constexpr std::uint32_t outline = 0xff000000;

inline std::array<float, 4> iconUv(float u, float v) {
    constexpr float sheet = 256.f, cell = 16.f;
    return {u / sheet, v / sheet, (u + cell) / sheet, (v + cell) / sheet};
}

inline void panelBox(Painter& p, UiRect r) {
    p.box(r, outline);
    p.box({r.x + 1, r.y + 1, r.w - 2, r.h - 2}, panel);
}

inline void dividerLine(Painter& p, float x, float y, float length) {
    p.box({x, y, 1, length}, divider);
}

inline void button(Context& ctx, UiRect r, std::string const& label, std::string const& id, bool active = false,
                   bool enabled = true) {
    auto& b = ctx.builder;
    auto& p = ctx.painter;
    bool hovered = enabled && b.hovered(r);
    auto base = !enabled ? buttonDisabled : hovered || active ? buttonHover : buttonFill;
    p.box(r, outline);
    p.box({r.x + 1, r.y + 1, r.w - 2, r.h - 2}, base);
    p.box({r.x + 1, r.y + 1, r.w - 2, 1}, bevelLight);
    p.box({r.x + 1, r.y + 1, 1, r.h - 2}, bevelLight);
    p.box({r.x + 1, r.y + r.h - 2, r.w - 2, 1}, bevelDark);
    p.box({r.x + r.w - 2, r.y + 1, 1, r.h - 2}, bevelDark);
    p.text(r.x + 1, r.y + (r.h - 10) / 2 + 1, r.w - 2, label, textShadow, .9f, true);
    p.text(r.x, r.y + (r.h - 10) / 2, r.w, label, enabled ? textColor : textMuted, .9f, true);
    if (enabled) b.hit(r, id);
}

inline void iconButton(Context& ctx, UiRect r, std::string const& id, float u, float v) {
    auto& b = ctx.builder;
    auto& p = ctx.painter;
    bool hovered = b.hovered(r);
    p.box(r, outline);
    p.box({r.x + 1, r.y + 1, r.w - 2, r.h - 2}, hovered ? buttonHover : buttonFill);
    p.box({r.x + 1, r.y + 1, r.w - 2, 1}, bevelLight);
    p.box({r.x + 1, r.y + 1, 1, r.h - 2}, bevelLight);
    p.box({r.x + 1, r.y + r.h - 2, r.w - 2, 1}, bevelDark);
    p.box({r.x + r.w - 2, r.y + 1, 1, r.h - 2}, bevelDark);
    if (ctx.data.uiIcons) b.image(ctx.data.uiIcons, {r.x + (r.w - 16) / 2, r.y + (r.h - 16) / 2, 16, 16}, iconUv(u, v));
    b.hit(r, id);
}

inline void listRow(Context& ctx, UiRect r, std::string const& label, std::string const& id, bool selected,
                    bool enabled = true) {
    auto& b = ctx.builder;
    auto& p = ctx.painter;
    bool hovered = enabled && b.hovered(r);
    if (selected || hovered) p.box(r, selected ? rowFillHover : rowFill);
    p.text(r.x + 4, r.y + (r.h - 10) / 2, r.w - 8, label, enabled ? textColor : textMuted, .9f);
    if (enabled) b.hit(r, id);
}

inline void textField(Context& ctx, UiRect r, std::string const& id, std::string const& value,
                      std::string const& hint, bool focused) {
    auto& b = ctx.builder;
    auto& p = ctx.painter;
    p.box(r, outline);
    p.box({r.x + 1, r.y + 1, r.w - 2, r.h - 2}, focused ? 0xff1f1f1f : 0xff1a1a1a);
    auto label = value.empty() ? hint : value;
    p.text(r.x + 4, r.y + (r.h - 10) / 2, r.w - 8, fitText(label, r.w - 8, .9f),
           value.empty() ? 0xff777777 : textColor, .9f);
    b.hit(r, id);
}

inline void checkBox(Context& ctx, float x, float y, std::string const& label, std::string const& id, bool checked,
                     float textWidth = 400.f) {
    auto& b = ctx.builder;
    auto& p = ctx.painter;
    UiRect box{x, y + 1, 11, 11};
    p.box(box, outline);
    p.box({box.x + 1, box.y + 1, box.w - 2, box.h - 2}, checked ? 0xff6b6b6b : 0xff2a2a2a);
    if (checked) p.box({box.x + 3, box.y + 3, 5, 5}, textColor);
    p.text(x + 16, y + 1, textWidth, label, textColor, .9f);
    b.hit({x, y, 16 + textWidth, 14}, id);
}

inline void slider(Context& ctx, UiRect r, std::string const& route, double minimum, double maximum, double step,
                   bool setting) {
    auto& b = ctx.builder;
    auto& p = ctx.painter;
    auto v = setting ? ctx.data.settings.value(route, 0.0) : ctx.data.values.value(route, 0.0);
    auto fraction = maximum > minimum ? std::clamp((v - minimum) / (maximum - minimum), 0.0, 1.0) : 0.0;
    auto id = "range:" + route;
    UiRect track{r.x, r.y + r.h / 2 - 1, r.w, 3};
    p.box(track, outline);
    p.box({track.x + 1, track.y + 1, track.w - 2, 1}, 0xff5a5a5a);
    p.box({track.x + 1, track.y + 1, static_cast<float>((track.w - 2) * fraction), 1}, bevelLight);
    UiRect knob{r.x + static_cast<float>(r.w * fraction) - 4, r.y + r.h / 2 - 5, 8, 10};
    p.box(knob, outline);
    p.box({knob.x + 1, knob.y + 1, knob.w - 2, knob.h - 2}, buttonFill);
    b.hit(r, id);
    ctx.builder.ranges.push_back({r, id, route, minimum, maximum, step, setting});
}

inline void pager(Context& ctx, float cx, float y, std::size_t page, std::size_t pages, std::string const& preId,
                  std::string const& nextId) {
    auto& p = ctx.painter;
    button(ctx, {cx, y, 52, 14}, "<", preId, false, page > 0);
    button(ctx, {cx + 110, y, 52, 14}, ">", nextId, false, page + 1 < pages);
    auto label = std::to_string(page + 1) + "/" + std::to_string(pages ? pages : 1);
    p.text(cx, y + 2, 162, label, textColor, .9f, true);
}

inline void hint(Context& ctx, float cx, float y, float width, std::string const& label) {
    if (label.empty()) return;
    ctx.painter.text(cx, y, width, label, textMuted, .85f);
}
}
