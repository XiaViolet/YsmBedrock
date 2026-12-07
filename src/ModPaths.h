#pragma once
#include <filesystem>
#include <system_error>
#include <utility>
#include <vector>

namespace ysm::paths {
namespace details {
inline void moveIf(const std::filesystem::path& from, const std::filesystem::path& to) {
    std::error_code ec;
    if (!std::filesystem::exists(from, ec) || std::filesystem::exists(to, ec)) return;
    std::filesystem::create_directories(to.parent_path(), ec);
    std::filesystem::rename(from, to, ec);
    if (ec) std::filesystem::copy_file(from, to, std::filesystem::copy_options::overwrite_existing, ec);
}
inline void moveTree(const std::filesystem::path& from, const std::filesystem::path& to) {
    std::error_code ec;
    if (!std::filesystem::is_directory(from, ec) || std::filesystem::exists(to, ec)) return;
    std::filesystem::rename(from, to, ec);
    if (ec) std::filesystem::copy(from, to, std::filesystem::copy_options::recursive, ec);
}
}

inline std::filesystem::path config(std::filesystem::path const& modDir) { return modDir / "config"; }
inline std::filesystem::path cache(std::filesystem::path const& modDir) { return modDir / "cache"; }
inline std::filesystem::path diagnostics(std::filesystem::path const& modDir) { return modDir / "diagnostics"; }

inline void ensure(std::filesystem::path const& modDir) {
    std::error_code ec;
    for (auto const& dir : {config(modDir), cache(modDir), diagnostics(modDir)})
        std::filesystem::create_directories(dir, ec);
}

inline void migrate(std::filesystem::path const& modDir) {
    ensure(modDir);
    constexpr std::pair<char const*, int> files[] = {
        {"ui-settings.json", 0}, {"ui-settings.json.tmp", 0}, {"selection.json", 0},
        {"relay.json", 0}, {"room-sync.json", 0},
        {"diagnostics.enable", 0}, {"target-render-probe.enable", 0}, {"mouse-diagnostics.enable", 0},
        {"room-metrics.enable", 0}, {"pbr-draw-probe.enable", 0},
        {"model-library.json", 2}, {"relay-status.json", 2}, {"inspection.json", 2}, {"animation-startup.json", 2},
        {"animation-status.json", 2}, {"render-diagnostics.json", 2}, {"render-contexts.json", 2},
        {"runtime-status.json", 2}, {"skin-diagnostics.json", 2}, {"sound-status.json", 2},
        {"texture-status.json", 2}, {"early-texture-bindings.json", 2},
        {"particle-status.json", 2}, {"target-assignments-status.json", 2},
        {"target-rendered-status.json", 2}, {"target-render-probe-status.json", 2},
        {"target-renderer-routes.json", 2}, {"ui-input-status.json", 2}, {"ui-touch-status.json", 2},
        {"ui-mouse-status.json", 2}, {"ui-render-status.json", 2},
    };
    for (auto const& [name, slot] : files) {
        auto const& dir = slot == 0 ? config(modDir) : slot == 1 ? cache(modDir) : diagnostics(modDir);
        details::moveIf(modDir / name, dir / name);
    }
    for (char const* name : {"room-cache", "room-share", "room-diagnostics"})
        details::moveTree(modDir / name, cache(modDir) / name);
}
}
