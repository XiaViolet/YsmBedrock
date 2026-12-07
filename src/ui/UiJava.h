#pragma once

#include "ImageCodec.h"
#include "ui/UiContext.h"
#include "ui/UiText.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace ysm::ui::java {

inline constexpr std::uint32_t panel = 0xff222222;
inline constexpr std::uint32_t textColor = 0xfff3efe0;
inline constexpr std::uint32_t buttonFill = 0xff434242;
inline constexpr std::uint32_t buttonActive = 0xff1e90ff;
inline constexpr std::uint32_t hoverBorder = 0xfff3efe0;
inline constexpr std::uint32_t muted = 0xffa0a0a0;
inline constexpr std::uint32_t darkGray = 0xff555555;
inline constexpr std::uint32_t gray = 0xffaaaaaa;
inline constexpr std::uint32_t searchHint = 0xff777777;
inline constexpr std::uint32_t cardFill = 0xff434242;

inline constexpr float nameBarHeight = 20.f;

inline constexpr std::uint32_t packFill = 0xff9b51e0;
inline constexpr std::uint32_t packNameText = 0xff555555;
inline constexpr std::uint32_t packHover = 0xffe1bee7;
inline constexpr std::uint32_t wornBadge = 0xffc4202a;

inline constexpr std::uint32_t tooltipBackground = 0xf0100010;
inline constexpr std::uint32_t tooltipBorder = 0x505000ff;
inline constexpr std::uint32_t tooltipBorderFade = 0x5028007f;
inline constexpr float tooltipPadding = 4.f;
inline constexpr std::uint32_t checkMark = 0xffffffff;
inline constexpr std::uint32_t editBoxBorder = 0xffa0a0a0;
inline constexpr std::uint32_t sliderFill = 0xff2c2c2c;
inline constexpr std::uint32_t sliderEdge = 0xff000000;
inline constexpr std::uint32_t handleFill = 0xff6f6f6f;
inline constexpr std::uint32_t handleLight = 0xffaaaaaa;
inline constexpr std::uint32_t handleDark = 0xff565656;

inline constexpr std::uint32_t checkboxFill = 0xff2c2c2c;
inline constexpr std::uint32_t checkboxBorder = 0xff000000;
inline constexpr std::uint32_t checkboxHover = 0xffffffff;

inline constexpr float javaLineHeight = 9.f;
inline constexpr float textScale = 9.f / 11.f;

inline constexpr float checkboxSize = 20.f;
inline constexpr float checkboxTextX = 24.f;
inline constexpr std::uint32_t checkboxText = 0xffe0e0e0;

inline std::uint32_t shadowOf(std::uint32_t color) {
    return static_cast<std::uint32_t>(((color & 0xfcfcfcu) >> 2) | (color & 0xff000000u));
}

inline std::string clipWidth(std::string const& value, float width, float scale = 1.f) {
    std::string out;
    float used = 0;
    for (std::size_t i = 0; i < value.size();) {
        auto c = static_cast<unsigned char>(value[i]);
        float cell = glyphWidth(c) * scale;
        if (used + cell > width + .01f) break;
        auto n = std::min(utf8Stride(c), value.size() - i);
        out.append(value, i, n);
        used += cell;
        i += n;
    }
    return out;
}

inline std::vector<std::string> split(std::string value, float width, std::size_t maxLines = 2) {
    return splitJavaLines(std::move(value), width, maxLines);
}

inline void fill(Context& ctx, UiRect rect, std::uint32_t color) {
    ctx.painter.box(rect, color);
}

inline void fillGradient(Context& ctx, UiRect rect, std::uint32_t color) {
    if (rect.w > 0 && rect.h > 0) ctx.painter.box(rect, color);
}

inline void panelBox(Context& ctx, UiRect rect) { fill(ctx, rect, panel); }

inline void image(Context& ctx, UiRect dst, std::shared_ptr<TextureImage const> const& texture,
                  std::array<float, 4> uv) {
    if (!texture || dst.w <= 0 || dst.h <= 0) return;
    UiPaint paint{dst, 0xffffffff, {}, 1, false};
    paint.image = texture;
    paint.uv = uv;
    ctx.painter.push(std::move(paint));
}

