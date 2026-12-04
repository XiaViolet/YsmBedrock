#include "TaczCompat.h"
#include <windows.h>
#include <cstring>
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
GunStateFn gunStateFn() {
    static std::atomic<GunStateFn> cached{nullptr};
    static std::atomic<bool> resolved{false};
    if (resolved.load(std::memory_order_acquire)) return cached.load(std::memory_order_acquire);
    GunStateFn found = nullptr;
    if (auto module = GetModuleHandleW(L"tacz.dll")) {
        auto version = reinterpret_cast<int (*)()>(GetProcAddress(module, "tacz_bedrock_api_version"));
        if (version && version() == 1)
            found = reinterpret_cast<GunStateFn>(GetProcAddress(module, "tacz_bedrock_gun_state"));
    }
    cached.store(found, std::memory_order_release);
    resolved.store(true, std::memory_order_release);
    return found;
}
}

bool installed() {
    // A positive probe is permanent. A negative one is rechecked because a
    // loader may enable TaCZ after this client mod.
    static std::atomic<bool> found{false};
    if (found.load(std::memory_order_relaxed)) return true;
    if (!GetModuleHandleW(L"tacz.dll")) return false;
    found.store(true, std::memory_order_relaxed);
    return true;
}

void configure(bool enabled, bool clipSupport, bool armPose) {
    gBridge.store(enabled, std::memory_order_relaxed);
    gClips.store(enabled && clipSupport, std::memory_order_relaxed);
    gArms.store(enabled && armPose, std::memory_order_relaxed);
}

std::optional<std::string> gunId(ItemStack const& item) {
    if (!item.mItem) return std::nullopt;
    // Pad and gun packs share the "tacz:" namespace; the gun id tag is what
    // makes an item selectable as a gun.
    if (item.mItem->mFullName->getString() != gunItem) return std::nullopt;
    auto const& data = item.mUserData;
    if (!data || !data->contains(gunKey, Tag::String)) return std::nullopt;
    std::string value = static_cast<std::string const&>((*data)[gunKey]);
    if (value.empty() || value.size() > maxGunIdLength) return std::nullopt;
    return value;
}

void describe(HandItem& item, ItemStack const& stack) {
    if (!enabled()) return;
    if (!gunId(stack)) return;
    // The clips come from the tac:* namespace, so no category or tag routing is
    // involved. The flag only tells the controller that a gun is held, which is
    // also what ctrl.tac_hold_gun reports to the model's controllers.
    item.taczGun = true;
}

bool stateAvailable() { return gunStateFn() != nullptr; }

std::optional<GunState> state(Actor const& actor) {
    if (!enabled()) return std::nullopt;
    auto query = gunStateFn();
    if (!query) return std::nullopt;
    GunState result;
    char type[64]{};
    float aim = 0.f;
    int reloading = 0, fireCooldownMs = 0;
    if (!query(const_cast<Actor*>(&actor), type, static_cast<int>(sizeof(type)), &aim, &reloading, &fireCooldownMs))
        return std::nullopt;
    result.aim = aim;
    result.reloading = reloading != 0;
    result.fireCooldownMs = fireCooldownMs;
    result.type = type;
    if (auto id = gunId(actor.getCarriedItem())) result.gunId = *id;
    return result;
}
}
