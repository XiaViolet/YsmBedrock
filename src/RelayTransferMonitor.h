#pragma once
#include "ModelLoadProgress.h"
#include <algorithm>
#include <chrono>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace ysm {
// ModelRelay copies share one monitor so the player-preparation and manual selection workers obey the same limit.
class RelayTransferMonitor {
    using Clock = std::chrono::steady_clock;
public:
    struct Status {
        std::string key;
        ModelLoadProgress progress;
        std::uint64_t bytesPerSecond = 0;
    };
    class Transfer {
        RelayTransferMonitor& owner;
        Status status;
        Clock::time_point started = Clock::now();
    public:
        Transfer(RelayTransferMonitor& owner, std::string key, std::size_t bytes)
            : owner(owner), status{std::move(key), {ModelLoadProgress::Verifying, 0, bytes}} {
            std::lock_guard lock(owner.mutex);
            owner.active.emplace(this, &status);
        }
        Transfer(Transfer const&) = delete;
        ~Transfer() { std::lock_guard lock(owner.mutex); owner.active.erase(this); }
        void phase(ModelLoadProgress::Phase phase) {
            std::lock_guard lock(owner.mutex);
            status.progress.phase = phase;
            if (phase == ModelLoadProgress::Downloading) started = Clock::now();
            else status.bytesPerSecond = 0;
        }
        void received(std::size_t bytes) {
            Clock::time_point until;
            {
                std::lock_guard lock(owner.mutex);
                auto now = Clock::now();
                // Reserve a bounded chunk of shared bandwidth. Sleep only on the download worker.
                until = std::max(now, owner.available) + std::chrono::microseconds(bytes * 1000000ull / owner.limit);
                owner.available = until;
            }
            std::this_thread::sleep_until(until);
            std::lock_guard lock(owner.mutex);
            status.progress.completed += bytes;
            auto seconds = std::chrono::duration<double>(Clock::now() - started).count();
            if (seconds > 0) status.bytesPerSecond = static_cast<std::uint64_t>(status.progress.completed / seconds);
        }
    };
    std::vector<Status> snapshot() const {
        std::lock_guard lock(mutex);
        std::vector<Status> result;
        for (auto const& [transfer, status] : active) result.push_back(*status);
        return result;
    }
    std::uint64_t rateLimit() const { std::lock_guard lock(mutex); return limit; }
    void cycleLimit() {
        std::lock_guard lock(mutex);
        constexpr std::uint64_t limits[]{256u << 10, 1u << 20, 2u << 20, 4u << 20};
        auto next = std::upper_bound(std::begin(limits), std::end(limits), limit);
        limit = next == std::end(limits) ? limits[0] : *next;
    }
private:
    mutable std::mutex mutex;
    std::map<Transfer const*, Status const*> active;
    Clock::time_point available{};
    std::uint64_t limit = 1u << 20;
};
}
