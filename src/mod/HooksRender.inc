#include "mod/ModCore.h"
#include "mod/RenderSupport.h"
#include "mod/HandSupport.h"

namespace ysm {

LL_TYPE_INSTANCE_HOOK(PrepareAnimationHook, ll::memory::HookPriority::Normal, ClientAnimationComponent,
    &ClientAnimationComponent::prepRenderParamsForActorRendering, RenderParams&, ActorRenderData& data,
    BaseActorRenderContext* context, std::shared_ptr<DataDrivenModel> model, float frameAlpha) {
    model = Mod::getInstance().resolveTargetModel(data, std::move(model));
    auto& params = origin(data, context, std::move(model), frameAlpha);
    observeShoulderPreview(context, data);
    Mod::getInstance().prepareAnimationForRender(data, *this);
    return params;
}

LL_TYPE_INSTANCE_HOOK(BoneVisualMeshHook, ll::memory::HookPriority::Normal, SkinnedMesh,
    &SkinnedMesh::draw, void, ScreenContext& screen, dragon::RenderMetadata const& metadata,
    RenderController const* controller, uint subLayer, MaterialVariants const& material,
    ClientPBRTextureData const& texture, SortedMeshDrawList* queue,
    std::optional<glm::mat4> const& previous, std::optional<MERSUniformData> const& mers,
    ShadowContext shadow, bool dithering) {
    if (skipCollapsedYsmMesh(*this)) return;
    std::optional<HiddenAddonArms> duplicateArms;
    if (FirstPersonRenderScope::isActive() && !screen.isDrawingUI && shadow != ShadowContext::ShadowOnly
        && shadow != ShadowContext::PlayerShadowMapOnly) {
        auto parts = AddonFirstPersonHands::duplicates(controller);
        if (parts[0] || parts[1])
            duplicateArms.emplace(*mSkinnedParts, *mBoneMatrices, *mPreviousBoneMatrices, parts);
    }
    std::optional<AddonGunPaletteScope> addonPalette;
    if (auto* frame = ActorDrawScope::frame; frame && controller)
        for (auto const& grip : frame->addonGrips) if (grip.controller == controller) {
            if (!duplicateArms && (grip.placeholders[0] || grip.placeholders[1]))
                duplicateArms.emplace(*mSkinnedParts, *mBoneMatrices, *mPreviousBoneMatrices, grip.placeholders);
            addonPalette.emplace(*this, grip);
            break;
        }

    thread_local std::uint32_t drawCount = 0;
    bool measure = (++drawCount & 63) == 0;
    auto started = measure ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    std::array<BoneVisual, 16> localVisuals;
    std::vector<BoneVisual> overflowVisuals;
    auto visuals = Mod::getInstance().boneVisuals(*this, controller, localVisuals, overflowVisuals);
    auto lookedUp = measure ? std::chrono::steady_clock::now() : started;
    if (visuals.empty()) {
        origin(screen, metadata, controller, subLayer, material, texture, queue, previous, mers, shadow, dithering);
        return;
    }
    bool arkeWorldPass = !screen.isDrawingUI && !screen.isDrawingFirstPersonObjects
        && !FirstPersonRenderScope::isActive() && !dithering && shadow != ShadowContext::ShadowOnly
        && shadow != ShadowContext::PlayerShadowMapOnly && Mod::getInstance().usesArkeShader();
    drawBoneVisuals(*this, screen, queue, controller, material, visuals, arkeWorldPass, [&](MaterialVariants const& selected) {
        origin(screen, metadata, controller, subLayer, selected, texture, queue, previous, mers, shadow, dithering);
    });
    if (measure) recordSurfaceCpuCost(
        std::chrono::duration<double, std::micro>(lookedUp - started).count(),
        std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - lookedUp).count());
}

