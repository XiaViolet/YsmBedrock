#include "molang/MolangInternal.h"
#include "MolangPhysics.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <numbers>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace ysm {
std::string MolangContext::canonical(std::string name) {
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (name.starts_with("v.")) name.replace(0, 2, "variable.");
    else if (name.starts_with("t.")) name.replace(0, 2, "temp.");
    else if (name.starts_with("q.")) name.replace(0, 2, "query.");
    else if (name.starts_with("c.")) name.replace(0, 2, "context.");
    else if (name.starts_with("r.")) name.replace(0, 2, roamingPrefix);
    else if (name.starts_with("roaming.")) name.replace(0, 8, roamingPrefix);
    return name;
}
static bool localVariable(std::string const& name) {
    return name.starts_with("temp.") || name == "args";
}
void MolangContext::beginFrame(double delta, std::optional<double> time) {
    if (programDepth || commitDepth) throw std::runtime_error("Molang round cannot reenter an active evaluation");
    if (!std::isfinite(delta)) throw std::runtime_error("Invalid Molang frame delta");
    deltaTime = std::max(0.0, delta);
    physicsTime = time.value_or(physicsTime + deltaTime);
    if (!physics) physics = std::make_shared<MolangPhysics>();
    physics->advance(physicsTime, legacyMolang);
    ++frame;
    remainingSteps = DefaultExecutionSteps;
    frameFailures = failures;
    effects.clear();
    deferred.clear();
    deferredCaptures = 0;
    deferredOwner = nullptr;
    roundOpen = true;
    syncRounds = 0;
    syncLimitReported = false;
    allowActions = false;
    std::erase_if(localVariables, [](auto const& item) { return item.first != "args"; });
}
bool MolangContext::isAction(std::string const& name) {
    return name == "ctrl.set_animation" || name == "ctrl.set_beginning_transition_length"
        || name == "ctrl.indicate_reload" || name == "ctrl.reset" || name == "ysm.defer" || name == "ysm.sync"
        || name == "ysm.bone_color" || name == "ysm.bone_transparency" || name == "ysm.bone_glow"
        || name == "ysm.play_sound" || name == "ysm.stop_sound" || name == "ysm.stop_all_sounds"
        || name == "ysm.particle" || name == "ysm.abs_particle";
}
void MolangContext::emitParticle(ParticleCue cue) {
    if (observation || cue.name.empty()) return;
    auto emit = [this, cue = std::move(cue)]() mutable {
        if (particleCues.size() >= 4096) { diagnose("Particle command budget exceeded"); return; }
        try {

            cue.spawns = expandParticle(cue, random, 4096 - particleSpawnCount);
            particleSpawnCount += cue.spawns.size();
        } catch (std::exception const& failure) {
            diagnose(std::string("Particle dispatch: ") + failure.what());
        }
        particleCues.push_back(std::move(cue));
    };
    if (roundOpen) {
        if (effects.size() >= 4096) throw std::runtime_error("Molang effect budget exceeded");
        effects.push_back(std::move(emit));
    } else emit();
}
std::vector<ParticleCue> MolangContext::takeParticleCues() {
    std::vector<ParticleCue> result;
    result.swap(particleCues);
    particleSpawnCount = 0;
    return result;
}
void MolangContext::emitSound(SoundCue cue) {
    if (observation) return;
    auto emit = [this, cue = std::move(cue)] {
        if (soundCues.size() < 4096) soundCues.push_back(cue);
        else diagnose("Sound command budget exceeded");
    };
    if (roundOpen) {
        if (effects.size() >= 4096) throw std::runtime_error("Molang effect budget exceeded");
        effects.push_back(std::move(emit));
    } else emit();
}
void MolangContext::submit(std::function<void()> effect) {
    if (!allowActions) return;
    if (!roundOpen) throw std::runtime_error("Molang effect requires an open round");
    if (effects.size() >= 4096) throw std::runtime_error("Molang effect budget exceeded");
    effects.push_back(std::move(effect));
}
void MolangContext::finishFrame() {
    if (!roundOpen) return;
    if (programDepth) throw std::runtime_error("Molang round cannot close inside a program");
    drainDeferred();
    auto pending = std::move(effects);
    effects.clear();
    roundOpen = false;
    if (failures != frameFailures) return;
    struct Commit {
        std::size_t& depth;
        explicit Commit(std::size_t& value) : depth(value) { ++depth; }
        ~Commit() { --depth; }
    } commit(commitDepth);
    for (auto& effect : pending) effect();
}

