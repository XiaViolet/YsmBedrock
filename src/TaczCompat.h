#pragma once
#include "HandAnimationController.h"
#include "TaczGunState.h"
#include <atomic>
#include <optional>
#include <string>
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

bool installed();
void configure(bool enabled, bool clipSupport, bool armPose);
inline bool enabled() { return gBridge.load(std::memory_order_relaxed); }
// "Play the model's tac:* clips." Off leaves only the arm-pose bridge.
inline bool clipsEnabled() { return gClips.load(std::memory_order_relaxed); }
// "Rotate the YSM arms from the native pose." Only used when the model does not
// ship tac:* clips of its own.
inline bool armPoseEnabled() { return gArms.load(std::memory_order_relaxed); }

// The TaCZ gun id (for example "tacz:ak47") behind this stack, or nullopt.
std::optional<std::string> gunId(ItemStack const& item);
void describe(HandItem& item, ItemStack const& stack);
// Aim/reload/fire state from the gun mod, when both it and the bridge load.
std::optional<GunState> state(Actor const& actor);
// Whether the gun mod exposes the animation state at all. Older gun-mod builds
// predate the bridge, and a model that ships tac:* clips must then fall back to
// the native arm pose instead of playing nothing.
bool stateAvailable();

// The clip-name rules live in TaczGunState.h so tests can use them alone.
}
