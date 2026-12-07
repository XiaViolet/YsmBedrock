
#include "YsmUi.h"
#include "YsmUiCatalog.h"
#include "ui/UiCatalogProjection.h"
#include "ui/UiCatalogWorker.h"
#include "ui/UiContext.h"
#include "ui/UiJava.h"
#include "ui/UiJson.h"
#include "ui/UiPreviewFrame.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <limits>
#include <string>
#include <vector>

namespace ysm {
namespace {
namespace j = ui::java;

constexpr float panelX = 250.f;
constexpr float panelY = 152.5f;
constexpr float pageSize = 10.f;
constexpr std::size_t columns = 5;
constexpr float cardStepX = 55.f;
constexpr float cardStepY = 93.f;
namespace catalog = ui::catalogProjection;
constexpr float cardW = catalog::cardWidth, cardH = catalog::cardHeight;
constexpr float contentH = catalog::clipHeight;

constexpr float uvInfo = 80, uvInfoRow = 16;
constexpr float uvCube = 32, uvCubeRow = 16;
constexpr float uvStar = 16, uvStarRow = 0;
constexpr float uvPerson = 0, uvPersonRow = 0;
constexpr float uvKey = 48, uvKeyRow = 0;
constexpr float uvGrid = 32, uvGridRow = 0;
constexpr float uvFolder = 80, uvFolderRow = 0;
constexpr float uvDownload = 0, uvDownloadRow = 16;
constexpr float uvWrench = 16, uvWrenchRow = 16;
constexpr float uvBack = 0, uvBackRow = 32;

UiRect cardRect(std::size_t slot) {
    return {panelX + 143.f + cardStepX * static_cast<float>(slot % columns),
            panelY + 28.f + cardStepY * static_cast<float>(slot / columns), cardW, cardH};
}

void panels(ui::Context& ctx) {
    j::fill(ctx, {panelX, panelY, 135.f, 235.f}, j::panel);
    j::fill(ctx, {panelX + 138.f, panelY, 282.f, 235.f}, j::panel);
    j::fill(ctx, {panelX + 351.f, panelY + 7.f, 1.f, 14.f}, j::textColor);
}

void searchField(ui::Context& ctx) {
    UiRect const box{panelX + 144.f, panelY + 6.f, 140.f, 16.f};
    j::editBox(ctx, box, "search", ctx.search, ctx.searchFocused);
    if (ctx.search.empty() && !ctx.searchFocused)
        j::textClipped(ctx, {panelX, panelY, 420.f, 235.f}, panelX + 148.f, panelY + 10.f,
                       ctx.tr("搜索模型……", "Search models..."), j::searchHint);
}

void previewStage(ui::Context& ctx) {
    auto rect = ui::javaPreviewRect(panelX, panelY);
    ctx.preview(rect);
}

void previewName(ui::Context& ctx) {
    if (ctx.awaitingBrowse || ctx.modelName.empty()) return;
    auto const lines = j::split(ctx.modelName, 125.f, 2);

    float const nameTop = panelY + 205.f;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (lines[i].empty()) continue;
        j::textClipped(ctx, {panelX, panelY, 135.f, 235.f}, panelX, nameTop + 10.f * i, lines[i],
                       j::textColor, 1.f, true);
    }
}

void applyModelButton(ui::Context& ctx) {
    auto const& data = ctx.data;
    if (ctx.candidate == nullptr || !data.browseLoading.empty()) return;
    bool const inUse = data.enabled && ctx.candidate->source == data.source;
    bool twoLines = j::split(ctx.modelName, 125.f, 2).size() > 1;
    UiRect const row{panelX + 5.f, panelY + (twoLines ? 225.f : 215.f), 125.f, twoLines ? 10.f : 13.f};
    if (inUse) {
        j::fill(ctx, row, j::buttonFill);
        j::text(ctx, {row.x + 2.f, row.y + 2.f, row.w - 4.f, j::javaLineHeight},
                ctx.tr("已使用", "In use"), j::muted, 1.f, true);
        return;
    }
    j::flatButton(ctx, row, ctx.tr("使用此模型", "Use this model"), "wear", false);
}

struct TooltipSpec {
    UiRect anchor;
    std::string text;
};

void toolbar(ui::Context& ctx, std::vector<TooltipSpec>& tips) {
    auto tip = [&](UiRect rect, char const* zh, char const* en) { tips.push_back({rect, ctx.tr(zh, en)}); };
    UiRect const infoRect{panelX + 5.f, panelY + 5.f, 20.f, 20.f};
    j::iconButton(ctx, infoRect, "info", uvInfo, uvInfoRow);
    tip(infoRect, "打开详情界面", "Open Info GUI");
    UiRect const textureRect{panelX + 28.f, panelY + 5.f, 79.f, 20.f};
    j::iconButton(ctx, textureRect, "textures", uvCube, uvCubeRow);
    tip(textureRect, "打开预览界面", "Open Preview GUI");

    std::string const favoriteSource = ctx.candidate ? ctx.candidate->source : ctx.data.source;
    auto const& favorites = ctx.data.settings.value("favorites", Json::array());
    bool const starred = !favoriteSource.empty() &&
        std::find(favorites.begin(), favorites.end(), favoriteSource) != favorites.end();
    UiRect const favoriteRect{panelX + 110.f, panelY + 5.f, 20.f, 20.f};
    j::iconButton(ctx, favoriteRect, "favorite:" + favoriteSource, starred ? uvStar : uvPerson,
                  starred ? uvStarRow : uvPersonRow);
    tip(favoriteRect, "收藏当前模型", "Star Current Model");
    if (!ctx.currentPack.empty()) {
        UiRect const backRect{panelX + 110.f, panelY + 27.f, 20.f, 20.f};
        j::iconButton(ctx, backRect, "pack_up", uvBack, uvBackRow);
        tip(backRect, "返回", "Back");
    }

    j::checkbox(ctx, panelX + 5.f, panelY - 22.f, ctx.tr("优先显示模型 ID", "Show Model ID First"),
                "setting:show_model_id_first", ctx.data.settings.value("show_model_id_first", false), 200);
    j::flatButton(ctx, {panelX + 340, panelY - 22, 75, 18}, ctx.tr("联机玩家", "Players"), "download");

    auto category = [&](float x, char const* id, float u, bool selected, char const* zh, char const* en) {
        UiRect rect{panelX + x, panelY + 5.f, 18.f, 18.f};
        j::iconButton(ctx, rect, id, u, 0, selected);
        tip(rect, zh, en);
    };
    category(288, "favorite_filter", uvPerson, ctx.favoritesOnly, "收藏模型", "Starred models");
    category(308, "authorized_filter", uvKey, ctx.authorizedOnly, "已授权或免费", "Authorized or free");
    category(328, "all_filter", uvGrid, !ctx.favoritesOnly && !ctx.authorizedOnly, "全部模型", "All models");
    UiRect const importRect{panelX + 357.f, panelY + 5.f, 18.f, 18.f};
    j::iconButton(ctx, importRect, "import", uvFolder, uvFolderRow);
    tip(importRect, "打开模型文件夹", "Open Model Folder");
    UiRect const downloadRect{panelX + 377.f, panelY + 5.f, 18.f, 18.f};
    j::iconButton(ctx, downloadRect, "download", uvDownload, uvDownloadRow);
    tip(downloadRect, "打开下载界面", "Open Download GUI");
    UiRect const configRect{panelX + 397.f, panelY + 5.f, 18.f, 18.f};
    j::iconButton(ctx, configRect, "settings", uvWrench, uvWrenchRow);
    tip(configRect, "打开配置界面", "Open Config GUI");
}

void cardHover(ui::Context& ctx, UiRect r, std::string const& id, bool pack) {
    if (!ctx.builder.hovered(r) && ctx.builder.focus != id) return;
    auto makeSwatch = [](std::uint32_t color) {
        auto byte = [color](int shift) { return static_cast<unsigned char>(color >> shift); };
        return std::make_shared<TextureImage const>(TextureImage{"", 1, 1, {},
            {byte(16), byte(8), byte(0), byte(24)}, "RGBA"});
    };
    static auto const modelSwatch = makeSwatch(j::hoverBorder);
    static auto const packSwatch = makeSwatch(j::packHover);
    auto const& swatch = pack ? packSwatch : modelSwatch;
    auto edge = [&](UiRect rect) { j::image(ctx, rect, swatch, {0.f, 0.f, 1.f, 1.f}); };
    edge({r.x, r.y, r.w, 1.f});
    edge({r.x, r.y + 1.f, 1.f, r.h - 2.f});
    edge({r.x + r.w - 1.f, r.y + 1.f, 1.f, r.h - 2.f});
    edge({r.x, r.y + r.h - 1.f, r.w, 1.f});
}

void cardName(ui::Context& ctx, UiRect card, std::string const& name, std::uint32_t textColor, bool shadow) {
    auto const lines = j::split(name, 45.f, 2);
    for (std::size_t i = 0; i < lines.size() && i < 2; ++i) {
        if (lines[i].empty()) continue;
        float const y = card.y + card.h - (lines.size() > 1 ? (19.f - 9.f * i) : 15.f);
        j::textClipped(ctx, card, card.x, y, lines[i], textColor, 1.f, true, shadow);
    }
}

void packCard(ui::Context& ctx, ui_catalog::PackEntry const& entry, std::size_t slot) {
    UiRect const r = cardRect(slot);
    std::string const id = "pack:" + entry.path;
    j::fill(ctx, r, j::packFill);
    auto const info = uiCatalogWorker().packInfo(entry.path);
    auto const cover = info.cover ? info.cover : ctx.data.uiDefaultCard;
    if (cover)
        j::imageClipped(ctx, r, r, cover, {0.f, 0.f, 1.f, 1.f});
    auto preferred = info.localized(ctx.data.locale).name;
    std::string const label = preferred.empty() ? entry.label : preferred;
    cardName(ctx, r, label, j::packNameText, false);
    if (ctx.builder.hovered(r)) ctx.tooltip(r, label + "\n" + ctx.tr("模型数 ", "Models ") + std::to_string(entry.count));
    cardHover(ctx, r, id, true);
    ctx.builder.hit(r, id);
}

void modelTooltip(ui::Context& ctx, UiRect rect, ui_catalog::Card const& card, std::string const& error) {
    auto const& row = *card.row;
    auto const& locale = ctx.data.locale;
    auto lang = modelLanguage(row.value("languages", Json::object()), locale);
    auto local = [&](std::string key, std::string fallback) { return localizedModelText(lang, locale, key, std::move(fallback)); };
    constexpr std::uint32_t gray = 0xffaaaaaa, darkGray = 0xff555555;
    std::vector<ui::TooltipLine> lines{{card.name, 0xffffaa00}};
    auto detail = [&](std::string label, std::string value) {
        if (!value.empty()) lines.push_back({std::move(value), darkGray, label + ": "});
    };
    auto tips = local("metadata.tips", textField(row, "tips"));
    if (!tips.empty()) lines.push_back({std::move(tips), gray});
    std::string names;
    auto authors = row.find("authors");
    if (authors != row.end() && authors->is_array()) for (std::size_t i = 0; i < authors->size(); ++i) {
        auto const& author = (*authors)[i];
        auto key = "metadata.authors." + std::to_string(i);
        auto name = local(key + ".name", textField(author, "name"));
        auto role = local(key + ".role", textField(author, "role"));
        if (name.empty()) continue;
        if (!names.empty()) names += "丨";
        names += role.empty() ? name : role + ": " + name;
    }
    if (names.empty()) names = local("metadata.authors.0.name", textField(row, "author"));
    auto license = row.value("license", Json{});
    auto type = license.is_string() ? license.get<std::string>() : textField(license, "type");
    if (!names.empty() || !type.empty()) lines.push_back({});
    detail(ctx.tr("作者", "Authors"), names);
    detail(ctx.tr("协议", "License"), type);
    if (ctx.shiftDown) {
        detail(ctx.tr("文件", "File"), card.source);
        auto hash = textField(row, "hash");
        if (!hash.empty()) detail(ctx.tr("哈希", "Hash"), hash);
        else detail(ctx.tr("标识", "ID"), textField(row, "id", ui_catalog::displayId(card.source)));
        if (auto version = row.find("version"); version != row.end() && !version->is_null())
            detail(ctx.tr("版本", "Version"), version->is_string() ? version->get<std::string>() : version->dump());
        else if (auto spec = row.find("source_spec"); spec != row.end() && spec->is_number_integer())
            detail(ctx.tr("格式版本", "Format version"), spec->dump());
        if (auto ex = row.find("export"); ex != row.end() && ex->is_object()) {
            detail(ctx.tr("导出信息", "Export"), textField(*ex, "extra"));
            if (auto t = ex->find("timestamp"); t != ex->end() && t->is_number_integer() && *t > 0) {
                auto stamp = t->get<std::time_t>();
                std::tm localTime{};
                char formatted[32]{};
                if (localtime_s(&localTime, &stamp) == 0 &&
                    std::strftime(formatted, sizeof(formatted), "%Y-%m-%d %H:%M:%S", &localTime))
                    detail(ctx.tr("导出时间", "Timestamp"), formatted);
            }
        }
    }
    if (!error.empty()) {
        lines.push_back({std::string(ctx.tr("加载失败", "Load failed")) + ": " + error.substr(0, error.find('\n')), 0xffff5555});
        if (ctx.shiftDown) detail(ctx.tr("根因", "Root cause"), error);
    }
    lines.push_back({});
    if (auto st = row.find("stats"); st != row.end() && st->is_object()) {
        auto count = [&](char const* key) { return std::to_string(st->value(key, std::size_t{})); };
        lines.push_back({ctx.tr("主模型: ", "Main model: ") + count("bones") + ctx.tr(" 骨骼, ", " bones, ") +
                         count("cubes") + ctx.tr(" 方块, ", " cubes, ") + count("faces") + ctx.tr(" 面", " faces"), gray});
    }
    if (auto it = row.find("texture_count"); it != row.end() && it->is_number_integer())
        lines.push_back({ctx.tr("贴图数量: ", "Textures: ") + it->dump(), gray});
    ctx.tooltip(rect, std::move(lines));
}

void modelBackground(ui::Context& ctx, ui_catalog::Card const& card, UiRect r) {
    j::fill(ctx,r,j::cardFill);
    if (auto cover=uiCatalogWorker().cover(card.source)) j::imageClipped(ctx,r,r,cover,{0.f,0.f,1.f,1.f});
}

void modelArt(ui::Context& ctx, ui_catalog::Card const& card,UiRect r) {
    UiRect const content{r.x,r.y,r.w,contentH};
    auto art = UiCardAnimator::instance().image({card.source});
    if (!art) art = uiCatalogWorker().art(card.source);
    if (art) {
        ctx.scene.cardFrames.push_back({ctx.scene.paint.size(), card.source, 0, {}});
        j::imageClipped(ctx, content, r, art, {0.f, 0.f, 1.f, 1.f});
    } else {
        ctx.scene.loadingCards = true;
        j::centeredText(ctx, {r.x, r.y + 30, r.w, 10}, UiCardAnimator::dots(), j::textColor);
    }

}

void modelForeground(ui::Context& ctx, ui_catalog::Card const& card, UiRect r, bool showId, std::string const& error) {
    auto const& data=ctx.data;
    auto id="select:"+card.source;
    auto const& row = *card.row;
    if (textField(row, "status") == "invalid" || !error.empty()) {
        j::fill(ctx, r, 0xff5c3131);
        j::centeredText(ctx, {r.x, r.y + 18, r.w, 12}, "!", 0xffff5555);
        cardName(ctx, r, card.name, 0xffffaaaa, false);
        ctx.builder.hit(r, "failed_card");
        if (ctx.builder.hovered(r)) modelTooltip(ctx, r, card, error);
        return;
    }
    auto const foreground = uiCatalogWorker().foreground(card.source);
    if (foreground) j::imageClipped(ctx, r, r, foreground, {0.f, 0.f, 1.f, 1.f});

    auto label = showId || card.name == card.source ? ui_catalog::displayId(card.source) : card.name;
    cardName(ctx, r, label, j::textColor, true);
    cardHover(ctx, r, id, false);

    UiRect const star{r.x + r.w - 14.f, r.y, 16.f, 16.f};
    if (data.uiIcons && (card.starred || ctx.builder.hovered(r))) j::image(ctx, star, data.uiIcons, {card.starred ? 1.f / 16.f : 0.f, 0.f,
                                                           card.starred ? 1.f / 8.f : 1.f / 16.f, 1.f / 16.f});
    if (row.value("selectable", true)) ctx.builder.hit(r, id);
    else {
        static auto const veil = std::make_shared<TextureImage const>(TextureImage{
            "card_disabled", 1, 1, {}, {0x22, 0x22, 0x22, 0x9f}, "RGBA"});
        j::image(ctx, r, veil, {0, 0, 1, 1});
        ctx.builder.hit(r, "disabled_card");
    }
    ctx.builder.hit(star, "favorite:" + card.source);
    if (ctx.builder.hovered(star)) ctx.tooltip(star, ctx.tr("收藏模型", "Star model"));
    else if (ctx.builder.hovered(r)) modelTooltip(ctx, r, card, {});
}

std::string sortKey(ui_catalog::Card const& card, std::size_t mode) {
    if (mode == 0) return ui_catalog::foldAscii(card.name);
    if (mode == 2) {
        auto const author = card.row ? textField(*card.row, "author") : std::string{};
        return ui_catalog::foldAscii(author.empty() ? card.name : author);
    }
    return ui_catalog::foldAscii(card.source);
}

void footer(ui::Context& ctx, std::size_t pages) {
    auto const label = std::to_string(ctx.listPage + 1) + "/" + std::to_string(pages ? pages : 1);
    j::centeredText(ctx, {panelX + 138.f, panelY + 219.f, 282.f, j::javaLineHeight}, label, j::textColor);
    j::textClipped(ctx, {panelX, panelY, 135.f, 235.f}, panelX + 2.f, panelY + 226.f, "YsmBedrock 0.29.49",
                   j::darkGray);
    if (ctx.currentPack.empty()) return;
    auto const lines = j::split("📂 " + ctx.currentPack, 270.f, std::numeric_limits<std::size_t>::max());
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (lines[i].empty()) continue;
        float const y = panelY - static_cast<float>((lines.size() - i) * 10 + 2);
        j::textClipped(ctx, {0.f, 0.f, ui::designWidth, panelY}, panelX + 142.f, y, lines[i], j::textColor);
    }
}

