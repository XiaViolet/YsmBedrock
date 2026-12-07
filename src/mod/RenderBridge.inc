#include "mod/ModCore.h"
#include "mod/RenderSupport.h"

namespace ysm {

static bool usesAddonGunRig(ItemStack const& item) {
    if (!item.mItem) return false;
    auto const& id = item.mItem->mFullName->getString();
    return !id.starts_with("minecraft:") && !(tacz::enabled() && tacz::usesNativeGunSocket(id));
}
void Mod::renderFirstPerson(BaseActorRenderContext& context, std::function<void()> const& draw) {
    auto* owner = context.mClientInstance.getLocalPlayer();
    if (FirstPersonRenderScope::depth() == 1)
        if (owner) animation.capturePreHandAngles(*owner, context.mFrameAlpha);
    if (lastPlayer && uiSettings.value("disable_self_hands", false)) {
        runtime.vanillaHands(*lastPlayer, draw);
        return;
    }
    std::optional<AddonFirstPersonHands> addonHands;
    bool const rendersOwner = owner && animation.rendersPlayer(*owner);
    if (rendersOwner)
        if (auto* component = owner->getAnimationComponent().tryGetClient()) addonHands.emplace(*component);
    if (owner && rendersOwner && !context.mScreenContext.isDrawingUI && tacz::enabled()) {
        auto const& selected = owner->getSelectedItem();
        bool const selectedGun = selected.mItem && tacz::usesNativeGunSocket(selected.mItem->mFullName->getString());
        bool const vanillaOrEmpty = !selected.mItem || selected.mItem->mFullName->getString().starts_with("minecraft:");

        if (selectedGun || tacz::shouldWatchFirstPersonGunArms(vanillaOrEmpty)) {
            drawWithGunArms(context.mScreenContext, animation.armGeometry(), runtime.publishedTextures().color, draw);
            return;
        }
    }
    draw();
}

bool Mod::ownsMenuPointer(IClientInstance const& client) const { return ui.ownsMenuPointer(client); }

bool Mod::suppressMenuMouseCapture(IClientInstance const& client) { return ui.suppressMouseCapture(client); }

void Mod::updateRenderTexture(ClientSkinInfoData& skin, SerializedSkinRef const& serialized) {
    try {
        if (auto client = ll::service::getClientInstance()) {
            relay.updateTexture(*client, skin, serialized);
            // Always bind the engine's skin/PBR handles. The active publisher owns the single animation update.
            if (runtime.updateRenderTexture(*client, skin, serialized) && skinPublishDepth.load() == 0)
                animation.setRenderTexture(runtime.renderTexture(), runtime.textureName());
        }
    } catch (std::exception const& error) { self->getLogger().warn("Using fallback skin texture: {}", error.what()); }
}

void Mod::prepareGeometry(RenderController& controller, std::shared_ptr<DataDrivenGeometry> const& geometry, RenderParams& params) {
    auto* frame = ActorDrawScope::frame;
    if (frame && params.mActor && params.mActor == frame->data.mActor && !frame->data.mIsInUI
        && !firstPersonEquipmentPass(params, FirstPersonRenderScope::isActive()) && params.mActor->isPlayer()
        && (animation.rendersPlayer(*params.mActor) || relay.rendersPlayer(*params.mActor))) {
        auto const& item = params.mActor->getCarriedItem();
        if (usesAddonGunRig(item)) {
            auto mask = handDrawMask(*params.mActor, AttachableSlotIndex::CarriedItem, false);
            if (mask) if (auto grip = addonGunGrip(geometry, controller, params, defaultAttachableGrip(
                *params.mActor, AttachableSlotIndex::CarriedItem, mask))) {
                auto old = std::ranges::find_if(frame->addonGrips, [&](auto const& g) { return g.controller == &controller; });
                if (old == frame->addonGrips.end()) frame->addonGrips.push_back(*grip);
                else *old = *grip;
            }
        }
    }
    animation.prepareGeometry(controller, geometry, params);
    relay.prepareGeometry(controller, geometry, params);
    if (targetRenderingEnabled) targetResources.prepareGeometry(controller, geometry, params);
}

std::span<BoneVisual const> Mod::boneVisuals(SkinnedMesh const& mesh, RenderController const* controller,
    std::span<BoneVisual> local, std::vector<BoneVisual>& overflow) {
    Actor const* owner = ActorDrawScope::frame ? static_cast<Actor*>(ActorDrawScope::frame->data.mActor) : nullptr;
    if (owner && animation.rendersPlayer(*owner))
        return animation.boneVisuals(mesh, controller, local, overflow, owner);
    if (owner && relay.rendersPlayer(*owner))
        return relay.visuals(mesh, controller, local, overflow, owner);
    if (targetRenderingEnabled) {
        auto target = targetResources.visuals(mesh, controller, local, overflow);
        if (!target.empty()) return target;
    }
    auto visuals = animation.boneVisuals(mesh, controller, local, overflow);
    return visuals.empty() ? relay.visuals(mesh, controller, local, overflow) : visuals;
}

bool Mod::needsIndividualSurfaces(Actor& actor) const {
    if (auto* owner = shoulderParrotOwner(actor);
        owner && (animation.rendersPlayer(*owner) || relay.rendersPlayer(*owner))) return true;
    if (actor.isPlayer() && (animation.rendersPlayer(actor) || relay.rendersPlayer(actor))) {
        auto const& item = actor.getCarriedItem();

        if (usesAddonGunRig(item) && hasActiveAddonGun(actor)) return true;
    }
    return animation.needsIndividualSurfaces(actor) || relay.needsSurfaces(actor) || (targetRenderingEnabled
        && (targetResources.hasActiveTarget(actor) || (actor.isPlayer() && actor.getVehicle()
            && targetResources.hasActiveTarget(*actor.getVehicle()))));
}

#ifdef YSM_COMPARE_EQUIPMENT
bool Mod::samplesEquipmentPose(Actor const& actor) const {
    if (!actor.isPlayer() || (!animation.rendersPlayer(actor) && !relay.rendersPlayer(actor))) return false;
    auto addon = [](ItemStack const& stack) {
        return stack.mItem && !stack.mItem->mFullName->getString().starts_with("minecraft:");
    };
    return addon(actor.getCarriedItem()) || addon(actor.getOffhandSlot());
}
#endif

bool Mod::hasPlayerModel(Actor const& actor) const {
    return actor.isPlayer() && ((runtime.isActive() && animation.rendersPlayer(actor)) || relay.rendersPlayer(actor));
}

unsigned Mod::handDrawMask(Actor const& actor, AttachableSlotIndex slot, bool nativeUi) const {
    if (!actor.isPlayer()) return 1;
    if (slot != AttachableSlotIndex::CarriedItem && slot != AttachableSlotIndex::OffhandItem) return 1;
    bool offhand = slot == AttachableSlotIndex::OffhandItem;
    if (runtime.isActive() && animation.rendersPlayer(actor)) return animation.handDrawMask(actor, offhand, nativeUi);
    return relay.handDrawMask(actor, offhand, nativeUi);
}

int Mod::usingHand(Actor const& actor) const {
    if (runtime.isActive() && animation.rendersPlayer(actor)) return animation.usingHand(actor);
    return relay.usingHand(actor);
}

bool Mod::drivesLanceCharge(Actor const& actor) const {
    if (runtime.isActive() && animation.rendersPlayer(actor)) return animation.drivesLanceCharge(actor);
    return relay.drivesLanceCharge(actor);
}

bool Mod::drawParrot(BaseActorRenderContext& context, ActorRenderData& data, std::function<void()> const& draw) {
    auto* owner = data.mActor ? shoulderParrotOwner(*data.mActor) : nullptr;
    if (!owner) return false;
    observeShoulderPassengers(*owner, targetResources, relay.shoulderSeats(*owner));
    if (!animation.rendersPlayer(*owner)) return relay.drawParrot(*owner, context, data, draw);
    drawShoulderParrot(animation, *owner, context, data, draw);
    return true;
}

bool Mod::drawPassenger(Actor& actor, BaseActorRenderContext& context, std::function<void()> const& draw) {
    static thread_local Actor const* applying = nullptr;
    if (applying == &actor || !targetRenderingEnabled || !actor.isPlayer() || FirstPersonRenderScope::isActive()) return false;
    auto* vehicle = actor.getVehicle();
    auto& screen = static_cast<ScreenContext&>(context.mScreenContext);
    if (!vehicle || screen.isDrawingUI || animation.rendersPlayer(actor) || relay.rendersPlayer(actor)) return false;
    auto alpha = context.mFrameAlpha;
    auto matrix = targetResources.passengerTransform(actor, *vehicle, alpha, false);
    if (!matrix) return false;
    auto pos = actor.getInterpolatedPosition(std::clamp(alpha, 0.f, 1.f));
    auto camera = *context.mImpl->mCameraPosition;
    glm::vec3 pivot(pos.x - camera.x, pos.y - camera.y + actor.getFeetPos().y - actor.getPosition().y, pos.z - camera.z);
    auto& stack = static_cast<mce::Camera&>(screen.camera).worldMatrixStack;
    auto scope = stack->push(false);
    auto& current = *stack->getTop()._m;
    current = glm::translate(current, pivot) * *matrix * glm::translate(glm::mat4(1), -pivot);
    struct Restore { Actor const*& slot; Actor const* old; ~Restore() { slot = old; } };
    Restore guard{applying, std::exchange(applying, &actor)};
    draw();
    return true;
}

bool Mod::suppressNativeGlideRotation(Actor const& actor, bool firstPerson, std::array<float, 2> const& rotation) {
    return (runtime.isActive() && animation.suppressNativeGlideRotation(actor, firstPerson, rotation))
        || relay.suppressGlide(actor, firstPerson, rotation);
}

void Mod::bindResourceTexture(SerializedSkinRef const& skin, std::shared_ptr<ActorResourceDefinition> const& definition) {
    runtime.bindResourceTexture(skin, definition);
    relay.bindTexture(skin, definition);
}

void Mod::reportFirstPersonPass(bool rendered) {
    if (runtime.isActive()) animation.reportFirstPersonPass(rendered);
}

void Mod::prepareAnimationForRender(ActorRenderData& data, AnimationComponent& component) {
    if (data.mActor && data.mActor->isPlayer() && !data.mIsInUI) observeShoulderPassengers(*data.mActor, targetResources, relay.shoulderSeats(*data.mActor));
    relay.prepareForRender(data, component);
    if (targetRenderingEnabled) targetResources.prepareFrame(*component.mRenderParams,
        debugOverlay ? paths::diagnostics(self->getModDir()) / "target-render-probe-status.json" : std::filesystem::path{});
    if (debugOverlay && runtime.isActive() && lastPlayer && (data.mIsInUI || UiRenderContextTracker::isActive()) && uiRenderContexts.size() < 8) {
        uiRenderContexts.push_back({{"same_actor", data.mActor == lastPlayer},
            {"native_ui_flag", static_cast<bool>(data.mIsInUI)}, {"ui_context", UiRenderContextTracker::isActive()},
            {"same_component", &component == &lastPlayer->getAnimationComponent()},
            {"component_initialized", static_cast<bool>(component.mAnimationComponentInitialized)}});
        reports.write("render-contexts.json", Json{{"ui", uiRenderContexts}});
    }
    if (!runtime.isActive() || !lastPlayer || data.mActor != lastPlayer
        || !lastPlayer->mSkin || !lastPlayer->mSkin->mSkinImpl->mObject.mId->starts_with("ysm.client.")) return;
    animation.prepareForRender(*lastPlayer, component);
}

}
