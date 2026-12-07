
#include "ModelLocalization.h"
#include "WheelGeometry.h"
#include "YsmUi.h"
#include "ui/UiContext.h"
#include "ui/UiJson.h"
#include "ui/UiText.h"
#include "ui/UiWheel.h"
#include "ui/rewrite/ScreenKit.h"
#include "ui/rewrite/WheelConfigColumn.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace ysm {
namespace {
namespace rw = ui::rewrite;

constexpr float ox = ui::designWidth / 2.f - 70.f;
constexpr float oy = ui::designHeight / 2.f - 8.f;
constexpr float pi = 3.14159265f;
constexpr int slots = 8;
constexpr float sectorSpan = 2.f * pi / slots;
constexpr float sectorGap = pi / 90.f;

constexpr float textRadius = 65.f;
constexpr float gearRadius = 35.f;
constexpr float wrapWidth = 50.f;
constexpr float lineHeight = 9.f;

constexpr std::uint32_t sectorNormal = 0x90000000;
constexpr std::uint32_t sectorHover = 0xf0ffb100;
constexpr std::uint32_t configRing = 0x7000ceff;
constexpr std::uint32_t configHover = 0xf000ceff;

constexpr std::uint32_t textCream = 0xfff3efe0;
constexpr std::uint32_t textRed = 0xffff5555;
constexpr std::uint32_t keyYellow = 0xffffff55;
constexpr std::uint32_t pathWhite = 0xffffffff;
constexpr std::uint32_t pageAqua = 0xff55ffff;
constexpr std::uint32_t gearGold = 0xffffaa00;
constexpr std::uint32_t plateTop = 0x00000000;
constexpr std::uint32_t plateBottom = 0xcf000000;
constexpr std::uint32_t groupFill = 0xef434242;

constexpr float configLeft = 125.f;
constexpr float configTop = -46.f;
constexpr float configBottom = 110.f;
constexpr float configStep = 50.f;
constexpr float configScrollWidth = 28.f, configScrollHeight = 60.f;
constexpr float configRowWidth = 115.f;
constexpr float sliderWidth = 115.f, sliderHeight = 15.f;
constexpr float checkRowHeight = 12.f;
constexpr float sliderRowAdvance = 17.f;
constexpr float checkRowAdvance = 14.f;

int sectorAt(float dx, float dy) {
    if (dx == 0 && dy == 0) return -1;
    float angle = std::atan2(dy, dx);
    if (angle < 0) angle += 2.f * pi;
    float const cell = std::floor(angle / sectorSpan);
    float const local = angle - cell * sectorSpan;
    return local > sectorGap && local < sectorSpan - sectorGap ? static_cast<int>(cell) % slots : -1;
}

bool isClassify(ui::WheelEntry const& entry) { return entry.key.starts_with('#'); }
bool hasConfig(ui::WheelEntry const& entry) { return !entry.form.empty(); }

void fan(ui::Context& ctx, int slot, float inner, float outer, std::uint32_t color) {
    float const radius = std::max(inner, outer);
    ctx.scene.paint.push_back(
        {{ox - radius, oy - radius, radius * 2, radius * 2}, color, {}, 1, false, inner, slot});
    ctx.scene.paint.back().rawColor = true;
}

void drawSectors(ui::Context& ctx, std::vector<ui::WheelEntry> const& entries, std::size_t page, int outerHover,
                 int innerHover) {
    int const visible = std::min<int>(slots, static_cast<int>(entries.size()) -
                                                static_cast<int>(page * static_cast<std::size_t>(slots)));
    for (int i = 0; i < visible; ++i) {
        auto const& entry = entries[page * static_cast<std::size_t>(slots) + static_cast<std::size_t>(i)];
        bool const configurable = hasConfig(entry);
        bool const outer = i == outerHover;
        bool const inner = i == innerHover;
        if (outer) {
            if (configurable) {
                fan(ctx, i, 50.f, 115.f, sectorHover);
                fan(ctx, i, 25.f, 50.f, sectorNormal);
            } else {
                fan(ctx, i, 25.f, 115.f, sectorHover);
            }
        } else {
            fan(ctx, i, 25.f, 105.f, sectorNormal);
        }
        if (!configurable) continue;
        if (inner) fan(ctx, i, 15.f, 50.f, configHover);
        else fan(ctx, i, 25.f, 50.f, configRing);
    }
}

void keyHint(ui::Context& ctx, float centerX, float y, int slot) {
    auto& painter = ctx.painter;
    std::string const key = std::to_string(slot + 1);
    std::string const open = "[ ", close = " ]";
    float const wOpen = rw::javaWidth(open), wKey = rw::javaWidth(key), wClose = rw::javaWidth(close);
    float x = centerX - (wOpen + wKey + wClose) / 2;
    rw::javaText(painter, x, y, wOpen + 1, open, keyYellow);
    rw::javaText(painter, x + wOpen, y, wKey + 1, key, textCream);
    rw::javaText(painter, x + wOpen + wKey, y, wClose + 1, close, textCream);
}

void drawSectorText(ui::Context& ctx, std::vector<ui::WheelEntry> const& entries, std::size_t page, bool root) {
    auto& painter = ctx.painter;
    int const visible = std::min<int>(slots, static_cast<int>(entries.size()) -
                                                static_cast<int>(page * static_cast<std::size_t>(slots)));
    for (int i = 0; i < visible; ++i) {
        std::size_t const index = page * static_cast<std::size_t>(slots) + static_cast<std::size_t>(i);
        auto const& entry = entries[index];
        float const angle = sectorSpan * static_cast<float>(i) + sectorSpan / 2;

        int const centerX = static_cast<int>(ox + textRadius * std::cos(angle));
        int const baseY = static_cast<int>(oy + textRadius * std::sin(angle) - 4.5f);
        if (hasConfig(entry)) {

            int const gearX = static_cast<int>(ox + gearRadius * std::cos(angle));
            int const gearY = static_cast<int>(oy + gearRadius * std::sin(angle) - 4.5f);
            rw::javaCentered(painter, static_cast<float>(gearX), static_cast<float>(gearY), 20.f, "\u2699", gearGold);
        }
        if (!entry.label.empty()) {

            auto const lines = ui::splitJavaLines(entry.label, wrapWidth, 4);
            float y = static_cast<float>(baseY) - static_cast<float>(lines.size()) * lineHeight + 2.f;
            if (!root) y += lineHeight;
            std::uint32_t const color = isClassify(entry) ? textRed : textCream;
            for (auto const& line : lines) {
                if (!line.empty()) rw::javaCentered(painter, static_cast<float>(centerX), y, wrapWidth, line, color);
                y += lineHeight;
            }
        } else {

            rw::javaCentered(painter, static_cast<float>(centerX), static_cast<float>(baseY) - 8, wrapWidth,
                             std::to_string(index), textCream);
        }

        if (root) keyHint(ctx, static_cast<float>(centerX), static_cast<float>(baseY) + 4.f, i);
    }
}

std::string pathText(ui::Context const& ctx) {
    std::string joined;
    for (std::size_t n = 1; n < ctx.categories.size(); ++n) joined += " > " + ctx.categories[n].first;
    return ctx.tr("路径：根目录", "Path: root") + joined;
}

void wheelButton(ui::Context& ctx, UiRect rect, std::string const& text, std::string const& action, bool active = false) {
    auto const hover = active || ctx.builder.hovered(rect);
    rw::nineSlice(ctx.painter, rw::rouletteTexture(), rect, 0, hover ? 64.f : 24.f, 200, 15, 256, 2, 3, 2, 2);
    rw::javaCentered(ctx.painter, rect.x + rect.w / 2, rw::scrollingTextY(rect.y, rect.h), rect.w - 2, text, textCream);
    ctx.builder.hit(rect, action);
}

void drawLockButton(ui::Context& ctx) {
    bool const locked = ctx.data.settings.value("movement_lock", false);
    auto const on = ctx.tr("锁定：开", "Lock: On");
    auto const off = ctx.tr("锁定：关", "Lock: Off");
    float const width = std::max(48.f, std::max(rw::javaWidth(on), rw::javaWidth(off)) + 4.f);
    wheelButton(ctx, {ox - width / 2, oy - 10, width, 20}, locked ? on : off, "setting:movement_lock", locked);
}

}

