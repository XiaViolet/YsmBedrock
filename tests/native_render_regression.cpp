#include "BoneVisual.h"
#include "NativeTextureResidency.h"
#include "NativePoseLayout.h"
#include "HandSlotBinding.h"
#include "ShieldBlockReaction.h"
#include "IndexedBodyPose.h"
#include "ClientGeometry.h"
#include "RenderSpace.h"
#include "LocatorRules.h"
#include "SkinPublication.h"
#include "TaczCompat.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <iostream>
#include <numeric>
#include <random>
#include <stdexcept>

using namespace ysm;

void require(bool passed, char const* label) {
    if (!passed) throw std::runtime_error(label);
}

void textureResidency() {
    struct Handle {
        IsMissingTexture mIsMissingTexture = IsMissingTexture::No;
        TextureLoadState mTextureLoadState = TextureLoadState::LoadedBit;
    } image, replacement;
    struct Group {
        Handle* bound;
        bool loaded = true;
        bool isLoaded(int slot, bool, cg::TextureSetLayerType layer) const {
            return loaded && slot == 3 && layer == cg::TextureSetLayerType::Color;
        }
        struct Binding { Handle* mClientTexture; };
        Binding getTexture(int, bool, std::nullopt_t, cg::TextureSetLayerType) const { return {bound}; }
    } group{&image};
    require(residentColorTexture(group, 3, &image), "uploaded icon");
    image.mIsMissingTexture = IsMissingTexture::Yes;
    require(!residentColorTexture(group, 3, &image), "missing tile is not a cache hit");
    image.mIsMissingTexture = IsMissingTexture::No;
    image.mTextureLoadState = TextureLoadState::PendingBit;
    require(!residentColorTexture(group, 3, &image), "pending upload is not drawable");
    image.mTextureLoadState = TextureLoadState::LoadedBit;
    group.loaded = false;
    require(!residentColorTexture(group, 3, &image), "unloaded group slot");
    group.loaded = true;
    group.bound = &replacement;
    require(!residentColorTexture(group, 3, &image) && residentColorTexture(group, 3, &replacement),
            "group rebind invalidates stale handle and accepts replacement");
}

void boneLayout() {
    {
        auto nameOf = [](std::string const& name) -> std::string const& { return name; };
        std::vector<std::string> actor{"root", "rightarm", "leftarm"};
        int slot = 1;
        require(namedPoseBone(actor, "rightarm", slot, nameOf) == &actor[1], "baked slot");
        std::swap(actor[1], actor[2]);
        require(namedPoseBone(actor, "rightarm", slot, nameOf) == &actor[2] && slot == 2, "reordered live pose");
        std::vector<std::string> other{"rightarm"};
        require(namedPoseBone(other, "rightarm", slot, nameOf) == &other[0] && slot == 0, "other actor layout");
        require(!namedPoseBone(other, "leftarm", slot, nameOf), "independent missing left arm");
        other.clear();
        require(!namedPoseBone(other, "rightarm", slot, nameOf), "empty hierarchy after reload");
    }
    std::vector<std::string> order{"Root", "Arm", "Grip"};
    int bindings[]{3, 7, 11};
    unsigned resolutions = 0;
    auto resolve = [&](std::string const& name) -> int const* {
        ++resolutions;
        if (name == "Root" || name == "ROOT") return &bindings[0];
        if (name == "Arm") return &bindings[1];
        if (name == "Grip") return &bindings[2];
        return nullptr;
    };
    NativePoseLayout<int> layout;
    auto bind = [&] {
        return layout.bind(order.size(), [&](std::size_t i) -> auto const& { return order[i]; }, resolve);
    };
    require(bind() && resolutions == 3, "cold bindings");
    std::vector<std::string>(order).swap(order);
    require(bind() && resolutions == 3, "rebuilt engine storage");
    std::swap(order[1], order[2]);
    require(bind() && resolutions == 5 && layout[1] == 11 && layout[2] == 7, "reordered bindings");
    order[0] = "ROOT";
    require(bind() && layout[0] == 3, "source name normalization");
    order[2] = "foreign";
    require(!bind(), "foreign layout of equal size");
    order[2] = "Arm";
    require(bind() && layout[2] == 7, "return to owner after failed bind");
    order.resize(1);
    require(bind() && layout[0] == 3, "shorter hierarchy");
    order = {"Grip", "Arm", "ROOT"};
    require(bind() && layout[0] == 11 && layout[2] == 3, "regrown hierarchy");
}