MolangValue eventArguments(std::string const& name, std::span<MolangValue const> args) {
    auto signature = builtinSignature(name);
    if (!signature) throw std::runtime_error("Missing Molang event signature: " + name);
    if (args.size() < signature->minimum || args.size() > signature->maximum)
        throw std::runtime_error(std::string("Invalid ") + name + " argument count (" + std::to_string(signature->minimum)
            + ".." + std::to_string(signature->maximum) + ")");
    std::vector<MolangValue> values;
    values.reserve(args.size());
    for (auto const& value : args) {
        auto number = static_cast<float>(value.number());
        if (!std::isfinite(number))
            throw std::runtime_error(name + " arguments must be finite floats");
        values.emplace_back(static_cast<double>(number));
    }
    return MolangValue(std::move(values));
}

struct MolangSyncClocks {
    MolangContext& context;
    std::array<std::pair<std::string, std::optional<MolangValue>>, 4> entries;
    explicit MolangSyncClocks(MolangContext& value) : context(value) {
        std::array<char const*, 4> names{"query.anim_time", "query.state_time", "query.any_animation_finished",
            "query.all_animations_finished"};
        for (std::size_t i = 0; i < names.size(); ++i) {
            auto found = context.queries.find(names[i]);
            entries[i] = {names[i], found == context.queries.end() ? std::optional<MolangValue>{} : found->second};
            context.queries[names[i]] = 0.0;
        }
    }
    ~MolangSyncClocks() {
        for (auto const& [name, value] : entries) {
            if (value) context.queries[name] = *value;
            else context.queries.erase(name);
        }
    }
};

void MolangContext::dispatchSync(std::span<MolangValue const> args) {
    if (roundOpen || programDepth) throw std::runtime_error("Molang sync ingress cannot reenter an active round");
    if (!library) throw std::runtime_error("Molang sync ingress has no current function library");
    auto packed = eventArguments("ysm.sync", args);
    if (!commitDepth && !syncDepth) { syncRounds = 0; syncLimitReported = false; }
    if (syncDepth >= 64 || syncRounds >= 256) {
        if (!syncLimitReported) {
            ++failures;
            diagnose(syncDepth >= 64 ? "Molang sync nesting budget exceeded (64)" : "Molang sync delivery budget exceeded (256)");
            syncLimitReported = true;
        }
        return;
    }
    ++syncDepth;
    ++syncRounds;
    struct Round {
        MolangContext& context;
        std::size_t failures, steps, captures;
        void const* owner;
        bool permission;
        explicit Round(MolangContext& value)
            : context(value), failures(value.frameFailures), steps(value.remainingSteps), captures(value.deferredCaptures),
              owner(value.deferredOwner), permission(value.allowActions) {
            context.frameFailures = context.failures;
            context.remainingSteps = DefaultExecutionSteps;
            context.deferredCaptures = 0;
            context.deferredOwner = nullptr;
            context.allowActions = false;
            context.roundOpen = true;
        }
        ~Round() {
            context.effects.clear();
            context.deferred.clear();
            context.roundOpen = false;
            context.frameFailures = failures;
            context.remainingSteps = steps;
            context.deferredCaptures = captures;
            context.deferredOwner = owner;
            context.allowActions = permission;
            --context.syncDepth;
        }
    } round(*this);
    MolangSyncClocks clocks(*this);
    MolangSoundScope soundScope(*this, "global");
    ++syncDispatches;
    for (auto const& handler : library->events("sync")) {
        remainingSteps = DefaultExecutionSteps;
        MolangActionScope permission(*this, true);
        handler.evaluate(*this, packed);
    }
    finishFrame();
}

