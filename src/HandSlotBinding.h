#pragma once
#include <algorithm>
#include <array>
#include <cctype>
#include <string>
#include <string_view>
#include <cmath>
#include <optional>
#include <vector>
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/matrix_transform.hpp>

namespace ysm {
class HiddenAddonArms {
    struct Saved { std::vector<glm::mat4>* palette; std::size_t index; glm::mat4 original; };
    std::array<Saved, 4> saved;
    unsigned count{};
    void hide(std::vector<glm::mat4>& palette, std::size_t index) {
        if (index >= palette.size()) return;
        auto& matrix = palette[index];
        saved[count++] = {&palette, index, matrix};
        matrix[0] = matrix[1] = matrix[2] = glm::vec4(0.f);
    }
public:
    template<class Part>
    HiddenAddonArms(std::vector<Part*> const& joints, std::vector<glm::mat4>& current,
        std::vector<glm::mat4>& previous, std::array<Part const*, 2> const& parts) {

        for (auto* part : parts) {
            if (!part) continue;
            auto at = std::ranges::find(joints, part);
            if (at == joints.end()) continue;
            auto index = static_cast<std::size_t>(at - joints.begin());
            hide(current, index);
            hide(previous, index);
        }
    }
    HiddenAddonArms(HiddenAddonArms const&) = delete;
    HiddenAddonArms& operator=(HiddenAddonArms const&) = delete;
    ~HiddenAddonArms() {

        while (count) {
            auto& entry = saved[--count];
            if (entry.index < entry.palette->size()) (*entry.palette)[entry.index] = entry.original;
        }
    }
};

inline std::optional<glm::vec3> addonGripPosition(glm::mat4 const& pose, bool nativeArm) {
    float det = glm::determinant(glm::mat3(pose));
    if (!std::isfinite(det) || std::abs(det) <= 1.e-8f) return {};

    auto point = glm::vec3(nativeArm ? pose * glm::vec4(-1.f, 9.f, -2.f, 1.f) : pose[3]);
    if (!std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z)) return {};
    return point;
}

inline std::optional<glm::mat4> nativeEquipmentAtGrip(glm::mat4 const& native, glm::mat4 const& grip) {
    if (!addonGripPosition(native, false) || !addonGripPosition(grip, false)) return {};
    glm::mat4 result = grip;
    for (int axis = 0; axis < 3; ++axis)
        result[axis] = glm::vec4(glm::normalize(glm::vec3(native[axis])) * glm::length(glm::vec3(grip[axis])), 0.f);
    if (std::signbit(glm::determinant(glm::mat3(native))) != std::signbit(glm::determinant(glm::mat3(grip))))
        result[0] = -result[0];
    return result;
}
struct EquipmentLocatorOffset { glm::vec3 position, scale; };
inline std::optional<EquipmentLocatorOffset> equipmentLocatorOffset(
    glm::mat4 const& parent, glm::mat4 const& native, glm::mat4 const& grip) {
    auto from = addonGripPosition(native, false), to = addonGripPosition(grip, false);
    if (!from || !to || !addonGripPosition(parent, false)) return {};
    auto local = glm::inverse(glm::mat3(parent)) * (*to - *from);
    EquipmentLocatorOffset delta{{local.x, -local.y, local.z}, {}};
    for (int axis = 0; axis < 3; ++axis)
        delta.scale[axis] = glm::length(glm::vec3(grip[axis])) / glm::length(glm::vec3(native[axis]));
    return delta;
}

inline bool usesAnimatedLanceRoll(bool vanillaCharge, glm::vec3 rotation) {
    return vanillaCharge && !rotation.x && !rotation.y && rotation.z != 0;
}
inline glm::mat4 slotRootAtGrip(glm::mat4 const& grip, glm::vec3 position, glm::vec3 rotation, glm::vec3 scale) {
    auto pose = glm::translate(grip, {position.x, -position.y, position.z});
    if (rotation.z) pose = glm::rotate(pose, glm::radians(rotation.z), {0,0,1});
    if (rotation.y) pose = glm::rotate(pose, glm::radians(rotation.y), {0,1,0});
    if (rotation.x) pose = glm::rotate(pose, glm::radians(rotation.x), {1,0,0});
    return glm::scale(pose, scale);
}