void YsmUi::buildWheelPage(ui::Context& ctx) {
    auto const& data = ctx.data;

    if (data.enabled) {
        float const left = std::max(-48.f, 8.f - ctx.metrics.ox / ctx.metrics.scale);
        ctx.scene.preview = UiRect{left, 66.f, 258.f - left, 400.f};
        ctx.scene.previewCamera = ctx.previewCamera;
        ctx.scene.animatePreview = true;
        ctx.scene.livePlayerPreview = true;
    }
    auto entries = ui::wheelEntries(data, ctx.categories.back().first);
    auto const pages = entries.empty() ? std::size_t{1} : (entries.size() - 1) / ui::wheelSlots + 1;
    auto& page = ctx.categories.back().second;
    if (page >= pages) page = 0;

    float const dx = ctx.metrics.mouseX - ox, dy = ctx.metrics.mouseY - oy;
    float const distance = std::hypot(dx, dy);
    int const slot = distance > 20.f && distance < 100.f ? sectorAt(dx, dy) : -1;
    auto const index = page * ui::wheelSlots + static_cast<std::size_t>(slot < 0 ? 0 : slot);
    bool const exists = slot >= 0 && index < entries.size();
    int const outerHover = exists && distance > 50.f && distance < 100.f ? slot : -1;
    int const innerHover = exists && distance > 20.f && distance < 50.f && hasConfig(entries[index]) ? slot : -1;
    ctx.wheelHovered = outerHover;
    ctx.wheelConfigHovered = innerHover;
    bool const root = page == 0 && ctx.categories.size() == 1;

    rw::javaCentered(ctx.painter, ox + 195, oy - 100, 300, pathText(ctx), pathWhite);
    drawSectors(ctx, entries, page, outerHover, innerHover);
    drawSectorText(ctx, entries, page, root);

    rw::verticalGradient(ctx.painter, {ox + 157, oy - 87, 81, 15}, plateTop, plateBottom);
    rw::javaCentered(ctx.painter, ox + 197, oy - 83, 81,
                     std::to_string(page + 1) + "/" + std::to_string(pages), pageAqua);
    wheelButton(ctx, {ox + 125, oy - 102, 30, 30}, "<", "wheel_prev");
    wheelButton(ctx, {ox + 240, oy - 102, 30, 30}, ">", "wheel_next");
    rw::flatButton(ctx, {ox + 125, oy - 70, 145, 22}, ctx.tr("返回", "Return"), "back");
    drawLockButton(ctx);

    if (outerHover >= 0 || innerHover >= 0)
        ctx.tooltip({ctx.metrics.mouseX, ctx.metrics.mouseY, 0, 8}, entries[index].description);
    if (!ctx.wheelConfig.empty()) rw::drawWheelConfigColumn(ctx);
}
}
