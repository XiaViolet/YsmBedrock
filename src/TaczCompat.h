#pragma once
#include "HandAnimationController.h"
#include "TaczGunState.h"
#include <atomic>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class Actor;
class ItemStack;

namespace ysm::tacz {
// TaCZ-Bedrock (Timeless and Classics Guns Zero) bridge.
//
// The port renders its guns as ordinary held items and rotates the native
// player skeleton, so nothing here links against tacz.dll. Gun identity comes
// from the item id plus the mod's own GunId user data, and the animation state
// from the versioned C surface tacz.dll exports when the bridge is present.
//
// The settings mirror and the clip-name rules stay header-inline: the shared
// core sources (HandAnimationController) need them without the Bedrock item
// headers that only the client build links.
inline std::atomic<bool> gBridge{true};
inline std::atomic<bool> gClips{true};
inline std::atomic<bool> gArms{true};

enum class Support { Missing, NativePose, StateV1 };
// The gun renderer uses Bedrock's hand socket regardless of animation preferences.
inline constexpr bool usesNativeGunSocket(std::string_view item) {
    return item == "tacz:modern_kinetic_gun";
}
Support support();
void configure(bool enabled, bool clipSupport, bool armPose);
inline bool enabled() { return gBridge.load(std::memory_order_relaxed); }
// "Play the model's tac:* clips." Off leaves only the arm-pose bridge.
inline bool clipsEnabled() { return gClips.load(std::memory_order_relaxed); }
// "Rotate the YSM arms from the native pose." Only used when the model does not
// ship tac:* clips of its own.
inline bool armPoseEnabled() { return gArms.load(std::memory_order_relaxed); }

void readMainhand(HandInput& input, ItemStack const& stack, Actor const& actor);

// The clip-name rules live in TaczGunState.h so tests can use them alone.
}