inline std::optional<glm::mat4> slotParentForPose(glm::mat4 const& item, glm::vec3 position,
    glm::vec3 rotation, glm::vec3 scale) {
    if (scale.x == 0 || scale.y == 0 || scale.z == 0) return {};
    return item * glm::affineInverse(slotRootAtGrip(glm::mat4(1), position, rotation, scale));
}

inline glm::mat4 javaHandAtGrip(glm::mat4 const& grip) {
    auto hand = glm::rotate(grip, glm::radians(180.f), {0,0,1});
    hand = glm::translate(hand, {0,-1,-1.6f});
    return glm::rotate(hand, glm::radians(-90.f), {1,0,0});
}

inline glm::mat4 actorPixelSpace(glm::mat4 const& actorTransform) {
    return glm::scale(actorTransform, glm::vec3(1.f / 16.f));
}

// Keep the engine's authored block/JSON display relative to the old wrist, including any transform
// already applied by HumanoidAdditionalRendering before ItemInHandRenderer::renderItem.
inline glm::mat4 remountItem(glm::mat4 const& pixels, glm::mat4 const& previous, glm::mat4 const& entry) {
    // Native inventory draws may already carry this wrist. Keep their display exactly, even at large UI coordinates.
    if (pixels == previous) return entry;
    if (addonGripPosition(previous, false)) return pixels * glm::affineInverse(previous) * entry;
    return glm::scale(javaHandAtGrip(pixels), glm::vec3(16.f));
}

inline glm::mat4 javaItemDisplay(glm::mat4 const& grip, bool left, glm::vec3 translation,
    glm::vec3 rotation, float scale = 1.f) {
    auto hand = javaHandAtGrip(grip);
    float sign = left ? -1.f : 1.f;
    auto item = glm::translate(hand, {sign * translation.x, translation.y, translation.z});
    item = glm::rotate(item, glm::radians(rotation.x), {1,0,0});
    item = glm::rotate(item, glm::radians(sign * rotation.y), {0,1,0});
    item = glm::rotate(item, glm::radians(sign * rotation.z), {0,0,1});
    return glm::scale(item, glm::vec3(scale));
}

inline glm::mat4 hudItemFromWorld(glm::mat4 const& grip, glm::mat4 const& worldItem) {
    return grip * glm::rotate(glm::mat4(1.f), glm::radians(-180.f), {0,0,1}) * glm::affineInverse(grip) * worldItem;
}

inline glm::mat4 taczStackAtGrip(glm::mat4 const& worldGrip) {
    static auto const itemBasis = [] {
        auto m = glm::rotate(glm::mat4(1.f), glm::radians(60.f), {0,0,1});
        m = glm::rotate(m, glm::radians(-90.f), {1,0,0});
        m = glm::rotate(m, glm::radians(20.f), {0,0,1});
        return glm::scale(m, glm::vec3(.375f));
    }();

    return glm::translate(worldGrip, glm::vec3(5.f, 1.f, -1.6f) / 16.f) * itemBasis;
}

inline glm::mat4 taczPortraitStackAtGrip(glm::mat4 const& pixelGrip) {
    constexpr float pixelsPerBlock = 16.f;

    static const float bedrockItemScale = .375f;
    static const glm::vec3 bedrockHandBoneOffset{-5.f / 16.f, 0.f, 0.f};

    static auto const javaHandToRaw = [] {
        auto m = glm::rotate(glm::mat4(1.f), glm::radians(-180.f), {0,1,0});
        m = glm::rotate(m, glm::radians(90.f), {1,0,0});
        m = glm::translate(m, -bedrockHandBoneOffset);
        m = glm::rotate(m, glm::radians(60.f), {0,0,1});
        m = glm::rotate(m, glm::radians(-90.f), {1,0,0});
        m = glm::rotate(m, glm::radians(20.f), {0,0,1});
        return glm::scale(m, glm::vec3(bedrockItemScale));
    }();

    auto hand = glm::translate(pixelGrip, {0.f, -1.f, -1.6f});
    hand = glm::rotate(hand, glm::radians(-90.f), {1,0,0});
    return glm::scale(hand, glm::vec3(pixelsPerBlock)) * javaHandToRaw;
}

