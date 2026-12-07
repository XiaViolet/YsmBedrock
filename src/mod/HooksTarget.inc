#include "mod/ModCore.h"
#include "mod/RenderSupport.h"

namespace ysm {

LL_TYPE_INSTANCE_HOOK(TargetOwnerSetHook, ll::memory::HookPriority::Normal, Actor,
    ll::memory::SymbolView("?setOwner@Actor@@UEAAXUActorUniqueID@@@Z"), void, ActorUniqueID const owner) {
    origin(owner);
    Mod::getInstance().recordProjectileOwner(*this, owner);
}
LL_TYPE_INSTANCE_HOOK(TargetSaveHook, ll::memory::HookPriority::Normal, Actor,
    &Actor::save, bool, CompoundTag& data) {
    bool saved = origin(data);
    if (saved) Mod::getInstance().entitySaving(*this, data);
    return saved;
}
LL_TYPE_INSTANCE_HOOK(TargetLoadHook, ll::memory::HookPriority::Normal, Actor,
    &Actor::$load, bool, CompoundTag const& data, DataLoadHelper& helper) {
    bool loaded = origin(data, helper);
    if (loaded) Mod::getInstance().entityLoaded(*this, data);
    return loaded;
}
LL_TYPE_INSTANCE_HOOK(TargetMountHook, ll::memory::HookPriority::Normal, Actor,
    &Actor::$startRiding, bool, Actor& vehicle, bool force) {
    auto result = origin(vehicle, force);
    if (result) Mod::getInstance().observeTargetMount(*this);
    return result;
}
LL_TYPE_INSTANCE_HOOK(BowLaunchHook, ll::memory::HookPriority::Normal, ShooterItemComponent,
    &ShooterItemComponent::_shootProjectiles, void, ItemStack& stack, Player* player, int remaining) {
    ArrowLaunchScope scope(player, stack);
    origin(stack, player, remaining);
}
LL_TYPE_INSTANCE_HOOK(CrossbowLaunchHook, ll::memory::HookPriority::Normal, CrossbowItem,
    &CrossbowItem::$use, ItemStack&, ItemStack& stack, Player& player, HandSlot hand) {
    ArrowLaunchScope scope(&player, stack);
    return origin(stack, player, hand);
}
LL_TYPE_INSTANCE_HOOK(PlayerProjectileHook, ll::memory::HookPriority::Normal, ProjectileItemComponent,
    &ProjectileItemComponent::shootProjectile, Actor*, BlockSource& region, Vec3 const& pos,
    Vec3 const& direction, float power, Player* player) {
    auto* arrow = origin(region, pos, direction, power, player);
    Mod::getInstance().publishSpawnedArrow(arrow, player);
    return arrow;
}
LL_TYPE_INSTANCE_HOOK(SpawnerProjectileHook, ll::memory::HookPriority::Normal, Spawner,
    &Spawner::$spawnProjectile, Actor*, BlockSource& region, ActorDefinitionIdentifier const& type,
    Actor* shooter, Vec3 const& pos, Vec3 const& dir) {
    auto* arrow = origin(region, type, shooter, pos, dir);
    Mod::getInstance().publishSpawnedArrow(arrow, shooter);
    return arrow;
}
LL_TYPE_INSTANCE_HOOK(TargetProjectileShootHook, ll::memory::HookPriority::Normal, ProjectileComponent,
    static_cast<void (ProjectileComponent::*)(Actor&, Vec3 const&, float, float, Vec3 const&, Actor*)>(&ProjectileComponent::shoot),
    void, Actor& actor, Vec3 const& direction, float power, float uncertainty, Vec3 const& baseSpeed, Actor* target) {
    origin(actor, direction, power, uncertainty, baseSpeed, target);
    Mod::getInstance().recordProjectileShot(actor, *this);
}
LL_TYPE_INSTANCE_HOOK(TargetActorSpawnHook, ll::memory::HookPriority::Normal, LegacyClientNetworkHandler,
    static_cast<void (LegacyClientNetworkHandler::*)(NetworkIdentifier const&, AddActorPacket const&)>(&LegacyClientNetworkHandler::$handle),
    void, NetworkIdentifier const& source, AddActorPacket const& packet) {
    origin(source, packet);

    if (auto* level = mClient.getLevel())
        if (auto* actor = level->fetchEntity(*packet.mEntityId, false))
            Mod::getInstance().recordClientActorSpawn(*actor, mClient.getLocalPlayer());
}

static auto const TargetDataDrawSignature = ll::memory::Signature::parse(
    "55 41 57 41 56 41 55 41 54 56 57 53 48 81 EC C8 01 00 00 48 8D AC 24 80 00 00 00 "
    "44 0F 29 BD 30 01 00 00 44 0F 29 B5 20 01 00 00 44 0F 29 AD 10 01 00 00 44 0F 29 A5 00 01 00 00 "
    "44 0F 29 9D F0 00 00 00 44 0F 29 95 E0 00 00 00 44 0F 29 8D D0 00 00 00 44 0F 29 85 C0 00 00 00 "
    "0F 29 BD B0 00 00 00 0F 29 B5 A0 00 00 00 48 C7 85 98 00 00 00 FE FF FF FF 4C 89 C6 48 89 55 38");
static auto const TargetBoatDrawSignature = ll::memory::Signature::parse(
    "55 41 57 41 56 41 55 41 54 56 57 53 48 81 EC 28 01 00 00 48 8D AC 24 80 00 00 00 "
    "0F 29 B5 90 00 00 00 48 C7 85 88 00 00 00 FE FF FF FF 48 89 4D 78 49 8B 38 48 85 FF 0F 84 2B 07 00 00 "
    "4D 89 C6 48 89 D3 4C 8B 7A 28 49 8B 77 18 4C 8D 6E 40 C6 46 78 01 48 8B 46 60 48 8B 4E 58 48 01 C8 "
    "48 FF C8 48 8B 4E 48 48 8B 56 50 48 FF CA 48 21 C2 48 8B 14 D1 4C 89 E9 E8 15 EB A5 FF 48 8B 46 60");
static auto const TargetTridentDrawSignature = ll::memory::Signature::parse(
    "55 41 57 41 56 41 55 41 54 56 57 53 48 81 EC 28 02 00 00 48 8D AC 24 80 00 00 00 "
    "44 0F 29 BD 90 01 00 00 44 0F 29 B5 80 01 00 00 44 0F 29 AD 70 01 00 00 44 0F 29 A5 60 01 00 00 "
    "44 0F 29 9D 50 01 00 00 44 0F 29 95 40 01 00 00 44 0F 29 8D 30 01 00 00 44 0F 29 85 20 01 00 00 "
    "0F 29 BD 10 01 00 00 0F 29 B5 00 01 00 00 48 C7 85 F8 00 00 00 FE FF FF FF 48 89 95 A8 00 00 00 4D 8B 38");

LL_TYPE_INSTANCE_HOOK(TargetDataDrawHook, ll::memory::HookPriority::Normal, ActorRenderer,
    TargetDataDrawSignature.view(), void, BaseActorRenderContext& context, ActorRenderData& data) {
    ActorDrawScope drawOwner(data);
#ifdef YSM_COMPARE_EQUIPMENT
    auto* owner = static_cast<Actor*>(data.mActor);
    NativeEquipmentPass posePass(owner && !data.mIsInUI && !FirstPersonRenderScope::isActive()
        && Mod::getInstance().samplesEquipmentPose(*owner) ? owner : nullptr);
#endif
    if (data.mActor && !data.mIsInUI &&
        Mod::getInstance().drawPassenger(*data.mActor, context, [&] { origin(context, data); })) return;
    if (Mod::getInstance().drawParrot(context, data, [&] { origin(context, data); })) return;
    if (!Mod::getInstance().drawTarget(*this, context, data)) origin(context, data);
}
LL_TYPE_INSTANCE_HOOK(TargetBoatDrawHook, ll::memory::HookPriority::Normal, ActorRenderer,
    TargetBoatDrawSignature.view(), void, BaseActorRenderContext& context, ActorRenderData& data) {
    if (!Mod::getInstance().drawTarget(*this, context, data)) origin(context, data);
}
LL_TYPE_INSTANCE_HOOK(TargetTridentDrawHook, ll::memory::HookPriority::Normal, ActorRenderer,
    TargetTridentDrawSignature.view(), void, BaseActorRenderContext& context, ActorRenderData& data) {
    if (!Mod::getInstance().drawTarget(*this, context, data)) origin(context, data);
}

static uintptr_t surfaceRouteEntry() {
    static auto const interior = ll::memory::Signature::parse(
        "4C 8B 51 08 4D 85 D2 0F 84 FB 00 00 00 49 8B 00 48 85 C0 0F 84 EF 00 00 00 4D 8B 42 38 4D 8B 5A 40 4D 29 C3");
    auto address = reinterpret_cast<uintptr_t>(interior.view().resolve(true));
    if (!address) return 0;
    DWORD64 base = 0;
    auto function = RtlLookupFunctionEntry(address, &base, nullptr);
    if (!function || base != reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr))) return 0;
    auto entry = base + function->BeginAddress;
    constexpr uintptr_t interiorOffset = 25;
    return address == entry + interiorOffset ? entry : 0;
}
static uintptr_t surfaceRouteAddress = 0;
LL_TYPE_INSTANCE_HOOK(WorldSurfaceRouteHook, ll::memory::HookPriority::Normal, DataDrivenRendererV2,
    surfaceRouteAddress, bool, Actor& actor, std::shared_ptr<ActorRenderer> const& renderer, ShadowContext shadow) {
    bool individual = Mod::getInstance().needsIndividualSurfaces(actor);
    recordSurfaceRoute(individual);
    if (individual) return false;
    return origin(actor, renderer, shadow);
}