inline void imageClipped(Context& ctx, UiRect clip, UiRect dst, std::shared_ptr<TextureImage const> const& texture,
                         std::array<float, 4> uv) {
    if (!texture || dst.w <= 0 || dst.h <= 0) return;
    float const x0 = std::max(dst.x, clip.x), y0 = std::max(dst.y, clip.y);
    float const x1 = std::min(dst.x + dst.w, clip.x + clip.w), y1 = std::min(dst.y + dst.h, clip.y + clip.h);
    if (x1 <= x0 || y1 <= y0) return;
    float const u = (x0 - dst.x) / dst.w, v = (y0 - dst.y) / dst.h;
    float const uw = (x1 - x0) / dst.w, vh = (y1 - y0) / dst.h;
    std::array<float, 4> sub{uv[0] + (uv[2] - uv[0]) * u, uv[1] + (uv[3] - uv[1]) * v,
                             uv[0] + (uv[2] - uv[0]) * (u + uw), uv[1] + (uv[3] - uv[1]) * (v + vh)};
    image(ctx, {x0, y0, x1 - x0, y1 - y0}, texture, sub);
}

inline void text(Context& ctx, UiRect box, std::string const& value, std::uint32_t color, float scale = 1.f,
                 bool centered = false, bool shadow = true) {
    if (value.empty() || box.w <= 0) return;
    auto line = clipWidth(plainText(value), box.w, scale);
    if (line.empty()) return;
    float const h = javaLineHeight * scale;
    float const renderScale = textScale * scale;
    if (shadow) {
        UiPaint dark{{box.x + 1, box.y + 1, box.w, h}, shadowOf(color), line, renderScale, centered, 0.f, -1, false,
                 0.f, 0.f, false, UiIcon::None, {}, {}};
        ctx.painter.push(std::move(dark));
    }
    UiPaint main{{box.x, box.y, box.w, h}, color, std::move(line), renderScale, centered, 0.f, -1, false,
                 0.f, 0.f, false, UiIcon::None, {}, {}};
    ctx.painter.push(std::move(main));
}

inline void textClipped(Context& ctx, UiRect clip, float x, float y, std::string const& value,
                        std::uint32_t color, float scale = 1.f, bool centered = false, bool shadow = true) {
    float const h = javaLineHeight * scale;
    if (y + h <= clip.y || y >= clip.y + clip.h) return;
    if (x >= clip.x + clip.w || x + 1.f < clip.x) return;
    float const left = std::max(x, clip.x);
    float top = y;
    if (top < clip.y) top = clip.y;
    if (top + h > clip.y + clip.h) return;
    float const width = clip.x + clip.w - left;
    auto line = clipWidth(plainText(value), width, scale);
    if (line.empty()) return;
    text(ctx, {left, top, width, h}, line, color, scale, centered, shadow);
}

inline void hoverBorder1(Context& ctx, UiRect r, std::uint32_t color) {
    fill(ctx, {r.x, r.y, r.w, 1}, color);
    fill(ctx, {r.x, r.y + r.h - 1, r.w, 1}, color);
    fill(ctx, {r.x, r.y + 1, 1, r.h - 2}, color);
    fill(ctx, {r.x + r.w - 1, r.y + 1, 1, r.h - 2}, color);
}

inline void editBox(Context& ctx, UiRect r, std::string const& id, std::string const& value, bool focused,
                    std::string const& placeholder = {}) {
    std::uint32_t border = focused ? 0xffffffff : editBoxBorder;
    fill(ctx, {r.x - 1, r.y - 1, r.w + 2, 1}, border);
    fill(ctx, {r.x - 1, r.y + r.h, r.w + 2, 1}, border);
    fill(ctx, {r.x - 1, r.y, 1, r.h}, border);
    fill(ctx, {r.x + r.w, r.y, 1, r.h}, border);
    fill(ctx, r, 0xff000000);
    (void)placeholder;

    if (!value.empty())
        text(ctx, {r.x + 4, r.y + std::floor((r.h - 8.f) / 2.f), r.w - 8, javaLineHeight}, value, textColor);
    ctx.builder.hit(r, id);
}

inline void flatButton(Context& ctx, UiRect r, std::string const& label, std::string const& id, bool active = false) {
    fill(ctx, r, active ? buttonActive : buttonFill);
    if (ctx.builder.hovered(r) || ctx.builder.focus == id) hoverBorder1(ctx, r, hoverBorder);

    text(ctx, {r.x + 2, r.y + std::floor((r.h - javaLineHeight) / 2.f) + 1.f, r.w - 4, javaLineHeight}, label,
         textColor, 1.f, true);
    ctx.builder.hit(r, id);
}