void MolangContext::drainDeferred() noexcept {
    auto previousPermission = allowActions;
    auto previousBudget = remainingSteps;
    try {
        while (!deferred.empty() && failures == frameFailures) {
            auto capture = std::move(deferred.back());
            deferred.pop_back();
            if (!library || capture.library != library) continue;
            MolangSoundScope soundScope(*this, capture.soundOwner);
            for (auto const& handler : capture.library->events("defer")) {

                remainingSteps = DefaultExecutionSteps;
                allowActions = true;
                handler.evaluate(*this, capture.arguments);
            }
        }
    } catch (std::exception const& error) {
        recordFailure(error);
    }
    if (failures != frameFailures) deferred.clear();
    remainingSteps = previousBudget;
    allowActions = previousPermission;
}
MolangDeferredScope::MolangDeferredScope(MolangContext& value, void const* owner)
    : context(value), previous(value.deferredOwner), changed(previous != owner), exceptions(std::uncaught_exceptions()) {
    if (changed) {
        context.drainDeferred();
        context.deferredOwner = owner;
    }
}
MolangDeferredScope::~MolangDeferredScope() {
    if (!changed) return;
    if (std::uncaught_exceptions() > exceptions) context.deferred.clear();
    else context.drainDeferred();
    context.deferredOwner = previous;
}
void MolangContext::recordFailure(std::exception const& error) {
    ++failures;

    if (dynamic_cast<ParticleSelectorError const*>(&error)) ++frameFailures;
    diagnose(error.what());
}
void MolangContext::diagnose(std::string message) {
    if (diagnostics.size() < 64) diagnostics.insert(std::move(message));
}

namespace {

constexpr std::string_view MissingJavaQueries[] = {
    "query.actor_count",
    "query.cape_flap_amount",
    "query.debug_output",
    "query.has_cape",
    "query.modified_distance_moved",
    "query.walk_distance",
    "ysm.attack_damage",
    "ysm.attack_knockback",
    "ysm.attack_speed",
    "ysm.biome_category",
    "ysm.block_reach",
    "ysm.dump_biome",
    "ysm.dump_effects",
    "ysm.dump_equipped_item",
    "ysm.dump_mods",
    "ysm.dump_relative_block",
    "ysm.effect_level",
    "ysm.elytra_rot_x",
    "ysm.elytra_rot_y",
    "ysm.entity_gravity",
    "ysm.entity_reach",
    "ysm.first_person_mod_hide",
    "ysm.frozen_ticks",
    "ysm.has_left_shoulder_parrot",
    "ysm.has_right_shoulder_parrot",
    "ysm.knockback_resistance",
    "ysm.ladder_facing",
    "ysm.left_shoulder_parrot_variant",
    "ysm.luck",
    "ysm.mouse",
    "ysm.movement_speed",
    "ysm.nametag_distance",
    "ysm.perlin_noise",
    "ysm.rendering_in_paperdoll",
    "ysm.right_shoulder_parrot_variant",
    "ysm.step_height_addition",
    "ysm.stinger_count",
    "ysm.swim_speed",
};
}
void MolangContext::diagnoseIfUnbound(std::string const& name) const {
    if (!reportUnboundQueries || diagnostics.size() >= 64) return;
    if (std::find(std::begin(MissingJavaQueries), std::end(MissingJavaQueries), name) == std::end(MissingJavaQueries))
        return;
    diagnostics.insert("Unbound Java query: " + name);
}

