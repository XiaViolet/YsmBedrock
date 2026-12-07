#pragma once

#include "ModelWarningSink.h"
#include "ModReports.h"
#include <algorithm>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ysm::modelwarnings {

inline constexpr std::size_t LoggedPerModel = 8;

namespace details {

struct Store {
    std::mutex mutex;
    std::map<std::string, std::vector<std::string>> models;
    bool started = false;
};
inline Store& store() {
    static Store instance;
    return instance;
}
inline std::string utf8(std::filesystem::path const& path) {
    auto text = path.u8string();
    return {reinterpret_cast<char const*>(text.data()), text.size()};
}

inline Json modelRecord(std::string const& source, std::vector<std::string> const& warnings) {
    return Json{{"source", source}, {"count", warnings.size()}, {"entries", warnings}};
}
}

inline std::string sourceKey(std::filesystem::path const& source) {
    std::vector<std::string> parts;
    for (auto const& component : source) parts.push_back(details::utf8(component));
    std::size_t start = parts.empty() ? 0 : parts.size() - 1;
    for (std::size_t i = parts.size(); i > 0; --i) {
        if (parts[i - 1] == "models") {
            start = i;
            break;
        }
    }
    std::string result;
    for (std::size_t i = start; i < parts.size(); ++i) {
        if (!result.empty()) result += '/';
        result += parts[i];
    }
    return result;
}

inline Json describe(std::filesystem::path const& source, std::vector<std::string> const& warnings) {
    return details::modelRecord(sourceKey(source), warnings);
}

namespace details {

inline bool merge(Store& state, std::string const& key, std::vector<std::string> const& warnings) {
    auto found = state.models.find(key);
    if (warnings.empty()) {
        if (found == state.models.end()) return false;
        state.models.erase(found);
        return true;
    }
    if (found != state.models.end() && found->second == warnings) return false;
    state.models.insert_or_assign(key, warnings);
    return true;
}

inline Json snapshot(Store const& state) {
    std::size_t total = 0;
    Json models = Json::array();
    for (auto const& [source, warnings] : state.models) {
        total += warnings.size();
        models.push_back(modelRecord(source, warnings));
    }
    return Json{{"count", total}, {"models", std::move(models)}};
}

inline void flush(Json const& report) {
    auto& channel = report::warningChannel();
    if (channel.root.empty()) return;
    try {
        if (report::Writer(channel.root).write("model-warnings.json", report)) return;
        if (channel.log) channel.log("[model-warnings] 无法写入 diagnostics/model-warnings.json");
    } catch (std::exception const& error) {
        if (channel.log) channel.log(std::string("[model-warnings] 汇总文件写入失败: ") + error.what());
    }
}

inline void logLoad(std::string const& source, std::vector<std::string> const& warnings) {
    auto const& channel = report::warningChannel();
    if (!channel.log || warnings.empty()) return;
    auto logged = std::min(warnings.size(), LoggedPerModel);
    std::string summary = "[model-warnings] " + source + ": 共 " + std::to_string(warnings.size()) + " 条加载警告";
    summary += logged < warnings.size()
        ? "（日志只打印前 " + std::to_string(logged) + " 条，完整清单见 diagnostics/model-warnings.json）"
        : "（完整清单见 diagnostics/model-warnings.json）";
    channel.log(summary);
    for (std::size_t i = 0; i < logged; ++i) {
        channel.log("[model-warnings] " + source + " (" + std::to_string(i + 1) + "/"
            + std::to_string(warnings.size()) + "): " + warnings[i]);
    }
}
}

inline void reportLoad(std::filesystem::path const& source, std::vector<std::string> const& warnings) {
    auto const& channel = report::warningChannel();

    if (channel.root.empty() && !channel.log) return;
    auto key = sourceKey(source);
    bool changed = false;
    Json report;
    {
        auto& state = details::store();
        std::scoped_lock lock(state.mutex);
        changed = details::merge(state, key, warnings);

        if (!state.started) {
            state.started = true;
            changed = true;
        }
        if (changed) report = details::snapshot(state);
    }
    if (changed) details::flush(report);
    details::logLoad(key, warnings);
}
}
