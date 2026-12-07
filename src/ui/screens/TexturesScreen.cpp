
#include "YsmUi.h"
#include "ui/UiContext.h"
#include "ui/UiCatalogWorker.h"
#include "ui/UiText.h"
#include "ui/rewrite/ScreenKit.h"
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace ysm {
namespace {
namespace rw = ui::rewrite;

constexpr float ox = 250.f;
constexpr float oy = 152.f;

constexpr std::size_t listRows = 11;
constexpr std::size_t tileRows = 2, tileColumns = 2;
constexpr std::size_t tilesPerPage = tileRows * tileColumns;

struct ClipCaption { std::string_view id; char const* zh; char const* en; char const* zhDesc; char const* enDesc; };
constexpr ClipCaption captions[] = {
#include "ui/JavaClipCaptions.inc"
};

std::string animationText(ui::Context& ctx, std::string const& rawName, bool description) {
    auto name = rawName;
    std::replace(name.begin(), name.end(), ':', '.');
    auto found = std::lower_bound(std::begin(captions), std::end(captions), name,
        [](ClipCaption const& item, std::string_view key) { return item.id < key; });
    std::string fallback = description ? "" : rawName;
    if (found != std::end(captions) && found->id == name)
        fallback = description ? ctx.tr(found->zhDesc, found->enDesc) : ctx.tr(found->zh, found->en);
    return ctx.local("gui.yes_steve_model.texture.button." + name + (description ? ".desc" : ""), fallback);
}

std::string textureCardLabel(ui::Context& ctx, std::string const& name) {
    return ctx.local("files.player.texture." + name, name);
}

std::vector<std::string> textureNames(ui::Context const& ctx) {
    auto textures = ctx.candidate ? ctx.candidate->textures : ctx.data.textures;
    static std::string const placeholder = "\xE2\x80\x94\xE2\x80\x94";
    std::erase_if(textures, [](std::string const& name) { return name.starts_with(placeholder); });
    std::sort(textures.begin(), textures.end());
    return textures;
}

void animationList(ui::Context& ctx, std::vector<std::string> const& animations) {

    ctx.lastTexturePage = animations.empty() ? 0 : (animations.size() - 1) / listRows;
    ctx.texturePage = std::min(ctx.texturePage, ctx.lastTexturePage);
    for (std::size_t n = 0; n < listRows; ++n) {
        auto index = ctx.texturePage * listRows + n;
        if (index >= animations.size()) break;
        auto const& name = animations[index];

        UiRect const row{ox + 5, oy + 27 + 17.f * static_cast<float>(n), 80, 16};
        rw::flatButton(ctx, row, animationText(ctx, name, false), "clip:" + name);
        if (ctx.builder.hovered(row)) {
            auto desc = animationText(ctx, name, true);
            if (!desc.empty()) ctx.tooltip(row, desc + "\n" + name);
        }
    }

    rw::javaCentered(ctx.painter, ox + 5 + 40, oy + 218, 80,
                     std::to_string(ctx.texturePage + 1) + "/" + std::to_string(ctx.lastTexturePage + 1),
                     rw::textCream);

    rw::flatButton(ctx, {ox + 11, oy + 214, 16, 16}, "<", "prev");
    rw::flatButton(ctx, {ox + 63, oy + 214, 16, 16}, ">", "next");
}

void textureTiles(ui::Context& ctx, std::vector<std::string> const& textures) {
    auto& painter = ctx.painter;
    auto const pages = textures.empty() ? std::size_t{1} : (textures.size() - 1) / tilesPerPage + 1;

    ctx.lastTextureCardPage = pages - 1;
    auto const page = ctx.textureCardPage = std::min(ctx.textureCardPage, ctx.lastTextureCardPage);
    std::vector<UiCardAnimator::Card> frames;
    for (std::size_t n = 0; n < tilesPerPage; ++n) {
        auto index = page * tilesPerPage + n;
        if (index >= textures.size()) break;
        auto const& name = textures[index];

        UiRect const card{ox + 306 + 56.f * static_cast<float>(n % tileColumns),
                          oy + 5 + 104.f * static_cast<float>(n / tileColumns), 54, 102};
        rw::rawBox(painter, card, rw::flatFill);
        auto const& names = ctx.candidate ? ctx.candidate->textures : ctx.data.textures;
        auto const indexInModel = static_cast<std::size_t>(std::find(names.begin(), names.end(), name) - names.begin());
        auto model = ctx.candidate ? ctx.candidate->renderer : ctx.data.renderer;
        UiCardAnimator::Card request{"", indexInModel, model, ctx.builder.hovered(card), ctx.builder.focus == "texture:" + name};
        if (model) frames.push_back(request);
        auto image = UiCardAnimator::instance().image(request);
        if (image) {
            ctx.scene.cardFrames.push_back({ctx.scene.paint.size(), "", indexInModel, model});
            rw::blit(painter, image, {card.x, card.y, card.w, card.h - 20}, {0, 0, 1, 1});
        } else {
            ctx.scene.loadingCards = true;
            rw::javaCentered(painter, card.x + card.w / 2, card.y + 36, card.w, UiCardAnimator::dots(), rw::textCream);
        }
        auto selected = ctx.candidate && ctx.candidate->source != ctx.data.source
            ? indexInModel == ctx.candidateTexture.value_or(ctx.candidate->texture) : name == ctx.data.texture;
        if (selected) rw::hoverBorder(painter, card);

        auto const lines = ui::splitJavaLines(textureCardLabel(ctx, name), 50, 2);
        if (lines.size() > 1) {
            rw::javaCentered(painter, card.x + card.w / 2, card.y + card.h - 19, card.w,
                             lines[0], rw::textCream);
            rw::javaCentered(painter, card.x + card.w / 2, card.y + card.h - 10, card.w,
                             lines[1], rw::textCream);
        } else if (!lines.empty()) {
            rw::javaCentered(painter, card.x + card.w / 2, card.y + card.h - 15, card.w,
                             lines[0], rw::textCream);
        }
        auto const id = "texture:" + name;
        if (ctx.builder.hovered(card) || ctx.builder.focus == id) rw::hoverBorder(painter, card);
        ctx.builder.hit(card, id);
    }
    uiCatalogWorker().animate(frames, ctx.data.settings.value("preview_quality", 1), ctx.data.settings.value("preview_fps", 60));
    rw::javaCentered(painter, ox + 302 + 59, oy + 219, 118,
                     std::to_string(page + 1) + "/" + std::to_string(pages), rw::textCream);

    rw::flatButton(ctx, {ox + 321, oy + 213, 18, 18}, "<", "texture_cards_prev");
    rw::flatButton(ctx, {ox + 383, oy + 213, 18, 18}, ">", "texture_cards_next");
}

void previewButtons(ui::Context& ctx) {
    rw::iconButton(ctx, {ox + 245, oy + 2, 16, 16}, "preview_ground", 64, 0);
    rw::iconButton(ctx, {ox + 263, oy + 2, 16, 16}, "reset_preview", 48, 16);
    rw::iconButton(ctx, {ox + 281, oy + 2, 16, 16}, "stop", 64, 16);
}
}

void YsmUi::buildTexturesPage(ui::Context& ctx) {
    auto& painter = ctx.painter;

    rw::rawBox(painter, {ox, oy + 22, 90, 213}, rw::panelFill);
    rw::rawBox(painter, {ox + 93, oy, 206, 235}, rw::panelFill);
    rw::rawBox(painter, {ox + 302, oy, 118, 235}, rw::panelFill);

    ctx.preview({ox + 93, oy, 206, 235});

    if (ctx.previewGround) {
        // A checkerboard below the model gives a stationary ground reference while orbiting the preview.
        for (int row = 0; row < 3; ++row) for (int column = 0; column < 10; ++column)
            rw::rawBox(painter, {ox + 116 + column * 16.f, oy + 200 + row * 4.f, 16, 4},
                       (row + column) % 2 ? 0xff494949 : 0xff3b3b3b);
    }
    auto const textures = textureNames(ctx);

    if (!clickedModelSource.empty() && !ctx.candidate && clickedModelSource != ctx.data.source) {
        rw::flatButton(ctx, {ox + 5, oy, 80, 18}, ctx.tr("返回", "Return"), "back");
        ctx.scene.preview.reset();
        uiCatalogWorker().animate({}, 1);
        return;
    }
    auto animations = ctx.clips;
    std::erase_if(animations, [](auto const& name) { return name.starts_with("#") || name.starts_with("——"); });
    std::sort(animations.begin(), animations.end());
    animations.erase(std::unique(animations.begin(), animations.end()), animations.end());
    animationList(ctx, animations);
    textureTiles(ctx, textures);

    rw::flatButton(ctx, {ox + 5, oy, 80, 18}, ctx.tr("返回", "Return"), "back");
    previewButtons(ctx);
    char const* zh[] = {"显示/隐藏地面", "重置相机", "停止动作"};
    char const* en[] = {"Toggle ground", "Reset camera", "Stop animation"};
    for (int i = 0; i < 3; ++i) {
        UiRect rect{ox + 245 + 18.f * i, oy + 2, 16, 16};
        if (ctx.builder.hovered(rect)) ctx.tooltip(rect, ctx.tr(zh[i], en[i]));
    }
}
}