void cardGrid(ui::Context& ctx, std::vector<ui_catalog::PackEntry> const& packs,
              std::vector<ui_catalog::Card> const& cards) {
    auto const showId = ctx.data.settings.value("show_model_id_first", false);
    auto const base = ctx.listPage * static_cast<std::size_t>(pageSize);
    std::vector<std::string> visible;
    std::vector<UiCardAnimator::Card> frames;
    for (std::size_t slot = 0; slot < static_cast<std::size_t>(pageSize); ++slot) {
        auto const index = base + slot;
        if (index < packs.size() || index - packs.size() >= cards.size()) continue;
        auto const& card = cards[index - packs.size()];
        if (textField(*card.row, "status") == "invalid") continue;
        if (!card.source.starts_with("server:")) visible.push_back(card.source);
        if (!card.row->value("selectable", true)) continue;
        UiCardAnimator::Card request{card.source, 0, {}, ctx.builder.hovered(cardRect(slot)),
                                     ctx.builder.focus == "select:" + card.source};
        if (card.source.starts_with("server:")) {
            request.roomFile = textField(*card.row, "card_path");
            request.roomDigest = textField(*card.row, "card_digest");
            request.roomSize = card.row->value("card_size", std::uint64_t{});
            if (request.roomFile.empty() || request.roomDigest.empty() || !request.roomSize) continue;
            request.spec = card.row->value("source_spec", 2u);
            request.origin = card.row->value("origin_version", -1);
        }
        frames.push_back(std::move(request));
    }

    uiCatalogWorker().request(visible);
    uiCatalogWorker().animate(frames, ctx.data.settings.value("preview_quality", 1), ctx.data.settings.value("preview_fps", 60));
    struct Cell { ui_catalog::Card const& card; UiRect rect; std::string error; bool valid; };
    std::vector<Cell> cells;
    for (std::size_t slot=0;slot<static_cast<std::size_t>(pageSize);++slot) {
        auto index=base+slot;
        if (index<packs.size()) { packCard(ctx,packs[index],slot); continue; }
        if (index-packs.size()>=cards.size()) break;
        auto const& card=cards[index-packs.size()];
        auto error=textField(*card.row,"error");
        if (error.empty()) error=uiCatalogWorker().loadError(card.source);
        bool valid=error.empty() && textField(*card.row,"status")!="invalid";
        cells.push_back({card,cardRect(slot),std::move(error),valid});
    }
    // Disjoint card rectangles let all portraits share one binding without crossing their own decorations.
    for (auto const& cell:cells) if (cell.valid) modelBackground(ctx,cell.card,cell.rect);
    for (auto const& cell:cells) if (cell.valid) modelArt(ctx,cell.card,cell.rect);
    for (auto const& cell:cells) modelForeground(ctx,cell.card,cell.rect,showId,cell.error);
}
}

