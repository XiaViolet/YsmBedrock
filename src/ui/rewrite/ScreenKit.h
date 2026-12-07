#pragma once

#include "ImageCodec.h"
#include "ui/UiContext.h"
#include "ui/UiPaint.h"
#include "ui/UiText.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace ysm::ui::rewrite {

inline constexpr float textScale = 9.f / 11.f;

inline constexpr float textHeight = 13.f;

inline float javaGlyphWidth(unsigned char c) {
    if (c >= 128) return 9.f;
    return c == ' ' || c == '.' || c == ',' || c == ':' || c == 'i' || c == 'l' || c == '\'' || c == '!' ||
                   c == '|' || c == ';'
               ? 3.f
               : 6.f;
}

inline std::string javaClipWidth(std::string const& line, float width) {
    std::string out;
    float used = 0;
    for (std::size_t i = 0; i < line.size();) {
        auto c = static_cast<unsigned char>(line[i]);
        auto n = std::min<std::size_t>(utf8Stride(c), line.size() - i);
        float const cell = javaGlyphWidth(c);
        if (used + cell > width + 1e-4f) break;
        out.append(line, i, n);
        used += cell;
        i += n;
    }
    return out;
}

inline constexpr std::uint32_t flatFill = 0xff434242;
inline constexpr std::uint32_t flatActive = 0xff1e90ff;
inline constexpr std::uint32_t flatHover = 0xfff3efe0;
inline constexpr std::uint32_t textCream = 0xfff3efe0;
inline constexpr std::uint32_t textWhite = 0xffffffff;
inline constexpr std::uint32_t panelFill = 0xff222222;

inline std::uint32_t shadowOf(std::uint32_t color) {
    return static_cast<std::uint32_t>(((color & 0xfcfcfcu) >> 2) | (color & 0xff000000u));
}

inline void rawBox(Painter& painter, UiRect rect, std::uint32_t color, float radius = 0) {
    if (rect.w <= 0 || rect.h <= 0) return;
    painter.box(rect, color, radius);
    painter.scene.paint.back().rawColor = true;
}

inline void paintText(Painter& painter, UiRect box, std::string const& value, std::uint32_t color,
                      bool centered = false, bool shadow = true) {
    if (box.w <= 0 || box.h <= 0) return;
    auto line = javaClipWidth(plainText(value), box.w);
    if (line.empty()) return;
    if (shadow) {
        UiPaint dark{{box.x + 1, box.y + 1, box.w, box.h}, shadowOf(color), line, textScale, centered};
        dark.rawColor = true;
        painter.push(std::move(dark));
    }
    UiPaint paint{box, color, std::move(line), textScale, centered};
    paint.rawColor = true;
    painter.push(std::move(paint));
}

inline void javaText(Painter& painter, float x, float y, float width, std::string const& value,
                     std::uint32_t color) {
    paintText(painter, {x, y, width, textHeight}, value, color, false);
}

inline void javaCentered(Painter& painter, float centerX, float y, float width, std::string const& value,
                         std::uint32_t color) {
    paintText(painter, {centerX - width / 2, y, width, textHeight}, value, color, true);
}

inline float javaWidth(std::string const& value) {
    float width = 0;
    auto text = plainText(value);
    for (std::size_t i = 0; i < text.size();) {
        auto c = static_cast<unsigned char>(text[i]);
        width += javaGlyphWidth(c);
        i += std::min<std::size_t>(utf8Stride(c), text.size() - i);
    }
    return width;
}

inline void verticalGradient(Painter& painter, UiRect rect, std::uint32_t top, std::uint32_t bottom) {
    auto mix = [](std::uint32_t a, std::uint32_t b, float t) -> std::uint32_t {
        auto lerpChannel = [&](int shift) {
            float const from = static_cast<float>((a >> shift) & 0xff);
            float const to = static_cast<float>((b >> shift) & 0xff);
            return static_cast<std::uint32_t>(std::lround(from + (to - from) * t)) & 0xffu;
        };
        return (lerpChannel(24) << 24) | (lerpChannel(16) << 16) | (lerpChannel(8) << 8) | lerpChannel(0);
    };
    int const rows = std::max(1, static_cast<int>(std::lround(rect.h)));
    for (int row = 0; row < rows; ++row) {
        float const t = (static_cast<float>(row) + .5f) / static_cast<float>(rows);
        rawBox(painter, {rect.x, rect.y + static_cast<float>(row), rect.w, 1.f}, mix(top, bottom, t));
    }
}

inline std::array<float, 4> atlasUv(float u, float v) {
    constexpr float sheet = 256.f, cell = 16.f;
    return {u / sheet, v / sheet, (u + cell) / sheet, (v + cell) / sheet};
}

inline std::array<float, 4> sheetUv(float sheet, float u, float v, float w, float h) {
    return {u / sheet, v / sheet, (u + w) / sheet, (v + h) / sheet};
}

