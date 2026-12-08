#pragma once
#include <chrono>
#include <algorithm>

namespace ysm {
inline constexpr int kMenuPreviewFpsCeiling = 240;
inline int menuPreviewFps(int requested, int displayHz, int quality) {
    constexpr int limits[]{60, 120, kMenuPreviewFpsCeiling};
    return std::min(requested > 0 ? requested : displayHz, limits[std::clamp(quality, 0, 2)]);
}

class PortraitCadence {
    using Clock = std::chrono::steady_clock;
    Clock::time_point next{};
    int fps = 60;
public:
    int rate() const { return fps; }
    void reset() { next = {}; }
    void rate(int value) {
        int limit = std::clamp(value, 5, kMenuPreviewFpsCeiling);
        if (limit != fps) { fps = limit; reset(); }
    }
    bool due(Clock::time_point now) const { return next == Clock::time_point{} || now >= next; }
    void submitted(Clock::time_point now) {
        auto period = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(1.0 / fps));
        if (due(now)) next = next == Clock::time_point{} || now - next >= period ? now + period : next + period;
    }
};
}
