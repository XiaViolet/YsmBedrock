#include "mod/ModCore.h"
#include "mod/RenderSupport.h"
#include "mod/HandSupport.h"
#include "NativeOrdinaryHandPose.h"

namespace ysm {

static std::optional<glm::mat4> worldHandSocket(BaseActorRenderContext& context, Actor& actor, bool left, unsigned copy) {
    auto* rig = actor.getAnimationComponent().tryGetClient();
    if (!rig || !context.mImpl || copy > 8) return {};
    static constexpr std::string_view names[][9] = {
        {"__ysm_world_rightitem", {}, "__ysm_rightitem2", "__ysm_rightitem3", "__ysm_rightitem4", "__ysm_rightitem5", "__ysm_rightitem6", "__ysm_rightitem7", "__ysm_rightitem8"},
        {"__ysm_world_leftitem", {}, "__ysm_leftitem2", "__ysm_leftitem3", "__ysm_leftitem4", "__ysm_leftitem5", "__ysm_leftitem6", "__ysm_leftitem7", "__ysm_leftitem8"}
    };
    auto name = names[left][copy];
    static thread_local std::array<std::array<int, 9>, 2> indices{};
    auto& cachedIndex = indices[left][copy];
    for (auto const& [_, bones] : *rig->mBoneOrientations) {
        auto* grip = namedPoseBone(bones, name, cachedIndex, [](auto const& bone) -> decltype(auto) {
            return bone.mName->getString();
        });
        if (!grip) continue;
        auto position = actor.getInterpolatedPosition(context.mFrameAlpha);
        auto camera = *context.mImpl->mCameraPosition;
        glm::vec3 relative(position.x - camera.x,
            position.y + (actor.getFeetPos().y - actor.getPosition().y) - camera.y, position.z - camera.z);
        return handLocatorInWorld(relative, actor.getInterpolatedBodyYaw(context.mFrameAlpha), *grip->mMatrix->_m);
    }
    return {};
}

LL_TYPE_INSTANCE_HOOK(OrdinaryItemHook, ll::memory::HookPriority::Highest, ItemInHandRenderer,
    &ItemInHandRenderer::renderItem, void, BaseActorRenderContext& context, Actor& actor, ItemStack const& item,
    bool fromJson, ItemContextFlags flags, bool asIs, bool mainHand) {
    NativeOrdinaryHandPose::Scope isolate(nullptr);
    auto draw = [&] { origin(context, actor, item, fromJson, flags, asIs, mainHand); };
    auto bits = static_cast<unsigned>(flags);
    auto& mod = Mod::getInstance();
    if (!(bits & static_cast<unsigned>(ItemContextFlags::InHand)) || (bits & static_cast<unsigned>(ItemContextFlags::FirstPersonPass))
        || !item.mItem || !mod.hasPlayerModel(actor)) return draw();
    auto const& id = item.mItem->mFullName->getString();
    auto slot = mainHand ? AttachableSlotIndex::CarriedItem : AttachableSlotIndex::OffhandItem;
    if (bits & static_cast<unsigned>(ItemContextFlags::UIPass)) {
        if (id.starts_with("minecraft:") && !mod.handDrawMask(actor, slot, true)) return;
        auto* pose = isolate.suspended();
        NativeOrdinaryHandPose::Scope portrait(pose && pose->portrait && pose->item == item.mItem.get() ? pose : nullptr);
        return draw();
    }
    if (!(bits & static_cast<unsigned>(ItemContextFlags::WorldPass))) return draw();
    if (mainHand && tacz::enabled() && tacz::usesNativeGunSocket(id)) {
        auto mask = mod.handDrawMask(actor, slot, false);
        if (!mask) return;
        if (auto grip = worldHandSocket(context, actor, false, defaultAttachableGrip(actor, slot, mask))) {
            auto& stack = context.mScreenContext.camera.worldMatrixStack.get();
            struct RestoreStack {
                MatrixStack& stack;
                glm::mat4 previous;
                ~RestoreStack() { *stack.getTop()._m = previous; }
            } restoreStack{stack, *stack.top()._m};
            *stack.getTop()._m = taczStackAtGrip(*grip);
            return draw();
        }
        return draw();
    }
    if (fromJson || asIs || !id.starts_with("minecraft:")) return draw();
    auto mask = mod.handDrawMask(actor, slot, false);
    if (!mask) return;
    auto kind = ordinaryHandModel(id, item.mBlock != nullptr, item.mItem->isHandEquipped());
    if (kind == OrdinaryHandModel::None) return draw();
    bool drawn = false;
    for (unsigned visible = mask & 0xffu; visible; visible &= visible - 1) {
        unsigned bit = static_cast<unsigned>(std::countr_zero(visible));
        if (auto grip = worldHandSocket(context, actor, !mainHand, bit ? bit + 1 : 0)) {
            auto pixels = glm::scale(*grip, glm::vec3(1.f / 16.f));
            NativeOrdinaryHandPose pose{item.mItem.get(), kind, ordinaryItemAtGrip(pixels, kind, !mainHand)};
            NativeOrdinaryHandPose::Scope apply(&pose);
            draw();

            if (!pose.applied) return;
            drawn = true;
        }
    }
    if (!drawn) draw();
}
LL_TYPE_INSTANCE_HOOK(OrdinaryTransformHook, ll::memory::HookPriority::Normal, ItemInHandRenderer,
    &ItemInHandRenderer::_applyDefaultItemTransforms, void, MatrixStack::MatrixStackRef& world,
    ItemStack const& item, bool inHand, BlockType const* block, BlockShape shape, ItemRenderCall const* call,
    float heldScale, bool fromJson) {
    origin(world, item, inHand, block, shape, call, heldScale, fromJson);
    auto* pose = NativeOrdinaryHandPose::current;
    if (!pose || pose->item != item.mItem.get() || !inHand || fromJson || (!pose->portrait && heldScale != 1.f)) return;
    if (pose->kind == OrdinaryHandModel::Block && (!block || shape != BlockShape::Block)) return;
    *world.mat->_m = pose->matrix;
    pose->applied = true;
}
LL_TYPE_INSTANCE_HOOK(FirstPersonHook, ll::memory::HookPriority::Highest, ItemInHandRenderer,
    &ItemInHandRenderer::renderFirstPerson, void, BaseActorRenderContext& context, Matrix const& projection, ItemContextFlags flags) {
    auto bits = static_cast<unsigned>(flags);
    bool handPass = (bits & static_cast<unsigned>(ItemContextFlags::FirstPersonPass)) != 0;
    bool otherPass = (bits & (static_cast<unsigned>(ItemContextFlags::WorldPass)
        | static_cast<unsigned>(ItemContextFlags::UIPass))) != 0;
    if (otherPass && !handPass) {
        origin(context, projection, flags);
        return;
    }
    FirstPersonRenderScope scope;
    Mod::getInstance().renderFirstPerson(context, [&] { origin(context, projection, flags); });
    Mod::getInstance().reportFirstPersonPass(true);
}

bool usingEquipmentSlot(Actor const& actor, AttachableSlotIndex slot, RenderParams const& params) {
    return !(params.mActorRenderData && params.mActorRenderData->mIsInUI)
        && Mod::getInstance().usingHand(actor) == (slot == AttachableSlotIndex::OffhandItem ? 1 : 0);
}

LL_TYPE_INSTANCE_HOOK(SetupAttachableHook, ll::memory::HookPriority::Normal, DataDrivenModel,
    &DataDrivenModel::setupAttachable, void, ItemStack const& item, AttachableSlotIndex const& slot, RenderParams& params, Actor& actor) {
    prepareEquipmentGrip(item, slot, params, actor, FirstPersonRenderScope::isActive(), [&]{ origin(item, slot, params, actor); });
}

static constexpr ll::memory::SymbolView nativeEquipmentSetup(
    "?setupAttachableNoChecks@DataDrivenModel@@QEAAXAEBVItemStack@@AEBW4AttachableSlotIndex@@AEAVRenderParams@@AEAVActor@@_N4@Z");
LL_TYPE_INSTANCE_HOOK(NativeEquipmentSetupHook, ll::memory::HookPriority::Normal, DataDrivenModel,
    nativeEquipmentSetup, void, ItemStack const& item, AttachableSlotIndex const& slot, RenderParams& params,
    Actor& actor, bool firstPerson, bool runParentSetup) {
    prepareEquipmentGrip(item, slot, params, actor, firstPerson,
        [&]{ origin(item, slot, params, actor, firstPerson, runParentSetup); });
}

using HandHooks = ll::memory::HookRegistrar<OrdinaryItemHook, OrdinaryTransformHook, FirstPersonHook>;
static std::unique_ptr<HandHooks> handHooks;
static bool usesNativeEquipmentSetup = false;
static std::unique_ptr<ll::memory::HookRegistrar<SetupAttachableHook>> legacyEquipmentSetup;
void installHandHooks() { handHooks = std::make_unique<HandHooks>(); }
void removeHandHooks() { handHooks.reset(); }
void installEquipmentSetupHooks() {
    usesNativeEquipmentSetup = nativeEquipmentSetup.resolve(true) && NativeEquipmentSetupHook::hook() == 0;
    if (!usesNativeEquipmentSetup) legacyEquipmentSetup = std::make_unique<ll::memory::HookRegistrar<SetupAttachableHook>>();
    ll::mod::NativeMod::current()->getLogger().info("Equipment grip setup: {}", usesNativeEquipmentSetup ? "native perspective" : "legacy");
}
void removeEquipmentSetupHooks() {
    legacyEquipmentSetup.reset();
    if (usesNativeEquipmentSetup) {
        NativeEquipmentSetupHook::unhook();
        usesNativeEquipmentSetup = false;
    }
}

}
