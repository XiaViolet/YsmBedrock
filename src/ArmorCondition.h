#pragma once

#include "JavaVanillaInputs.h"

#include <algorithm>
#include <array>
#include <map>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ysm {

class ArmorCondition {
public:

    static constexpr std::array<std::string_view, 6> Slots{"mainhand", "offhand", "feet", "legs", "chest", "head"};

    static bool isSlot(std::string_view name) { return std::ranges::find(Slots, name) != Slots.end(); }

    void addTest(std::string_view clip) {
        auto split = clip.find_first_of("$#");
        if (split == std::string_view::npos) return;
        auto slot = clip.substr(0, split);
        if (!isSlot(slot)) return;
        auto id = canonicalRegistryId(clip.substr(split + 1));
        if (id.empty()) return;
        auto& tests = slots[std::string(slot)];
        if (clip[split] == '#') {
            if (std::ranges::none_of(tests.tags, [&](TagTest const& test) { return test.tag == id; }))
                tests.tags.push_back({std::move(id), std::string(clip)});
        } else tests.ids.try_emplace(std::move(id), std::string(clip));
    }

    bool hasTest(std::string_view slot) const { return slots.find(slot) != slots.end(); }

    std::string doTest(std::string_view slot, std::string_view itemId, std::span<std::string const> tags) const {
        if (itemId.empty() || itemId == "minecraft:air") return {};
        auto found = slots.find(slot);
        if (found == slots.end()) return {};
        if (auto id = canonicalRegistryId(itemId); !id.empty()) {
            auto match = found->second.ids.find(id);
            if (match != found->second.ids.end()) return match->second;
        }
        for (auto const& test : found->second.tags)
            if (hasJavaItemTag(tags, test.tag)) return test.clip;
        return {};
    }

    std::vector<std::string> ids(std::string_view slot) const {
        auto found = slots.find(slot);
        if (found == slots.end()) return {};
        std::vector<std::string> result;
        for (auto const& [id, clip] : found->second.ids) result.push_back(id);
        return result;
    }
    std::vector<std::string> tags(std::string_view slot) const {
        auto found = slots.find(slot);
        if (found == slots.end()) return {};
        std::vector<std::string> result;
        for (auto const& test : found->second.tags) result.push_back(test.tag);
        return result;
    }
    std::size_t registeredSlots() const { return slots.size(); }

private:
    struct TagTest {
        std::string tag;
        std::string clip;
    };
    struct Tests {
        std::map<std::string, std::string, std::less<>> ids;
        std::vector<TagTest> tags;
    };
    std::map<std::string, Tests, std::less<>> slots;
};

}
