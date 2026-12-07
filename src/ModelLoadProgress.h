#pragma once
#include <cstdint>
#include <optional>

namespace ysm {
struct ModelLoadProgress {
    enum Phase { Idle, Discovering, Processing, Downloading, Verifying, Preparing, Finalizing };
    Phase phase = Idle;
    std::uint64_t completed = 0, total = 0;
    bool operator==(ModelLoadProgress const&) const = default;
    static ModelLoadProgress local(bool applying, std::optional<unsigned> steps, bool discovering) {
        if (applying) return {Finalizing, 4, 4};
        if (steps) return {Processing, *steps, 4};
        return {discovering ? Discovering : Idle};
    }
};
}
