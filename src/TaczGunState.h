#pragma once
#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace ysm::tacz {
// Snapshot of a third-party gun mod's animation state for one actor. TaCZ
// publishes it through a small C surface; the clip names a model authors are
// derived from these fields, so the struct stays free of render types and this
// header (the whole clip rule set) has no dependency beyond the standard
// library.
struct GunState {
    std::string type;              // pack index type: "rifle", "pistol", ...
    std::string gunId;             // "tacz:ak47"
    float aim = 0.f;               // synced 0..1 aiming progress
    bool reloading = false;
    int fireCooldownMs = 0;        // positive briefly after a shot
};

// Clip type suffixes for one pack type. YSM authors write tac:hold:rifle / :pistol
// / :rpg, and the Java provider folds every other gun type (smg, shotgun, sniper,
// dmr, mg) into the rifle poses. Both are tried, the exact pack type first.
inline std::vector<std::string> clipTypes(std::string const& raw) {
    std::vector<std::string> out;
    if (!raw.empty()) out.push_back(raw);
    auto folded = raw == "pistol" || raw == "rpg" ? raw : std::string("rifle");
    if (std::find(out.begin(), out.end(), folded) == out.end()) out.push_back(std::move(folded));
    return out;
}
// Clip candidates in precedence order, most specific first. A model may
// override one exact gun ("tac:hold$tacz:ak47"); the Java original then falls
// back to the pose type, then to the untyped clip.
inline void appendTyped(std::vector<std::string>& out, std::string_view prefix, GunState const& state) {
    for (auto const& type : clipTypes(state.type)) {
        out.emplace_back(std::string(prefix) + ":" + type);
        // Packs authored for the older gun layer ship <name>:<type>:old next to
        // the current clip; keep it as the least specific typed fallback.
        out.emplace_back(std::string(prefix) + ":" + type + ":old");
    }
    out.emplace_back(prefix);
}
inline std::vector<std::string> holdClips(GunState const& state, bool sprinting, bool climbing) {
    std::vector<std::string> result;
    if (!state.gunId.empty()) result.emplace_back("tac:hold$" + state.gunId);
    if (climbing) {
        // The shipped model packs spell the two climbing poses in this order:
        // a moving crawl uses tac:climb:<type>, a still one tac:climbing:<type>.
        appendTyped(result, "tac:climb", state);
        appendTyped(result, "tac:climbing", state);
    } else if (state.aim > 0.f) {
        appendTyped(result, "tac:aim", state);
    } else if (sprinting) {
        appendTyped(result, "tac:run", state);
        appendTyped(result, "tac:hold", state);
    } else {
        appendTyped(result, "tac:hold", state);
    }
    return result;
}
inline std::vector<std::string> useClips(GunState const& state, bool climbing) {
    std::vector<std::string> result;
    if (state.reloading) {
        if (!state.gunId.empty()) result.emplace_back("tac:reload$" + state.gunId);
        appendTyped(result, "tac:reload", state);
        return result;
    }
    if (state.fireCooldownMs <= 0) return result;
    if (!state.gunId.empty()) result.emplace_back("tac:fire$" + state.gunId);
    if (climbing) {
        appendTyped(result, "tac:climbing:fire", state);
        return result;
    }
    // Current YSM names the shot variants after the pose; older model packs
    // (including the ones shipped for this port) use tac:fire:<type>.
    if (state.aim > 0.f) {
        appendTyped(result, "tac:aim:fire", state);
        appendTyped(result, "tac:fire:aim", state);
    } else {
        appendTyped(result, "tac:hold:fire", state);
        appendTyped(result, "tac:fire", state);
    }
    return result;
}
}
