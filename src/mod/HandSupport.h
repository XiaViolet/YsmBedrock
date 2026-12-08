#pragma once

#include "mod/RenderSupport.h"

namespace ysm {

inline unsigned equipmentMask(Actor const& actor, AttachableSlotIndex slot, RenderParams const& params, bool firstPerson) {
    return firstPerson ? 1u : Mod::getInstance().handDrawMask(actor, slot, UiRenderContextTracker::isActive() || (params.mActorRenderData && params.mActorRenderData->mIsInUI));
}

inline void prepareEquipmentGrip(ItemStack const& item, AttachableSlotIndex slot, RenderParams& params,
                                 Actor& actor, bool firstPerson, auto&& nativeSetup) {
    firstPerson = firstPersonEquipmentPass(params, firstPerson);
    auto mask = equipmentMask(actor, slot, params, firstPerson);
    auto copy = defaultAttachableGrip(actor, slot, mask);
    auto hand = slot == AttachableSlotIndex::OffhandItem ? "leftitem" : slot == AttachableSlotIndex::CarriedItem ? "rightitem" : "";
    {
        HeldItemBoneScope items(params, hand, copy, firstPerson, item);
        nativeSetup();
        bindAttachableParent(params, slot, item, actor, copy, firstPerson);
    }
    if (!firstPerson && actor.isPlayer()) ActorDrawScope::retainOrdinaryGrip(params, actor, slot, mask, item);
}
}
