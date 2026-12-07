#pragma once

#include "ui/UiBuilder.h"
#include "ui/UiMetrics.h"
#include "ui/UiPaint.h"
#include "ui/UiRouter.h"
#include "ui/UiScene.h"
#include "ui/UiText.h"
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace ysm::ui {

inline std::vector<std::string> splitJavaLines(std::string const& input, float width, std::size_t maxLines = 2) {
    std::vector<std::string> lines;
    if (maxLines == 0) return lines;
    auto value = plainText(input);
    auto textWidth = [](std::string const& text) {
        float used = 0;
        for (std::size_t i = 0; i < text.size();) {
            auto c = static_cast<unsigned char>(text[i]);
            used += glyphWidth(c);
            i += std::min<std::size_t>(utf8Stride(c), text.size() - i);
        }
        return used;
    };
    std::string row;
    float used = 0;
    std::size_t lastSpace = std::string::npos;
    for (std::size_t i = 0; i < value.size() && lines.size() < maxLines;) {
        auto c = static_cast<unsigned char>(value[i]);
        auto n = std::min<std::size_t>(utf8Stride(c), value.size() - i);
        if (value[i] == '\n') {
            lines.push_back(std::move(row));
            row.clear(); used = 0; lastSpace = std::string::npos;
            i += 1;
            continue;
        }
        float const cell = glyphWidth(c);
        if (used + cell > width && !row.empty()) {
            if (lastSpace != std::string::npos) {

                lines.push_back(row.substr(0, lastSpace));
                row = row.substr(lastSpace + 1);
                used = textWidth(row);
                lastSpace = std::string::npos;
            } else {

                lines.push_back(std::move(row));
                row.clear(); used = 0; lastSpace = std::string::npos;
            }
            continue;
        }
        if (c == ' ' || c == '\t') lastSpace = row.size();
        row.append(value, i, n);
        used += cell;
        i += n;
    }
    if (lines.size() < maxLines && !row.empty()) lines.push_back(std::move(row));
    if (lines.size() > maxLines) lines.resize(maxLines);
    return lines;
}

inline constexpr float javaNameScale = 9.f / 11.f;

inline constexpr float nameLineHeight = 13.f;

inline std::string clipLineWidth(std::string const& line, float width) {
    std::string out;
    float used = 0;
    for (std::size_t i = 0; i < line.size();) {
        auto c = static_cast<unsigned char>(line[i]);
        auto n = std::min<std::size_t>(utf8Stride(c), line.size() - i);
        float const cell = glyphWidth(c);
        if (used + cell > width + 1e-4f) break;
        out.append(line, i, n);
        used += cell;
        i += n;
    }
    return out;
}

inline void clippedTextLine(Painter& painter, UiRect box, std::string const& text, std::uint32_t color,
                            float scale, bool centered = true) {
    auto line = clipLineWidth(plainText(text), box.w);
    if (line.empty()) return;
    painter.push({box, color, std::move(line), scale, centered});
}

struct TooltipLine {
    std::string text;
    std::uint32_t color = 0xfff3efe0;
    std::string label;
};
struct Context {

    UiScene& scene;
    Painter& painter;
    Builder& builder;
    Metrics metrics;

    UiSnapshot const& data;
    PageId& page;
    float screenMouseX = -1, screenMouseY = -1;

    bool libraryPage = false, awaitingBrowse = false;
    LibraryPreview const* candidate = nullptr;
    std::vector<std::string> const& clips;
    Json const& language;
    Json const& metadata;
    std::string const& modelName;

    std::string& currentPack;
    std::vector<std::pair<std::string, std::size_t>>& categories;
    std::string& formButton;
    std::string& formAction;
    std::string& search;
    std::string& previewClip;
    std::string& bindingRoute;
    bool& searchFocused;
    bool& favoritesOnly;
    bool authorizedOnly;
    bool& observersOpen;
    std::size_t& listPage;
    std::size_t& lastListPage;
    std::size_t& texturePage;
    std::size_t& lastTexturePage;
    std::size_t& textureCardPage;
    std::size_t& lastTextureCardPage;
    std::size_t& previewPage;
    std::size_t& infoPage;
    std::size_t& playerPage;
    std::size_t& formPage;
    std::size_t& radioPage;
    UiRect& wheelBounds;
    int& wheelHovered;
    PreviewCamera& previewCamera;
    std::optional<std::size_t> candidateTexture;
    bool previewGround;

    std::string& wheelConfig;
    float& wheelConfigScroll;
    float& wheelConfigMaxScroll;
    int& wheelConfigHovered;

    bool shiftDown = false;
    std::vector<TooltipLine> tooltipLines;
    UiRect tooltipAnchor{};

    void tooltip(UiRect anchor, std::string text) {
        if (!text.empty()) tooltip(anchor, std::vector<TooltipLine>{{std::move(text)}});
    }
    void tooltip(UiRect anchor, std::vector<TooltipLine> lines) {
        tooltipAnchor = anchor;
        tooltipLines = std::move(lines);
    }

    char const* tr(char const* zh, char const* en) const { return uiText(data.locale, zh, en); }
    std::string local(std::string const& key, std::string fallback = {}) const {
        return localizedModelText(language, data.locale, key, std::move(fallback));
    }

    void preview(UiRect r);

    void modelStage(UiRect r);
};
}
