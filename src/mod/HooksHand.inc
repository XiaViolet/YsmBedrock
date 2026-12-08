#include "mod/ModCore.h"
#include "mod/RenderSupport.h"
#include "mod/HandSupport.h"
#include "NativeOrdinaryHandPose.h"
#include "LocatorRules.h"

namespace ysm {

static thread_local ItemStack const* suppressedNativeItem = nullptr;

LL_TYPE_INSTANCE_HOOK(SuppressHiddenItemHook, ll::memory::HookPriority::Lowest, ItemInHandRenderer,
    &ItemInHandRenderer::renderItem, void, BaseActorRenderContext& context, Actor& actor, ItemStack const& item,
    bool fromJson, ItemContextFlags flags, bool asIs, bool mainHand) {
    if (mainHand && &item == suppressedNativeItem) return;
    origin(context, actor, item, fromJson, flags, asIs, mainHand);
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
    bool ui = (bits & static_cast<unsigned>(ItemContextFlags::UIPass)) || UiRenderContextTracker::isActive();
    if (auto* saved = isolate.suspended(); ui && saved && saved->portrait && saved->item == item.mItem.get()) {
        NativeOrdinaryHandPose::Scope portrait(saved);
        return draw();
    }
    if (!ui && !(bits & static_cast<unsigned>(ItemContextFlags::WorldPass))) return draw();
    // TaCZ places world offhand guns on the body independently of the left wrist.
    if (!ui && !mainHand && tacz::rendersGunItem(item)) return draw();
    auto slot = mainHand ? AttachableSlotIndex::CarriedItem : AttachableSlotIndex::OffhandItem;
    auto mask = mod.handDrawMask(actor, slot, ui);
    if (!mask) {
        if (!ui && mainHand && actor.isPlayer() && tacz::support() != tacz::Support::Missing) {
            // TaCZ reads the other hotbar slots from the player. Pass an empty hand so
            // its normal-priority hook can draw those guns without drawing the hidden item.
            auto const& empty = ItemStack::EMPTY_ITEM();
            struct Restore {
                ItemStack const* previous;
                ~Restore() { suppressedNativeItem = previous; }
            } guard{std::exchange(suppressedNativeItem, &empty)};
            origin(context, actor, empty, fromJson, flags, asIs, mainHand);
        }
        return;
    }
    auto* frame = ActorDrawScope::frame;
    bool scoped = frame && frame->data.mActor == &actor;
    auto& component = scoped ? static_cast<AnimationComponent&>(frame->data.mAnimationComponent) : actor.getAnimationComponent();
    auto* rig = component.tryGetClient();
    if (!rig) return draw();
    auto const hand = mainHand ? "rightitem" : "leftitem";
    auto const& id = item.mItem->mFullName->getString();
    bool gun = mainHand && tacz::enabled() && tacz::usesNativeGunSocket(id);
    auto kind = ordinaryHandModel(id, item.mBlock != nullptr, item.mItem->isHandEquipped());
    auto& stack = context.mScreenContext.camera.worldMatrixStack.get();
    // 1.26.60 WorldPass and native UIPass push the hand display on top of the actor transform.
    // The parent is in blocks: multiplying it by 1/16 reproduces the body mesh's pixel-space matrix
    // even when the world item is submitted outside ActorDrawScope. The top already includes the old wrist.
    if (stack.stack->size() < 2) return;
    auto modelPixels = actorPixelSpace(*(*stack.stack)[stack.stack->size() - 2]._m);
    auto entry = *stack.top()._m;
    static const auto names = [] {
        std::array<std::array<std::string, 8>, 2> result;
        for (unsigned side = 0; side < 2; ++side)
            for (unsigned i = 0; i < 8; ++i)
                result[side][i] = locatorRules::attachableGripBone(side ? "leftitem" : "rightitem", i ? i + 1 : 0);
        return result;
    }();
    static thread_local std::array<std::array<int, 9>, 2> cachedSlots{};
    auto& indices = cachedSlots[!mainHand];
    bool found = false;
    for (auto const& [_, bones] : *rig->mBoneOrientations) {
        auto byName = [](auto const& bone) -> decltype(auto) { return bone.mName->getString(); };
        auto const* wrist = namedPoseBone(bones, hand, indices.back(), byName);
        if (!wrist) continue;
        glm::mat4 nativeBone = *wrist->mMatrix->_m;
        for (unsigned visible = mask & 255u; visible; visible &= visible - 1) {
            auto bit = static_cast<unsigned>(std::countr_zero(visible));
            auto copy = bit ? bit + 1 : 0;
            auto const* bone = namedPoseBone(bones, names[!mainHand][bit], indices[bit], byName);
            if (!bone) continue;
            found = true;
            auto grip = *bone->mMatrix->_m;
            if (!addonGripPosition(grip, false)) continue;
            HeldItemBoneScope binding(component, hand, copy);
            auto pixels = modelPixels * grip;
            auto nativePixels = modelPixels * nativeBone;
            auto placed = stack.push(false);
            placed.stack->_isDirty = true;
            *placed.mat->_m = gun ? taczStackAtGrip(glm::scale(pixels, glm::vec3(16.f)))
                                  : remountItem(pixels, nativePixels, entry);
            NativeOrdinaryHandPose pose{item.mItem.get(), kind, ordinaryItemAtGrip(pixels, kind, !mainHand),
                                        false, gun || asIs || fromJson || kind == OrdinaryHandModel::None};
            NativeOrdinaryHandPose::Scope apply(&pose);
            draw();
        }
        if (found) return; // A collapsed locator is an authored hide, even if no draw was submitted.
    }
    draw();
}

LL_TYPE_INSTANCE_HOOK(OrdinaryTransformHook, ll::memory::HookPriority::Normal, ItemInHandRenderer,
    &ItemInHandRenderer::_applyDefaultItemTransforms, void, MatrixStack::MatrixStackRef& world,
    ItemStack const& item, bool inHand, BlockType const* block, BlockShape shape, ItemRenderCall const* call,
    float heldScale, bool fromJson) {
    origin(world, item, inHand, block, shape, call, heldScale, fromJson);
    auto* pose = NativeOrdinaryHandPose::current;
    if (!pose || pose->item != item.mItem.get() || !inHand || fromJson || pose->keepNativeDisplay
        || pose->kind == OrdinaryHandModel::None) return;
    // Stairs, fences and slabs inherit Java block/block display. Bedrock-specific meshes
    // (torch, cross, rows, chest, etc.) retain their native local transform on the new wrist.
    if (pose->kind == OrdinaryHandModel::Block && block && shape != BlockShape::Block
        && shape != BlockShape::Stairs && shape != BlockShape::Fence && shape != BlockShape::BlockHalf) return;
    *world.mat->_m = glm::scale(pose->matrix, glm::vec3(pose->portrait ? 1.f : heldScale));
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
    return !UiRenderContextTracker::isActive() && !(params.mActorRenderData && params.mActorRenderData->mIsInUI)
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

using HandHooks = ll::memory::HookRegistrar<OrdinaryItemHook, SuppressHiddenItemHook, OrdinaryTransformHook, FirstPersonHook>;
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
