#include "TaczCompat.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <exception>
#include "mc/deps/nbt/CompoundTag.h"
#include "mc/deps/nbt/StringTag.h"
#include "mc/world/actor/Actor.h"
#include "mc/world/item/Item.h"
#include "mc/world/item/ItemStack.h"

namespace ysm::tacz {
namespace {
constexpr std::string_view gunKey = "GunId";
constexpr std::size_t maxGunIdLength = 128;

using GunStateFn = int (*)(void*, char*, int, float*, int*, int*);

using IsKeepingFn = bool (*)();
constexpr char isKeepingExport[] = "?isKeeping@KeepingItemRenderer@other@client@api@tacz@@SA_NXZ";
struct Bridge {
    HMODULE module = nullptr;
    GunStateFn query = nullptr;
    Bridge() {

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

    if (!usesNativeGunSocket(item.mItem->mFullName->getString())) return std::nullopt;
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

bool shouldWatchFirstPersonGunArms(bool allowLegacyDrawFilter) {
    if (!enabled()) return false;
    try {
        Bridge bridge;
        if (!bridge.module) return false;
        auto keep = reinterpret_cast<IsKeepingFn>(GetProcAddress(bridge.module, isKeepingExport));
        if (keep) return keep();

        return allowLegacyDrawFilter && bridge.query;
    } catch (std::exception const&) {
        return false;
    }
}

void configure(bool enabled, bool clipSupport, bool armPose) {
    gBridge.store(enabled, std::memory_order_relaxed);
    gClips.store(enabled && clipSupport, std::memory_order_relaxed);
    gArms.store(enabled && armPose, std::memory_order_relaxed);
}

bool rendersGunItem(ItemStack const& item) {
    // gunId 已经包含“物品 id 是 tacz:modern_kinetic_gun 且带 GunId”的判断，
    // 与 TaCZ 的 nbt::readGun(item) 同源；support() 为 Missing 表示 tacz.dll 不在，
    // 这时没有任何 TaCZ 绘制分支会接手。
    // 注意这里不能看 YSM 自己的 tacz 兼容开关：TaCZ 的 hook 与那个开关无关，
    // 关掉 YSM 桥只影响 YSM 读不读枪状态，不影响 TaCZ 是否画枪。
    if (!gunId(item)) return false;
    return support() != Support::Missing;
}

void readMainhand(HandInput& input, ItemStack const& stack, Actor const& actor) {
    if (!enabled()) return;
    auto id = gunId(stack);
    if (!id) return;
    Bridge bridge;
    if (!bridge.module) return;
    auto& item = input.items[0];
    item.taczGun = true;
    item.taczGunId = *id;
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