LL_TYPE_INSTANCE_HOOK(RenderAttachableNoChecksHook, ll::memory::HookPriority::Normal, DataDrivenModel,
    &DataDrivenModel::renderAttachableNoChecks, void, ItemStack const& item, AttachableSlotIndex const& slot, RenderParams& params, Actor& actor) {
    bool firstPerson = firstPersonEquipmentPass(params, FirstPersonRenderScope::isActive());
    auto mask = equipmentMask(actor, slot, params, firstPerson);
    if (!mask) return;
    bool ysmCharge = slot == AttachableSlotIndex::CarriedItem && !firstPerson
        && !UiRenderContextTracker::isActive() && !(params.mActorRenderData && params.mActorRenderData->mIsInUI)
        && Mod::getInstance().drivesLanceCharge(actor);
    auto draw = [&] { origin(item, slot, params, actor); };
    auto drawGrip = [&](unsigned copy) { drawAtAttachableGrip(params, slot, item, actor, copy, firstPerson, ysmCharge, draw); };
    auto hand = slot == AttachableSlotIndex::OffhandItem ? "leftitem" : slot == AttachableSlotIndex::CarriedItem ? "rightitem" : "";
    if (mask & 1u) {
        HeldItemBoneScope primaryPose(params, hand, 0, firstPerson, item);
        drawGrip(0);
    }
    for (unsigned copy = 2; mask > 1 && copy <= 8; ++copy) {
        if ((mask & (1u << (copy - 1))) == 0) continue;
        HeldItemBoneScope copyPose(params, hand, copy, firstPerson, item);
        if (copyPose.bound()) drawGrip(copy);
    }
    if (mask > 1 || ysmCharge) bindAttachableParent(params, slot, item, actor, defaultAttachableGrip(actor, slot, mask), firstPerson);
}

using NativePlayerRotation = std::optional<std::pair<float, float>>;
LL_STATIC_HOOK(NativeGlideRotationHook, ll::memory::HookPriority::Normal,
    &ActorRenderData::getDamageOrGlidingXYRotation, NativePlayerRotation,
    Mob const& mob, float frameAlpha, bool firstPerson) {
    auto rotation = origin(mob, frameAlpha, firstPerson);
    if (rotation && Mod::getInstance().suppressNativeGlideRotation(mob, firstPerson,
            {rotation->first, rotation->second})) rotation.reset();
    return rotation;
}

LL_TYPE_INSTANCE_HOOK(TargetRendererRouteHook, ll::memory::HookPriority::Normal, ActorRenderDispatcher,
    &ActorRenderDispatcher::_getRenderer, std::shared_ptr<ActorRenderer>, Actor& actor) {
    auto renderer = origin(actor);
    Mod::getInstance().probeActorRenderer(actor, renderer);
    return Mod::getInstance().resolveTargetRenderer(actor, std::move(renderer));
}

LL_TYPE_INSTANCE_HOOK(PassengerSeatHook, ll::memory::HookPriority::Normal, ActorRenderDispatcher,
    static_cast<void (ActorRenderDispatcher::*)(BaseActorRenderContext&, Actor&, Vec3 const&, Vec3 const&, Vec2 const&, bool)>(
        &ActorRenderDispatcher::render), void, BaseActorRenderContext& ctx, Actor& actor,
    Vec3 const& cameraTarget, Vec3 const& position, Vec2 const& rotation, bool ignoreLighting) {
    auto draw = [&] { origin(ctx, actor, cameraTarget, position, rotation, ignoreLighting); };
    if (!Mod::getInstance().drawPassenger(actor, ctx, draw)) draw();
}

using RenderHooks = ll::memory::HookRegistrar<PrepareAnimationHook, BoneVisualMeshHook, RenderAttachableNoChecksHook,
    NativeGlideRotationHook, TargetRendererRouteHook, PassengerSeatHook>;
static std::unique_ptr<RenderHooks> renderHooks;
void installRenderHooks() { renderHooks = std::make_unique<RenderHooks>(); }
void removeRenderHooks() { renderHooks.reset(); }

}
