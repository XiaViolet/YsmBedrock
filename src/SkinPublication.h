#pragma once

#include <atomic>
#include <cstdint>
#include <optional>

namespace ysm {
// Publishing may synchronously call the skin texture hook, including while restoring a failed publication.
class ScopedSkinPublish {
    std::atomic_uint& depth;
public:
    explicit ScopedSkinPublish(std::atomic_uint& value) : depth(value) { ++depth; }
    ~ScopedSkinPublish() { --depth; }
    ScopedSkinPublish(ScopedSkinPublish const&) = delete;
    ScopedSkinPublish& operator=(ScopedSkinPublish const&) = delete;
};

class SkinRefreshBudget {
    std::optional<std::uint64_t> lastAttempt;
    unsigned consecutive = 0;
public:
    static constexpr unsigned maxConsecutive = 8;

    // A new skin gets a fresh streak, but publishing it does not advance the engine frame.
    void published() { consecutive = 0; }

    bool allow(std::uint64_t frame, bool replaced) {
        // An engine callback seeing our own immediate write is not evidence of a stable frame.
        if (lastAttempt == frame) return false;
        if (!replaced) { consecutive = 0; return false; }
        if (consecutive >= maxConsecutive) return false;
        lastAttempt = frame;
        ++consecutive;
        return true;
    }
};
}