void YsmUi::buildModelsPage(ui::Context& ctx) {
    panels(ctx);
    searchField(ctx);
    previewStage(ctx);
    previewName(ctx);
    applyModelButton(ctx);
    ui_catalog::Query query(ctx.search);
    auto entries = ui_catalog::cards(ctx.data, query.packOnly ? "" : ctx.search, ctx.favoritesOnly);
    if (ctx.authorizedOnly)
        std::erase_if(entries, [](auto const& card) {
            return !card.row->value("selectable", true) || textField(*card.row, "status") == "invalid";
        });
    std::vector<ui_catalog::PackEntry> packs;
    if (!ctx.favoritesOnly && !ctx.authorizedOnly && (query.blank() || query.packOnly)) {
        packs = ui_catalog::childPacks(entries, ctx.currentPack, query.packOnly);
        if (query.packOnly) {
            std::erase_if(packs, [&](auto const& pack) {
                if (query.matches(pack.path)) return false;
                auto text = uiCatalogWorker().packMetadata(pack.path).localized(ctx.data.locale);
                return !query.matches(text.name) && !query.matches(text.description);
            });
        } else {
            std::erase_if(entries, [&](auto const& card) { return !ui_catalog::directInPack(card.source, ctx.currentPack); });
        }
    }
    if (query.packOnly) entries.clear();

    std::size_t mode = catalogSort;
    auto read = [&](char const* key) {
        auto it = ctx.data.settings.find(key);
        return it != ctx.data.settings.end() && it->is_number_integer() ? it->get<int>() : -1;
    };
    int stored = read("hud_catalog_sort");
    if (stored < 0) stored = read("catalog_sort");
    if (stored >= 0) mode = static_cast<std::size_t>(std::clamp(stored, 0, 2));
    std::stable_sort(entries.begin(), entries.end(), [mode](auto const& a, auto const& b) {
        auto ka = sortKey(a, mode), kb = sortKey(b, mode);
        return ka != kb ? ka < kb : a.source < b.source;
    });
    auto const total = packs.size() + entries.size();
    ctx.lastListPage = total ? (total - 1) / static_cast<std::size_t>(pageSize) : 0;
    ctx.listPage = std::min(ctx.listPage, ctx.lastListPage);
    cardGrid(ctx, packs, entries);
    std::vector<TooltipSpec> tooltips;
    toolbar(ctx, tooltips);
    j::flatButton(ctx, {panelX + 198.f, panelY + 215.f, 52.f, 14.f}, ctx.tr("前一页", "Pre Page"), "page:-1");
    j::flatButton(ctx, {panelX + 308.f, panelY + 215.f, 52.f, 14.f}, ctx.tr("后一页", "Next Page"), "page:1");
    footer(ctx, ctx.lastListPage + 1);

    for (auto const& tooltip : tooltips)
        if (ctx.builder.hovered(tooltip.anchor)) ctx.tooltip(tooltip.anchor, tooltip.text);
}
}
