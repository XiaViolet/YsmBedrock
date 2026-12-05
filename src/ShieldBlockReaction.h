#pragma once
#include <cstdint>
#include <optional>

namespace ysm {
class ShieldBlockReaction {
    std::optional<std::int64_t> hit;
    std::int64_t previousTick = -1, normalStamp = 0, damagedStamp = 0;
    bool wasBlocked = false;
public:
    bool sample(std::int64_t tick, bool blocked, std::int64_t normal, std::int64_t damaged) {
        if (tick < previousTick) *this = {};
        // Bedrock replicates short hit flags and actor-local timestamps. A new
        // timestamp can record another hit before the previous flag falls.
        if ((blocked && !wasBlocked) || (previousTick >= 0 &&
            ((normal && normal != normalStamp) || (damaged && damaged != damagedStamp)))) hit = tick;
        previousTick = tick;
        normalStamp = normal;
        damagedStamp = damaged;
        wasBlocked = blocked;
        // Java writes 5 on a block and removes the entry on the tick after 0.
        return hit && tick - *hit <= 5;
    }
};
}