// HUD 小人持物栈矩阵有两种空间，取决于这次绘制会不会被 TaCZ 的 UIPass 分支接管：
//  - 接管（主手、物品是可绘制的 TaCZ 枪）：TaCZ 在 GunRenderer.cpp:5930/5960 会再乘
//    bedrockToJavaThirdPersonHandTransform()，所以栈里必须先乘它的逆矩阵；
//  - 不接管（TaCZ 不可用/物品没有枪状态/非主手）：走原生或普通物品路径，那一步不乘 B，
//    栈里若还带 B⁻¹ 就会多转 180°——这正是“状态一变枪屁股就朝前”的来源。
// 两种空间的最终手部姿态必须都等于 YSM Java 持物层 T(0,-1,-1.6)px * Rx(-90) * ×16。
inline glm::mat4 taczPortraitItemStackAtGrip(glm::mat4 const& pixelGrip, bool taCzAppliesHandTransform) {
    if (taCzAppliesHandTransform) return taczPortraitStackAtGrip(pixelGrip);
    // 不接管时用原生手持空间：定位骨像素 ×16 直接给原生持物入口，不带任何 TaCZ 逆矩阵。
    return glm::scale(pixelGrip, glm::vec3(16.f));
}

inline glm::mat4 nativeSpriteBasis(glm::vec3 position, glm::vec3 rotation, glm::vec3 scale,
    glm::vec3 pivot, glm::vec2 dimensions) {
    auto mesh = slotRootAtGrip(glm::mat4(1), {position.x,-position.y,position.z}, rotation, scale);
    auto centre = glm::vec3(dimensions.x * .5f, .5f, dimensions.y * .5f);
    mesh = glm::translate(mesh, centre - pivot);
    mesh = glm::rotate(mesh, glm::radians(-90.f), {1,0,0});
    return glm::scale(mesh, {dimensions.x / 16.f, dimensions.y / 16.f, 1.f});
}

enum class OrdinaryHandModel { None, Generated, Tool, Mace, Block };

inline OrdinaryHandModel ordinaryHandModel(std::string_view id, bool block, bool handEquipped) {
    if (!id.starts_with("minecraft:")) return OrdinaryHandModel::None;

    if (id == "minecraft:trident" || id.ends_with("_spear") || id == "minecraft:bow"
        || id == "minecraft:crossbow" || id == "minecraft:shield" || id == "minecraft:spyglass"
        || id == "minecraft:filled_map" || id == "minecraft:map") return OrdinaryHandModel::None;
    if (block) return OrdinaryHandModel::Block;
    if (id == "minecraft:mace") return OrdinaryHandModel::Mace;
    if (handEquipped || id == "minecraft:stick") return OrdinaryHandModel::Tool;
    return OrdinaryHandModel::Generated;
}

inline glm::mat4 ordinaryItemAtGrip(glm::mat4 const& grip, OrdinaryHandModel kind, bool left) {
    if (kind == OrdinaryHandModel::Block)
        return javaItemDisplay(grip, left, {0,2.5f,0}, {75,45,0}, 16.f * .375f);
    bool mace = kind == OrdinaryHandModel::Mace;
    auto display = kind == OrdinaryHandModel::Generated
        ? javaItemDisplay(grip, left, {0,3,1}, {0,0,0}, .55f)
        : javaItemDisplay(grip, left, {0,4,mace ? 1.f : .5f},
            {0,left ? 90.f : -90.f,left ? -55.f : 55.f}, mace ? 1.f : .85f);
    static auto const sprite = glm::affineInverse(nativeSpriteBasis({0,0,0}, {0,0,0}, {1,1,1}, {0,0,0}, {16,16}));
    return display * sprite;
}

inline glm::mat4 rangedSpriteAtGrip(glm::mat4 const& grip, bool bow, bool left) {
    if (bow) return javaItemDisplay(grip, left, {-1,-2,2.5f},
        left ? glm::vec3(-80,-280,40) : glm::vec3(-80,260,-40), .9f);
    return javaItemDisplay(grip, left, {2,.1f,-3}, {-90,0,left ? 30.f : -60.f}, .9f);
}

