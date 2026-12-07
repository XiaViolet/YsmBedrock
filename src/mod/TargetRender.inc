#include "mod/ModCore.h"
#include "mod/RenderSupport.h"

namespace ysm {

std::shared_ptr<DataDrivenModel> Mod::resolveTargetModel(ActorRenderData& data, std::shared_ptr<DataDrivenModel> model) {
    if (!targetRenderingEnabled || !data.mActor) return model;
    targetResources.observeProjectile(*data.mActor);
    if (data.mActor->isPlayer()) targetResources.rememberPrototype(model);
    if (auto client = ll::service::getClientInstance())
        return targetResources.resolveModel(*data.mActor, std::move(model), *client,
            paths::diagnostics(self->getModDir()) / "target-render-probe-status.json");
    return model;
}

std::shared_ptr<ActorRenderer> Mod::resolveTargetRenderer(Actor& actor, std::shared_ptr<ActorRenderer> renderer) {
    if (targetRenderingEnabled) {
        targetResources.observeProjectile(actor);
        if (auto client = ll::service::getClientInstance())
            renderer = targetResources.resolveRenderer(actor, std::move(renderer), *client,
                paths::diagnostics(self->getModDir()) / "target-render-probe-status.json");
    }
    targetResources.observeRenderRoute(actor, targetRenderingEnabled);
    return renderer;
}

bool Mod::usesTargetRendering() const { return targetRenderingEnabled; }

void Mod::entityLoaded(Actor const& actor, CompoundTag const& data) { targetResources.entityLoaded(actor, data); }

void Mod::entitySaving(Actor const& actor, CompoundTag& data) { targetResources.entitySaving(actor, data); }

void Mod::observeTargetMount(Actor const& actor) {
    if (targetRenderingEnabled) targetResources.observeMount(actor);
}

void Mod::recordProjectileOwner(Actor const& actor, ActorUniqueID const& owner) {
    if (targetRenderingEnabled && (actor.getEntityContext().tryGetComponent<ProjectileComponent>()
        || actor.hasType(ActorType::FishingHook) || actor.hasType(ActorType::FireworksRocket)
        || actor.hasType(ActorType::Projectile)))
        targetResources.projectileOwnerSet(actor, owner.rawID);
}

void Mod::publishSpawnedArrow(Actor* arrow, Actor* shooter) {
    if (!arrow || !shooter || !shooter->isPlayer() || arrow->getLevel().isClientSide()
        || &arrow->getLevel() != &shooter->getLevel()
        || arrow->getActorIdentifier().mCanonicalName->getString() != "minecraft:arrow") return;
    auto& player = static_cast<Player&>(*shooter);
    auto* launch = ArrowLaunchScope::current;
    auto weapon = launch && launch->player == &player ? launch->crossbow : std::nullopt;
    if (!weapon) weapon = ArrowLaunchScope::weapon(*player.mItemInUse->mItem);
    if (!weapon) weapon = ArrowLaunchScope::weapon(player.getCarriedItem());
    if (!weapon) weapon = ArrowLaunchScope::weapon(player.getOffhandSlot());
    if (!weapon) return;
    auto id = arrow->getOrCreateUniqueID().rawID;
    relay.recordServerArrow(player, id, *weapon);
    static thread_local std::int64_t last = 0;
    static thread_local unsigned samples = 0;
    if (last != id && samples < 16) {
        last = id;
        ++samples;
        self->getLogger().info("Room arrow launch entity={} owner={} host={} item={}", id,
            player.getOrCreateUniqueID().rawID, bool(player.mIsHostingPlayer), *weapon ? "crossbow" : "bow");
    }
}

void Mod::recordProjectileShot(Actor& actor, ProjectileComponent const& component) {
    targetResources.projectileOwnerSet(actor, component.mOwnerId->rawID);
    if (actor.getLevel().isClientSide()) return;
    auto* launch = ArrowLaunchScope::current;
    auto* shooter = launch ? static_cast<Actor*>(launch->player) : nullptr;
    if (!shooter) shooter = actor.getLevel().fetchEntity(*component.mOwnerId, false);
    if (!shooter) shooter = actor.getLevel().fetchEntity(actor.getOwnerId(), false);
    publishSpawnedArrow(&actor, shooter);
}

void Mod::recordClientActorSpawn(Actor const& actor, LocalPlayer const* localPlayer) {
    if (targetRenderingEnabled) targetResources.projectileClientSpawned(actor, localPlayer);
}

bool Mod::drawTarget(ActorRenderer& original, BaseActorRenderContext& context, ActorRenderData& data) {
    static thread_local unsigned depth = 0;
    if (depth || !data.mActor || !targetRenderingEnabled) return false;

    if (data.mActor->hasType(ActorType::AbstractArrow)) targetResources.observeProjectile(*data.mActor);
    if (!targetResources.hasActiveTarget(*data.mActor)) return false;
    auto borrowed = std::shared_ptr<ActorRenderer>(&original, [](ActorRenderer*) {});
    auto replacement = resolveTargetRenderer(*data.mActor, borrowed);
    if (replacement == borrowed) return false;
    struct DrawScope {
        unsigned& depth;
        explicit DrawScope(unsigned& value) : depth(value) { ++depth; }
        ~DrawScope() { --depth; }
    } scope(depth);
    replacement->render(context, data);
    return true;
}

void Mod::probeActorRenderer(Actor& actor, std::shared_ptr<ActorRenderer> const& renderer) {
    if (!debugOverlay || !targetRenderingEnabled || !renderer || targetRendererTypes.size() >= 32) return;
    auto id = actor.getActorIdentifier().mCanonicalName->getString();
    if (!targetRendererTypes.insert(id).second) return;
    auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(L"Minecraft.Windows.exe"));
    auto rva = [&](void const* object) -> Json {
        if (!object) return nullptr;
        auto value = *reinterpret_cast<std::uintptr_t const*>(object);
        return value >= base ? Json(value - base) : Json();
    };
    targetRendererReports.push_back({{"entity", id}, {"renderer_vtable_rva", rva(renderer.get())},
        {"model_vtable_rva", rva(renderer->mModel.get())},
        {"target_match", pack && targetResources.hasActiveTarget(actor)}});
    reports.write("target-renderer-routes.json", targetRendererReports);
}

}
