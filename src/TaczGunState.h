#pragma once
#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace ysm::tacz {

struct GunState {
    std::string type;
    std::string gunId;
    float aim = 0.f;
    bool reloading = false;
    int fireCooldownMs = 0;
    bool shotPulse = false, fromRoom = false, reloadPulse = false;
    int meleeCooldownMs = 0, drawCooldownMs = 0;
};

enum class CrawlPose { None, Moving, Still };

inline std::string_view gunFamily(std::string_view type) {
    return type == "pistol" || type == "rpg" ? type : "rifle";
}

inline void appendTyped(std::vector<std::string>& out, std::string const& prefix, GunState const& state) {
    if (!state.gunId.empty()) out.push_back(prefix + "$" + state.gunId);
    auto family = gunFamily(state.type);
    auto typed = prefix + ":" + std::string(family);
    out.push_back(typed);
    if (!state.type.empty() && state.type != family) {
        auto extended = prefix + ":" + state.type;
        out.push_back(extended);
        out.push_back(extended + ":old");
    }
    out.push_back(typed + ":old");
    out.push_back(prefix);
}
inline std::vector<std::string> holdClips(GunState const& state, bool sprinting, CrawlPose crawl) {
    std::vector<std::string> result;
    if (crawl != CrawlPose::None) {
        appendTyped(result, crawl == CrawlPose::Moving ? "tac:climb" : "tac:climbing", state);
    } else if (state.aim > 0.f) {
        appendTyped(result, "tac:aim", state);
    } else if (sprinting) {
        appendTyped(result, "tac:run", state);
    }
    appendTyped(result, "tac:hold", state);
    return result;
}
inline std::vector<std::string> useClips(GunState const& state, CrawlPose crawl) {
    std::vector<std::string> result;
    if (state.reloading) {
        appendTyped(result, "tac:reload", state);
        return result;
    }
    if (state.meleeCooldownMs > 0) {
        appendTyped(result, "tac:melee", state);
        return result;
    }
    if (state.fireCooldownMs <= 0 && !state.shotPulse) return result;
    if (crawl == CrawlPose::Still) {
        appendTyped(result, "tac:climbing:fire", state);
    } else if (state.aim > 0.f) {
        appendTyped(result, "tac:aim:fire", state);
        appendTyped(result, "tac:fire:aim", state);
    } else {
        appendTyped(result, "tac:hold:fire", state);
    }

    appendTyped(result, "tac:fire", state);
    return result;
}
}
