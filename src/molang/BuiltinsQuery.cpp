#include "molang/MolangInternal.h"
#include "JavaVanillaInputs.h"
#include "MolangPhysics.h"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <array>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ysm {
bool isBoneVector(std::string_view name) {
    return name == "ysm.bone_rot" || name == "ysm.bone_scale" || name == "ysm.bone_pos"
        || name == "ysm.bone_pivot_abs";
}

std::array<double, 3> bonePivot(MolangContext const& context, std::string const& name) {
    if (!context.boneRig) return {};
    auto const& rig = *context.boneRig;
    auto node = rig.find(name);
    if (node == rig.end()) return {};

    auto pointInRenderSpace = [](auto const& value) { return glm::dvec3(-value[0], value[1], value[2]); };
    glm::dvec3 point = pointInRenderSpace(node->second.pivot);
    for (std::size_t traversed = 0; node != rig.end(); ++traversed) {
        if (traversed == rig.size()) return {};
        if (auto value = context.boneChannels.find(node->first); value != context.boneChannels.end()) {
            auto const& channels = value->second;
            auto pivot = pointInRenderSpace(node->second.pivot);
            auto relative = (point - pivot) * glm::dvec3(channels.scale[0], channels.scale[1], channels.scale[2]);
            if (channels.rotation != std::array<double, 3>{}) {
                auto matrix = glm::rotate(glm::dmat4(1), glm::radians(channels.rotation[2]), glm::dvec3(0, 0, 1));
                matrix = glm::rotate(matrix, -glm::radians(channels.rotation[1]), glm::dvec3(0, 1, 0));
                matrix = glm::rotate(matrix, -glm::radians(channels.rotation[0]), glm::dvec3(1, 0, 0));
                relative = glm::dvec3(matrix * glm::dvec4(relative, 0));
            }
            point = pivot + pointInRenderSpace(channels.position) + relative;
        }
        if (node->second.parent.empty()) break;
        node = rig.find(node->second.parent);
    }
    return {-point.x, point.y, point.z};
}

