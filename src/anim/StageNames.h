#pragma once

#include <string>
#include <string_view>

namespace ysm::stages {

inline constexpr std::string_view player = "player";
inline constexpr std::string_view firstPersonArm = "fp.arm";
inline constexpr std::string_view vehicle = "vehicle";
inline constexpr std::string_view projectile = "projectile";

inline constexpr std::string_view passenger = "passenger";

inline constexpr std::string_view groupPreParallel = "pre_parallel";
inline constexpr std::string_view groupPreMain = "pre_main";
inline constexpr std::string_view groupPostMain = "post_main";
inline constexpr std::string_view groupPreHold = "pre_hold";
inline constexpr std::string_view groupPostHold = "post_hold";
inline constexpr std::string_view groupPreSwing = "pre_swing";
inline constexpr std::string_view groupPostSwing = "post_swing";
inline constexpr std::string_view groupPreUse = "pre_use";
inline constexpr std::string_view groupPostUse = "post_use";
inline constexpr std::string_view groupParallel = "parallel";

inline constexpr std::string_view groupMain = "main";
inline constexpr std::string_view groupMove = "move";
inline constexpr std::string_view groupRide = "ride";

inline constexpr std::string_view playerMain = "player.main";
inline constexpr std::string_view playerVehicle = "player.vehicle";
inline constexpr std::string_view playerPassenger = "player.passenger";
inline constexpr std::string_view playerHoldMainhand = "player.hold_mainhand";
inline constexpr std::string_view playerHoldOffhand = "player.hold_offhand";
inline constexpr std::string_view playerFire = "player.fire";
inline constexpr std::string_view playerSwing = "player.swing";
inline constexpr std::string_view playerPreSwing = "player.pre_swing";
inline constexpr std::string_view playerPostSwing = "player.post_swing";
inline constexpr std::string_view playerUse = "player.use";
inline constexpr std::string_view playerCap = "player.cap";

inline constexpr std::string_view playerParallelPrefix = "player.parallel_";

inline constexpr std::string_view handHoldMainhand = "hand.hold_mainhand";
inline constexpr std::string_view handHoldOffhand = "hand.hold_offhand";
inline constexpr std::string_view handFire = "hand.fire";
inline constexpr std::string_view handSwing = "hand.swing";
inline constexpr std::string_view handUse = "hand.use";

inline constexpr std::string_view firstPersonArmMisc = "fp.arm.misc";

inline constexpr std::string_view firstPersonArmParallel = "fp.arm.parallel";
inline constexpr std::string_view firstPersonArmParallelPrefix = "fp.arm.parallel_";

inline constexpr std::string_view vehicleOrigin = "vehicle.origin";
inline constexpr std::string_view vehicleParallelPrefix = "vehicle.parallel_";
inline constexpr std::string_view projectileParallelPrefix = "projectile.parallel_";

inline std::string stageName(std::string_view category, std::string_view stage) {
    std::string name(category);
    name += '.';
    name += stage;
    return name;
}

inline std::string armorStage(std::string_view category, std::string_view slot) {
    std::string name(category);
    name += ".armor_";
    name += slot;
    return name;
}

}
