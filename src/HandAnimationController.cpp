#include "HandAnimationController.h"
#include "JavaVanillaInputs.h"
#include "TaczCompat.h"
#include "anim/StageNames.h"
#include <algorithm>
#include <cmath>
#include <charconv>
#include <limits>

namespace ysm {
EquipmentArmSource HandAnimationController::equipmentArmSource(HandInput const& input, bool nativeTaczArms) const {

    if (input.items[0].taczGun)
        return !authoredGunPose && nativeTaczArms ? EquipmentArmSource::NativeTacz : EquipmentArmSource::Model;
    return input.items[0].isAddon() || input.items[1].isAddon() ? EquipmentArmSource::Addon : EquipmentArmSource::Model;
}
namespace {
bool usesFileHandLoop(std::string version) {

    auto first = version.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return true;
    version = AnimationSampler::normalized(version.substr(first, version.find_last_not_of(" \t\r\n") - first + 1));
    if (auto metadata = version.find('+'); metadata != std::string::npos) version.resize(metadata);
    std::array<int, 3> numbers{};
    char const* cursor = version.data();
    char const* end = cursor + version.size();
    for (int part = 0; part < 3; ++part) {
        auto [next, error] = std::from_chars(cursor, end, numbers[part]);
        if (error == std::errc::result_out_of_range) numbers[part] = std::numeric_limits<int>::max();
        if (next == cursor) break;
        cursor = next;
        if (part == 2 || cursor == end || *cursor != '.') break;
        ++cursor;
    }
    constexpr std::array<int, 3> boundary{2, 4, 2};
    if (numbers != boundary) return numbers > boundary;
    while (cursor != end && (*cursor == '-' || *cursor == '.')) ++cursor;
    if (cursor == end) return true;
    std::string qualifier(cursor, end);
    if (qualifier.starts_with("snapshot")) {
        cursor += 8;
        while (cursor != end && (*cursor == '-' || *cursor == '.')) ++cursor;
        int snapshot = 0;
        auto parsed = std::from_chars(cursor, end, snapshot);
        return parsed.ec == std::errc::result_out_of_range || snapshot >= 32;
    }

    for (auto const* prefix : {"alpha", "beta", "milestone", "rc", "cr"})
        if (qualifier.starts_with(prefix)) return false;
    if (qualifier.size() > 1 && (qualifier[0] == 'a' || qualifier[0] == 'b' || qualifier[0] == 'm')
        && qualifier[1] >= '0' && qualifier[1] <= '9') return false;
    return true;
}
}
void adaptBedrockHandItem(HandItem& item) {
    appendJavaItemTags(item.id, item.tags);

    item.category = innerClassify::getClassify(item.category, item.tags);

    static constexpr std::array<std::string_view, 2> spearTags{"minecraft:is_spear", "minecraft:spears"};
    static constexpr std::string_view vanillaSpears[]{
        "minecraft:wooden_spear", "minecraft:stone_spear", "minecraft:copper_spear", "minecraft:iron_spear",
        "minecraft:golden_spear", "minecraft:diamond_spear", "minecraft:netherite_spear"};
    auto hasTag = [&](std::string_view tag) { return std::ranges::find(item.tags, tag) != item.tags.end(); };
    if (std::ranges::find(vanillaSpears, item.id) == std::end(vanillaSpears)
        && std::ranges::none_of(spearTags, hasTag)) return;
    for (auto tag : spearTags) if (!hasTag(tag)) item.tags.emplace_back(tag);
    item.category = "lance";
    item.useAction = "lance";
}
HandAnimationController::HandAnimationController(Json const& animations) {
    auto version = animations.value("ysm_origin_version", Json(""));
    if (version.is_number_unsigned()) {

        auto origin = version.get<std::uint32_t>();
        // Some modern exporters leave historical provenance unset. The wire identity still uses the raw zero.
        authoredHandLoop = origin >= 19 || (origin == 0 && animations.value("ysm_binary_container_version", 0u) >= 19);
    } else authoredHandLoop = usesFileHandLoop(version.get<std::string>());
    for (auto const& name : animations.value("ysm_fallback_animations", Json::array()))
        fallbackClips.insert(name.get<std::string>());
    for (auto const& [name, clip] : animations.at("animations").items()) {
        clips.insert(name);
        conditions.add(name);
        if (name.starts_with("tac:")) hasGunClips = true;
    }
}
std::string HandAnimationController::firstGunClip(std::vector<std::string> const& candidates) const {

    std::string const* firstDefault = nullptr;
    for (auto const& name : candidates) {
        if (!clips.contains(name)) continue;
        if (!fallbackClips.contains(name)) return name;
        if (!firstDefault) firstDefault = &name;
    }
    return firstDefault ? *firstDefault : std::string{};
}
std::string HandAnimationController::select(std::string const& prefix, HandItem const& item, bool holding) const {
    auto present = [&](std::string const& name) { return clips.contains(name) ? name : std::string(); };
    if (item.id.empty()) return holding ? present(prefix + ":empty") : "";
    if (holding && item.charged) if (auto name = present(prefix + ":charged_crossbow"); !name.empty()) return name;
    if (holding && item.fishing) if (auto name = present(prefix + ":fishing"); !name.empty()) return name;
    if (auto name = present(prefix + "$" + item.id); !name.empty()) return name;
    if (auto clip = conditions.matchingTag(prefix, item.tags); !clip.empty()) return clip;
    if (item.isLance()) {
        auto lance = present(prefix + ":lance");
        if (!lance.empty() && !fallbackClips.contains(lance)) return lance;

        if (auto legacy = present(prefix + ":melee_spear"); !legacy.empty()) return legacy;
        return lance;
    }
    if (!item.category.empty()) if (auto name = present(prefix + ":" + item.category); !name.empty()) return name;

    if (auto use = innerClassify::useAnimationSelection(item.useAction); !use.empty())
        return present(prefix + ":" + std::string(use));
    return "";
}
void HandAnimationController::choose(Playback& playback, std::string name, std::string identity, bool reload) {
    if (name == playback.name && identity == playback.identity && !reload) return;
    playback = {std::move(name), std::move(identity), 0, true};
}
std::vector<AnimationLayer> HandAnimationController::update(double time, HandInput const& input, AnimationSampler const& sampler) {
    if (!std::isfinite(time) || time < 0 || !std::isfinite(input.swingProgress)
        || input.usingHand < -1 || input.usingHand > 1 || input.swingingHand < -1 || input.swingingHand > 1)
        throw std::runtime_error("Invalid hand animation input");

    if (lastTime >= 0 && time < lastTime) {
        holds = {}; use = {}; swing = {}; fire = {}; previousSwingHand = -1; swingOwner = -1;
        taczWasReloading = false;
        previousGunCooldown = previousGunMeleeCooldown = 0;
    }
    double delta = lastTime < 0 || time < lastTime ? 0 : time - lastTime;
    lastTime = time;
    nativeSpearPose = false;
    authoredGunPose = false;
    if (!input.enabled) {
        holds = {}; use = {}; swing = {}; fire = {}; previousSwingHand = -1; swingOwner = -1;
        taczWasReloading = false;
        previousGunCooldown = previousGunMeleeCooldown = 0;
        return {};
    }
    auto identity = [](HandItem const& item) { return item.identity.empty() ? item.id : item.identity; };
    bool gunActive = hasGunClips && !input.sleeping && input.items[0].taczGun && input.gun && tacz::clipsEnabled();
    auto gunHold = gunActive ? firstGunClip(tacz::holdClips(*input.gun, input.sprinting, input.crawl)) : std::string{};
    bool hasGunHold = !gunHold.empty();
    for (int hand = 0; hand < 2; ++hand) {
        auto& playback = holds[hand];

        playback.time += delta;
        if (hand == 0 && hasGunHold) {
            choose(playback, std::move(gunHold), identity(input.items[hand]));
        } else if (input.usingHand != hand && input.swingingHand != hand) {
            choose(playback, select(hand == 0 ? "hold_mainhand" : "hold_offhand", input.items[hand], true), identity(input.items[hand]));
        }
    }
    double previousFireTime = fire.time;
    fire.time += delta;
    auto reaction = gunActive && input.usingHand != 1 ? firstGunClip(tacz::useClips(*input.gun, input.crawl)) : std::string{};
    bool reloading = gunActive && input.gun->reloading;
    int cooldown = gunActive ? input.gun->fireCooldownMs : 0;
    int meleeCooldown = gunActive ? input.gun->meleeCooldownMs : 0;
    if (!reaction.empty()) {
        bool restart = reloading ? (!taczWasReloading || input.gun->reloadPulse)
            : meleeCooldown > 0 ? meleeCooldown > previousGunMeleeCooldown
            : input.gun->shotPulse || cooldown > previousGunCooldown;
        choose(fire, std::move(reaction), identity(input.items[0]), restart);
    } else if (!fire.name.empty()) {

        auto clip = sampler.clipInfo(fire.name, AnimationLoop::Once);

        if (!gunActive || input.usingHand == 1 || fire.identity != identity(input.items[0]) || !clip || previousFireTime >= clip->length
            || (taczWasReloading && input.gun->fromRoom))
            fire = {};
    }
    authoredGunPose = (hasGunHold && !fallbackClips.contains(holds[0].name))
        || (!fire.name.empty() && !fallbackClips.contains(fire.name));
    use.time += delta;
    if (input.usingHand >= 0 && !input.sleeping && !(input.usingHand == 0 && (hasGunHold || !fire.name.empty()))) {
        auto const& item = input.items[input.usingHand];
        std::string prefix = input.usingHand == 0 ? "use_mainhand" : "use_offhand";
        auto selected = select(prefix, item, false);
        if (selected.empty() && !(input.usingHand == 0 && item.isLance()) && clips.contains(prefix)) selected = prefix;
        choose(use, selected, std::to_string(input.usingHand) + ":" + identity(item));
    } else choose(use, "", "");
    taczWasReloading = reloading;
    previousGunCooldown = cooldown;
    previousGunMeleeCooldown = meleeCooldown;

    if (swingOwner >= 0 && swing.identity != std::to_string(swingOwner) + ":" + identity(input.items[swingOwner])) {
        choose(swing, "", "");
        swingOwner = -1;
    }
    swing.time += delta;
    bool chargingSpear = input.usingHand == 0 && input.items[0].isLance();
    if (chargingSpear && (input.swingingHand == 0 || (input.swingingHand < 0 && swingOwner == 0))) {
        choose(swing, "", "");
        swingOwner = -1;
    } else if (input.swingingHand >= 0 && !input.sleeping) {
        auto const& item = input.items[input.swingingHand];
        std::string prefix = input.swingingHand == 0 ? "swing" : "swing_offhand";
        auto selected = select(prefix, item, false);
        auto fallback = input.swingingHand == 0 ? "swing_hand" : "swing_offhand";
        if (selected.empty() && !(input.swingingHand == 0 && item.isLance()) && clips.contains(fallback)) selected = fallback;
        bool started = previousSwingHand != input.swingingHand || input.swingProgress + 1e-6 < previousSwingProgress;
        choose(swing, selected, std::to_string(input.swingingHand) + ":" + identity(item), started);
        swingOwner = input.swingingHand;
    }
    previousSwingHand = input.swingingHand;
    previousSwingProgress = input.swingProgress;
    if (!input.sleeping && input.items[0].isLance()) {

        auto const& active = input.usingHand == 0 ? use : input.swingingHand == 0 ? swing : holds[0];
        nativeSpearPose = active.name.empty();
    }
    std::vector<AnimationLayer> result;
    auto append = [&](Playback& playback, std::string_view owner) {
        if (!playback.name.empty()) {
            AnimationLayer layer{playback.name, playback.time, false, std::string(owner), playback.restart};
            if (!authoredHandLoop && !fallbackClips.contains(playback.name))
                layer.loop = owner == stages::handSwing ? AnimationLoop::Once : AnimationLoop::Loop;
            result.push_back(std::move(layer));
        }
        playback.restart = false;
    };

    if (input.usingHand != 1 && input.swingingHand != 1) append(holds[1], stages::handHoldOffhand);
    if (hasGunHold || (input.usingHand != 0 && input.swingingHand != 0)) append(holds[0], stages::handHoldMainhand);
    if (!fire.name.empty()) {
        AnimationLayer layer{fire.name, fire.time, false, std::string(stages::handFire), fire.restart};
        layer.loop = AnimationLoop::Once;
        result.push_back(std::move(layer));
        fire.restart = false;
    }
    append(swing, stages::handSwing);
    append(use, stages::handUse);
    return result;
}
}