inline void iconButton(Context& ctx, UiRect r, std::string const& id, float u, float v, bool selected = false) {
    fill(ctx, r, selected ? 0xff1e90ff : buttonFill);
    if (ctx.builder.hovered(r) || ctx.builder.focus == id) hoverBorder1(ctx, r, hoverBorder);
    if (ctx.data.uiIcons) {
        constexpr float sheet = 256.f;
        auto const dx = std::floor((r.w - 16) / 2), dy = std::floor((r.h - 16) / 2);
        image(ctx, {r.x + dx, r.y + dy, 16, 16}, ctx.data.uiIcons,
              {u / sheet, v / sheet, (u + 16) / sheet, (v + 16) / sheet});
    }
    ctx.builder.hit(r, id);
}

inline float glyphRunWidth(std::string const& value) {
    float used = 0;
    auto const plain = plainText(value);
    for (std::size_t i = 0; i < plain.size();) {
        auto c = static_cast<unsigned char>(plain[i]);
        used += glyphWidth(c);
        i += std::min(utf8Stride(c), plain.size() - i);
    }
    return used;
}

inline void checkbox(Context& ctx, float x, float y, std::string const& label, std::string const& id, bool checked,
                     float maxWidth = 400.f) {
    UiRect box{x, y, checkboxSize, checkboxSize};
    UiRect whole{x, y, maxWidth, checkboxSize};
    bool hover = ctx.builder.hovered(whole) || ctx.builder.focus == id;
    fill(ctx, box, hover ? checkboxHover : checkboxBorder);
    fill(ctx, {box.x + 1, box.y + 1, box.w - 2, box.h - 2}, checkboxFill);
    if (checked) {

        static constexpr std::uint8_t mark[][2] = {
            {15, 7}, {16, 7}, {13, 8}, {14, 8}, {15, 8}, {12, 9}, {13, 9}, {14, 9}, {4, 10}, {5, 10},
            {11, 10}, {12, 10}, {5, 11}, {6, 11}, {7, 11}, {10, 11}, {11, 11}, {6, 12}, {7, 12}, {8, 12},
            {9, 12}, {10, 12}, {11, 12}, {7, 13}, {8, 13}, {9, 13}, {10, 13}, {8, 14}, {9, 14}, {9, 15},
        };
        for (auto const& dot : mark) fill(ctx, {x + dot[0], y + dot[1], 1, 1}, checkMark);
    }

    text(ctx, {x + checkboxTextX, y + 6.f, maxWidth - checkboxTextX, javaLineHeight}, label, checkboxText, 1.f, false);
    auto width = std::min(maxWidth, checkboxTextX + glyphRunWidth(label) + 1.f);
    ctx.builder.hit({x, y, width, checkboxSize}, id);
}

inline void slider(Context& ctx, UiRect r, std::string const& route, double minimum, double maximum, double step,
                   bool setting, std::string const& label) {
    auto v = setting ? ctx.data.settings.value(route, 0.0) : ctx.data.values.value(route, 0.0);
    auto fraction = maximum > minimum ? std::clamp((v - minimum) / (maximum - minimum), 0.0, 1.0) : 0.0;
    auto id = "range:" + route;
    bool hover = ctx.builder.hovered(r) || ctx.builder.focus == id;
    fill(ctx, r, hover ? 0xffffffff : sliderEdge);
    fill(ctx, {r.x + 1, r.y + 1, r.w - 2, r.h - 2}, sliderFill);

    float const handleW = 8.f, handleH = std::min(r.h, 20.f);
    float const handleX = r.x + std::round((r.w - handleW) * static_cast<float>(fraction));
    float const handleY = r.y + (r.h - handleH) / 2;
    fill(ctx, {handleX, handleY, handleW, handleH}, hover ? 0xffffffff : sliderEdge);
    fill(ctx, {handleX + 1, handleY + 1, handleW - 2, handleH - 2}, handleFill);
    fill(ctx, {handleX + 1, handleY + 1, 1, handleH - 2}, handleLight);
    fill(ctx, {handleX + handleW - 2, handleY + 1, 1, handleH - 2}, handleDark);
    fill(ctx, {handleX + 1, handleY + handleH - 2, handleW - 2, 1}, handleDark);

    if (!label.empty())
        text(ctx, {r.x, r.y + std::floor((r.h - 8.f) / 2.f), r.w, javaLineHeight}, label, 0xffffffff);
    ctx.builder.hit(r, id);
    ctx.builder.ranges.push_back({r, id, route, minimum, maximum, step, setting});
}

inline void centeredText(Context& ctx, UiRect box, std::string const& value, std::uint32_t color, float scale = 1.f,
                         bool shadow = true) {
    text(ctx, box, value, color, scale, true, shadow);
}

