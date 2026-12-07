#pragma once

#include "mod/ModCore.h"

namespace ysm {
struct ActorDrawScope {
    static inline thread_local ActorDrawScope* frame = nullptr;
    ActorDrawScope* parent;
    ActorRenderData& data;
    std::vector<AddonGunGrip> addonGrips;
    std::array<std::optional<HeldItemBoneScope>, 2> ordinaryGrips;
    explicit ActorDrawScope(ActorRenderData& data) : parent(std::exchange(frame, this)), data(data) {}
    ~ActorDrawScope() { frame = parent; }

    static void retainOrdinaryGrip(RenderParams& params, Actor& actor, AttachableSlotIndex slot, unsigned mask, ItemStack const& item) {
        auto* root = params.mRootAnimationComponent ? params.mRootAnimationComponent : params.mAnimationComponent;
        if (!frame || frame->data.mActor != &actor || root != &static_cast<AnimationComponent&>(frame->data.mAnimationComponent)) return;
        bool left = slot == AttachableSlotIndex::OffhandItem;
        if (!left && slot != AttachableSlotIndex::CarriedItem) return;
        auto& retained = frame->ordinaryGrips[left];
        retained.reset();
        if (!mask) return;
        auto const* hand = left ? "leftitem" : "rightitem";
        auto copy = (mask & 1u) ? 0u : 1u + static_cast<unsigned>(std::countr_zero(mask));
        retained.emplace(params, hand, copy, false, item);
    }
};

struct ArrowLaunchScope {
    static inline thread_local ArrowLaunchScope* current = nullptr;
    Player* player;
    std::optional<bool> crossbow;
    ArrowLaunchScope* previous;
    static std::optional<bool> weapon(ItemStack const& stack) {
        if (stack.isNull() || !stack.mItem) return {};
        auto const& id = stack.mItem->mFullName->getString();
        if (id == "minecraft:bow") return false;
        if (id == "minecraft:crossbow") return true;
        return {};
    }
    ArrowLaunchScope(Player* player, ItemStack const& stack)
        : player(player), crossbow(weapon(stack)), previous(std::exchange(current, this)) {}
    ~ArrowLaunchScope() { current = previous; }
};
}