inline glm::mat4 builtinItemMesh(glm::mat4 const& display) {

    return glm::scale(glm::translate(display, {-8,-8,-8}), {1,-1,-1});
}
inline glm::mat4 shieldAtGrip(glm::mat4 const& grip, bool left, bool blocking) {
    auto offset = blocking ? (left ? glm::vec3(11.51f,7,2.5f) : glm::vec3(-3.49f,11,-2))
                           : glm::vec3(10,6,left ? 12 : -4);
    auto display = javaItemDisplay(grip, left, offset, blocking ? glm::vec3(45,155,0) : glm::vec3(0,90,0));

    return glm::translate(builtinItemMesh(display), {0,12.5f,2});
}

inline glm::mat4 tridentAtGrip(glm::mat4 const& grip, bool left, bool throwing) {
    glm::vec3 offset = throwing ? glm::vec3(8,-17,left ? -7 : 9)
                                : (left ? glm::vec3(3,17,12) : glm::vec3(11,17,-2));
    auto item = javaItemDisplay(grip, left, offset, throwing ? glm::vec3(0,90,180) : glm::vec3(0,60,0));
    return builtinItemMesh(item);
}

inline glm::mat4 spyglassAtGrip(glm::mat4 const& grip, bool left = false) {

    return slotRootAtGrip(grip, {left ? 1.f : -1.f,0,6}, {180,left ? 90.f : -90.f,0}, {1,1,1});
}

inline std::optional<glm::mat4> spyglassSlotParent(glm::mat4 const& grip, glm::vec3 position,
    glm::vec3 rotation, glm::vec3 scale, bool left = false) {
    auto item = spyglassAtGrip(grip, left);

    return slotParentForPose(item, position, rotation, scale);
}

inline bool usesSpyglassSlotBone(std::string_view source) {
    // Vanilla packs spell the same Molang predicate with either query prefix and hand.
    std::string expression;
    for (unsigned char c : source)
        if (!std::isspace(c)) expression += static_cast<char>(std::tolower(c));
    if (expression.ends_with(';')) expression.pop_back();
    for (size_t pos = 0; (pos = expression.find("query.", pos)) != expression.npos; ++pos)
        expression.replace(pos, 6, "q.");
    std::string_view tail(expression);
    if (!tail.starts_with("q.item_slot_to_bone_name(q.")) return false;
    tail.remove_prefix(sizeof("q.item_slot_to_bone_name(q.") - 1);
    for (std::string_view hand : {"main_hand", "off_hand"}) {
        if (!tail.starts_with(hand)) continue;
        tail.remove_prefix(hand.size());
        if (!tail.starts_with("_item_use_duration>")) return false;
        tail.remove_prefix(sizeof("_item_use_duration>") - 1);
        for (std::string_view zero : {"0.0f", "0.0", "0"}) {
            if (!tail.starts_with(zero)) continue;
            auto slots = tail.substr(zero.size());
            return slots == "?'head':'main_hand')" || slots == "?'head':'off_hand')";
        }
    }
    return false;
}

inline bool usesEquipmentSlotBone(std::string_view source) {
    if (source == "q.item_slot_to_bone_name(c.item_slot)") return true;
    std::string expression;
    for (unsigned char c : source)
        if (!std::isspace(c)) expression += static_cast<char>(std::tolower(c));
    if (expression.ends_with(';')) expression.pop_back();
    std::string_view query = expression;
    if (query.starts_with("query.")) query.remove_prefix(6);
    else if (query.starts_with("q.")) query.remove_prefix(2);
    else return false;
    return query == "item_slot_to_bone_name(c.item_slot)"
        || query == "item_slot_to_bone_name(context.item_slot)";
}

inline std::optional<glm::mat4> retargetSlotBone(glm::mat4 const& child, glm::mat4 const* oldParent,
    glm::mat4 const& target, bool localIdentity, bool sameParent) {
    if (localIdentity) return target;
    if (sameParent) return {};
    if (!oldParent) return target * child;
    if (std::abs(glm::determinant(*oldParent)) < 1e-10f) return {};
    return target * glm::inverse(*oldParent) * child;
}
}
