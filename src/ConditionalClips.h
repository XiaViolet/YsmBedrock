#pragma once
#include "JavaVanillaInputs.h"
#include <algorithm>
#include <map>
#include <string>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace ysm {

class ConditionalClips {
    struct Entry {
        std::string clip;
        std::string tag;
    };
    std::map<std::string, std::vector<Entry>> groups;
public:
    void add(std::string const& clip) {
        auto split = clip.find_first_of("$#");
        if (split == std::string::npos)
            return;
        auto& tags = groups[clip.substr(0, split)];
        if (clip[split] != '#')
            return;
        auto tag = canonicalRegistryId(std::string_view(clip).substr(split + 1));
        if (tag.empty())
            return;
        tags.push_back({clip, std::move(tag)});
    }
    std::string matchingTag(std::string const& group, std::span<std::string const> tags) const {
        if (tags.empty())
            return {};
        auto found = groups.find(group);
        if (found == groups.end())
            return {};
        for (auto const& entry : found->second)
            if (hasJavaItemTag(tags, entry.tag)) return entry.clip;
        return {};
    }
};
}
