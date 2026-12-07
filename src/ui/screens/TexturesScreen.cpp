
#include "YsmUi.h"
#include "ui/UiContext.h"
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

std::string textureButtonLabel(ui::Context& ctx, std::string const& name) {
    auto key = name;
    std::replace(key.begin(), key.end(), ':', '.');
    return ctx.local("gui.yes_steve_model.texture.button." + key, name);
}

std::string textureCardLabel(ui::Context& ctx, std::string const& name) {
    return ctx.local("files.player.texture." + name, name);
}

std::vector<std::string> textureNames(ui::Context const& ctx) {
    auto textures = ctx.data.textures;
    static std::string const placeholder = "\xE2\x80\x94\xE2\x80\x94";
    std::erase_if(textures, [](std::string const& name) { return name.starts_with(placeholder); });
    std::sort(textures.begin(), textures.end());
    return textures;
}

void textureList(ui::Context& ctx, std::vector<std::string> const& textures) {

    ctx.lastTexturePage = textures.empty() ? 0 : (textures.size() - 1) / listRows;
    ctx.texturePage = std::min(ctx.texturePage, ctx.lastTexturePage);
    for (std::size_t n = 0; n < listRows; ++n) {
        auto index = ctx.texturePage * listRows + n;
        if (index >= textures.size()) break;
        auto const& name = textures[index];

        UiRect const row{ox + 5, oy + 27 + 17.f * static_cast<float>(n), 80, 16};
        rw::flatButton(ctx, row, textureButtonLabel(ctx, name), "texture:" + name);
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

    std::size_t page = 0;
    if (auto found = std::find(textures.begin(), textures.end(), ctx.data.texture); found != textures.end())
        page = static_cast<std::size_t>(found - textures.begin()) / tilesPerPage;
    page = std::min(page, pages - 1);
    for (std::size_t n = 0; n < tilesPerPage; ++n) {
        auto index = page * tilesPerPage + n;
        if (index >= textures.size()) break;
        auto const& name = textures[index];

        UiRect const card{ox + 306 + 56.f * static_cast<float>(n % tileColumns),
                          oy + 5 + 104.f * static_cast<float>(n / tileColumns), 54, 102};
        rw::rawBox(painter, card, rw::flatFill);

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
    rw::javaCentered(painter, ox + 302 + 59, oy + 219, 118,
                     std::to_string(page + 1) + "/" + std::to_string(pages), rw::textCream);

    auto const cardPageTarget = [&](long target) -> std::string {
        if (target < 0 || static_cast<std::size_t>(target) >= textures.size()) return "texture_card_noop";
        return "texture:" + textures[static_cast<std::size_t>(target)];
    };
    rw::flatButton(ctx, {ox + 321, oy + 213, 18, 18}, "<",
                   cardPageTarget(static_cast<long>(page) * 4 - 4));
    rw::flatButton(ctx, {ox + 383, oy + 213, 18, 18}, ">",
                   cardPageTarget(static_cast<long>(page) * 4 + 4));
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

    ctx.scene.preview = UiRect{ox + 93, oy, 206, 235};
    ctx.scene.previewCamera = ctx.previewCamera;
    ctx.scene.previewClip.clear();
    ctx.scene.libraryPreview = false;
    ctx.scene.animatePreview = true;

    auto const textures = textureNames(ctx);

    textureList(ctx, textures);
    textureTiles(ctx, textures);

    rw::flatButton(ctx, {ox + 5, oy, 80, 18}, ctx.tr("返回", "Return"), "back");
    previewButtons(ctx);
}
}
