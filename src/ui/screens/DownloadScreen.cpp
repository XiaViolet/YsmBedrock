#include "YsmUi.h"
#include "ui/UiJava.h"
#include "ui/UiJson.h"

namespace ysm {
namespace {
namespace j = ui::java;
constexpr float left = 200, width = 520;
constexpr std::size_t rowsPerPage = 3;

void rowText(ui::Context& ctx, UiRect area, std::string const& value, std::uint32_t color) {
    j::text(ctx, area, value, color);
    if (!value.empty() && ctx.builder.hovered(area)) ctx.tooltip(area, value);
}

void peerRow(ui::Context& ctx, float y, Json const& row, bool host) {
    auto id = ui::str(row, "id"), key = ui::str(row, "key");
    rowText(ctx, {left, y + 3, 200, 12}, ui::str(row, "name", id), j::textColor);
    rowText(ctx, {left + 205, y + 3, 310, 12}, ui::str(row, "rates"), j::muted);
    rowText(ctx, {left, y + 17, width, 12}, ui::str(row, "state"), j::textColor);
    if (row.value("retry", false))
        j::flatButton(ctx, {left, y + 30, 92, 16}, ctx.tr("重新下载", "Retry download"),
                      "room:retry:" + ui::str(row, "stream") + "|" + id);
    bool hidden = row.value("hidden", false);
    j::flatButton(ctx, {left + 98, y + 30, 82, 16}, hidden ? ctx.tr("本机显示", "Show locally") : ctx.tr("本机屏蔽", "Hide locally"),
                  "peer:" + id, hidden);
    if (host && !key.empty()) {
        j::flatButton(ctx, {left + 187, y + 30, 104, 16}, ctx.tr("本场拒绝", "Deny once"), "room:deny-once:" + key);
        j::flatButton(ctx, {left + 298, y + 30, 106, 16}, ctx.tr("长期拒绝", "Deny always"), "room:deny:" + key);
    }
}

void deniedRow(ui::Context& ctx, float y, Json const& row) {
    auto key = ui::str(row, "key");
    bool const once = row.value("temporary", false);
    std::string state = once ? ctx.tr("本场已拒绝", "Denied this session") : ctx.tr("长期已拒绝", "Always denied");
    rowText(ctx, {left, y + 5, width, 12}, state + " · " + ui::str(row, "title", key), j::muted);
    j::flatButton(ctx, {left, y + 25, 110, 18}, ctx.tr("重新允许", "Allow again"),
                  std::string(once ? "room:allow-once:" : "room:allow:") + key);
    if (once) j::flatButton(ctx, {left + 116, y + 25, 130, 18}, ctx.tr("改为长期拒绝", "Deny always"), "room:deny:" + key);
}
}

void YsmUi::buildDownloadPage(ui::Context& ctx) {
    auto const& room = ctx.data.room;
    bool const host = room.value("host", false), active = room.value("active", false);
    j::panelBox(ctx, {left - 8, 117, width + 16, 308});
    j::centeredText(ctx, {left, 123, width, 12}, ctx.tr("下载与房间同步", "Downloads and room sync"), j::textColor);
    bool const external = room.value("external", false);
    if (!external) {
        j::flatButton(ctx, {left, 139, 90, 18}, ctx.tr("共享文件夹", "Shared folder"), "room:folder");
        j::flatButton(ctx, {left + 94, 139, 85, 18}, ctx.tr("房间规则", "Room rules"), "room:settings");
    } else j::text(ctx, {left, 143, 175, 12}, ctx.tr("服务器模型同步", "Server model sync"), j::textColor);
    j::flatButton(ctx, {left + 183, 139, 80, 18}, ctx.tr("全部刷新", "Refresh all"), "room:reload");
    if (host) {
        bool automatic = room.value("auto_receive", true);
        j::flatButton(ctx, {left + 267, 139, 125, 18}, automatic ? ctx.tr("自动接收 · 开", "Auto receive: on")
                      : ctx.tr("自动接收 · 关", "Auto receive: off"), "room:toggle-auto", automatic);
        j::flatButton(ctx, {left + 396, 139, 123, 18}, ctx.observersOpen ? ctx.tr("返回玩家", "Back to players")
                      : ctx.tr("客端显示回报", "Client reports"), "room_observers");
    }
    auto const speed = std::string(ctx.tr("本机上传 ", "Up ")) + std::to_string(room.value("upload_bps", 0ull) / 1024)
        + ctx.tr(" KiB/s · 下载 ", " KiB/s · Down ") + std::to_string(room.value("download_bps", 0ull) / 1024) + " KiB/s";
    if (active) {
        j::text(ctx, {left, 168, 264, 12}, speed, j::textColor);
        j::flatButton(ctx, {left + 270, 161, 124, 18}, std::string(ctx.tr("本机限速 ", "Rate limit: "))
                      + std::to_string(room.value("rate_limit", 0ull) / 1024) + " KiB/s", "room:cycle-rate");
        auto target = ui::str(room, "upload_retry");
        if (!target.empty()) j::flatButton(ctx, {left + 398, 161, 122, 18}, ctx.tr("重新上传我的模型", "Retry my upload"), "room:retry-upload:" + target);
    }
    auto message = ui::str(room, "message");
    if (!active && message.empty()) message = ctx.tr("等待房间或服务器连接", "Waiting for a room or server");
    rowText(ctx, {left, 184, width, 12}, message, j::muted);

    static Json const empty = Json::array();
    auto list = [&](char const* key) -> Json const& {
        auto it = room.find(key);
        return it != room.end() && it->is_array() ? *it : empty;
    };
    auto const& peers = ctx.data.players;
    auto const& denied = host ? list("denied") : empty;
    auto const& offers = list("offers");
    auto const& assets = list("assets");
    auto const& reports = list("observations");
    bool const showReports = host && ctx.observersOpen;
    auto const deniedStart = peers.size();
    auto const offerStart = deniedStart + denied.size();
    auto const assetStart = offerStart + offers.size();
    auto const count = showReports ? reports.size() : assetStart + assets.size();
    auto const pages = std::max<std::size_t>(1, (count + rowsPerPage - 1) / rowsPerPage);
    ctx.playerPage = std::min(ctx.playerPage, pages - 1);
    if (!count) j::centeredText(ctx, {left, 255, width, 12}, showReports ? ctx.tr("暂无客端回报", "No client reports")
                                : ctx.tr("暂无同步项目", "No transfers"), j::muted);
    for (std::size_t row = 0; row < rowsPerPage; ++row) {
        auto index = ctx.playerPage * rowsPerPage + row;
        if (index >= count) break;
        float const y = 201 + static_cast<float>(row) * 54;
        j::fill(ctx, {left - 2, y, width + 4, 50}, j::cardFill);
        if (showReports) {
            if (reports[index].is_string())
                rowText(ctx, {left, y + 9, width, 20}, reports[index].get_ref<std::string const&>(), j::textColor);
        } else if (index < deniedStart) peerRow(ctx, y, peers[index], host);
        else if (index < offerStart) deniedRow(ctx, y, denied[index - deniedStart]);
        else if (index < assetStart) {
            auto const& offer = offers[index - offerStart];
            rowText(ctx, {left, y + 6, width, 12}, ui::str(offer, "title"), j::textColor);
            j::flatButton(ctx, {left, y + 25, 115, 18}, ctx.tr("接收分享", "Accept share"), "room:offer:" + ui::str(offer, "key"));
        } else {
            auto const& asset = assets[index - assetStart];
            rowText(ctx, {left, y + 5, width, 12}, ui::str(asset, "title"), j::textColor);
            bool retry = asset.value("retry", false);
            rowText(ctx, {left, y + 23, retry ? width - 106 : width, 16}, ui::str(asset, "state"), j::muted);
            if (retry) j::flatButton(ctx, {left + width - 100, y + 20, 100, 18}, ctx.tr("重试下载", "Retry download"),
                                     "room:select:" + ui::str(asset, "key"));
        }
    }
    j::flatButton(ctx, {left, 391, 80, 20}, ctx.tr("返回", "Return"), "back");
    j::flatButton(ctx, {left + 178, 391, 40, 20}, "<", "prev");
    j::centeredText(ctx, {left + 220, 397, 80, 12}, std::to_string(ctx.playerPage + 1) + "/" + std::to_string(pages), j::textColor);
    j::flatButton(ctx, {left + 302, 391, 40, 20}, ">", "next");
}
}