namespace {
std::optional<MolangValue> callCameraAndBiomeBuiltin(MolangContext& context, std::string const& name, std::span<MolangValue const> args) {
    if (name == "query.rotation_to_camera") {
        if (args.size() != 1) return 0.0;
        double axis = args[0].number();
        return axis == 0 ? context.cameraRotation[0] : axis == 1 ? context.cameraRotation[1] : 0.0;
    }
    if (name == "query.biome_has_any_tag" || name == "query.biome_has_all_tags") {
        if (context.biomeId.empty() || args.empty()) return 0.0;
        auto matches = [&](MolangValue const& value) {
            if (!value.isString()) return false;
            auto text = value.string();
            auto tag = std::string_view(text);
            if (tag.starts_with('#')) tag.remove_prefix(1);
            return hasJavaBiomeTag(context.biomeId, canonicalRegistryId(tag));
        };
        return (name == "query.biome_has_any_tag" ? std::ranges::any_of(args, matches) : std::ranges::all_of(args, matches)) ? 1.0 : 0.0;
    }
    return std::nullopt;
}

std::optional<MolangValue> callParticleBuiltin(MolangContext& context, std::string const& name, std::span<MolangValue const> args) {
    if (name == "ysm.particle" || name == "ysm.abs_particle") {
        if (args.empty() || args.size() > 255 || !args[0].isString())
            throw std::runtime_error("Invalid particle arguments");
        std::vector<float> values;
        values.reserve(args.size() - 1);
        for (std::size_t i = 1; i < args.size(); ++i) values.push_back(static_cast<float>(args[i].number()));
        auto cue = prepareParticle(args[0].string(), values, name == "ysm.abs_particle");
        cue.origin = context.particleOrigin;
        context.submit([&context, cue = std::move(cue)] { context.emitParticle(cue); });
        return MolangValue{};
    }
    return std::nullopt;
}

std::optional<MolangValue> callSoundBuiltin(MolangContext& context, std::string const& name, std::span<MolangValue const> args) {
    if (name == "ysm.play_sound" || name == "ysm.stop_sound" || name == "ysm.stop_all_sounds") {
        bool play = name == "ysm.play_sound", all = name == "ysm.stop_all_sounds";
        if (args.size() < (play ? 2u : all ? 0u : 1u) || args.size() > (play ? 5u : all ? 1u : 2u))
            throw std::runtime_error("Invalid sound arguments");
        auto scalar = [&](std::size_t at, float fallback) {
            if (at >= args.size()) return fallback;
            auto value = static_cast<float>(args[at].number());
            if (!std::isfinite(value)) throw std::runtime_error("Non-finite sound argument");
            return value;
        };
        auto integer = [](float value) {
            return static_cast<int>(std::clamp(static_cast<double>(value), -2147483648.0, 2147483647.0));
        };
        SoundCue cue;
        bool valid = true;
        if (!all) {
            if (args[0].isString()) cue.id = "s:" + args[0].string();
            else {
                auto id = integer(scalar(0, 0));
                valid = id >= 0;
                if (id != 0) cue.id = "n:" + std::to_string(id);
            }
        }
        if (play) {
            if (!args[1].isString()) throw std::runtime_error("Invalid sound selector");
            cue.name = args[1].string();
            auto mode = integer(scalar(2, 0));
            valid = valid && mode >= 0 && mode <= 7 && cue.name.find_first_not_of(" \t\r\n") != std::string::npos;
            cue.owner = (mode & 2) ? "global" : context.soundOwner;
            cue.force = (mode & 1) != 0;
            cue.looping = (mode & 4) != 0;
            cue.volume = std::clamp(scalar(3, 1), .001f, 1000.f);
            cue.pitch = std::clamp(scalar(4, 1), .001f, 1000.f);
        } else {
            cue.owner = scalar(all ? 0 : 1, 0) != 0 ? "global" : context.soundOwner;
            cue.stopId = !all;
        }
        context.submit([&context, cue = std::move(cue), valid] { if (valid) context.emitSound(cue); });
        return MolangValue{};
    }
    return std::nullopt;
}

std::optional<MolangValue> callBoneVisualBuiltin(MolangContext& context, std::string const& name, std::span<MolangValue const> args) {
    if (name == "ysm.bone_color" || name == "ysm.bone_transparency" || name == "ysm.bone_glow") {
        if (args.size() != (name == "ysm.bone_color" ? 4u : 2u) || !args[0].isString())
            throw std::runtime_error("Invalid bone visual arguments");
        auto rounded = [&](std::size_t i, int minimum, int maximum) {
            auto value = static_cast<float>(args[i].number());
            if (!std::isfinite(value)) throw std::runtime_error("Non-finite bone visual argument");

            return static_cast<int>(std::clamp(std::floor(static_cast<double>(value) + .5),
                static_cast<double>(minimum), static_cast<double>(maximum)));
        };
        auto key = args[0].string();
        std::array<int, 3> color{};
        int value = 0;
        if (name == "ysm.bone_color") for (std::size_t i = 0; i < 3; ++i) color[i] = rounded(i + 1, 0, 255);
        else value = rounded(1, name == "ysm.bone_glow" ? -1 : 0, name == "ysm.bone_glow" ? 15 : 255);

        auto found = context.boneVisuals.find(key);
        auto* target = found == context.boneVisuals.end() ? nullptr : &found->second;
        context.submit([target, name, color, value] {
            if (!target) return;
            if (name == "ysm.bone_color") target->color = color;
            else if (name == "ysm.bone_glow") target->glow = value;
            else target->alpha = value;
        });
        return MolangValue{};
    }
    return std::nullopt;
}

std::optional<MolangValue> callSyncBuiltin(MolangContext& context, std::string const& name,
    std::span<MolangValue const> args) {
    if (name == "ysm.sync") {
        auto packed = eventArguments("ysm.sync", args);
        auto source = context.library;
        if (context.localSync) context.submit([&context, source, packed] {
            if (context.library == source) context.dispatchSync(packed.array());
        });
        else if (context.networkSync) context.submit([&context, source, packed] {
            if (context.library != source) return;
            if (context.syncOut.size() >= 4096) {
                context.diagnose("Molang network event backlog exceeded (4096)");
                return;
            }
            auto& message = context.syncOut.emplace_back();
            for (auto const& value : packed.array()) message.push_back(static_cast<float>(value.number()));
        });
        else context.submit([] {});
        return MolangValue{};
    }
    return std::nullopt;
}
std::optional<MolangValue> callKeyboardBuiltin(MolangContext& context, std::string const& name, std::span<MolangValue const> args) {
    if (name == "ysm.keyboard") {
        if (args.empty() || args.size() > 255) throw std::runtime_error("ysm.keyboard requires 1..255 keys");
        if (!context.keyboardEnabled) return 0.0;
        for (auto const& argument : args) {
            auto key = static_cast<float>(argument.number());
            if (std::isfinite(key) && key >= 32 && key < 349 && context.pressedKeys.contains(static_cast<int>(key))) return 1.0;
        }
        return 0.0;
    }
    return std::nullopt;
}

std::optional<MolangValue> callModVersionBuiltin(MolangContext& context, std::string const& name, std::span<MolangValue const> args) {
    if (name == "ysm.mod_version") {
        requireArgumentCount(name, args, 1);
        if (!args[0].isString()) return MolangValue{};
        auto found = context.modVersions.find(args[0].string());
        return found == context.modVersions.end() ? std::string() : found->second;
    }
    return std::nullopt;
}

std::optional<MolangValue> callBoneVectorBuiltin(MolangContext& context, std::string const& name, std::span<MolangValue const> args, std::unordered_map<std::string, MolangValue>& bonePivots) {
    if (isBoneVector(name)) {
        requireArgumentCount(name, args, 1);
        if (!args[0].isString()) return MolangValue{};
        auto const& boneName = args[0].stringValue();
        if (name == "ysm.bone_pivot_abs") {
            if (auto cached = bonePivots.find(boneName); cached != bonePivots.end()) return cached->second;
            auto value = MolangValue::vector(bonePivot(context, boneName));
            if (context.boneRig && context.boneRig->contains(boneName)) bonePivots.emplace(boneName, value);
            return value;
        }
        auto found = context.boneChannels.find(boneName);
        if (found == context.boneChannels.end()) return MolangValue::vector({});
        if (name == "ysm.bone_scale") return MolangValue::vector(found->second.scale);
        if (name == "ysm.bone_pos") return MolangValue::vector(found->second.position);
        return MolangValue::vector(found->second.rotation);
    }
    return std::nullopt;
}

std::optional<MolangValue> callAnimationClockBuiltin(MolangContext& context, std::string const& name, std::span<MolangValue const> args) {
    if (name == "query.any_animation_finished" || name == "query.all_animations_finished") {
        requireArgumentCount(name, args, 0);
        return context.read(name);
    }
    return std::nullopt;
}

std::optional<MolangValue> callPositionBuiltin(MolangContext& context, std::string const& name, std::span<MolangValue const> args) {
    if (name == "query.position" || name == "query.position_delta") {
        requireArgumentCount(name, args, 1);
        auto axis = std::trunc(argumentNumber(args, 0));
        if (axis >= 0 && axis < 3) {
            auto const& values = name == "query.position" ? context.entityPosition : context.positionDelta;
            return values[static_cast<std::size_t>(axis)];
        }
        return name == "query.position" ? MolangValue{} : MolangValue{0.0};
    }
    return std::nullopt;
}

std::optional<MolangValue> callEquipmentBuiltin(MolangContext& context, std::string const& name,
    std::span<MolangValue const> args) {
    (void)context;
    (void)args;
    if (name == "query.is_item_name_any" || name == "query.equipped_item_any_tag" || name == "query.equipped_item_all_tags"
        || name == "query.max_durability" || name == "query.remaining_durability" || name == "ysm.equipped_enchantment_level")
        return MolangValue{};
    return std::nullopt;
}
std::optional<MolangValue> callBlockQueryBuiltin(MolangContext& context, std::string const& name, std::span<MolangValue const> args) {
    if (name == "query.relative_block_has_any_tag" || name == "query.relative_block_has_all_tags"
        || name == "ysm.relative_block_name" || name == "ysm.relative_block_name_any") {
        if (!context.blockLookup || args.size() < 3) return MolangValue{};
        std::array<int, 3> position{};
        for (std::size_t i = 0; i < position.size(); ++i) {
            auto offset = static_cast<float>(argumentNumber(args, i));
            if (!std::isfinite(offset) || std::abs(offset) > 5) return MolangValue{};

            auto block = std::floor(context.particleOrigin.position[i] + offset);
            if (!std::isfinite(block) || block < std::numeric_limits<int>::min() || block > std::numeric_limits<int>::max())
                return MolangValue{};
            position[i] = static_cast<int>(block);
        }
        if (name != "ysm.relative_block_name_any")
            return context.blockLookup(position, args.subspan(3), name == "query.relative_block_has_all_tags");
        auto actual = context.blockLookup(position, {}, false);
        if (!actual.isString()) return MolangValue{};
        for (auto const& argument : args.subspan(3)) {
            if (!argument.isString()) return MolangValue{};
            auto id = canonicalRegistryId(argument.string());
            if (id.empty()) return MolangValue{};
            if (id == actual.string()) return 1.0;
        }
        return 0.0;
    }
    return std::nullopt;
}

std::optional<MolangValue> callPhysicsBuiltin(MolangContext& context, std::string const& name, std::span<MolangValue const> args) {
    (void)args;
    if (name == "ysm.first_order" || name == "ysm.second_order") {
        if (!context.physics) context.physics = std::make_shared<MolangPhysics>();
        return context.physics->evaluate(name == "ysm.first_order", args);
    }
    return std::nullopt;
}

std::optional<MolangValue> callQueryBeforeHost(MolangContext& context, std::string const& name,
    std::span<MolangValue const> args) {
    if (auto value = callCameraAndBiomeBuiltin(context, name, args)) return value;
    if (auto value = callParticleBuiltin(context, name, args)) return value;
    if (auto value = callSoundBuiltin(context, name, args)) return value;
    if (auto value = callBoneVisualBuiltin(context, name, args)) return value;
    if (auto value = callSyncBuiltin(context, name, args)) return value;
    return std::nullopt;
}

std::optional<MolangValue> callQueryAfterHost(MolangContext& context, std::string const& name,
    std::span<MolangValue const> args, std::unordered_map<std::string, MolangValue>& bonePivots) {
    if (auto value = callKeyboardBuiltin(context, name, args)) return value;
    if (auto value = callModVersionBuiltin(context, name, args)) return value;
    if (auto value = callBoneVectorBuiltin(context, name, args, bonePivots)) return value;
    if (auto value = callAnimationClockBuiltin(context, name, args)) return value;
    if (auto value = callPositionBuiltin(context, name, args)) return value;
    if (auto value = callEquipmentBuiltin(context, name, args)) return value;
    if (auto value = callBlockQueryBuiltin(context, name, args)) return value;
    if (auto value = callPhysicsBuiltin(context, name, args)) return value;
    return std::nullopt;
}
}

MolangValue MolangContext::callBuiltin(std::string const& name, std::span<MolangValue const> args) {
    if (isAction(name) && !allowActions) return {};
    if (auto value = callQueryBeforeHost(*this, name, args)) return *value;
    if (name == "ysm.defer") {
        auto packed = eventArguments("ysm.defer", args);
        if (deferredCaptures++ >= 64) throw std::runtime_error("Molang deferred capture budget exceeded (64)");

        deferred.push_back({std::move(packed), library, soundOwner});
        return {};
    }
    if (auto it = functions.find(name); it != functions.end()) return it->second(args);
    if (isAction(name)) return {};
    if (auto value = callQueryAfterHost(*this, name, args, bonePivots)) return *value;
    return callMathBuiltin(*this, name, args);
}
}