void compare(std::vector<BoneVisual> const& palette) {
    auto old = planBoneVisualPasses(palette);
    auto now = planBoneDraws(palette);
    require(now.passCount() == old.size(), "pass count");
    if (now.uniform) {
        require(now.groups.empty(), "uniform material allocated a bone list");
        require(std::all_of(palette.begin(), palette.end(), [&](auto const& v) {return v == *now.uniform;}), "merged different surfaces");
        if (old.empty()) return;
        require(old.size() == 1 && old[0].visual == *now.uniform && old[0].bones.size() == palette.size(), "uniform surface coverage");
        for (std::size_t i = 0; i < palette.size(); ++i) require(old[0].bones[i] == i, "uniform bone index");
    } else {
        for (std::size_t i = 0; i < old.size(); ++i) {
            require(now.groups[i].visual == old[i].visual, "material order or attributes");
            require(now.groups[i].bones == old[i].bones, "masked current/previous palette indices");
        }
    }
}

// Bit 0 is a collapsed current palette, bit 1 a collapsed previous palette.
void verifyCollapsedPlan(std::vector<BoneVisual> const& visuals, std::vector<unsigned> const& state) {
    auto reference = planBoneVisualPasses(visuals);
    auto plan = planBoneDraws(visuals);
    auto fullyCollapsed = [&](std::size_t bone) { return state[bone] == 3; };
    auto omitted = omitCollapsedMaterialPasses(plan, visuals, fullyCollapsed);
    if (!uniformBoneVisual(visuals)) {
        std::size_t fastOmitted = 0;
        auto fast = planMixedRigidDraws(visuals, fullyCollapsed, fastOmitted);
        require(fastOmitted == omitted && fast.uniform == plan.uniform &&
            fast.groups.size() == plan.groups.size(), "rigid palette coverage or omitted count");
        for (std::size_t i = 0; i < fast.groups.size(); ++i)
            require(fast.groups[i].visual == plan.groups[i].visual && fast.groups[i].bones == plan.groups[i].bones,
                "rigid palette material order or current/previous mask indices");
    }
    std::vector<BoneVisualPass> visible;
    for (auto pass : reference) {
        std::erase_if(pass.bones, fullyCollapsed);
        if (!pass.bones.empty()) visible.push_back(std::move(pass));
    }
    std::vector<BoneVisualPass> actual;
    if (plan.uniform && plan.passCount()) {
        actual.push_back({*plan.uniform, {}});
        for (std::size_t i = 0; i < visuals.size(); ++i)
            if (!fullyCollapsed(i)) actual.back().bones.push_back(i);
        if (actual.back().bones.empty()) actual.clear();
    } else for (auto pass : plan.groups) {
        std::erase_if(pass.bones, fullyCollapsed);
        if (!pass.bones.empty()) actual.push_back(std::move(pass));
    }
    require(actual.size() == visible.size(), "per-frame visible material count");
    for (std::size_t i = 0; i < actual.size(); ++i) {
        require(actual[i].visual == visible[i].visual, "tint, alpha, glow, cutout and order");
        require(actual[i].bones == visible[i].bones, "interpolated material-to-bone assignment");
    }
}

void collapsedMatrices() {
    // Include unaligned storage, both zeros, tiny values and invalid poses.
    alignas(16) std::array<float, 17> storage{};
    std::span<float, 16> matrix(storage.data()+1, 16);
    matrix[15] = 1;
    constexpr auto inf = std::numeric_limits<float>::infinity();
    constexpr auto tiny = std::numeric_limits<float>::denorm_min();
    std::array<float, 10> probes{0.f, -0.f, 1.f, -75.f, tiny, -tiny, inf, -inf,
        std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::max()};
    for (unsigned i=0; i<16; ++i) {
        for (float value : probes) {
            matrix[i] = value;
            bool expected = i < 12 ? (std::bit_cast<std::uint32_t>(value) << 1) == 0
                : i == 15 ? value == 1 : std::isfinite(value);
            require(collapsedSkinMatrix(matrix) == expected, "collapsed matrix component");
        }
        matrix[i] = i == 15 ? 1.f : -0.f;
    }
}