LL_TYPE_INSTANCE_HOOK(ArrowDamageHook, ll::memory::HookPriority::Normal, Mob,
    ll::memory::SymbolView("?hurtEffects@Mob@@UEAAXAEBVActorDamageSource@@MAEBUHurtEffectsSettings@@@Z"),
    void, ActorDamageSource const& source, float damage, HurtEffectsSettings const& settings) {
    if (damage > 0 && isPlayer() && source.mCause == SharedTypes::Legacy::ActorDamageCause::Projectile
        && source.getEntityType() == ActorType::Arrow) {
        auto arrow = source.getEntityUniqueID().rawID;
        if (arrow) recordNativeArrowHit(*this, arrow);
    }
    origin(source, damage, settings);
}
using ArrowDamageHooks = ll::memory::HookRegistrar<ArrowDamageHook>;

using TargetDataDrawHooks = ll::memory::HookRegistrar<TargetDataDrawHook>;
using TargetBoatDrawHooks = ll::memory::HookRegistrar<TargetBoatDrawHook>;
using TargetTridentDrawHooks = ll::memory::HookRegistrar<TargetTridentDrawHook>;
using TargetOwnerHooks = ll::memory::HookRegistrar<TargetOwnerSetHook, TargetMountHook>;
using TargetShootHooks = ll::memory::HookRegistrar<TargetProjectileShootHook, BowLaunchHook, CrossbowLaunchHook, PlayerProjectileHook, SpawnerProjectileHook>;
using TargetSpawnHooks = ll::memory::HookRegistrar<TargetActorSpawnHook>;
using EntityStorageHooks = ll::memory::HookRegistrar<TargetSaveHook, TargetLoadHook>;
using ArrowDamageHooks = ll::memory::HookRegistrar<ArrowDamageHook>;
using SurfaceHooks = ll::memory::HookRegistrar<WorldSurfaceRouteHook>;
static std::unique_ptr<SurfaceHooks> surfaceHooks;
static std::unique_ptr<TargetDataDrawHooks> targetDataDrawHooks;
static std::unique_ptr<TargetBoatDrawHooks> targetBoatDrawHooks;
static std::unique_ptr<TargetTridentDrawHooks> targetTridentDrawHooks;
static std::unique_ptr<TargetOwnerHooks> targetOwnerHooks;
static std::unique_ptr<TargetShootHooks> targetShootHooks;
static std::unique_ptr<TargetSpawnHooks> targetSpawnHooks;
static std::unique_ptr<EntityStorageHooks> entityStorageHooks;
static std::unique_ptr<ArrowDamageHooks> arrowDamageHooks;

