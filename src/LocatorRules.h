#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cstdint>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ysm::locatorRules {

enum class ModelKind { HumanoidFull, HumanoidFirstPerson, Projectile, Vehicle };

enum class PlayerLocator : std::size_t {
    Head, LeftHand, RightHand, Backpack, Elytra, Pistol, Rifle,
    LeftWaist, RightWaist, LeftShoulder, RightShoulder, Blade, Sheath
};

inline constexpr std::string_view playerLocatorNameTable[] = {
    "Head", "LeftHandLocator", "RightHandLocator", "BackpackLocator", "ElytraLocator",
    "PistolLocator", "RifleLocator", "LeftWaistLocator", "RightWaistLocator",
    "LeftShoulderLocator", "RightShoulderLocator", "BladeLocator", "SheathLocator"};
static_assert(std::size(playerLocatorNameTable) == static_cast<std::size_t>(PlayerLocator::Sheath) + 1,
    "PlayerLocator 枚举必须与 PlayerLocator.java 的名字表一一对应");

inline std::span<std::string_view const> playerLocatorNames() { return playerLocatorNameTable; }

inline std::string_view playerLocatorName(PlayerLocator locator) {
    return playerLocatorNameTable[static_cast<std::size_t>(locator)];
}

enum class FirstPersonPart { LeftArm, RightArm, Background };

inline constexpr std::string_view firstPersonPartNameTable[] = {"LeftArm", "RightArm", "Background"};
static_assert(std::size(firstPersonPartNameTable) == static_cast<std::size_t>(FirstPersonPart::Background) + 1,
    "FirstPersonPart 枚举必须与 FirstPersonLocator.java 的名字表一一对应");

inline std::string_view firstPersonPartName(FirstPersonPart part) {
    return firstPersonPartNameTable[static_cast<std::size_t>(part)];
}

inline std::span<FirstPersonPart const> firstPersonParts() {
    static constexpr std::array parts{FirstPersonPart::LeftArm, FirstPersonPart::RightArm, FirstPersonPart::Background};
    return parts;
}

inline std::span<std::string_view const> firstPersonLocatorNames() { return firstPersonPartNameTable; }

inline constexpr std::string_view vehiclePassengerLocatorName = "PassengerLocator";

inline std::span<std::string_view const> vehicleLocatorNames() {
    static constexpr std::array<std::string_view, 1> names{vehiclePassengerLocatorName};
    return names;
}

inline std::span<std::string_view const> projectileLocatorNames() {

    return {};
}

struct LocatorType {
    std::string_view id;
    ModelKind kind;
    std::span<std::string_view const> names;
};

inline std::array<LocatorType, 4> const& locatorTypes() {
    static std::array<LocatorType, 4> const types{{
        {"ysm:player", ModelKind::HumanoidFull, playerLocatorNames()},
        {"ysm:first_person", ModelKind::HumanoidFirstPerson, firstPersonLocatorNames()},
        {"ysm:vehicle", ModelKind::Vehicle, vehicleLocatorNames()},
        {"ysm:projectile", ModelKind::Projectile, projectileLocatorNames()},
    }};
    return types;
}

inline LocatorType const* locatorType(ModelKind kind) {
    for (auto const& type : locatorTypes())
        if (type.kind == kind) return &type;
    return nullptr;
}

inline std::span<std::string_view const> locatorNames(ModelKind kind) {
    auto const* type = locatorType(kind);
    return type ? type->names : std::span<std::string_view const>{};
}

inline bool isRegisteredLocator(ModelKind kind, std::string_view name) {
    for (auto const& candidate : locatorNames(kind))
        if (candidate == name) return true;
    return false;
}

inline std::string_view modelKindName(ModelKind kind) {
    switch (kind) {
        case ModelKind::HumanoidFull: return "HUMANOID_FULL";
        case ModelKind::HumanoidFirstPerson: return "HUMANOID_FIRST_PERSON";
        case ModelKind::Projectile: return "PROJECTILE";
        case ModelKind::Vehicle: return "VEHICLE";
    }
    return {};
}

inline std::optional<ModelKind> parseModelKind(std::string_view name) {
    if (name == "player" || name == "HUMANOID_FULL" || name == "humanoid_full")
        return ModelKind::HumanoidFull;
    if (name == "first_person" || name == "HUMANOID_FIRST_PERSON" || name == "humanoid_first_person")
        return ModelKind::HumanoidFirstPerson;
    if (name == "vehicle" || name == "VEHICLE") return ModelKind::Vehicle;
    if (name == "projectile" || name == "PROJECTILE") return ModelKind::Projectile;
    return std::nullopt;
}

enum class HandSide { Right, Left };

inline constexpr std::array<HandSide, 2> handSides{HandSide::Right, HandSide::Left};

inline std::string_view handLocatorName(HandSide side) {
    return playerLocatorName(side == HandSide::Right ? PlayerLocator::RightHand : PlayerLocator::LeftHand);
}

inline std::string_view handNativeName(HandSide side) {
    return side == HandSide::Right ? "rightitem" : "leftitem";
}

inline bool isHandLocatorName(std::string_view name) {
    return name == handLocatorName(HandSide::Right) || name == handLocatorName(HandSide::Left);
}