inline std::uint32_t nameBarColor(TextureImage const* texture) {
    if (texture == nullptr || texture->width == 0 || texture->height == 0) return cardFill;
    std::size_t const rows = std::max<std::size_t>(1, static_cast<std::size_t>(texture->height) * 20 / 90);
    if (texture->rgba.size() < static_cast<std::size_t>(texture->width) * texture->height * 4) return cardFill;
    std::uint64_t sum[3]{};
    std::uint64_t count = 0;
    for (std::size_t y = texture->height - rows; y < texture->height; ++y) {
        for (std::size_t x = 0; x < texture->width; ++x) {
            auto const* pixel = &texture->rgba[(y * texture->width + x) * 4];
            if (pixel[3] == 0) continue;
            for (int channel = 0; channel < 3; ++channel) sum[channel] += pixel[channel];
            ++count;
        }
    }
    if (count == 0) return cardFill;
    auto average = [&](int channel) {
        return static_cast<std::uint32_t>((sum[channel] + count / 2) / count) & 0xffu;
    };
    return 0xff000000u | (average(0) << 16) | (average(1) << 8) | average(2);
}

inline void tooltip(Context& ctx, UiRect anchor, std::vector<TooltipLine> const& content) {
    float const minX = -ctx.metrics.ox / ctx.metrics.scale + 2.f;
    float const minY = -ctx.metrics.oy / ctx.metrics.scale + 2.f;
    float const maxX = designWidth - minX, maxY = designHeight - minY;
    float const available = std::max(1.f, maxX - minX - 2 * tooltipPadding);
    constexpr float bottomInset = 3.f;
    auto limit = static_cast<std::size_t>(std::max(1.f, (maxY - minY - 2 * tooltipPadding - bottomInset) / javaLineHeight));
    std::vector<TooltipLine> lines;
    float width = 0;
    for (auto const& item : content) {
        if (lines.size() == limit) break;
        auto value = item.label + item.text;
        std::erase(value, '\r');
        auto wrapped = split(value, std::min(240.f, available), limit - lines.size());
        if (wrapped.empty()) wrapped.emplace_back();
        for (auto& row : wrapped) {
            width = std::max(width, glyphRunWidth(row));
            auto label = !item.label.empty() && row.starts_with(item.label) ? item.label : std::string{};
            lines.push_back({row.substr(label.size()), item.color, std::move(label)});
        }
    }
    if (lines.empty()) return;
    width += 2 * tooltipPadding;
    float const height = lines.size() * javaLineHeight + 2 * tooltipPadding + bottomInset;
    float y = anchor.y + anchor.h + 2.f;
    if (y + height > maxY) y = anchor.y - height - 2.f;
    UiRect const box{std::clamp(anchor.x, minX, std::max(minX, maxX-width)),
                     std::clamp(y, minY, std::max(minY, maxY-height)), width, height};
    fill(ctx, box, tooltipBackground);
    fill(ctx, {box.x, box.y, box.w, 1}, tooltipBorder);
    fill(ctx, {box.x, box.y + box.h - 1, box.w, 1}, tooltipBorderFade);

    auto mix = [](std::uint32_t from, std::uint32_t to, float t) {
        auto channel = [&](int shift) {
            float const a = static_cast<float>((from >> shift) & 0xff);
            float const b = static_cast<float>((to >> shift) & 0xff);
            return static_cast<std::uint32_t>(std::lround(a + (b - a) * t)) & 0xffu;
        };
        return (channel(24) << 24) | (channel(16) << 16) | (channel(8) << 8) | channel(0);
    };
    int const rows = std::max(1, static_cast<int>(std::lround(box.h)) - 2);
    for (int row = 0; row < rows; ++row) {
        std::uint32_t const color = mix(tooltipBorder, tooltipBorderFade, (static_cast<float>(row) + .5f) / rows);
        fill(ctx, {box.x, box.y + 1.f + static_cast<float>(row), 1.f, 1.f}, color);
        fill(ctx, {box.x + box.w - 1.f, box.y + 1.f + static_cast<float>(row), 1.f, 1.f}, color);
    }
    float lineY = box.y + tooltipPadding;
    for (auto const& line : lines) {
        auto x = box.x + tooltipPadding;
        if (!line.label.empty()) {
            text(ctx, {x, lineY, width - 2 * tooltipPadding, javaLineHeight}, line.label, textColor);
            x += glyphRunWidth(line.label);
        }
        text(ctx, {x, lineY, box.x + width - tooltipPadding - x, javaLineHeight}, line.text, line.color);
        lineY += javaLineHeight;
    }
}

inline void tooltip(Context& ctx, UiRect anchor, std::string const& value) {
    if (!value.empty()) tooltip(ctx, anchor, std::vector<TooltipLine>{{value, textColor}});
}

}