void installTargetHooks() {
    entityStorageHooks = std::make_unique<EntityStorageHooks>();
    if (TargetDataDrawSignature.view().resolve(true)) targetDataDrawHooks = std::make_unique<TargetDataDrawHooks>();
    if (Mod::getInstance().usesTargetRendering()) {
        if (TargetBoatDrawSignature.view().resolve(true)) targetBoatDrawHooks = std::make_unique<TargetBoatDrawHooks>();
        if (TargetTridentDrawSignature.view().resolve(true)) targetTridentDrawHooks = std::make_unique<TargetTridentDrawHooks>();
    }
    if (Mod::getInstance().usesTargetRendering()
        && ll::memory::SymbolView("?setOwner@Actor@@UEAAXUActorUniqueID@@@Z").resolve(true))
        targetOwnerHooks = std::make_unique<TargetOwnerHooks>();
    if (Mod::getInstance().usesTargetRendering()) {
        targetShootHooks = std::make_unique<TargetShootHooks>();
        targetSpawnHooks = std::make_unique<TargetSpawnHooks>();
    }
    if (ll::memory::SymbolView("?hurtEffects@Mob@@UEAAXAEBVActorDamageSource@@MAEBUHurtEffectsSettings@@@Z").resolve(true))
        arrowDamageHooks = std::make_unique<ArrowDamageHooks>();
    surfaceRouteAddress = surfaceRouteEntry();
    bool supported = surfaceRouteAddress != 0;
    setSurfaceRouteSupport(supported);
    if (supported) surfaceHooks = std::make_unique<SurfaceHooks>();
}

void removeTargetHooks() {
    entityStorageHooks.reset();
    arrowDamageHooks.reset();
    targetSpawnHooks.reset();
    targetShootHooks.reset();
    targetOwnerHooks.reset();
    targetTridentDrawHooks.reset();
    targetBoatDrawHooks.reset();
    targetDataDrawHooks.reset();
}
void removeSurfaceHooks() { surfaceHooks.reset(); }

}
