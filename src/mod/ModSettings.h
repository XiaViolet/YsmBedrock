#pragma once

#include "KeyBindings.h"
#include "ModPaths.h"
#include "ui/UiMetrics.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>

namespace ysm::settings {
namespace details {
inline constexpr std::size_t MaxSettingsBytes = 65536;

inline constexpr std::size_t MaxFavorites = 512;
inline constexpr std::size_t MaxFavoriteBytes = 128;

inline bool acceptList(Json const& saved, Json& slot, bool players) {
    if (!saved.is_array()) return false;
    Json list = Json::array();
    for (auto const& item : saved) {
        if (list.size() >= (players ? 1024 : MaxFavorites)) break;
        if (!item.is_string()) continue;
        auto const& text = item.get_ref<std::string const&>();
        if (text.empty() || text.size() > (players ? 64 : MaxFavoriteBytes)) continue;
        if (players && !text.starts_with("uuid:") && text.find_first_not_of("0123456789") != text.npos) continue;
        if (std::find(list.begin(), list.end(), text) != list.end()) continue;
        list.push_back(text);
    }
    slot = std::move(list);
    return true;
}

inline bool accept(Json const& current, Json const& saved, Json& slot, std::string const& key) {
    if (current.is_boolean()) {
        if (!saved.is_boolean()) return false;
        slot = saved;
        return true;
    }
    if (key == "favorites" || key == "hidden_players") return acceptList(saved, slot, key == "hidden_players");
    if (key == "loading_state_position" || key == "hud_loading_state_position" ||
        key == "catalog_sort" || key == "hud_catalog_sort") {
        if (!saved.is_number_integer()) return false;
        slot = static_cast<int>(std::clamp(saved.get<double>(), 0., key.ends_with("position") ? 5. : 2.));
        return true;
    }
    if (key == "key_model_menu" || key == "key_roulette") {
        if (!saved.is_string()) return false;

        auto chord = KeyChord::parse(saved.get<std::string>());
        if (!chord) return false;
        slot = chord->text();
        return true;
    }
    if (key == "menu_theme" || key == "preview_quality" || key == "preview_fps") {
        if (!saved.is_number_integer()) return false;
        auto low = key == "preview_fps" ? 15 : 0;
        auto high = key == "menu_theme" ? 3 : key == "preview_quality" ? 2 : 240;
        slot = key == "preview_fps" && saved == 0 ? 0 :
            static_cast<int>(std::clamp(saved.get<double>(), double(low), double(high)));
        return true;
    }
    if (key == "ui_scale") {

        if (!saved.is_number_integer()) return false;
        slot = std::clamp(saved.get<int>(), ui::uiScaleMin, ui::uiScaleMax);
        return true;
    }
    if (key == "hud_fps") {
        if (!saved.is_number_integer()) return false;
        slot = static_cast<int>(std::clamp(saved.get<double>(), 5.0, 60.0));
        return true;
    }
    if (key == "sound_volume" || key.starts_with("hud_")) {
        if (!saved.is_number_integer()) return false;
        slot = static_cast<int>(std::clamp(saved.get<double>(), 0.0, 100.0));
        return true;
    }
    return false;
}
}

inline std::filesystem::path file(std::filesystem::path const& modDir) {
    return paths::config(modDir) / "ui-settings.json";
}

inline bool debugOverlayEnabled(std::filesystem::path const& modDir, Json const& values) {
    if (values.value("debug_overlay", false)) return true;
    static std::filesystem::path cachedConfig;
    static bool diagnosticsFile = false;
    auto config = paths::config(modDir);
    if (cachedConfig != config) {
        cachedConfig = config;
        diagnosticsFile = std::filesystem::exists(config / "diagnostics.enable");
    }
    return diagnosticsFile;
}

inline Json load(std::filesystem::path const& modDir, Json defaults) {
    auto const path = file(modDir);
    std::error_code sizeError;
    if (!std::filesystem::exists(path) || std::filesystem::file_size(path, sizeError) > details::MaxSettingsBytes
        || sizeError)
        return defaults;
    try {
        std::ifstream stream(path);
        auto input = Json::parse(stream);
        // Old releases persisted 60 even when the player never chose a menu frame limit.
        if (!input.contains("preview_fps_v2") && input.contains("preview_fps") && input["preview_fps"] == 60)
            input["preview_fps"] = 0;
        // Existing installs can contain either spelling. Prefer the key the runtime previously consumed.
        for (auto const& [canonical, alias] : {std::pair{"disable_other_models", "disable_other_model"},
                 std::pair{"hud_loading_state_position", "loading_state_position"}, std::pair{"hud_catalog_sort", "catalog_sort"}}) {
            if (!defaults.contains(canonical)) continue;
            Json normalized = defaults.at(canonical);
            for (auto key : {alias, canonical}) if (input.contains(key))
                details::accept(defaults.at(canonical), input.at(key), normalized, canonical);
            input[alias] = normalized;
            input[canonical] = normalized;
        }
        for (auto const& [key, value] : defaults.items()) {
            auto saved = input.find(key);
            if (saved == input.end()) continue;
            details::accept(value, *saved, defaults[key], key);
        }
    } catch (std::exception const&) {

    }
    return defaults;
}

inline bool save(std::filesystem::path const& modDir, Json const& values) {
    auto const path = file(modDir);
    auto const temporary = path.string() + ".tmp";
    try {
        std::filesystem::create_directories(path.parent_path());
        {
            std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
            out << values.dump(2);
            if (!out) return false;
        }
        std::error_code renameError;
        std::filesystem::rename(temporary, path, renameError);
        return !renameError;
    } catch (std::exception const&) {
        std::error_code cleanupError;
        std::filesystem::remove(temporary, cleanupError);
        return false;
    }
}
}
