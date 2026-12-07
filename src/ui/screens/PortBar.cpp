
#include "YsmUi.h"
#include "ui/UiContext.h"
#include "ui/UiJava.h"
#include "ui/screens/PortBar.h"
#include <algorithm>
#include <string>

namespace ysm {
namespace {
namespace j = ui::java;

constexpr float padding = 12.f;
constexpr float columnGap = 8.f;
constexpr float columnWidth = (ui::other_settings::width - 2.f * padding - columnGap) / 2.f;
constexpr float buttonHeight = 18.f;
constexpr float rowPitch = 22.f;
constexpr float backWidth = 80.f;
constexpr float headerGap = 6.f;
constexpr float scaleLabelWidth = 48.f;
constexpr float scaleTrackWidth = 108.f;
constexpr float scaleValueWidth = 36.f;
constexpr float scaleGap = 3.f;

void scalingRow(ui::Context& ctx, float x, float y) {
    int const scale = std::clamp(ctx.data.settings.value("ui_scale", ui::uiScaleDefault),
                                 ui::uiScaleMin, ui::uiScaleMax);
    j::text(ctx, {x, y + 4.f, scaleLabelWidth, j::javaLineHeight}, ctx.tr("界面缩放", "UI scale"), j::textColor);
    float const trackX = x + scaleLabelWidth + scaleGap;
    j::slider(ctx, {trackX, y, scaleTrackWidth, buttonHeight}, "ui_scale", ui::uiScaleMin, ui::uiScaleMax,
              1, true, std::string{});
    j::text(ctx, {trackX + scaleTrackWidth + scaleGap, y + 4.f, scaleValueWidth, j::javaLineHeight},
            std::to_string(scale) + "%", j::textColor);
}

void qualityRow(ui::Context& ctx, float x, float y) {
    int const quality = std::clamp(ctx.data.settings.value("preview_quality", 1), 0, 2);
    static constexpr char const* zh[] = {"流畅", "标准", "高清"};
    static constexpr char const* en[] = {"Fast", "Normal", "High"};
    j::flatButton(ctx, {x, y, columnWidth, buttonHeight},
                  std::string(ctx.tr("预览质量:", "Preview Quality: ")) + ctx.tr(zh[quality], en[quality]),
                  "cycle:preview_quality");
}

void adjustHudButton(ui::Context& ctx, float x, float y, bool enabled) {
    UiRect const rect{x, y, columnWidth, buttonHeight};
    auto const* text = ctx.tr("调整 HUD 小窗", "Adjust HUD avatar");
    if (enabled) {
        j::flatButton(ctx, rect, text, "hud_edit");
        return;
    }
    j::fill(ctx, rect, j::buttonFill);
    j::text(ctx, {x + 2.f, y + (buttonHeight - j::javaLineHeight) / 2.f, columnWidth - 4.f, j::javaLineHeight},
            text, j::muted, 1.f, true);
}

void bindingRow(ui::Context& ctx, float x, float y, char const* route, char const* zh, char const* en) {
    auto const it = ctx.data.settings.find(route);
    bool const capturing = ctx.bindingRoute == route;
    std::string const chord = capturing ? ctx.tr("请按键（Esc 取消）", "Press a key (Esc cancels)")
        : it != ctx.data.settings.end() && it->is_string() ? it->get<std::string>() : "?";
    j::flatButton(ctx, {x, y, columnWidth, buttonHeight}, std::string(ctx.tr(zh, en)) + " " + chord,
                  std::string("bind:") + route, capturing);
}
}

void YsmUi::buildOtherSettingsPage(ui::Context& ctx) {
    constexpr float width = ui::other_settings::width, height = ui::other_settings::height;
    constexpr float left = (ui::designWidth - width) / 2.f, top = (ui::designHeight - height) / 2.f;
    constexpr float x0 = left + padding, x1 = x0 + columnWidth + columnGap;
    constexpr float headerY = top + padding, y0 = headerY + buttonHeight + headerGap;
    j::fill(ctx, {left, top, width, height}, j::panel);
    j::hoverBorder1(ctx, {left, top, width, height}, j::checkboxBorder);
    j::flatButton(ctx, {x0, headerY, backWidth, buttonHeight}, ctx.tr("返回", "Return"), "back");
    auto const& title = ui::pageText(Page::OtherSettings);
    j::text(ctx, {left + width / 2.f - backWidth, headerY + 4.f, 2.f * backWidth, j::javaLineHeight},
            ctx.tr(title.zhTitle, title.enTitle), j::textColor, 1.f, true);

    bool const avatar = ctx.data.settings.value("show_hud_avatar", false);
    scalingRow(ctx, x0, y0);
    qualityRow(ctx, x1, y0);
    j::checkbox(ctx, x0, y0 + rowPitch, ctx.tr("显示调试信息", "Show debug info"), "setting:debug_overlay",
                ctx.data.settings.value("debug_overlay", false), columnWidth);
    j::checkbox(ctx, x1, y0 + rowPitch, ctx.tr("只看收藏", "Favorites only"), "favorite_filter",
                ctx.favoritesOnly, columnWidth);
    j::checkbox(ctx, x0, y0 + rowPitch * 2.f, ctx.tr("显示 HUD 纸娃娃", "Show HUD avatar"), "setting:show_hud_avatar",
                avatar, columnWidth);
    adjustHudButton(ctx, x1, y0 + rowPitch * 2.f, avatar && ctx.data.enabled && !ctx.data.settings.value("disable_player_render", false));
    auto const fps = ctx.data.settings.value("hud_fps", 60);
    j::slider(ctx, {x0, y0 + rowPitch * 5.f, columnWidth, buttonHeight}, "hud_fps", 5, 60, 1, true,
              std::string(ctx.tr("纸娃娃帧率  ", "HUD FPS  ")) + std::to_string(fps));
    j::flatButton(ctx, {x1, y0 + rowPitch * 5.f, columnWidth, buttonHeight},
                  ctx.tr("选择源文件夹", "Select source folder"), "import_folder");
    bindingRow(ctx, x0, y0 + rowPitch * 3.f, "key_model_menu", "模型库按键:", "Model menu:");
    bindingRow(ctx, x1, y0 + rowPitch * 3.f, "key_roulette", "转盘按键:", "Roulette:");
    j::flatButton(ctx, {x0, y0 + rowPitch * 4.f, columnWidth, buttonHeight},
                  ctx.tr("导入模型文件", "Import model file"), "import_file");
    j::flatButton(ctx, {x1, y0 + rowPitch * 4.f, columnWidth, buttonHeight},
                  ctx.tr("重置预览相机", "Reset preview camera"), "reset_preview");
}
}