inline void blit(Painter& painter, std::shared_ptr<TextureImage const> const& texture, UiRect rect,
                 std::array<float, 4> uv) {
    if (!texture || rect.w <= 0 || rect.h <= 0) return;
    UiPaint paint{rect, 0xffffffffu, {}, 1, false};
    paint.image = texture;
    paint.uv = uv;
    painter.push(std::move(paint));
}

inline std::filesystem::path& uiAssetRoot() {
    static std::filesystem::path root;
    return root;
}
inline void setUiAssetRoot(std::filesystem::path root) {
    uiAssetRoot() = std::move(root);
}
inline std::shared_ptr<TextureImage const> uiTexture(std::string const& path) {
    static std::map<std::string, std::shared_ptr<TextureImage const>> cache;
    if (auto found = cache.find(path); found != cache.end()) return found->second;
    std::shared_ptr<TextureImage const> result;
    std::error_code code;
    auto file = std::filesystem::path(path);
    if (auto const& root = uiAssetRoot(); !root.empty()) file = root / file;
    if (std::filesystem::exists(file, code)) {
        auto const size = std::filesystem::file_size(file, code);
        if (!code && size > 0 && size <= (4u << 20)) {
            std::ifstream stream(file, std::ios::binary);
            std::vector<unsigned char> bytes(static_cast<std::size_t>(size));
            stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            if (stream) result = std::make_shared<TextureImage const>(decodeTexture(path, std::move(bytes), 16u << 20));
        }
    }
    return cache.emplace(std::move(path), std::move(result)).first->second;
}

inline void nineSlice(Painter& painter, std::shared_ptr<TextureImage const> const& texture, UiRect dst,
                      float u0, float v0, float sourceW, float sourceH, float sheet,
                      float borderLeft, float borderRight, float borderTop, float borderBottom) {
    if (!texture || dst.w <= 0 || dst.h <= 0) return;
    float const left = std::min(borderLeft, dst.w / 2);
    float const right = std::min(borderRight, dst.w - left);
    float const top = std::min(borderTop, dst.h / 2);
    float const bottom = std::min(borderBottom, dst.h - top);
    struct Piece {
        float source, size, target, extent;
    };
    Piece const cols[3]{{0, left, 0, left},
                        {left, sourceW - left - borderRight, left, dst.w - left - right},
                        {sourceW - borderRight, right, dst.w - right, right}};
    Piece const rows[3]{{0, top, 0, top},
                        {top, sourceH - top - borderBottom, top, dst.h - top - bottom},
                        {sourceH - borderBottom, bottom, dst.h - bottom, bottom}};
    for (auto const& row : rows) {
        if (row.extent <= 0) continue;
        for (auto const& col : cols) {
            if (col.extent <= 0) continue;
            UiRect const piece{dst.x + col.target, dst.y + row.target, col.extent, row.extent};
            blit(painter, texture, piece,
                 sheetUv(sheet, u0 + col.source, v0 + row.source, col.size, row.size));
        }
    }
}

inline void hoverBorder(Painter& painter, UiRect rect) {
    rawBox(painter, {rect.x, rect.y + 1, 1, rect.h - 2}, flatHover);
    rawBox(painter, {rect.x, rect.y, rect.w, 1}, flatHover);
    rawBox(painter, {rect.x + rect.w - 1, rect.y + 1, 1, rect.h - 2}, flatHover);
    rawBox(painter, {rect.x, rect.y + rect.h - 1, rect.w, 1}, flatHover);
}

inline float scrollingTextY(float y, float height) {
    return y + std::floor((height - 9.f) / 2.f) + 1.f;
}

inline void flatButton(Context& ctx, UiRect rect, std::string const& label, std::string const& id,
                       bool active = false) {
    auto& painter = ctx.painter;
    rawBox(painter, rect, active ? flatActive : flatFill);
    if (ctx.builder.hovered(rect) || ctx.builder.focus == id) hoverBorder(painter, rect);
    if (!label.empty())
        javaCentered(painter, rect.x + rect.w / 2, scrollingTextY(rect.y, rect.h), rect.w - 4, label, textCream);
    ctx.builder.hit(rect, id);
}

inline void iconButton(Context& ctx, UiRect rect, std::string const& id, float u, float v) {
    auto& painter = ctx.painter;
    rawBox(painter, rect, flatFill);
    if (ctx.builder.hovered(rect) || ctx.builder.focus == id) hoverBorder(painter, rect);
    if (ctx.data.uiIcons)
        blit(painter, ctx.data.uiIcons,
             {rect.x + std::floor((rect.w - 16) / 2), rect.y + std::floor((rect.h - 16) / 2), 16, 16},
             atlasUv(u, v));
    ctx.builder.hit(rect, id);
}

inline std::shared_ptr<TextureImage const> const& rouletteTexture() {
    static auto const texture = uiTexture("assets/ui/roulette.png");
    return texture;
}

inline std::shared_ptr<TextureImage const> const& defaultAvatarTexture() {
    static auto const texture = uiTexture("assets/ui/default_avatar.png");
    return texture;
}

}
