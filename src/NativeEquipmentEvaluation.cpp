#include "NativeEquipmentEvaluation.h"
#include <unordered_map>
#include "mc/world/actor/Actor.h"
#include "mc/world/actor/RenderParams.h"
#include "mc/world/actor/animation/AnimationComponent.h"
#include "mc/world/actor/animation/ActorAnimationControllerPlayer.h"
#include "mc/world/actor/animation/ActorAnimationControllerStatePlayer.h"
#include "mc/world/actor/animation/ActorAnimationInfo.h"
#include "mc/world/actor/animation/ActorSkeletalAnimation.h"
#include "mc/world/actor/animation/ActorSkeletalAnimationPlayer.h"
#include "mc/world/actor/animation/BoneAnimation.h"
#ifdef YSM_COMPARE_EQUIPMENT
#include "ll/api/memory/Hook.h"
#include "mc/world/actor/animation/ApplyAnimationContext.h"
#include "mc/world/actor/animation/BoneOrientation.h"
#endif
#ifdef YSM_COMPARE_EQUIPMENT
#include "../tests/equipment_ab.h"
#endif

namespace ysm {
namespace {
unsigned readEquipmentChannels(ActorSkeletalAnimation const& animation) {
    // Stock walking, swinging and holding continue to use the model author's pose.
    auto const& file = *animation.mSourceFilePathWithExtension;
    auto const& id = animation.mName->getString();
    if (id.starts_with("animation.player.") && (file.empty() || file.ends_with("player.animation.json"))) return 0;
    unsigned mask = 0;
    for (auto const& channel : *animation.mBoneAnimations) {
        auto const& name = channel.mBoneName->getString();
        if (name == "rightarm") mask |= RightShoulder;
        else if (name == "leftarm") mask |= LeftShoulder;
        else if (name == "rightitem") mask |= RightWrist;
        else if (name == "leftitem") mask |= LeftWrist;
    }
    return mask;
}

unsigned equipmentChannels(ActorSkeletalAnimationPlayer const& player) {
    auto const& info = player.mAnimationData->mActorAnimationInfoPtr;
    if (!info || !info->mPtr) return 0;
    struct Entry { std::weak_ptr<ActorAnimationInfo> owner; ActorSkeletalAnimation const* animation; unsigned channels; };
    static thread_local std::unordered_map<ActorAnimationInfo const*, Entry> cache;
    auto asset = info->mPtr.get();
    auto it = cache.find(info.get());
    if (it != cache.end() && it->second.animation == asset && it->second.owner.lock() == info)
        return it->second.channels;
    if (cache.size() >= 256) cache.clear();
    auto mask = readEquipmentChannels(*asset);
    cache.insert_or_assign(info.get(), Entry{info, asset, mask});
    return mask;
}

unsigned activeEquipmentChannels(ActorAnimationPlayer const& player, unsigned depth = 0) {
    if (depth >= 16) return 0;
    switch (player.getAnimationType()) {
    case ActorAnimationType::SkeletalAnimation:
        return equipmentChannels(static_cast<ActorSkeletalAnimationPlayer const&>(player));
    case ActorAnimationType::AnimationController: {
        auto const& controller = static_cast<ActorAnimationControllerPlayer const&>(player);
        auto const& states = *controller.mAnimationControllerStatePlayers;
        auto channels = [&](int index) -> unsigned {
            if (index < 0 || static_cast<std::size_t>(index) >= states.size() || !states[index]) return 0;
            return activeEquipmentChannels(*states[index], depth + 1);
        };
        unsigned result = channels(controller.mCurrStateIndex);
        if (controller.mBlendTransitionTime > 0 && controller.mBlendTransitionStateIndex != controller.mCurrStateIndex)
            result |= channels(controller.mBlendTransitionStateIndex);
        return result;
    }
    case ActorAnimationType::AnimationControllerState: {
        unsigned result = 0;
        for (auto const& child : *static_cast<ActorAnimationControllerStatePlayer const&>(player).mAnimationPlayers)
            if (child) result |= activeEquipmentChannels(*child, depth + 1);
        return result;
    }
    default: return 0;
    }
}


unsigned scanEquipmentChannels(AnimationComponent& component) {
    unsigned mask = 0;
    for (auto const& player : *component.mComponentAnimationPlayers)
        if (player) mask |= activeEquipmentChannels(*player);
    if (auto single = component.mPlaySingleAnimation.get()) mask |= activeEquipmentChannels(*single);
    return mask;
}
}

#ifdef YSM_COMPARE_EQUIPMENT
namespace {
thread_local EquipmentObservationCost lastCost;
using ObservationClock = std::chrono::steady_clock;
long long elapsedObservation(ObservationClock::time_point start) {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(ObservationClock::now() - start).count();
}
}
EquipmentObservationCost lastEquipmentObservation() { return lastCost; }
thread_local NativeEquipmentPass* NativeEquipmentPass::active = nullptr;
NativeEquipmentPass::NativeEquipmentPass(Actor* owner)
    : previous(active), actor(owner), component(owner ? &owner->getAnimationComponent() : nullptr) {
    active = owner ? this : nullptr;
}
NativeEquipmentPass::~NativeEquipmentPass() { active = previous; }
NativeEquipmentPass* NativeEquipmentPass::match(RenderParams& p) {
    auto* sample = active;
    if (!sample || p.mActor != sample->actor || p.mAnimationComponent != sample->component) return nullptr;
    if (sample->params && sample->params != &p) return nullptr;
    sample->params = &p;
    return sample;
}
std::optional<unsigned> NativeEquipmentPass::take(RenderParams& p) {
    auto* sample = active;
    lastCost = {};
    if (!sample || sample->params != &p || (!sample->states && !sample->clips)) return {};
    lastCost = {sample->observationNs, sample->states, sample->clips};
    sample->observationNs = 0;
    auto result = sample->mask;
    sample->params = nullptr;
    sample->mask = sample->states = sample->clips = 0;
    return result;
}
using NativePoses = std::unordered_map<SkeletalHierarchyIndex, std::vector<BoneOrientation>>;
LL_TYPE_INSTANCE_HOOK(StateEvaluation, ll::memory::HookPriority::Normal, ActorAnimationControllerStatePlayer,
    &ActorAnimationControllerStatePlayer::$applyToPose, void, ApplyAnimationContext const& context,
    RenderParams& params, NativePoses& dest, float weight) {
    if (NativeEquipmentPass::active) {
        auto begin = ObservationClock::now();
        if (auto* sample = NativeEquipmentPass::match(params)) {
            ++sample->states;
            sample->observationNs += elapsedObservation(begin);
        }
    }
    origin(context, params, dest, weight);
}
LL_TYPE_INSTANCE_HOOK(ClipEvaluation, ll::memory::HookPriority::Normal, ActorSkeletalAnimationPlayer,
    &ActorSkeletalAnimationPlayer::$applyToPose, void, ApplyAnimationContext const& context,
    RenderParams& params, NativePoses& dest, float weight) {
    if (NativeEquipmentPass::active) {
        auto begin = ObservationClock::now();
        if (auto* sample = NativeEquipmentPass::match(params)) {
            ++sample->clips;
            if (weight > 0) sample->mask |= equipmentChannels(*this);
            sample->observationNs += elapsedObservation(begin);
        }
    }
    origin(context, params, dest, weight);
}
static bool stateHook{}, clipHook{};
void installEquipmentEvaluation() {
    stateHook = StateEvaluation::hook() == 0;
    clipHook = ClipEvaluation::hook() == 0;
    if (!clipHook && stateHook) { StateEvaluation::unhook(); stateHook = false; }
}
void removeEquipmentEvaluation() {
    if (stateHook) StateEvaluation::unhook();
    if (clipHook) ClipEvaluation::unhook();
    stateHook = clipHook = false;
}
#endif

unsigned evaluatedEquipmentChannels(AnimationComponent& component, RenderParams& params) {
#ifdef YSM_COMPARE_EQUIPMENT
    // An active trigger with zero blend weight can still own a socket on the
    // transition frame. Record that distinction without changing game output.
    unsigned mask = 0;
    equipment_ab::measure("controller_mask",
        [&] { mask = scanEquipmentChannels(component); return std::optional<unsigned>(mask); },
        [&] { return NativeEquipmentPass::take(params); });
    return mask;
#else
    (void)params;
    return scanEquipmentChannels(component);
#endif
}
}
