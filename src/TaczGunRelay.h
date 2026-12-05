#pragma once
#include "TaczGunState.h"
#include <chrono>
#include <cmath>
#include <cstdint>
#include <deque>
#include <optional>

namespace ysm::tacz {
// The v1 provider exposes recoil as a short, descending cooldown on the gun owner.
// Carry the most recent edge across room polls. Absolute clocks never cross machines.
using GunClock = std::chrono::steady_clock;
constexpr unsigned shotWindowMs = 500;
struct GunPose {
    std::string id, type;
    std::uint32_t shot = 0, reload = 0;
    unsigned shotAgeMs = shotWindowMs, aim = 0;
    bool reloading = false;
    // Global shot counter at equip time. Older peers omit this field.
    std::optional<std::uint32_t> equipShotBase{};
};
inline bool validGunName(std::string_view s) {
    return s.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_./:-") == std::string_view::npos;
}
class GunPublisher {
    std::optional<GunPose> current;
    GunClock::time_point lastShot{};
    std::uint32_t shots = 0, reloads = 0;
    int previousCooldown = 0;
public:
    void observe(std::optional<GunState> const& state, GunClock::time_point now) {
        if (!state || state->gunId.empty() || state->gunId.size() > 128 || state->type.size() > 63
            || !validGunName(state->gunId) || !validGunName(state->type)) {
            current.reset();
            previousCooldown = 0;
            return;
        }
        if (!current || current->id != state->gunId) {
            current = GunPose{state->gunId, state->type, shots, reloads};
            current->equipShotBase = shots;
            lastShot = {};
            previousCooldown = 0;
        }
        if (state->fireCooldownMs > previousCooldown) {
            current->shot = ++shots;
            lastShot = now;
        }
        if (state->reloading && !current->reloading) current->reload = ++reloads;
        current->reloading = state->reloading;
        current->aim = static_cast<unsigned>(std::lround(std::clamp(state->aim, 0.f, 1.f) * 255.f));
        previousCooldown = state->fireCooldownMs;
    }
    std::optional<GunPose> snapshot(GunClock::time_point now) const {
        auto result = current;
        if (result && lastShot != GunClock::time_point{}) {
            auto age = std::chrono::duration_cast<std::chrono::milliseconds>(now - lastShot).count();
            result->shotAgeMs = static_cast<unsigned>(std::clamp<std::int64_t>(age, 0, shotWindowMs));
        }
        return result;
    }
};
class GunObserver {
    std::optional<GunPose> current;
    // The wire carries the newest edge's age and a cumulative count. Space a
    // batch across the observed poll interval rather than restarting recoil
    // on consecutive fast render passes.
    struct Shot { GunClock::time_point due, expires; };
    static constexpr std::size_t maxPendingShots = 16;
    std::deque<Shot> pendingShots;
    GunClock::time_point lastReceipt{};
    bool skipReload = false, pendingReload = false;
public:
    void receive(std::optional<GunPose> const& next, bool initial, GunClock::time_point now) {
        if (!next) { current.reset(); pendingShots.clear(); skipReload = pendingReload = false; return; }
        bool switched = !current || current->id != next->id || current->equipShotBase != next->equipShotBase;
        if (initial || switched) pendingShots.clear();
        const std::uint32_t edges = !switched ? next->shot - current->shot
            : next->equipShotBase ? next->shot - *next->equipShotBase : std::uint32_t(next->shot != 0);
        if (!initial && !switched && edges > UINT32_MAX / 2) return;
        if (!initial && edges && next->shotAgeMs < shotWindowMs) {
            using Ms = std::chrono::milliseconds;
            const auto latest = now - Ms(next->shotAgeMs);
            const auto spacing = std::clamp(std::chrono::duration_cast<Ms>(latest - lastReceipt)
                / static_cast<Ms::rep>(edges), Ms(20), Ms(125));
            const auto count = std::min<std::size_t>(edges, maxPendingShots);
            std::erase_if(pendingShots, [now](Shot const& shot) { return now >= shot.expires; });
            while (pendingShots.size() + count > maxPendingShots) pendingShots.pop_front();
            auto due = pendingShots.empty() ? now : std::max(now, pendingShots.back().due + spacing);
            for (auto remaining = count; remaining > 0; --remaining) {
                const auto age = spacing * static_cast<Ms::rep>(remaining - 1);
                const auto expires = latest - age + Ms(shotWindowMs);
                if (due >= expires) continue;
                pendingShots.push_back({due, expires});
                due += spacing;
            }
        }
        lastReceipt = now;
        if (initial) {
            skipReload = next->reloading;
            pendingReload = false;
        } else if (switched || !next->reloading || next->reload != current->reload) {
            skipReload = false;
            pendingReload = next->reloading;
        }
        current = next;
    }
    std::optional<GunState> sample(std::string const& heldId, GunClock::time_point now) {
        if (!current || current->id != heldId) return {};
        while (!pendingShots.empty() && now >= pendingShots.front().expires) pendingShots.pop_front();
        bool shot = !pendingShots.empty() && now >= pendingShots.front().due;
        if (shot) pendingShots.pop_front();
        auto state = GunState{current->type, heldId, current->aim / 255.f, current->reloading && !skipReload,
            shot ? 1 : 0, shot, true, pendingReload};
        pendingReload = false;
        return state;
    }
};
}
