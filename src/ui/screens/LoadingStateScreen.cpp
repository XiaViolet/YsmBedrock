#include "YsmUi.h"
#include "ui/rewrite/ScreenKit.h"

namespace ysm {
void YsmUi::updateLoading(ModelLoadProgress progress, Json const& settings, std::string const& locale) {
    if (settings.value("disable_loading_state_screen", false)) progress = {};
    int const position = std::clamp(settings.value("hud_loading_state_position", settings.value("loading_state_position", 0)), 0, 5);
    if (progress != loadingState || position != loadingPosition || locale != loadingLocale) {
        loadingState = progress;
        loadingPosition = position;
        loadingLocale = locale;
        sceneDirty = true;
    }
}

void YsmUi::drawLoadingOverlay(UiScene& scene, float width, float height) const {
    if (!showsLoading() || width <= 0 || height <= 0) return;
    namespace rw = ui::rewrite;
    struct Caption { char const* zh; char const* en; std::uint32_t color; };
    constexpr Caption captions[] = {
        {"", "", 0}, {"正在扫描模型库", "Scanning model library", 0xffff55ff},
        {"正在加载模型", "Loading model", 0xff55ff55}, {"正在下载模型", "Downloading model", 0xff55ff55},
        {"正在校验模型", "Verifying model", 0xffffaa00}, {"正在准备模型", "Preparing model", 0xff55ff55},
        {"正在应用模型", "Applying model", 0xffffaa00}
    };
    auto const& caption = captions[loadingState.phase];
    std::string text = uiText(loadingLocale, caption.zh, caption.en);
    auto fraction = loadingState.total ? std::min(1., double(loadingState.completed) / loadingState.total) : 0.;
    if (loadingState.total) text += " " + std::to_string(static_cast<int>(fraction * 100)) + "%";
    float const inset = std::min(10.f, width / 8);
    auto x = [&](float w) {
        switch (loadingPosition % 3) {
        case 0: return inset;
        case 1: return (width - w) / 2;
        default: return width - inset - w;
        }
    };
    // Java raises the bottom-center notification to clear the cross-platform hotbar.
    float const y = std::clamp(loadingPosition < 3 ? 10.f : height - (loadingPosition == 4 ? 85.f : 30.f),
                               0.f, std::max(0.f, height - 22.f));
    // The Bedrock font atlas rounds glyph extents differently from Java, especially for CJK at low HUD scales.
    // Leave room for its final glyph and the percentage suffix before anchoring the label.
    float const prefixWidth = rw::javaWidth("[YSM] ");
    float const estimated = prefixWidth + rw::javaWidth(text);
    float const textWidth = std::min(width - 2 * inset, estimated + std::max(12.f, estimated * .15f));
    auto const first = scene.paint.size();
    ui::Painter painter{scene};
    rw::paintText(painter, {x(textWidth), y, prefixWidth + 2, rw::textHeight}, "[YSM] ", 0xffffffff, false);
    rw::paintText(painter, {x(textWidth) + prefixWidth, y, std::max(1.f, textWidth - prefixWidth), rw::textHeight},
                  text, caption.color, false);
    if (loadingState.total && height >= 22.f) {
        float const barWidth = std::min(150.f, width - 2 * inset);
        rw::rawBox(painter, {x(barWidth), y + 12, barWidth, 10}, 0xff555555);
        rw::rawBox(painter, {x(barWidth), y + 12, static_cast<float>(std::floor(barWidth * fraction)), 10}, 0xff00ff00);
    }
    scene.overlayStart = std::min(scene.overlayStart, first);
    for (auto i = first; i < scene.paint.size(); ++i) scene.paint[i].overlay = true;
}
}