void renderResourceIdentities() {
    std::array<int, 2> parts{};
    std::shared_ptr<int> first(parts.data(), [](int*) {});
    RenderResourceIdentity saved(first);
    auto owners = first.use_count();
    require(saved.matches(first) && first.use_count() == owners, "cached render owner");
    std::shared_ptr<int> alias(first, &parts[1]);
    require(!saved.matches(alias), "different mesh in same owner");
    std::shared_ptr<int> rebuilt(parts.data(), [](int*) {});
    require(!saved.matches(rebuilt), "new render owner at same address");
    alias.reset();
    first.reset();
    require(saved.expired() && !saved.matches(rebuilt), "expired registration");
    require(RenderResourceIdentity<int>().matches({}), "empty mesh slot");
}

void addonReloadArmFaces() {
    int gun, leftArm, battery, rightArm;
    std::vector<int*> joints{&gun, &leftArm, &battery, &rightArm};
    std::vector<glm::mat4> current, previous;
    for (unsigned i = 0; i < joints.size(); ++i) {
        current.push_back(glm::translate(glm::mat4(1.f), {float(i), 2.f, 3.f}));
        previous.push_back(glm::translate(glm::mat4(1.f), {4.f, float(i), 6.f}));
    }
    previous.pop_back(); // The previous frame need not contain every new palette entry.
    auto original = current, originalPrevious = previous;
    {
        HiddenAddonArms mask(joints, current, previous, std::array<int const*, 2>{&rightArm, &leftArm});
        require(current[1][0] == glm::vec4(0) && current[3][1] == glm::vec4(0)
            && previous[1][2] == glm::vec4(0), "both frames must hide duplicate arm faces");
        require(current[0] == original[0] && current[2] == original[2] && previous[2] == originalPrevious[2],
            "gun and animated battery must keep their matrices");
        require(current[1][3] == original[1][3], "collapsed arm must retain its anchor");
        // The mixed-material renderer swaps storage before returning to the outer draw.
        auto next = current, nextPrevious = previous;
        current.swap(next);
        previous.swap(nextPrevious);
    }
    require(current == original && previous == originalPrevious, "a later draw must see both original palettes");
}

void skinPublication() {
    std::atomic_uint depth{0};
    {
        ScopedSkinPublish outer(depth);
        struct Rollback {};
        try {
            ScopedSkinPublish nested(depth);
            require(depth == 2, "nested skin publication");
            throw Rollback{};
        } catch (Rollback const&) {}
        require(depth == 1, "rollback preserves outer publisher");
    }
    require(depth == 0, "normal texture callbacks resume");

    SkinRefreshBudget local, peer;
    for (unsigned frame = 0; frame < SkinRefreshBudget::maxConsecutive; ++frame) {
        require(local.allow(frame, true), "first overwrite in frame");
        require(!local.allow(frame, false) && !local.allow(frame, true), "callback cannot rearm same frame");
    }
    require(!local.allow(100, true) && !local.allow(101, true), "persistent overwrites are bounded");
    require(peer.allow(101, true), "independent peer budget");
    require(!local.allow(102, false) && local.allow(103, true), "stable skin rearms budget");
    local.published();
    require(!local.allow(103, true) && local.allow(104, true), "republish respects the frame limit");
    for (unsigned n = 1; n < SkinRefreshBudget::maxConsecutive; ++n)
        require(local.allow(104 + n, true), "fresh skin has a full consecutive budget");
    require(!local.allow(200, true), "new skin is still bounded");
}

