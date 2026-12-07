#pragma once

#include <algorithm>
#include <array>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ysm::innerClassify {

struct Category {
    std::string_view id;
    std::string_view javaTag;
};

inline std::span<Category const> categories() {
    static constexpr std::array<Category, 11> table{{
        {"sword", "ysm:swords"}, {"axe", "ysm:axes"}, {"pickaxe", "ysm:pickaxes"},
        {"shovel", "ysm:shovels"}, {"hoe", "ysm:hoes"}, {"shield", "ysm:shields"},
        {"crossbow", "ysm:crossbows"}, {"bow", "ysm:bows"}, {"fishing_rod", "ysm:fishing_rods"},
        {"spear", "ysm:tridents"}, {"throwable_potion", "ysm:throwable_potion"}}};
    return table;
}

inline std::string_view platformMissingCategory() { return "slashblade"; }

inline bool isKnownCategory(std::string_view name) {
    return std::ranges::any_of(categories(), [name](Category const& category) { return category.id == name; });
}

inline bool hasTag(std::span<std::string const> tags, std::string_view tag) {
    return std::ranges::find(tags, tag) != tags.end();
}

inline std::string getClassify(std::string_view portCategory, std::span<std::string const> tags) {
    for (auto const& category : categories())
        if (portCategory == category.id || hasTag(tags, category.javaTag)) return std::string(category.id);
    return {};
}

inline std::string doClassifyTest(std::string_view prefix, std::string_view portCategory,
    std::span<std::string const> tags) {
    auto category = getClassify(portCategory, tags);
    if (category.empty()) return {};
    return std::string(prefix) + category;
}

inline std::string_view useAnimationName(std::string_view useAction) {
    return useAction.empty() ? std::string_view("none") : useAction;
}

inline std::string_view useAnimationSelection(std::string_view useAction) {
    auto name = useAnimationName(useAction);
    return name == "none" ? std::string_view{} : name;
}

inline bool matchesFilter(std::string_view portCategory, std::string_view useAction,
    std::span<std::string const> tags, std::string_view value) {
    auto category = getClassify(portCategory, tags);
    return (!category.empty() && category == value) || useAnimationName(useAction) == value;
}

}