void MolangContext::copyHostInputsFrom(MolangContext const& owner) {
    queries = owner.queries;
    entityPosition = owner.entityPosition;
    positionDelta = owner.positionDelta;
    cameraRotation = owner.cameraRotation;
    biomeId = owner.biomeId;
    particleOrigin = owner.particleOrigin;
    pressedKeys = owner.pressedKeys;
    keyboardEnabled = owner.keyboardEnabled;
    modVersions = owner.modVersions;
}

MolangContext MolangContext::forObservation() const {
    if (programDepth || roundOpen || commitDepth) throw std::runtime_error("Cannot observe an active Molang round");
    auto result = *this;
    if (physics) result.physics = std::make_shared<MolangPhysics>(*physics);
    result.observation = true;
    result.allowActions = false;
    result.deltaTime = 0;
    result.remainingSteps = DefaultExecutionSteps;
    result.effects.clear();
    result.networkSync = false;
    result.syncOut.clear();
    result.soundCues.clear();
    result.particleCues.clear();
    result.particleSpawnCount = 0;
    result.soundOwner = "global";
    result.deferred.clear();
    result.deferredOwner = nullptr;
    result.deferredCaptures = 0;
    return result;
}
MolangValue MolangContext::read(std::string const& name) const {
    if (name == "math.pi") return legacyMolang ? std::numbers::pi_v<float> : std::numbers::pi;
    if (name == "true") return 1.0;
    if (name == "false") return 0.0;
    if (name == "null") return {};
    if (name == "ctrl.state_continue") return 2.0;
    if (name == "ctrl.state_stop") return 3.0;
    if (name == "ctrl.state_pause") return 4.0;
    if (name == "ctrl.state_bypass") return 5.0;
    if (name == "ctrl.loop") return 10.0;
    if (name == "ctrl.play_once") return 11.0;
    if (name == "ctrl.hold_on_last_frame") return 12.0;
    if (roaming && name.starts_with(roamingPrefix)) return static_cast<double>(roaming->read(name.substr(roamingPrefix.size())));
    auto const& slots = localVariable(name) ? localVariables : variables;
    if (auto it = slots.find(name); it != slots.end()) {
        if (name.starts_with("variable.roaming.")) return static_cast<double>(static_cast<float>(it->second.number()));
        return it->second;
    }
    if (name.starts_with("variable.roaming.")) return 0.0;
    if (auto it = queries.find(name); it != queries.end()) return it->second;
    if (name == "ysm.shoot_item_id") return std::string{};
    diagnoseIfUnbound(name);
    return {};
}
void MolangContext::writeVariable(std::string const& name, MolangValue value) {
    if (name.starts_with(roamingPrefix)) {
        auto scalar = static_cast<float>(value.number());
        if (!std::isfinite(scalar)) throw std::runtime_error("Non-finite Molang roaming assignment");
        if (roaming) {
            roaming->write(name.substr(roamingPrefix.size()), scalar);
            return;
        }
        value = static_cast<double>(scalar);
    }
    auto& slots = localVariable(name) ? localVariables : variables;
    slots[name] = std::move(value);
}

std::optional<MolangCallSignature> MolangContext::signature(std::string const& name) const {
    if (name.starts_with("fn.")) return library && library->contains(std::string_view(name).substr(3))
        ? std::optional<MolangCallSignature>(MolangCallSignature{0, 255}) : std::nullopt;
    if (auto builtin = builtinSignature(name)) return *builtin;
    if (name.starts_with("math.")) return {};
    if (functions.contains(name)) return MolangCallSignature{0, name.starts_with("ctrl.") ? 0u : 255u};
    auto const& slots = localVariable(name) ? localVariables : variables;
    if (slots.contains(name) || queries.contains(name) || name.starts_with("ctrl.state_")) return MolangCallSignature{0, 0};
    return {};
}
MolangValue MolangContext::call(std::string const& name, std::span<MolangValue const> args) {

    if (name.starts_with("fn.") && library) return library->call(std::string_view(name).substr(3), *this, args);
    return callBuiltin(name, args);
}
}