inline bool asciiDigit(char value) { return value >= '0' && value <= '9'; }

inline std::string_view strippedBoneName(std::string_view bone) {
    std::size_t suffix = bone.size();
    while (suffix > 0 && asciiDigit(bone[suffix - 1])) --suffix;
    return suffix > 0 && suffix < bone.size() ? bone.substr(0, suffix) : bone;
}

inline bool isLocatorBone(std::string_view bone, std::string_view locator) {
    return !bone.empty() && !locator.empty() && strippedBoneName(bone) == locator;
}

namespace detail {

template <class Entry>
inline std::string_view boneNameOf(Entry const& entry) {
    if constexpr (requires { entry.first; }) return std::string_view(entry.first);
    else return std::string_view(entry);
}
}

template <class Range>
inline std::vector<std::string_view> locatorGroupIn(std::string_view locator, Range const& names) {
    std::vector<std::string_view> group;
    for (auto const& entry : names) {
        auto name = detail::boneNameOf(entry);
        if (isLocatorBone(name, locator)) group.emplace_back(name);
    }
    return group;
}

inline std::vector<std::string_view> locatorGroup(std::string_view locator,
    std::span<std::string const> boneNames) {
    return locatorGroupIn(locator, boneNames);
}

inline constexpr std::uint32_t maxAttachableCopy = 8;

inline std::optional<std::uint32_t> mappedGripCopy(std::string_view bone, std::string_view locator) {
    if (bone == locator) return 0;
    if (!bone.starts_with(locator)) return std::nullopt;
    auto suffix = bone.substr(locator.size());
    if (suffix.empty() || suffix.front() == '0') return std::nullopt;
    std::uint32_t value = 0;
    auto [end, error] = std::from_chars(suffix.data(), suffix.data() + suffix.size(), value);
    if (error != std::errc{} || end != suffix.data() + suffix.size()) return std::nullopt;
    if (value < 2 || value > maxAttachableCopy) return std::nullopt;
    return value;
}

struct GripCopy {

    std::uint32_t copy = 0;
    std::string_view bone;

    unsigned maskBit() const { return copy ? copy - 1 : 0; }
};

struct GripGroup {

    bool primary = false;
    std::vector<GripCopy> copies;
    std::vector<std::string_view> unmapped;
};

inline GripGroup handGripGroup(std::string_view locator, std::span<std::string const> boneNames) {
    GripGroup group;
    for (auto const& bone : boneNames) {
        if (!isLocatorBone(bone, locator)) continue;
        auto copy = mappedGripCopy(bone, locator);
        if (!copy) {
            group.unmapped.emplace_back(bone);
            continue;
        }
        if (!*copy) {
            if (group.primary) group.unmapped.emplace_back(bone);
            else {
                group.primary = true;
                group.copies.push_back({0, bone});
            }
            continue;
        }
        bool duplicate = std::ranges::any_of(group.copies, [copy](GripCopy const& entry) {
            return entry.copy == *copy;
        });
        if (duplicate) group.unmapped.emplace_back(bone);
        else group.copies.push_back({*copy, bone});
    }
    if (!group.primary) {

        for (auto const& entry : group.copies) group.unmapped.emplace_back(entry.bone);
        group.copies.clear();
    }
    std::ranges::sort(group.copies, {}, &GripCopy::copy);
    return group;
}

inline GripGroup handGripGroup(HandSide side, std::span<std::string const> boneNames) {
    return handGripGroup(handLocatorName(side), boneNames);
}

inline unsigned selectedGripCopy(unsigned mask) {
    if (!mask || (mask & 1u)) return 0;
    return 1u + static_cast<unsigned>(std::countr_zero(mask));
}

inline std::string attachableGripBone(std::string_view hand, unsigned copy) {
    if (!copy) return "__ysm_world_" + std::string(hand);
    return "__ysm_" + std::string(hand) + std::to_string(copy);
}

inline std::string equipmentFrameBone(std::string_view hand) {
    return "__ysm_equipment_" + std::string(hand);
}

inline std::optional<std::string_view> firstPersonRoot(FirstPersonPart part,
    std::span<std::string const> boneNames) {
    auto name = firstPersonPartName(part);
    std::optional<std::string_view> root;
    for (auto const& bone : boneNames)
        if (std::string_view(bone) == name) root = bone;
    return root;
}

inline std::vector<std::string_view> passengerLocatorGroup(std::span<std::string const> boneNames) {
    return locatorGroupIn(vehiclePassengerLocatorName, boneNames);
}

template <class Range>
inline std::optional<std::string_view> passengerLocatorIn(unsigned seat, Range const& boneNames) {
    unsigned index = 0;
    for (auto const& entry : boneNames) {
        auto name = detail::boneNameOf(entry);
        if (isLocatorBone(name, vehiclePassengerLocatorName) && index++ == seat) return name;
    }
    return std::nullopt;
}

inline std::optional<std::string_view> passengerLocator(unsigned seat,
    std::span<std::string const> boneNames) {
    return passengerLocatorIn(seat, boneNames);
}

inline std::string portPassengerLocatorName(unsigned seat) {
    return seat == 0 ? std::string(vehiclePassengerLocatorName)
                     : std::string(vehiclePassengerLocatorName) + std::to_string(seat + 1);
}

}
