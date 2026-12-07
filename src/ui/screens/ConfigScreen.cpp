
#include "YsmUi.h"
#include "ui/UiContext.h"
#include "ui/UiJava.h"
#include <algorithm>
#include <cstddef>
#include <iterator>
#include <string>

namespace ysm {
namespace {
namespace j = ui::java;

constexpr float left = (ui::designWidth - 420.f) / 2.f;
constexpr float top = 137.5f;
constexpr float rowHeight = 18.f;
constexpr float sliderWidth = 320.f;
constexpr float checkPitch = 22.f;
constexpr float firstCheck = 45.f;
constexpr float positionTop = 264.f;

struct CheckSpec {
    char const* key;
    char const* zh;
    char const* en;
};
constexpr CheckSpec kChecks[] = {
    {"disable_self_model", "阻止渲染自身玩家模型", "Prevents rendering of self player's model"},
    {"disable_other_model", "阻止渲染其他玩家模型", "Prevents rendering of other player's model"},
    {"print_animation_roulette_msg", "是否显示轮盘动画播放信息", "Whether to print animation roulette play message"},
    {"disable_self_hands", "阻止渲染玩家自身手臂", "Prevents rendering of self player's hands"},
    {"disable_player_render", "禁用额外玩家渲染", "Disable extra player render"},
    {"disable_projectile_model", "阻止渲染自定义投掷物模型", "Prevents rendering of projectile model"},
    {"disable_vehicle_model", "阻止渲染自定义载具模型", "Prevents rendering of vehicle model"},
    {"disable_external_first_person_anim", "禁用其他模组第一人称动画", "Disable external first person animation."},
    {"disable_loading_state_screen", "禁用加载状态界面", "Disable loading state screen"},
    {"use_compatibility_renderer", "使用兼容渲染器", "Use compatibility renderer"},
};

constexpr char const* kPositions[] = {"TOP_LEFT", "TOP_CENTER", "TOP_RIGHT", "BOTTOM_LEFT", "BOTTOM_CENTER",
                                      "BOTTOM_RIGHT"};

bool checked(Json const& settings, char const* key) {
    if (std::string_view{key} == "disable_other_model")
        return settings.value(key, settings.value("disable_other_models", false));
    return settings.value(key, std::string_view{key} == "print_animation_roulette_msg");
}

int loadingPosition(Json const& settings) {
    int const persisted = settings.value("hud_loading_state_position", -1);
    int const index = persisted >= 0 ? persisted : settings.value("loading_state_position", 0);
    return std::clamp(index, 0, static_cast<int>(std::size(kPositions)) - 1);
}

void soundSlider(ui::Context& ctx) {
    UiRect const rect{left + 5.f, top + 24.f, sliderWidth, rowHeight};
    auto const value = std::clamp(static_cast<int>(ctx.data.settings.value("sound_volume", 100)), 0, 100);
    auto const label = std::string(ctx.tr("动画音量：", "Animation Sound Volume: ")) + std::to_string(value) + "%";
    j::slider(ctx, rect, "sound_volume", 0, 100, 1, true, label);
}

void loadingPositionRow(ui::Context& ctx) {
    UiRect const button{left + 5.f, top + positionTop, 100.f, 20.f};
    j::flatButton(ctx, button, kPositions[loadingPosition(ctx.data.settings)], "cycle:loading_state_position");
    j::textClipped(ctx, {left, top + positionTop, 420.f, 20.f}, left + 110.f, top + positionTop + 6.f,
                   ctx.tr("加载状态界面位置", "Loading state screen position"), 0xffffffff, 1.f, false, false);
}
}

void YsmUi::buildSettingsPage(ui::Context& ctx) {

    j::flatButton(ctx, {left + 5.f, top + 2.f, 80.f, rowHeight}, ctx.tr("返回", "Return"), "back");
    auto const& other = ui::pageText(Page::OtherSettings);
    j::flatButton(ctx, {left + 90.f, top + 2.f, 110.f, rowHeight}, ctx.tr(other.zhTitle, other.enTitle),
                  "other_settings");
    auto const& avatar = ui::pageText(Page::ExtraPlayerConfig);
    j::flatButton(ctx, {left + 205, top + 2, 125, rowHeight}, ctx.tr(avatar.zhTitle, avatar.enTitle), "extra_player_config");
    soundSlider(ctx);
    for (std::size_t i = 0; i < std::size(kChecks); ++i) {
        auto const& spec = kChecks[i];

        float const y = top + firstCheck + static_cast<float>(i) * checkPitch;
        auto const key = std::string_view(spec.key);
        if (key == "use_compatibility_renderer" || key == "disable_external_first_person_anim") {
            UiRect rect{left + 5.f, y, 400.f, j::checkboxSize};
            j::fill(ctx, {rect.x, y, j::checkboxSize, j::checkboxSize}, j::darkGray);
            j::text(ctx, {rect.x + j::checkboxTextX, y + 6, rect.w - j::checkboxTextX, j::javaLineHeight},
                    ctx.tr(spec.zh, spec.en), j::muted);
            ctx.builder.hit(rect, "unavailable");
            if (ctx.builder.hovered(rect)) ctx.tooltip(rect, ctx.tr("基岩版暂不适用", "Unavailable on Bedrock"));
            continue;
        }
        j::checkbox(ctx, left + 5.f, y, ctx.tr(spec.zh, spec.en),
                    "setting:" + std::string(spec.key), checked(ctx.data.settings, spec.key));
    }
    loadingPositionRow(ctx);
}
}
