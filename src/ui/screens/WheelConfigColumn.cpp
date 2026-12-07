
#include "WheelGeometry.h"
#include "ui/UiContext.h"
#include "ui/UiJson.h"
#include "ui/UiText.h"
#include "ui/rewrite/ScreenKit.h"
#include "ui/rewrite/WheelConfigColumn.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace ysm::ui::rewrite {
namespace {

constexpr float ox = designWidth / 2.f - 70.f;
constexpr float oy = designHeight / 2.f - 8.f;

constexpr float configRowWidth = 115.f;
constexpr float checkRowHeight = 12.f;
constexpr float checkRowAdvance = 14.f;
constexpr float sliderWidth = 115.f;
constexpr float sliderHeight = 15.f;
constexpr float sliderRowAdvance = 17.f;
constexpr float configStep = 50.f;
constexpr float scrollWidth = 28.f, scrollHeight = 60.f;
constexpr std::uint32_t groupFill = 0xef434242;

Json configFormsOf(ui::Context const& ctx, std::string const& button) {
    for (auto const& item : ui::buttons(ctx.data.descriptor))
        if (ui::str(item, "id") == button) return item.value("config_forms", Json::array());
    return Json::array();
}
std::string configKey(std::string const& button, std::size_t index, char const* suffix) {
    return "properties.extra_animation_buttons." + button + ".config_forms." + std::to_string(index) + suffix;
}

std::string javaDecimal(double value) {
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.2f", value);
    std::string text = buffer;
    while (!text.empty() && text.back() == '0') text.pop_back();
    if (!text.empty() && text.back() == '.') text.pop_back();
    if (text == "-0") text = "0";
    return text;
}

std::string rangeLabel(ui::Context& ctx, std::string const& title, double value) {
    return title + ctx.tr("：", ": ") + javaDecimal(value);
}
std::vector<std::string> radioNames(Json const& form) {
    std::vector<std::string> names;
    auto const& labels = form.value("labels", Json::object());
    if (labels.is_object()) {
        for (auto it = labels.begin(); it != labels.end(); ++it) names.push_back(it.key());
    } else if (labels.is_array()) {
        for (auto const& item : labels) names.push_back(ui::str(item, "name"));
    }
    return names;
}

int radioColumns(ui::Context& ctx, std::string const& button, std::size_t index, std::vector<std::string> const& names) {
    int widest = 0;
    for (std::size_t i = 0; i < names.size(); ++i) {
        auto label = ctx.local(configKey(button, index, ".labels.") + std::to_string(i),
                               names[i]);
        widest = std::max(widest, static_cast<int>(std::lround(javaWidth(label))) + 16);
    }
    if (widest == 0) widest = 115;
    return std::max(1, 115 / widest);
}
float radioGroupHeight(std::size_t count, int columns) {
    return static_cast<float>((static_cast<int>(count) - 1) / columns + 1) * 14.f + 14.f;
}

void drawCheckRow(ui::Context& ctx, std::string const& button, Json const& form, std::size_t index, float y) {
    auto& painter = ctx.painter;
    std::string const route = button + "/" + std::to_string(index);
    bool const checked = ctx.data.values.value(route, 0.) != 0;
    bool const hovered = ctx.builder.hovered({ox + wheelConfigLeft, oy + y, configRowWidth, checkRowHeight});

    blit(painter, rouletteTexture(), {ox + wheelConfigLeft, oy + y, configRowWidth, checkRowHeight},
             sheetUv(256.f, checked ? 128.f : 0.f, hovered ? 12.f : 0.f, configRowWidth, checkRowHeight));
    auto const label = ctx.local(configKey(button, index, ".title"), ui::str(form, "title"));
    javaText(painter, ox + wheelConfigLeft + 14, oy + y + 2, configRowWidth - 15, label, textWhite);
    ctx.builder.hit({ox + wheelConfigLeft, oy + y, configRowWidth, checkRowHeight}, "value:" + route + ":toggle");
}

void drawRangeRow(ui::Context& ctx, std::string const& button, Json const& form, std::size_t index, float y) {
    auto& painter = ctx.painter;
    std::string const route = button + "/" + std::to_string(index);
    double const value = ctx.data.values.value(route, 0.);
    double const lo = form.value("min", 0.), hi = form.value("max", 100.);
    double const step = form.value("step", 0.);
    float const fraction =
        hi > lo ? static_cast<float>(std::clamp((value - lo) / (hi - lo), 0.0, 1.0)) : 0.f;
    UiRect const track{ox + wheelConfigLeft, oy + y, sliderWidth, sliderHeight};
    bool const hovered = ctx.builder.hovered(track);
    auto const& texture = rouletteTexture();

    nineSlice(painter, texture, track, 0, (ctx.builder.focus == "range:" + route ? 44.f : 24.f), 200, 15, 256,
                  2, 3, 2, 2);
    float const handleX = track.x + static_cast<float>(std::lround(value >= 0 && hi != lo ? fraction * (sliderWidth - 8) : 0));

    nineSlice(painter, texture, {handleX, track.y, 8, sliderHeight}, 0, hovered ? 64.f : 84.f, 200, 15, 256,
                  2, 3, 2, 2);
    auto const title = ctx.local(configKey(button, index, ".title"), ui::str(form, "title"));
    javaCentered(painter, track.x + track.w / 2, track.y + 4, track.w - 4, rangeLabel(ctx, title, value),
                     textWhite);

    std::string const id = "range:" + route;
    ctx.builder.hit(track, id);
    ctx.builder.ranges.push_back({track, id, route, lo, hi, step, false});
}

void drawRadioGroup(ui::Context& ctx, std::string const& button, Json const& form, std::size_t index, float y) {
    auto& painter = ctx.painter;
    std::string const route = button + "/" + std::to_string(index);
    auto const names = radioNames(form);
    if (names.empty()) return;
    int const columns = radioColumns(ctx, button, index, names);
    float const height = radioGroupHeight(names.size(), columns);

    rawBox(painter, {ox + wheelConfigLeft, oy + y, configRowWidth, height}, groupFill);
    ctx.builder.hit({ox + wheelConfigLeft, oy + y, configRowWidth, 14}, "form_title");
    auto const title = ctx.local(configKey(button, index, ".title"), ui::str(form, "title"));
    javaCentered(painter, ox + wheelConfigLeft + configRowWidth / 2, oy + y + 4, configRowWidth - 4, title,
                     textWhite);
    int const selected = static_cast<int>(std::lround(ctx.data.values.value(route, 0.)));
    int const cellWidth = static_cast<int>(std::lround(110.f / static_cast<float>(columns)));
    for (std::size_t i = 0; i < names.size(); ++i) {
        float const cellX = ox + wheelConfigLeft + 2.f +
                            static_cast<float>(cellWidth) * static_cast<float>(i % static_cast<std::size_t>(columns));
        float const cellY = oy + y + 14.f +
                            14.f * static_cast<float>(i / static_cast<std::size_t>(columns));
        bool const checked = static_cast<int>(i) == selected;
        bool const hovered = ctx.builder.hovered({cellX, cellY, static_cast<float>(cellWidth), checkRowHeight});
        blit(painter, rouletteTexture(), {cellX, cellY, static_cast<float>(cellWidth), checkRowHeight},
                 sheetUv(256.f, checked ? 128.f : 0.f, hovered ? 12.f : 0.f,
                             static_cast<float>(cellWidth), checkRowHeight));
        auto const label = ctx.local(configKey(button, index, ".labels.") + std::to_string(i), names[i]);
        javaText(painter, cellX + 14, cellY + 2, static_cast<float>(cellWidth) - 15, label, textWhite);
        ctx.builder.hit({cellX, cellY, static_cast<float>(cellWidth), checkRowHeight},
                        "value:" + route + ":label" + std::to_string(i));
    }
}

float configRowHeight(ui::Context& ctx, std::string const& button, Json const& form, std::size_t index) {
    auto const type = ui::str(form, "type");
    if (type == "checkbox") return checkRowHeight;
    if (type == "range") return sliderHeight;
    if (type == "radio") return radioGroupHeight(radioNames(form).size(), radioColumns(ctx, button, index, radioNames(form)));
    return 0.f;
}
float configRowAdvance(ui::Context& ctx, std::string const& button, Json const& form, std::size_t index) {
    auto const type = ui::str(form, "type");
    if (type == "checkbox") return checkRowAdvance;
    if (type == "range") return sliderRowAdvance;
    if (type == "radio") return configRowHeight(ctx, button, form, index) + 3.f;
    return 0.f;
}

void drawConfigColumnImpl(ui::Context& ctx) {
    auto const forms = configFormsOf(ctx, ctx.wheelConfig);
    float offset = wheelConfigTop;
    for (std::size_t i = 0; i < forms.size(); ++i) offset += configRowAdvance(ctx, ctx.wheelConfig, forms[i], i);
    ctx.wheelConfigMaxScroll = std::max(0.f, offset - wheelConfigBottom);
    ctx.wheelConfigScroll = std::clamp(ctx.wheelConfigScroll, 0.f, ctx.wheelConfigMaxScroll);
    bool const canUp = ctx.wheelConfigScroll > 0.f;
    bool const canDown = ctx.wheelConfigScroll < ctx.wheelConfigMaxScroll;
    flatButton(ctx, {ox + 242, oy + wheelConfigTop, scrollWidth, scrollHeight}, "\u2191",
                   "wheel_config_up", canUp);
    flatButton(ctx, {ox + 242, oy + 50, scrollWidth, scrollHeight}, "\u2193", "wheel_config_down",
                   canDown);
    float y = wheelConfigTop - ctx.wheelConfigScroll;
    for (std::size_t i = 0; i < forms.size(); ++i) {
        float const rowY = y;
        float const rowHeight = configRowHeight(ctx, ctx.wheelConfig, forms[i], i);
        y += configRowAdvance(ctx, ctx.wheelConfig, forms[i], i);

        if (rowY + rowHeight <= wheelConfigTop || rowY >= wheelConfigBottom) continue;
        UiRect row{ox + wheelConfigLeft, oy + rowY, configRowWidth, rowHeight};
        auto const firstPaint = ctx.scene.paint.size(), firstHit = ctx.builder.hits.size(), firstRange = ctx.builder.ranges.size();
        auto clip = [](UiRect& rect) {
            auto const bottom = std::min(rect.y + rect.h, oy + wheelConfigBottom);
            rect.y = std::max(rect.y, oy + wheelConfigTop);
            rect.h = std::max(0.f, bottom - rect.y);
        };
        clip(row);
        if (ctx.builder.hovered(row))
            ctx.tooltip(row, ctx.local(configKey(ctx.wheelConfig, i, ".description"), ui::str(forms[i], "description")));
        auto const type = ui::str(forms[i], "type");
        if (type == "checkbox") drawCheckRow(ctx, ctx.wheelConfig, forms[i], i, rowY);
        else if (type == "range") drawRangeRow(ctx, ctx.wheelConfig, forms[i], i, rowY);
        else if (type == "radio") drawRadioGroup(ctx, ctx.wheelConfig, forms[i], i, rowY);
        if (rowY >= wheelConfigTop && rowY + rowHeight <= wheelConfigBottom) continue;
        // Clip hits along with pixels, so partially scrolled controls cannot accept clicks outside the column.
        for (auto j = firstHit; j < ctx.builder.hits.size(); ++j) clip(ctx.builder.hits[j].rect);
        for (auto j = firstRange; j < ctx.builder.ranges.size(); ++j) clip(ctx.builder.ranges[j].rect);
        for (auto j = firstPaint; j < ctx.scene.paint.size(); ++j) {
            auto& item = ctx.scene.paint[j];
            auto original = item.rect;
            clip(item.rect);
            if (original.h <= 0 || item.rect.h == original.h) continue;
            if (!item.text.empty()) { item.text.clear(); item.color = 0; }
            if (item.image) {
                float v = item.uv[1], span = item.uv[3] - v;
                item.uv[1] = v + span * (item.rect.y - original.y) / original.h;
                item.uv[3] = item.uv[1] + span * item.rect.h / original.h;
            }
        }
    }
}

}

void drawWheelConfigColumn(Context& ctx) { drawConfigColumnImpl(ctx); }
}