int main() {
    using ysm::tacz::GunIndexAbi;
    using ysm::tacz::gunIndexAbi;
    require(gunIndexAbi("1.2.0-beta.2") == GunIndexAbi::Beta2
        && gunIndexAbi("1.2.0-beta.3") == GunIndexAbi::Beta3,
        "TaCZ beta.2 and beta.3 must select different gun index layouts");
    for (auto version : {"", "1.2.0-beta.1", "1.2.0-beta.4", "1.2.0", "1.2.0-beta.3-custom"})
        require(gunIndexAbi(version) == GunIndexAbi::Unsupported, "Unverified TaCZ builds must use native rendering");
    require(boatHeading(0, 0, 1) == -90.f && boatHeading(90, 90, 1) == 0.f, "east and south motor tests on 1.26.60.05");
    require(boatHeading(179, -179, .5f) == 90.f && boatCarrierYaw(90, -90) == 180.f,
        "interpolate across the wrap and remove the renderer body yaw");
    require(vehicleHeading(37, false) == 37, "other vehicle headings are unchanged");
    for (double invalid : {0., std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()})
        for (unsigned axis = 0; axis < 3; ++axis) {
            Triple scale{1, -1, .7};
            scale[axis] = invalid;
            require(!drawableLocatorScale(scale), "zero or nonfinite locator axis hides its descendants");
        }
    require(drawableLocatorScale({-1, .7, 1}), "mirrored hand stays visible");
    std::vector<std::string> suffixOnly{"RightHandLocator2", "RightHandLocator1"};
    auto numbered = locatorRules::handGripGroup("RightHandLocator", suffixOnly);
    require(numbered.copies.size() == 2 && numbered.copies[0].bone == "RightHandLocator1"
        && numbered.copies[1].maskBit() == 1, "numbered hands work without a bare locator");
    std::vector<std::string> canonical{"RightHandLocator", "RightHandLocator1"};
    for (unsigned i = 2; i <= 8; ++i) canonical.push_back("RightHandLocator" + std::to_string(i));
    auto full = locatorRules::handGripGroup("RightHandLocator", canonical);
    require(full.copies.size() == 8 && full.unmapped.size() == 1 && full.unmapped[0] == "RightHandLocator1",
        "unassigned numeric aliases never displace the eight canonical hand slots");
    for (unsigned bit = 0; bit < full.copies.size(); ++bit)
        require(full.copies[bit].maskBit() == bit && full.copies[bit].bone == canonical[bit ? bit + 1 : 0],
            "published hand-mask assignments are stable");
    HandVisibilityByPass visibility({3, 1});
    visibility.update(false, {2, 0});
    for (bool remote : {true, false}) for (bool nativeUI : {true, false})
        require(visibility.get(HandVisibilityByPass::inventoryPass(nativeUI, true, true, remote), false) == 2,
                "in-level native paper doll sees the refreshed world mask");
    require(usesSpyglassSlotBone(" Query.Item_Slot_To_Bone_Name( q.OFF_HAND_ITEM_USE_DURATION > 0 ? 'head' : 'off_hand' );")
        && usesSpyglassSlotBone("q.item_slot_to_bone_name(query.main_hand_item_use_duration>0.0f?'head':'main_hand')")
        && !usesSpyglassSlotBone("q.item_slot_to_bone_name('head')"), "scope bindings match both authored hand slots");
    auto rightScope = spyglassAtGrip(glm::mat4(1), false);
    auto leftScope = spyglassAtGrip(glm::mat4(1), true);
    require(rightScope[3].x == -leftScope[3].x && rightScope[3].z == leftScope[3].z
        && std::abs(rightScope[0].z + leftScope[0].z) < 1e-6f, "offhand spyglass mirrors position and rotation");
    textureResidency();
    skinPublication();
    ShieldBlockReaction reaction;
    require(!reaction.sample(100, false, 75, 0), "old shield hit is not replayed");
    require(reaction.sample(101, true, 112, 0), "blocked hit");
    require(reaction.sample(106, false, 112, 0) && !reaction.sample(107, false, 112, 0), "five-tick shield reaction");
    require(reaction.sample(110, true, 112, 121) && reaction.sample(112, true, 112, 123)
        && reaction.sample(117, false, 112, 123), "repeated hit while blocking");
    require(!reaction.sample(1, false, 0, 0), "new world resets shield reaction");
    addonReloadArmFaces();
    auto shoulder = glm::rotate(glm::translate(glm::mat4(1), {-5.f, 2.f, 0.f}),
        glm::radians(-90.f), {1.f, 0.f, 0.f});
    auto palm = ysm::addonGripPosition(shoulder, true);
    require(palm && glm::length(*palm - glm::vec3(-6.f, 0.f, -9.f)) < 1.e-4f,
        "raised right arm must attach the weapon to the palm face");
    glm::mat4 ysmGrip(1.f);
    ysmGrip[3] = glm::vec4(*palm, 1.f);
    require(ysm::addonGripPosition(ysmGrip, false) == palm, "authored grip already carries its pivot");
    auto smallGrip = glm::scale(ysmGrip, {0.7f, 0.8f, 0.9f});
    auto wrist = glm::scale(actorPixelSpace(glm::mat4(1)) * smallGrip, glm::vec3(16.f));
    auto movedWrist = glm::translate(glm::mat4(1), {3,4,-7}) * wrist;
    auto turnedWrist = glm::rotate(glm::mat4(1), glm::radians(90.f), {0,1,0}) * wrist;
    auto gun = taczStackAtGrip(wrist);
    auto moved = taczStackAtGrip(movedWrist);
    auto turned = taczStackAtGrip(turnedWrist);
    require(glm::length(glm::vec3(moved[3] - gun[3]) - glm::vec3(3,4,-7)) < 1.e-5f,
        "gun follows its actor exactly once in camera-relative space");
    auto yaw = glm::rotate(glm::mat4(1.f), glm::radians(90.f), {0,1,0});
    for (unsigned axis = 0; axis < 4; ++axis)
        require(glm::length(turned[axis] - yaw * gun[axis]) < 1.e-5f, "gun and animated palm turn together");
    for (bool left : {false, true}) {
        for (auto kind : {OrdinaryHandModel::Tool, OrdinaryHandModel::Mace, OrdinaryHandModel::Generated, OrdinaryHandModel::Block}) {
            auto held = ordinaryItemAtGrip(wrist, kind, left);
            auto heldTurned = ordinaryItemAtGrip(turnedWrist, kind, left);
            for (int axis = 0; axis < 4; ++axis)
                require(glm::length(heldTurned[axis] - yaw * held[axis]) < 1.e-5f,
                    "each stock item must rotate about the same animated hand");
        }
    }
    auto root = glm::rotate(glm::translate(glm::mat4(1), {3,4,5}), .72f, glm::normalize(glm::vec3(1,2,3)));
    auto torch = glm::scale(glm::translate(glm::mat4(1), {1,2,-3}), glm::vec3(.375f));
    auto original = root * shoulder;
    auto desired = root * smallGrip;
    auto attached = remountItem(desired, original, original * torch);
    for (int i = 0; i < 4; ++i)
        require(glm::length(attached[i] - (desired * torch)[i]) < 1e-5f, "noncube display inherits tilted actor and animated grip exactly once");
    for (bool charge : {false, true}) {
        auto channels = glm::vec3(0, 0, charge ? 45 : 0);
        if (usesAnimatedLanceRoll(charge, channels)) channels.z = 0;
        auto lance = slotRootAtGrip(desired, {}, channels, {1,1,1});
        require(lance == desired, "authored spear charge and rest preserve scaled wine fox grip");
    }
    auto aimed = ysm::nativeEquipmentAtGrip(shoulder, smallGrip);
    require(aimed && (*aimed)[3] == smallGrip[3] && glm::length((*aimed)[1] - shoulder[1] * 0.8f) < 1.e-5f,
        "a smaller model keeps its grip and proportions while taking the native aiming axis");
    require(!ysm::nativeEquipmentAtGrip(glm::mat4(0), smallGrip) && !ysm::nativeEquipmentAtGrip(shoulder, glm::mat4(0)),
        "a hidden or unprepared hand must not provide equipment axes");
    auto locator = ysm::equipmentLocatorOffset(shoulder, glm::mat4(1), smallGrip);
    require(locator && glm::length(locator->scale - glm::vec3(0.7f, 0.8f, 0.9f)) < 1.e-5f,
        "the effects rig must use the same scale as the drawn weapon");
    auto offset = locator->position * glm::vec3(1, -1, 1);
    require(glm::length(glm::mat3(shoulder) * offset - glm::vec3(smallGrip[3])) < 1.e-4f,
        "native locator translation must reach the model hand through a rotated parent");
    require(!ysm::addonGripPosition(glm::mat4(0), true), "hidden native palm has no grip");
    ysmGrip[3].x = std::numeric_limits<float>::quiet_NaN();
    require(!ysm::addonGripPosition(ysmGrip, false), "invalid animated grip must preserve native drawing");
    collapsedMatrices();
    renderResourceIdentities();
    boneLayout();
    BodyPoseLayout body({{"native_eye", "Eye"}, {"native_hair", "Hair"}, {"native_hair_fx", "Hair"}});
    IndexedBodyPose first, second;
    Pose sample;
    sample["Eye"].rotation[0] = 15;
    sample["OnlyInClip"].scale[1] = 2;
    first.replace(std::move(sample), body);
    require(first.at(body.slot("Eye"))->rotation[0] == 15 && !first.at(body.slot("Hair")), "sparse body sample");
    require(!first.at(body.slot("OnlyInClip")) && first.values().contains("OnlyInClip"), "preserve unmapped pose");
    Pose next;
    next["Hair"].position[2] = 3;
    second.replace(Pose(next), body);
    first.replace(std::move(next), body);
    require(!first.at(body.slot("Eye")) && first.at(body.slot("Hair"))->position[2] == 3, "replaced pose slots");
    Pose arms, inventory;
    arms["Hair"].position[2] = -12;
    inventory["Hair"].position[2] = 7;
    require(first.forBinding("Hair", body.slot("Hair"), &arms)->position[2] == -12
        && first.forBinding("Hair", body.slot("Hair"), nullptr)->position[2] == 3
        && first.forBinding("Hair", body.slot("Hair"), &inventory)->position[2] == 7,
        "authored arm, live body and independent inventory read their own cached poses");
    first.clear();
    require(!first.at(body.slot("Hair")) && second.at(body.slot("Hair"))->position[2] == 3, "independent player poses");
    std::array<BoneVisual, 6> materials{};
    materials[1].color = {99, 107, 215};
    materials[2].alpha = 128;
    materials[3].glow = 9;
    materials[4].oneSided = true;
    materials[5].alpha = 0;
    compare({});
    // Exercise both the allocation-free native draw and mixed material submission.
    for (auto const& v : materials) {
        compare({v});
        compare(std::vector<BoneVisual>(1034, v));
        compare(std::vector<BoneVisual>(6896, v));
    }
    for (auto const& a : materials) for (auto const& b : materials) compare({a,b,a,b});
    // All 4 possible current/previous combinations for three mixed bones.
    // Includes nonzero-alpha materials, hidden opaque and visible zero-alpha bones.
    for (auto const& a : materials) for (auto const& b : materials)
        for (unsigned mask = 0; mask < 64; ++mask)
            verifyCollapsedPlan({a, b, BoneVisual{}}, {mask & 3u, (mask >> 2) & 3u, (mask >> 4) & 3u});
    auto withHiddenGlow = planBoneDraws(std::array{materials[0], materials[3]});
    require(omitCollapsedMaterialPasses(withHiddenGlow, std::array{materials[0], materials[3]},
        [](std::size_t i) { return i == 1; }) == 1 && withHiddenGlow.uniform == materials[0],
        "invisible glow pass removed and only visible palette submitted in full");
    auto withTransparent = planBoneDraws(std::array{materials[0], materials[3], materials[5]});
    require(omitCollapsedMaterialPasses(withTransparent, std::array{materials[0], materials[3], materials[5]},
        [](std::size_t i) { return i == 1; }) == 1 && !withTransparent.uniform,
        "transparent non-collapsed geometry stays masked");
    std::mt19937 rng(42);
    for (unsigned n : {1u, 2u, 8u, 48u, 63u, 64u, 65u, 128u}) {
        for (unsigned distinct : {2u, 8u, 9u, 16u}) {
            std::vector<BoneVisual> palette(n);
            std::vector<unsigned> state(n);
            for (unsigned i = 0; i < n; ++i) {
                palette[i].glow = i % distinct;
                state[i] = rng() % 4;
            }
            verifyCollapsedPlan(palette, state);
        }
    }
    for(int i=0;i<500;++i) {
        std::vector<BoneVisual> palette(rng() % 97);
        for (auto& v : palette) v = materials[rng() % materials.size()];
        compare(palette);
    }
    std::cout << "160 matrix component cases, 2304 interpolated culling cases, 32 palette bound cases and 2 optimization checks passed; native pose layout 8 cases and 5 validated bone-slot cases passed; 555 native material plans match reference (including 500 random palettes).\n";
}
