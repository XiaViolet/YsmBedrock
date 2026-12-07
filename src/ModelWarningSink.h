#pragma once

#include <atomic>
#include <filesystem>
#include <string>
#include <vector>

namespace ysm::modelwarnings {
using Sink = void (*)(std::filesystem::path const&, std::vector<std::string> const&);
inline std::atomic<Sink> sink{nullptr};

// Standalone loaders keep their own warning list without installing the mod's logger or file writer.
inline void record(std::filesystem::path const& source, std::vector<std::string> const& warnings) {
    if (auto receive = sink.load(std::memory_order_acquire)) receive(source, warnings);
}
}
