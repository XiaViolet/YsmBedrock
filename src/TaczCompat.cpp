#include "TaczCompat.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <mutex>
#include "ll/api/service/Bedrock.h"
#include "mc/client/game/ClientInstance.h"
#include "mc/client/player/LocalPlayer.h"
#include "mc/deps/nbt/CompoundTag.h"
#include "mc/deps/nbt/StringTag.h"
#include "mc/world/actor/Actor.h"
#include "mc/world/item/Item.h"
#include "mc/world/item/ItemStack.h"
#include <tacz/api/TimelessAPI.h>
#include <tacz/api/client/gameplay/IClientPlayerGunOperator.h>
#include <tacz/api/client/other/KeepingItemRenderer.h>
#include <tacz/api/entity/IGunOperator.h>

namespace ysm::tacz {
namespace {
constexpr std::string_view gunKey = "GunId";
constexpr std::size_t maxGunIdLength = 128;

namespace api = ::tacz::api;
constexpr wchar_t moduleName[] = L"tacz.dll";
constexpr char isKeepingExport[] = "?isKeeping@KeepingItemRenderer@other@client@api@tacz@@SA_NXZ";
// The names come from the Windows x64 client import library. Inline SDK helpers have no imports.
constexpr char const* stateExports[] = {
    "?getCommonGunIndex@TimelessAPI@api@tacz@@SA?AV?$optional@UCommonGunIndexView@api@tacz@@@std@@"
        "AEBUResourceLocation@23@@Z",
    "?getSynAimingProgress@IGunOperator@entity@api@tacz@@QEBAMXZ",
    "?getSynReloadState@IGunOperator@entity@api@tacz@@QEBA?AVReloadState@234@XZ",
    "?getSynShootCoolDown@IGunOperator@entity@api@tacz@@QEBA_JXZ",
    "?getSynMeleeCoolDown@IGunOperator@entity@api@tacz@@QEBA_JXZ",
    "?getSynDrawCoolDown@IGunOperator@entity@api@tacz@@QEBA_JXZ",
    "?getClientAimingProgress@IClientPlayerGunOperator@gameplay@client@api@tacz@@QEBAMM@Z",
    "?getClientReloadState@IClientPlayerGunOperator@gameplay@client@api@tacz@@QEBA?AVReloadState@entity@45@XZ",
    "?getClientShootCoolDown@IClientPlayerGunOperator@gameplay@client@api@tacz@@QEBA_JXZ",
    "?isCrawl@IClientPlayerGunOperator@gameplay@client@api@tacz@@QEBA_NXZ",
};

struct Probe {
    HMODULE module = nullptr;
    bool hasKeeping = false, hasStateApi = false;
};

Probe probe() {
    static std::mutex mutex;
    static Probe cached;
    std::scoped_lock lock(mutex);
    if (GetModuleHandleW(moduleName) == cached.module) return cached;

    HMODULE loaded = nullptr;
    if (!GetModuleHandleExW(0, moduleName, &loaded)) return cached = {};

    Probe result{loaded};
    result.hasKeeping = GetProcAddress(loaded, isKeepingExport) != nullptr;
    result.hasStateApi = std::ranges::all_of(stateExports, [loaded](char const* name) {
        return GetProcAddress(loaded, name) != nullptr;
    });
    // Once resolved, delay imports retain addresses for the lifetime of YSM. Keep the
    // verified provider resident from the probe through the first call and subsequent calls.
    if (result.hasKeeping || result.hasStateApi) {
        HMODULE pinned = nullptr;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN, moduleName, &pinned)) {
            result.hasKeeping = result.hasStateApi = false;
        }
    }
    FreeLibrary(loaded);
    return cached = result;
}

__declspec(noinline) bool isKeeping() {
    return api::client::other::KeepingItemRenderer::isKeeping();
}

__declspec(noinline) void readSdkState(HandInput& input, std::string id, Actor const& actor, float frameAlpha) {
    std::string type;
    if (auto location = api::ResourceLocation::parse(id)) {
        if (auto index = api::TimelessAPI::getCommonGunIndex(*location)) type = std::move(index->type);
    }

    auto client = ll::service::getClientInstance();
    auto* localPlayer = client ? client->getLocalPlayer() : nullptr;
    auto synced = api::entity::IGunOperator::fromLivingEntity(const_cast<Actor&>(actor));
    auto cooldown = synced.getSynShootCoolDown();
    float aim;
    bool reloading;
    if (localPlayer && static_cast<Actor const*>(localPlayer) == &actor) {
        auto local = api::client::gameplay::IClientPlayerGunOperator::fromLocalPlayer(*localPlayer);
        aim = local.getClientAimingProgress(frameAlpha);
        reloading = local.getClientReloadState().isReloading();
        cooldown = std::max(cooldown, local.getClientShootCoolDown());
        input.taczCrawling = local.isCrawl();
    } else {
        aim = synced.getSynAimingProgress();
        reloading = synced.getSynReloadState().isReloading();
    }
    auto cooldownMs = [](int64_t value) {
        return static_cast<int>(std::clamp<int64_t>(value, 0, std::numeric_limits<int>::max()));
    };
    input.gun = GunState{std::move(type), std::move(id),
        std::isfinite(aim) ? std::clamp(aim, 0.f, 1.f) : 0.f, reloading, cooldownMs(cooldown)};
    input.gun->meleeCooldownMs = cooldownMs(synced.getSynMeleeCoolDown());
    input.gun->drawCooldownMs = cooldownMs(synced.getSynDrawCoolDown());
}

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
    auto bridge = probe();
    if (bridge.hasStateApi) return Support::StateV1;
    return bridge.module ? Support::NativePose : Support::Missing;
}

bool shouldWatchFirstPersonGunArms(bool allowLegacyDrawFilter) {
    if (!enabled()) return false;
    try {
        auto bridge = probe();
        if (bridge.hasKeeping) return isKeeping();
        return allowLegacyDrawFilter && bridge.hasStateApi;
    } catch (...) {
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

void readMainhand(HandInput& input, ItemStack const& stack, Actor const& actor, float frameAlpha) {
    if (!enabled()) return;
    auto id = gunId(stack);
    if (!id) return;
    auto bridge = probe();
    if (!bridge.module) return;
    auto& item = input.items[0];
    item.taczGun = true;
    item.taczGunId = *id;
    item.identity += "$" + *id;
    if (!clipsEnabled() || !bridge.hasStateApi) return;

    try {
        readSdkState(input, std::move(*id), actor,
            std::isfinite(frameAlpha) ? std::clamp(frameAlpha, 0.f, 1.f) : 1.f);
    } catch (...) {
        // Preserve gun identity so native arm rendering can take over.
    }
}

}
