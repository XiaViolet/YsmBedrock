#pragma once
#include "AnimationSampler.h"
#include <algorithm>
#include <string_view>
#include <utility>
#include <vector>

namespace ysm {
// One table of source names is shared by all players using a compiled model.
class BodyPoseLayout {
    std::vector<std::string> names;
    friend class IndexedBodyPose;
public:
    static constexpr std::size_t missing = std::string_view::npos;
    explicit BodyPoseLayout(std::map<std::string, std::string> const& nativeToSource) {
        names.reserve(nativeToSource.size());
        for (auto const& entry : nativeToSource) names.push_back(entry.second);
        std::sort(names.begin(), names.end());
        names.erase(std::unique(names.begin(), names.end()), names.end());
    }
    std::size_t slot(std::string_view name) const {
        auto found = std::lower_bound(names.begin(), names.end(), name);
        return found != names.end() && *found == name ? static_cast<std::size_t>(found - names.begin()) : missing;
    }
};

// Each player owns the sample and the pointers into it. Render passes reuse
// this index until an action clears or replaces the sample.
class IndexedBodyPose {
    Pose pose;
    std::vector<BonePose const*> slots;
public:
    IndexedBodyPose() = default;
    IndexedBodyPose(IndexedBodyPose const&) = delete;
    IndexedBodyPose& operator=(IndexedBodyPose const&) = delete;
    Pose const& values() const { return pose; }
    BonePose const* at(std::size_t slot) const { return slot < slots.size() ? slots[slot] : nullptr; }
    void clear() { slots.clear(); pose.clear(); }
    void replace(Pose&& next, BodyPoseLayout const& layout) {
        slots.resize(layout.names.size());
        pose = std::move(next);
        auto bone = pose.begin();
        for (std::size_t i = 0; i < slots.size(); ++i) {
            auto const& name = layout.names[i];
            while (bone != pose.end() && bone->first < name) ++bone;
            if (bone != pose.end() && bone->first == name) {
                slots[i] = &bone->second;
                ++bone;
            } else slots[i] = nullptr;
        }
    }
};
}
