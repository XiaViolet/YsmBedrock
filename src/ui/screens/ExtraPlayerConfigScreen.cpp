#include "YsmUi.h"
#include "ui/UiJava.h"

namespace ysm {
void YsmUi::buildExtraPlayerConfigPage(ui::Context& ctx) {
    namespace j = ui::java;
    constexpr UiRect panel{250, 156, 420, 228};
    constexpr UiRect viewport{260, 208, 178, 104};
    j::panelBox(ctx, panel);
    j::flatButton(ctx, {260, 162, 75, 18}, ctx.tr("返回", "Return"), "back");
    j::centeredText(ctx, {353, 167, 237, 12}, ctx.tr("纸娃娃设置", "HUD avatar settings"), j::textColor);
    auto const& settings = ctx.data.settings;
    j::checkbox(ctx, 260, 183, ctx.tr("显示 HUD 纸娃娃", "Show HUD avatar"), "setting:show_hud_avatar",
                settings.value("show_hud_avatar", false), 188);
    j::fill(ctx, viewport, 0xff333333);
    auto preview = hudRect(viewport.w, viewport.h);
    preview.x += viewport.x;
    preview.y += viewport.y;
    j::hoverBorder1(ctx, preview, j::muted);
    if (ctx.data.enabled) {
        ctx.scene.preview = preview;
        ctx.scene.previewCamera = PreviewCamera{settings.value("hud_yaw", 50) * 3.6f - 180.f, 0};
        ctx.scene.livePlayerPreview = ctx.scene.animatePreview = true;
    }
    struct Slider { char const* key; char const* zh; char const* en; int min; int initial; int max; };
    constexpr Slider sliders[] = {
        {"hud_x", "水平位置", "Horizontal", 0, 12, 100}, {"hud_y", "垂直位置", "Vertical", 0, 82, 100},
        {"hud_size", "尺寸", "Size", 10, 40, 100}, {"hud_yaw", "角度", "Angle", 0, 50, 100},
        {"hud_fps", "纸娃娃帧率", "HUD FPS", 5, 60, 60},
    };
    float y = 186;
    for (auto const& slider : sliders) {
        auto const value = settings.value(slider.key, slider.initial);
        auto const display = std::string_view(slider.key) == "hud_yaw"
            ? std::to_string(std::lround(value * 3.6 - 180)) + "°" : std::to_string(value);
        j::slider(ctx, {450, y, 208, 18}, slider.key, slider.min, slider.max, 1, true,
                  std::string(ctx.tr(slider.zh, slider.en)) + "  " + display);
        y += 24;
    }
    bool const editable = ctx.data.enabled && settings.value("show_hud_avatar", false) && !settings.value("disable_player_render", false);
    UiRect edit{260, 324, 178, 20};
    if (editable) j::flatButton(ctx, edit, ctx.tr("屏幕上直接调整", "Adjust on screen"), "hud_edit");
    else {
        j::fill(ctx, edit, j::buttonFill);
        j::centeredText(ctx, {edit.x, edit.y + 5, edit.w, 12}, ctx.tr("屏幕上直接调整", "Adjust on screen"), j::muted);
        if (ctx.builder.hovered(edit)) ctx.tooltip(edit, ctx.tr("请启用模型、额外玩家渲染和纸娃娃",
                                                              "Enable the model, extra player rendering and HUD avatar"));
    }
    j::text(ctx, {260, 359, 398, 12}, ctx.tr("拖动定位，滚轮缩放，点击空白处完成", "Drag to move, scroll to resize, click outside to finish"), j::muted);
}
}
