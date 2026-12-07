#pragma once

#include "UiTextAtlas.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <system_error>

#ifndef YSM_UITEXT_PREWARM_NO_CLIENT
#include "mc/client/game/IClientInstance.h"
#include "mc/client/gui/GuiData.h"
#include "mc/client/gui/ScreenSizeData.h"
#endif

namespace ysm {
namespace uiTextPrewarm {

inline constexpr char disableFile[] = "ui-text-prewarm.disable";

inline std::uint64_t signature(UiSnapshot const& snapshot) {
    std::uint64_t hash = 1469598103934665603ull;
    auto mix = [&](std::uint64_t value) { hash ^= value; hash *= 1099511628211ull; };
    auto text = [&](std::string const& value) { for (unsigned char c : value) mix(c); mix(0x9e); };
    text(snapshot.source); text(snapshot.texture); text(snapshot.message); text(snapshot.locale);
    text(snapshot.browseLoading);
    mix(snapshot.generation);
    mix(snapshot.catalog.size()); mix(snapshot.textures.size()); mix(snapshot.clips.size());
    mix(snapshot.players.size()); mix(snapshot.values.size()); mix(snapshot.room.size());
    mix(snapshot.descriptor.size()); mix(snapshot.language.size()); mix(snapshot.settings.size());
    mix(static_cast<std::uint64_t>(snapshot.enabled) | (static_cast<std::uint64_t>(snapshot.loading) << 1) |
        (static_cast<std::uint64_t>(snapshot.tacz) << 2) | (static_cast<std::uint64_t>(snapshot.browsing != nullptr) << 3));
    return hash;
}

inline void observe(UiSnapshot const& snapshot, bool menuOpen, float width, float height,
                    float hotbarTop, float density, bool enabled) {
    struct State {
        bool attempted = false, stopped = false;
        std::size_t builds = 0;
        std::uint64_t signature = 0;
        float width = 0, height = 0, hotbarTop = 0, density = 0;
        std::chrono::steady_clock::time_point first{}, lastBuild{};
    };
    static State state;
    if (!enabled || state.stopped) return;
    if (menuOpen) { state.stopped = true; return; }
    if (!(width > 0) || !(height > 0) || !std::isfinite(density)) return;
    auto now = std::chrono::steady_clock::now();
    if (!state.attempted) state.first = now;
    constexpr std::size_t maxBuilds = 8;
    constexpr auto minInterval = std::chrono::milliseconds(150);
    constexpr auto deadline = std::chrono::seconds(8);
    if (state.builds >= maxBuilds || now - state.first > deadline) { state.stopped = true; return; }

    auto current = signature(snapshot);
    bool geometryChanged = state.width != width || state.height != height ||
        state.hotbarTop != hotbarTop || state.density != density;
    if (state.attempted && (current == state.signature && !geometryChanged || now - state.lastBuild < minInterval)) return;

    YsmUi replica;
    replica.open(false);
    replica.update(snapshot);
    auto const& scene = replica.draw(width, height, hotbarTop);
    auto split = std::min(scene.overlayStart, scene.paint.size());
    prewarmUiTextMasks(std::span<UiPaint const>(scene.paint).first(split), density);
    state.attempted = true;
    state.builds += 1;
    state.signature = current;
    state.width = width; state.height = height; state.hotbarTop = hotbarTop; state.density = density;
    state.lastBuild = now;
}

inline bool disabled(std::filesystem::path const& configDir) {
    static std::atomic<int> cached{-1};
    if (cached.load(std::memory_order_relaxed) < 0) {
        std::error_code code;
        cached.store(std::filesystem::exists(configDir / disableFile, code) ? 1 : 0, std::memory_order_relaxed);
    }
    return cached.load(std::memory_order_relaxed) != 0;
}

#ifndef YSM_UITEXT_PREWARM_NO_CLIENT

inline void observe(UiSnapshot const& snapshot, bool menuOpen, IClientInstance& client,
                    std::filesystem::path const& configDir) {
    if (disabled(configDir)) return;
    auto gui = client.getGuiData();
    auto const& size = *gui->mScreenSizeData;
    auto width = size.clientUIScreenSize->x;
    auto height = size.clientUIScreenSize->y;
    if (!(width > 0) || !(height > 0)) return;
    auto density = std::clamp(std::min(size.clientScreenSize->x / width, size.clientScreenSize->y / height), .5f, 12.f);
    auto hotbarTop = (*gui->mHUDHotbarRectangle)._y0;
    observe(snapshot, menuOpen, width, height, hotbarTop, density, true);
}
#endif

}
}
