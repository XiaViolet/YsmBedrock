#include "TaczCompat.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include "mc/deps/nbt/CompoundTag.h"
#include "mc/deps/nbt/StringTag.h"
#include "mc/world/actor/Actor.h"
#include "mc/world/item/Item.h"
#include "mc/world/item/ItemStack.h"

namespace ysm::tacz {
namespace {
// The gun item TaCZ's AbstractGunItem uses for every gun it ships.
constexpr std::string_view gunItem = "tacz:modern_kinetic_gun";
constexpr std::string_view gunKey = "GunId";
constexpr std::size_t maxGunIdLength = 128;

// Version 1 of the C surface declared in tacz's client/compat/YsmBridge.cpp.
using GunStateFn = int (*)(void*, char*, int, float*, int*, int*);
struct Bridge {
    HMODULE module = nullptr;
    GunStateFn query = nullptr;
    Bridge() {
        // Keep the provider loaded through the call. A later probe can see a newly enabled DLL.
        if (!GetModuleHandleExW(0, L"tacz.dll", &module)) return;
        auto version = reinterpret_cast<int (*)()>(GetProcAddress(module, "tacz_bedrock_api_version"));
        if (version && version() == 1)
            query = reinterpret_cast<GunStateFn>(GetProcAddress(module, "tacz_bedrock_gun_state"));
    }
    ~Bridge() { if (module) FreeLibrary(module); }
    Bridge(Bridge const&) = delete;
    Bridge& operator=(Bridge const&) = delete;
};

std::optional<std::string> gunId(ItemStack const& item) {
    if (!item.mItem) return std::nullopt;
    // Pad and gun packs share the "tacz:" namespace; the gun id tag is what
    // makes an item selectable as a gun.
    if (item.mItem->mFullName->getString() != gunItem) return std::nullopt;
    auto const& data = item.mUserData;
    if (!data || !data->contains(gunKey, Tag::String)) return std::nullopt;
    auto const& value = static_cast<std::string const&>((*data)[gunKey]);
    if (value.empty() || value.size() > maxGunIdLength) return std::nullopt;
    return value;
}

}

Support support() {
    Bridge bridge;
    if (bridge.query) return Support::StateV1;
    return bridge.module ? Support::NativePose : Support::Missing;
}

void configure(bool enabled, bool clipSupport, bool armPose) {
    gBridge.store(enabled, std::memory_order_relaxed);
    gClips.store(enabled && clipSupport, std::memory_order_relaxed);
    gArms.store(enabled && armPose, std::memory_order_relaxed);
}

void readMainhand(HandInput& input, ItemStack const& stack, Actor const& actor) {
    if (!enabled()) return;
    auto id = gunId(stack);
    if (!id) return;
    Bridge bridge;
    if (!bridge.module) return;
    auto& item = input.items[0];
    item.taczGun = true;
    item.identity += "$" + *id;
    if (!clipsEnabled() || !bridge.query) return;
    char type[64]{};
    float aim = 0.f;
    int reloading = 0, fireCooldownMs = 0;
    if (!bridge.query(const_cast<Actor*>(&actor), type, static_cast<int>(sizeof(type)), &aim, &reloading, &fireCooldownMs)) return;
    auto end = std::find(std::begin(type), std::end(type), '\0');
    input.gun = GunState{std::string(type, end), std::move(*id),
        std::isfinite(aim) ? std::clamp(aim, 0.f, 1.f) : 0.f, reloading != 0, std::max(0, fireCooldownMs)};
}
}
