
#include "ModelLocalization.h"
#include "YsmUi.h"
#include "ui/UiContext.h"
#include "ui/UiJson.h"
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

constexpr std::size_t authorsPerPage = 5;
constexpr float cardWidth = 70.f, cardHeight = 130.f;

constexpr std::uint32_t cardFill = 0x8f434242;
constexpr std::uint32_t cardHover = 0x8f306bac;
constexpr std::uint32_t tipsFill = 0x8f5b5b5b;
constexpr std::uint32_t goldText = 0xffffaa00;
constexpr std::uint32_t greenText = 0xff55ff55;
constexpr std::uint32_t grayText = 0xffaaaaaa;

std::string authorText(ui::Context& ctx, std::size_t index, char const* field, std::string const& fallback) {
    return ctx.local("metadata.authors." + std::to_string(index) + "." + field, fallback);
}

void authorTile(ui::Context& ctx, UiRect card, std::size_t index, Json const& author) {
    auto& painter = ctx.painter;
    bool const hovered = ctx.builder.hovered(card);
    rw::rawBox(painter, card, hovered ? cardHover : cardFill);

    auto const& avatars = ctx.candidate ? ctx.candidate->authorAvatars : ctx.data.authorAvatars;
    auto const avatar = index < avatars.size() && avatars[index] ? avatars[index] : rw::defaultAvatarTexture();
    rw::blit(painter, avatar, {card.x + 3, card.y + 3, 64, 64}, {0, 0, 1, 1});

    auto const name = authorText(ctx, index, "name", ui::str(author, "name"));
    if (!name.empty()) rw::javaCentered(painter, card.x + 35, card.y + 73, card.w - 4, name, goldText);

    auto const role = authorText(ctx, index, "role", ui::str(author, "role"));
    if (!role.empty()) rw::javaCentered(painter, card.x + 35, card.y + 82, card.w, role, greenText);

    auto const contact = author.value("contact", Json::object());
    std::string target = "author:" + std::to_string(index);
    std::string details;
    if (contact.is_object()) {
        for (auto const& [kind, value] : contact.items()) {
            if (!value.is_string()) continue;
            auto const& address = value.get_ref<std::string const&>();
            if (address.empty()) continue;
            if (!details.empty()) details += "\n";
            details += kind + ": " + address;
            if (target.starts_with("author:") && (address.starts_with("https://") || address.starts_with("http://")))
                target = "link:" + address;
        }
    }
    ctx.builder.hit(card, target);

    auto const comment = authorText(ctx, index, "comment", ui::str(author, "comment"));
    if (hovered) ctx.tooltip(card, details.empty() ? comment : details);
    auto const lines = ui::splitJavaLines(comment, 64, 4);
    float y = card.y + 95;
    for (auto const& line : lines) {
        if (line.empty()) { y += 9; continue; }
        if (y + 9 > card.y + card.h) break;
        rw::javaText(painter, card.x + 3, y, card.w - 6, line, rw::textWhite);
        y += 9;
    }
}

void emptyTile(ui::Context& ctx, UiRect card) {
    rw::rawBox(ctx.painter, card, cardFill);
    rw::javaCentered(ctx.painter, card.x + card.w / 2, card.y + card.h / 2, card.w, "......", grayText);
}

void authorCards(ui::Context& ctx) {
    auto authors = ctx.metadata.value("authors", Json::array());
    if (!authors.is_array()) authors = Json::array();

    if (authors.size() <= ctx.infoPage * authorsPerPage) ctx.infoPage = 0;
    auto const pages = std::max<std::size_t>(1, (authors.size() + authorsPerPage - 1) / authorsPerPage);
    ctx.infoPage = std::min(ctx.infoPage, pages - 1);
    for (std::size_t n = 0; n < authorsPerPage; ++n) {

        UiRect const card{ox + 25 + 75.f * static_cast<float>(n), oy + 15, cardWidth, cardHeight};
        auto index = ctx.infoPage * authorsPerPage + n;
        if (index < authors.size()) authorTile(ctx, card, index, authors.at(index));
        else emptyTile(ctx, card);
    }

    rw::flatButton(ctx, {ox + 2, oy + 25, 18, 100}, "<", "prev");
    rw::flatButton(ctx, {ox + 25 + 375, oy + 25, 18, 100}, ">", "next");
}

void tipsPanel(ui::Context& ctx) {
    auto& painter = ctx.painter;
    rw::rawBox(painter, {ox + 25, oy + 150, 280, 70}, tipsFill);
    auto const tips = ctx.local("metadata.tips", ui::str(ctx.metadata, "tips"));
    auto const lines = ui::splitJavaLines(tips, 270, 8);
    float y = oy + 154;
    for (auto const& line : lines) {
        if (line.empty()) { y += 9; continue; }

        if (y + 9 > oy + 220) break;
        rw::javaText(painter, ox + 30, y, 275, line, rw::textWhite);
        y += 9;
    }
}

void linkButtons(ui::Context& ctx) {
    auto links = ctx.metadata.value("link", Json::object());
    if (!links.is_object()) links = Json::object();
    float y = oy + 150;
    char const* keys[2] = {"home", "donate"};
    char const* zh[2] = {"主页", "赞助"};
    char const* en[2] = {"Home Page", "Donate"};
    for (std::size_t n = 0; n < 2; ++n) {
        auto found = links.find(keys[n]);
        if (found == links.end() || !found->is_string()) continue;
        auto const& url = found->get_ref<std::string const&>();
        if (url.find_first_not_of(" \t\r\n") == std::string::npos) continue;
        rw::flatButton(ctx, {ox + 310, y, 85, 20}, ctx.tr(zh[n], en[n]), "link:" + url);
        y += 25;
    }
    rw::flatButton(ctx, {ox + 310, y, 85, 20}, ctx.tr("返回", "Return"), "back");
}
}

void YsmUi::buildInfoPage(ui::Context& ctx) {

    tipsPanel(ctx);
    authorCards(ctx);
    linkButtons(ctx);
}
}
