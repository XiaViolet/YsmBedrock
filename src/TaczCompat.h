#pragma once
#include "HandAnimationController.h"
#include "TaczGunState.h"
#include <atomic>
#include <optional>
#include <string>
#include <string_view>

class Actor;
class ItemStack;

namespace ysm::tacz {

inline std::atomic<bool> gBridge{true};
inline std::atomic<bool> gClips{true};
inline std::atomic<bool> gArms{true};

enum class Support { Missing, NativePose, StateV1 };
enum class GunIndexAbi { Unsupported, Beta2, Beta3 };
inline constexpr GunIndexAbi gunIndexAbi(std::string_view version) {
    if (version == "1.2.0-beta.2") return GunIndexAbi::Beta2;
    if (version == "1.2.0-beta.3") return GunIndexAbi::Beta3;
    return GunIndexAbi::Unsupported;
}

inline constexpr bool usesNativeGunSocket(std::string_view item) {
    return item == "tacz:modern_kinetic_gun";
}
Support support();

bool shouldWatchFirstPersonGunArms(bool allowLegacyDrawFilter);
void configure(bool enabled, bool clipSupport, bool armPose);
inline bool enabled() { return gBridge.load(std::memory_order_relaxed); }

inline bool clipsEnabled() { return gClips.load(std::memory_order_relaxed); }

inline bool armPoseEnabled() { return gArms.load(std::memory_order_relaxed); }

void readMainhand(HandInput& input, ItemStack const& stack, Actor const& actor, float frameAlpha = 1.f);

// TaCZ 的 UIPass 纸娃娃分支只有在能读到这把枪的状态时才会接手绘制，
// 并在栈矩阵上再乘 bedrockToJavaThirdPersonHandTransform()（GunRenderer.cpp:6775-6779、
// 5930/5960）；否则回落到原生 nativeDraw()，那一步不会乘这个矩阵。
// HUD 小人必须据此二选一：TaCZ 接手时栈里预先乘它的逆矩阵，不接手时栈里不能再带逆矩阵，
// 否则同一把枪会在“TaCZ 正常绘制”和“TaCZ 回退”两种状态下相差 180°。
// 判据与 TaCZ 的 nbt::readGun(item) 同源：tacz.dll 在位、物品是枪且带 GunId。
bool rendersGunItem(ItemStack const& item);

}
