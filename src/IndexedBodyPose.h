#pragma once
#include "AnimationSampler.h"
#include <algorithm>
#include <string_view>
#include <utility>
#include <vector>

namespace ysm {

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

class IndexedBodyPose {
    Pose pose;
    std::vector<BonePose const*> slots;
public:
    IndexedBodyPose() = default;
    IndexedBodyPose(IndexedBodyPose const&) = delete;
    IndexedBodyPose& operator=(IndexedBodyPose const&) = delete;
    Pose const& values() const { return pose; }
    BonePose const* at(std::size_t slot) const { return slot < slots.size() ? slots[slot] : nullptr; }
    BonePose const* forBinding(std::string const& source, std::size_t bodySlot,
                               Pose const* overridePose) const {
        if (!overridePose) return at(bodySlot);
        auto found = overridePose->find(source);
        return found == overridePose->end() ? nullptr : &found->second;
    }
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
