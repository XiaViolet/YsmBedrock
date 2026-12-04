#pragma once
#include <cstddef>
#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace ysm {
// A baked slot can be shared across actors. The live orientation at that slot
// must still have the requested name after a skin change or partial rig rebuild.
template<class Bones, class NameOf>
auto namedPoseBone(Bones const& bones, std::string_view name, int& slot, NameOf nameOf)
    -> typename Bones::value_type const* {
    if (slot >= 0 && static_cast<std::size_t>(slot) < bones.size() && nameOf(bones[slot]) == name)
        return &bones[slot];
    auto it = std::find_if(bones.begin(), bones.end(), [&](auto const& b) { return nameOf(b) == name; });
    if (it == bones.end()) return nullptr;
    slot = static_cast<int>(it - bones.begin());
    return &*it;
}

// Native orientation arrays can be rebuilt or reordered when skins change.
// Only the prepared model bindings have a stable lifetime.
template<class Binding>
class NativePoseLayout {
    struct Entry {
        std::string name;
        Binding const* binding = nullptr;
    };
    std::vector<Entry> entries;
public:
    template<class NameAt, class Resolve>
    bool bind(std::size_t count, NameAt nameAt, Resolve resolve) {
        entries.resize(count);
        for (std::size_t i = 0; i < count; ++i) {
            auto const& name = nameAt(i);
            auto& entry = entries[i];
            if (entry.binding && entry.name == name) continue;
            entry.binding = resolve(name);
            if (!entry.binding) return false;
            entry.name = name;
        }
        return true;
    }

    Binding const& operator[](std::size_t index) const { return *entries[index].binding; }
};
}
