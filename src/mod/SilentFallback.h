#pragma once

#include <nlohmann/json.hpp>
namespace ysm {
using Json = nlohmann::ordered_json;
}
#include "ModReports.h"
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <map>
#include <mutex>
#include <source_location>
#include <string>
#include <string_view>

namespace ysm::silentfallback {

inline constexpr std::size_t LoggedPerCategory = 8;
inline constexpr std::size_t LoggedPerHour = 8;

namespace details {

inline constexpr std::size_t DetailLimit = 96;

struct Site {
    std::uint8_t category = 0;
    std::uint64_t count = 0;
    bool logged = false;
    std::string detail;
};

struct State {
    std::mutex mutex;
    std::map<std::string, Site> sites;
    std::array<std::size_t, 2> loggedPerCategory{};
    std::size_t loggedThisHour = 0;
    std::chrono::steady_clock::time_point hourStart = std::chrono::steady_clock::now();
    std::array<bool, 2> categoryCapNotice{};
};

inline State& shared() {
    static State value;
    return value;
}

inline std::string_view categoryName(std::uint8_t category) {
    return category == 0 ? std::string_view{"B/输入非法"} : std::string_view{"C/外部数据损坏"};
}

inline std::string_view fileName(std::string_view path) {
    auto slash = path.find_last_of("/\\");
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

inline std::string truncate(std::string_view text) {
    if (text.size() <= DetailLimit) return std::string(text);
    auto size = DetailLimit;
    while (size > 0 && (static_cast<unsigned char>(text[size]) & 0xc0) == 0x80) --size;
    std::string result(text.substr(0, size));
    result += "...";
    return result;
}

inline Json snapshot(State const& value) {
    Json sites = Json::array();
    for (auto const& [key, site] : value.sites) {
        sites.push_back(Json{{"site", key}, {"category", std::string(categoryName(site.category))},
            {"count", site.count}, {"logged", site.logged}, {"detail", site.detail}});
    }
    return Json{
        {"limits", Json{{"logged_per_category", LoggedPerCategory}, {"logged_per_hour", LoggedPerHour}}},
        {"logged", Json{{"input_invalid", value.loggedPerCategory[0]}, {"corrupt_data", value.loggedPerCategory[1]}}},
        {"sites", std::move(sites)}};
}

inline void flush(State const& value) {
    auto const& channel = report::warningChannel();
    if (channel.root.empty()) return;
    try {
        if (report::Writer(channel.root).write("silent-fallbacks.json", snapshot(value))) return;
        if (channel.log) channel.log("[silent-fallback] 无法写入 diagnostics/silent-fallbacks.json");
    } catch (std::exception const& error) {
        if (channel.log) channel.log(std::string("[silent-fallback] 汇总文件写入失败: ") + error.what());
    }
}

inline void report(std::uint8_t category, std::string_view detail, std::source_location location) {
    auto const& channel = report::warningChannel();

    if (channel.root.empty() && !channel.log) return;
    std::string key(fileName(location.file_name()));
    key += ':';
    key += std::to_string(location.line());
    std::string line;
    {
        auto& value = shared();
        std::scoped_lock lock(value.mutex);
        auto [found, inserted] = value.sites.try_emplace(key);
        auto& site = found->second;
        if (inserted) {
            site.category = category;
            site.detail = truncate(detail);
        }
        ++site.count;
        if (!inserted) {
            if ((site.count & (site.count - 1)) == 0) flush(value);
            return;
        }
        auto const now = std::chrono::steady_clock::now();
        if (now - value.hourStart >= std::chrono::hours(1)) {
            value.hourStart = now;
            value.loggedThisHour = 0;
        }
        bool const allowed = value.loggedPerCategory[category] < LoggedPerCategory
            && value.loggedThisHour < LoggedPerHour;
        if (allowed) {
            site.logged = true;
            ++value.loggedPerCategory[category];
            ++value.loggedThisHour;
            line = "[silent-fallback] ";
            line += categoryName(category);
            line += ' ';
            line += key;
            line += ": ";
            line += site.detail;
        } else if (!value.categoryCapNotice[category]) {
            value.categoryCapNotice[category] = true;
            line = "[silent-fallback] ";
            line += categoryName(category);
            line += " 已达日志上限（每类 ";
            line += std::to_string(LoggedPerCategory);
            line += " 条/会话，且全局 ";
            line += std::to_string(LoggedPerHour);
            line += " 条/小时）；后续只计数，完整统计见 diagnostics/silent-fallbacks.json";
        }

        flush(value);
    }
    if (!line.empty() && channel.log) channel.log(line);
}
}

inline void invalidInput(std::string_view detail, std::source_location location = std::source_location::current()) {
    details::report(0, detail, location);
}

inline void corruptData(std::string_view detail, std::source_location location = std::source_location::current()) {
    details::report(1, detail, location);
}
}
