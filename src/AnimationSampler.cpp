#include "AnimationSampler.h"
#include "anim/ProgramCache.h"
#include "LocatorRules.h"
#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstdlib>
#include <tuple>
#include <limits>
#include <atomic>
#include <unordered_map>
#include <utility>

namespace ysm {
namespace {
Triple& poseChannel(BonePose& pose, int index) {
    return index == 0 ? pose.position : index == 1 ? pose.rotation : pose.scale;
}

struct InstructionBudget {
    MolangContext& context;
    std::size_t& frameSteps;
    std::size_t entrySteps;
    std::size_t previousSteps;

    explicit InstructionBudget(AnimationEvaluation& evaluation)
        : context(evaluation.expressions), frameSteps(evaluation.remainingInstructionSteps),
          entrySteps(std::min(frameSteps, MolangContext::DefaultExecutionSteps)),
          previousSteps(std::exchange(context.remainingSteps, entrySteps)) {}

    ~InstructionBudget() {
        frameSteps -= entrySteps - context.remainingSteps;
        context.remainingSteps = previousSteps;
    }
};
}
Triple sourceRotationLerp(Triple const& origin, Triple const& destination, Triple const& initial, double progress) {
    constexpr double radians = 3.14159265358979323846 / 180;
    auto quaternion = [&](Triple const& offset) {

        double x = -(offset[0] + initial[0]) * radians / 2;
        double y = -(offset[1] + initial[1]) * radians / 2;
        double z = (offset[2] + initial[2]) * radians / 2;
        double sx = std::sin(x), cx = std::cos(x), sy = std::sin(y), cy = std::cos(y), sz = std::sin(z), cz = std::cos(z);
        return std::array<double, 4>{sx*cy*cz-cx*sy*sz, cx*sy*cz+sx*cy*sz,
            cx*cy*sz-sx*sy*cz, cx*cy*cz+sx*sy*sz};
    };
    auto start = quaternion(origin), end = quaternion(destination);
    double dot = 0;
    for (int i = 0; i < 4; ++i) dot += start[i] * end[i];
    double squared = 0;
    for (int i = 0; i < 4; ++i) {
        start[i] = start[i] * (1 - progress) + end[i] * (dot < 0 ? -progress : progress);
        squared += start[i] * start[i];
    }
    double length = std::sqrt(squared);
    for (auto& value : start) value /= length;
    auto [x, y, z, w] = start;
    return Triple{-std::atan2(y*z+w*x, 0.5-x*x-y*y) / radians - initial[0],
        -std::asin(std::clamp(-2*(x*z-w*y), -1.0, 1.0)) / radians - initial[1],
        std::atan2(x*y+w*z, 0.5-y*y-z*z) / radians - initial[2]};
}
void BonePoseHistory::apply(Pose& pose, double time, InitialRotationTable const& initialRotations,
    double resetSeconds) {
    if (!std::isfinite(time) || time < 0 || !std::isfinite(resetSeconds) || resetSeconds < 0)
        throw std::runtime_error("Invalid bone reset time");
    if (time < lastTime) reset();
    bool advanced = time != lastTime;
    lastTime = time;
    auto nextSnapshot = snapshots.begin();
    for (auto const& [name, bone] : pose) {
        if (std::none_of(bone.driven.begin(), bone.driven.end(), [](bool driven) { return driven; })) continue;
        while (nextSnapshot != snapshots.end() && nextSnapshot->first < name) ++nextSnapshot;
        if (nextSnapshot == snapshots.end() || nextSnapshot->first != name)
            nextSnapshot = snapshots.try_emplace(nextSnapshot, name);
        auto& snapshot = nextSnapshot++->second;
        for (int c = 0; c < 3; ++c) if (bone.driven[c]) {
            poseChannel(snapshot.origin, c) = c == 0 ? bone.position : c == 1 ? bone.rotation : bone.scale;
            snapshot.updated[c] = time;
            snapshot.active[c] = true;
        }
    }
    for (auto it = snapshots.begin(); it != snapshots.end();) {
        auto const& name = it->first;
        auto& snapshot = it->second;
        auto incoming = pose.end();
        for (int c = 0; c < 3; ++c) if (snapshot.active[c]) {
            if (advanced && snapshot.updated[c] == time) continue;

            if (!advanced && incoming == pose.end()) incoming = pose.find(name);
            if (incoming != pose.end() && incoming->second.driven[c]) continue;
            double progress = resetSeconds == 0 ? 1 : (time - snapshot.updated[c]) / resetSeconds;
            if (progress >= 1) { snapshot.active[c] = false; continue; }
            auto const& origin = poseChannel(snapshot.origin, c);
            if (incoming == pose.end()) incoming = pose.try_emplace(name).first;
            auto& target = poseChannel(incoming->second, c);
            if (c == 1) {
                auto base = initialRotations.find(name);
                target = sourceRotationLerp(origin, Triple{}, base ? *base : Triple{}, progress);
            } else for (int axis = 0; axis < 3; ++axis)
                target[axis] = origin[axis] + ((c == 2 ? 1.0 : 0.0) - origin[axis]) * progress;

        }
        if (std::none_of(snapshot.active.begin(), snapshot.active.end(), [](bool active) { return active; }))
            it = snapshots.erase(it);
        else ++it;
    }
}
std::string AnimationSampler::normalized(std::string name) {
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return name;
}
static double sourceAnimationTime(double seconds) {

    float ticks=static_cast<float>(seconds)*20.f;
    if(!std::isfinite(ticks)||seconds<0)throw std::runtime_error("Invalid animation time");
    return static_cast<double>(ticks)/20.0;
}
static double timestamp(std::string const& text) {
    char* end = nullptr;
    double result = std::strtod(text.c_str(), &end);
    if (end == text.c_str() || *end != '\0' || !std::isfinite(result) || result < 0)
        throw std::runtime_error("Invalid animation timestamp");
    return sourceAnimationTime(result);
}
namespace {
enum class TimelineAnnotation { None, Open, Close, Note };

TimelineAnnotation timelineAnnotation(std::string_view line) {
    auto start = line.find_first_not_of(" \t\r\n");
    if (start == line.npos) return TimelineAnnotation::None;
    line = line.substr(start, line.find_last_not_of(" \t\r\n") - start + 1);
    if (line == "[;") return TimelineAnnotation::Open;
    if (line == "];") return TimelineAnnotation::Close;
    auto label = line;
    if (label.ends_with(';')) label.remove_suffix(1);
    if (label.find_first_of("=()[]{}'\".+-*/?:,;!<>%&|") == label.npos
        && std::ranges::any_of(label, [](unsigned char c) { return c >= 0x80; }))
        return TimelineAnnotation::Note;
    if (!line.ends_with("';") || line.find(';') != line.size() - 1) return TimelineAnnotation::None;

    if (line.starts_with("['") && line.find('\'', 2) == line.size() - 2) return TimelineAnnotation::Open;
    if (line.starts_with("'注释：") || line.starts_with("'注释:")) return TimelineAnnotation::Note;
    return TimelineAnnotation::None;
}

std::string const& legacyChannelSource(std::string const& source) {
    if (source == "(-7.5+(1-0.7)*ysm.head_pitch))+(ctrl.elytra_fly==true?-30:0)") {
        static const std::string fixed = "(-7.5+(1-0.7)*ysm.head_pitch)+(ctrl.elytra_fly==true?-30:0)";
        return fixed;
    }
    if (source == "v.MHair_p10dot=((ysm.head_pitch>0?ysm.head_pitch/3:ysm.head_pitch/1.15)/v.time;") {
        static const std::string fixed = "v.MHair_p10dot=((ysm.head_pitch>0?ysm.head_pitch/3:ysm.head_pitch/1.15)/v.time);";
        return fixed;
    }
    return source;
}
}

std::shared_ptr<AnimationSampler::Compiled const> AnimationSampler::compile(Json const& document, Json const& geometry) {

    auto result = std::make_shared<Compiled>();
    static std::atomic<std::uint64_t> identityCounter{1};
    result->identity = identityCounter.fetch_add(1, std::memory_order_relaxed);
    auto& clips = result->clips;
    auto& conditions = result->conditions;
    auto& armorConditions = result->armorConditions;
    auto& headBones = result->headBones;
    std::map<std::string, Triple> initialRotations;
    auto& initialVisuals = result->initialVisuals;
    auto& roamingNames = result->roamingNames;
    auto& unsupported = result->unsupported;
    auto& diagnostics = result->diagnostics;
    auto& functions = result->functions;
    auto& controllerActions = result->controllerActions;
    bool legacyMolang = document.value("ysm_legacy_molang", document.value("ysm_legacy_variable_paths", false));
    result->legacyMolang = legacyMolang;
    auto rig = std::make_shared<MolangContext::BoneRig>();
    std::vector<std::pair<std::string, std::string>> sources;
    auto sourceFunctions = document.value("ysm_functions", Json::object());
    if (!sourceFunctions.is_object()) throw std::runtime_error("Invalid Molang function library");
    for (auto const& [name, body] : sourceFunctions.items()) sources.emplace_back(name, body.get<std::string>());
    functions = std::make_shared<MolangFunctionLibrary const>(sources);
    controllerActions = !functions->empty();
    diagnostics = functions->compileDiagnostics();
    if (!geometry.is_null()) for (auto const& bone : geometry.at("minecraft:geometry").at(0).at("bones")) {
        auto name = bone.at("name").get<std::string>();
        auto rotation = bone.value("rotation", Triple{});
        if (!std::all_of(rotation.begin(), rotation.end(), [](double value) { return std::isfinite(value); }))
            throw std::runtime_error("Invalid initial bone rotation");
        initialRotations[name] = rotation;
        auto pivot = bone.value("pivot", Triple{});
        rig->emplace(name, MolangContext::BoneBasis{pivot, bone.value("parent", "")});
        initialVisuals[name].glow = name.starts_with("ysmGlow") ? 15 : -1;

        if (locatorRules::isLocatorBone(name, locatorRules::playerLocatorName(locatorRules::PlayerLocator::Head)))
            headBones.insert(name);
    }

    if (!headBones.empty()) {
        std::vector<std::string> redundant;
        for (auto const& name : headBones) {
            auto current = name;
            for (std::size_t guard = 0; guard < 64; ++guard) {

                auto found = rig->find(current);
                if (found == rig->end()) break;
                auto const& parent = found->second.parent;
                if (parent.empty()) break;
                if (headBones.contains(parent)) {
                    redundant.push_back(name);
                    break;
                }
                current = parent;
            }
        }
        for (auto const& name : redundant) headBones.erase(name);
    }
    result->boneRig = std::move(rig);
    result->initialRotations.names.reserve(initialRotations.size());
    result->initialRotations.rotations.reserve(initialRotations.size());
    for (auto& [name, rotation] : initialRotations) {
        result->initialRotations.names.push_back(std::move(name));
        result->initialRotations.rotations.push_back(rotation);
    }

    std::unordered_map<std::string, MolangProgram> channelPrograms;
    auto compile = [&](Json const& value, double fallback, std::string const& location) {
        try {
            if (value.is_number()) return MolangProgram(value.get<double>());
            if (value.is_string()) {
                auto const& source = value.get_ref<std::string const&>();
                auto found = channelPrograms.find(source);
                if (found != channelPrograms.end()) return found->second;
                auto program = MolangProgram(legacyMolang ? legacyChannelSource(source) : source,
                    legacyMolang ? MolangDialect::Legacy : MolangDialect::Strict);
                controllerActions = controllerActions || program.hasControllerActions();
                auto names = program.roamingFields();
                roamingNames.insert(names.begin(), names.end());
                channelPrograms.emplace(source, program);
                return program;
            }
            throw std::runtime_error("Expected a number or expression");
        } catch (std::exception const& error) {
            ++unsupported;
            if (diagnostics.size() < 64) diagnostics.push_back(location + ": " + error.what());
            return MolangProgram(fallback);
        }
    };
    auto vector = [&](Json const& value, double fallback, std::string const& location) {
        VectorExpression result;
        if (!value.is_array()) {
            result.values[0] = compile(value, fallback, location);
            result.uniform = true;
        } else {
            if (value.size() != 3) throw std::runtime_error("Invalid animation vector");
            for (int axis = 0; axis < 3; ++axis) result.values[axis] = compile(value[axis], fallback, location);
        }
        result.finiteLiterals = std::all_of(result.values.begin(), result.values.end(), [](auto const& program) {
            auto value = program.numericLiteral();
            return value && std::isfinite(*value);
        });
        return result;
    };
    bool mergeInstructions = document.value("ysm_merge_multiline_expr", false);
    auto fallbackClips = document.value("ysm_fallback_animations", std::vector<std::string>{});
    std::set<std::string> fallbackNames(fallbackClips.begin(), fallbackClips.end());
    Json const emptyBones = Json::object();
    for (auto const& [name, source] : document.at("animations").items()) {
        conditions.add(name);
        armorConditions.addTest(name);
        auto& clip = clips[name];
        bool explicitLength = source.contains("animation_length");
        clip.length = source.value("animation_length", 0.0);
        if (!std::isfinite(clip.length) || clip.length < 0) throw std::runtime_error("Invalid animation length");
        clip.length=sourceAnimationTime(clip.length);
        auto loop = source.value("loop", Json(false));
        clip.explicitOnce = source.contains("loop") && loop == false;
        clip.loop = loop.is_boolean() && loop.get<bool>();
        if (loop.is_string()) {
            auto value = loop.get<std::string>();
            std::erase_if(value, [](unsigned char c) { return std::isspace(c); });
            std::ranges::transform(value, value.begin(), [](unsigned char c) { return std::tolower(c); });
            clip.hold = value == "hold_on_last_frame";
            clip.loop = value == "true" || value == "loop";
            clip.explicitOnce = value == "false";
        }
        if (source.contains("blend_weight")) clip.weight = compile(source["blend_weight"], 1, name + " blend_weight");
        if (source.contains("timeline")) for (auto const& [stamp, commands] : source["timeline"].items()) {
            Event event{timestamp(stamp), {}};
            auto location = name + " timeline " + stamp;
            if (commands.is_array()) {
                std::vector<TimelineAnnotation> annotations(commands.size());
                bool balanced = true;
                int depth = 0;
                if (legacyMolang) for (std::size_t i = 0; i < commands.size(); ++i) {
                    auto const& command = commands[i];
                    if (!command.is_string()) continue;
                    auto marker = timelineAnnotation(command.get_ref<std::string const&>());
                    annotations[i] = marker;
                    if (marker == TimelineAnnotation::Open) ++depth;
                    if (marker == TimelineAnnotation::Close && --depth < 0) balanced = false;
                }
                auto isInstruction = [&](std::size_t i) {
                    auto marker = annotations[i];
                    return commands[i].is_string() && marker != TimelineAnnotation::Note
                        && (marker == TimelineAnnotation::None || !balanced || depth != 0);
                };
                if (mergeInstructions && !fallbackNames.contains(name)) {
                    std::string merged;
                    for (std::size_t i = 0; i < commands.size(); ++i) if (isInstruction(i)) {
                        auto const& source = commands[i].get_ref<std::string const&>();
                        merged += legacyMolang ? legacyChannelSource(source) : source;
                        merged += '\n';
                    }
                    if (!merged.empty()) event.programs.push_back(compile(merged, 0, location));
                } else {
                    for (std::size_t i = 0; i < commands.size(); ++i) if (isInstruction(i))
                        event.programs.push_back(compile(commands[i], 0, location));
                }
            } else if (commands.is_string()) event.programs.push_back(compile(commands, 0, location));
            if (!event.programs.empty()) clip.events.push_back(std::move(event));
        }
        if (source.contains("sound_effects") && !source["sound_effects"].is_null()) {
            auto const& effects = source.at("sound_effects");
            if (!effects.is_object()) throw std::runtime_error("Invalid sound_effects in " + name);
            for (auto const& [stamp, group] : effects.items()) {
                auto time = timestamp(stamp);
                auto append = [&](Json const& effect) {
                    if (!effect.is_object()) throw std::runtime_error("Invalid sound keyframe in " + name);
                    auto value = effect.find("effect");
                    if (value != effect.end() && value->is_string() && !value->get_ref<std::string const&>().empty())
                        clip.sounds.emplace_back(time, value->get<std::string>());
                };
                if (group.is_array()) for (auto const& effect : group) append(effect);
                else append(group);
            }
            std::stable_sort(clip.sounds.begin(), clip.sounds.end(), [](auto const& a, auto const& b) { return a.first < b.first; });
        }
        std::stable_sort(clip.events.begin(), clip.events.end(), [](auto const& a, auto const& b) { return a.time < b.time; });
        auto const& bones = source.contains("bones") ? source.at("bones") : emptyBones;
        std::map<std::string, Channels, std::less<>> clipBones;
        for (auto const& [bone, channels] : bones.items()) {
            auto& target = clipBones[bone];
            std::array<char const*, 3> names{"position", "rotation", "scale"};
            for (int channel = 0; channel < 3; ++channel) {
                if (!channels.contains(names[channel])) continue;
                auto const& data = channels.at(names[channel]);
                double fallback = channel == 2 ? 1 : 0;
                Track track;
                auto append = [&](double time, Json const& value) {
                    bool split = value.is_object();
                    bool legacy = split && value.contains("vector") && !value["vector"].is_null();
                    auto has = [&](char const* key) { return split && value.contains(key) && !value[key].is_null(); };
                    auto postSource = legacy ? value["vector"] : has("post") ? value["post"] : has("pre") ? value["pre"] : split ? Json() : value;
                    auto preSource = legacy ? postSource : has("pre") ? value["pre"] : postSource;
                    auto post = vector(postSource, fallback, name + " " + bone);
                    auto pre = preSource == postSource ? post : vector(preSource, fallback, name + " " + bone);
                    auto easing = split ? value.value(legacy ? "easing" : "lerp_mode", Json()) : Json();
                    bool curved = easing.is_string() && normalized(easing.get<std::string>()) == "catmullrom";
                    track.keys.push_back({time, std::move(pre), std::move(post), curved});
                };
                if (data.is_object()) {
                    if (data.contains("pre") || data.contains("post")) append(0, data);
                    else {
                        track.keys.reserve(data.size());
                        for (auto const& [stamp, value] : data.items()) append(timestamp(stamp), value);
                    }
                } else append(0, data);
                if (track.keys.empty()) continue;
                std::sort(track.keys.begin(), track.keys.end(), [](auto const& a, auto const& b) { return a.time < b.time; });
                track.times.reserve(track.keys.size());
                for (auto const& key : track.keys) track.times.push_back(key.time);
                if (!explicitLength) clip.length = std::max(clip.length, track.keys.back().time);
                target.values[channel] = std::move(track);
            }
        }
        clip.bones.reserve(clipBones.size());
        for (auto& [bone, channels] : clipBones) clip.bones.emplace_back(std::move(bone), std::move(channels));

        if (!explicitLength && clip.length == 0)
            clip.length = std::numeric_limits<double>::infinity();
    }
    return result;
}
AnimationSampler::AnimationSampler(Json const& document, Json const& geometry)
    : compiled(anim::ProgramCache::acquire<Compiled>(anim::programFingerprint(document, geometry),
          [&]() { return compile(document, geometry); })) {}
AnimationSampler::Clip const* AnimationSampler::findClip(std::string const& name) const {
    static thread_local ClipLookup cache;
    if (cache.identity == compiled->identity && cache.name == name) return cache.clip;
    auto found = compiled->clips.find(name);
    cache.identity = compiled->identity;
    cache.name = name;
    cache.clip = found == compiled->clips.end() ? nullptr : &found->second;
    return cache.clip;
}
std::set<std::string> AnimationSampler::roamingFields(bool firstPerson) const {
    auto fields = compiled->functions->roamingFields(firstPerson);
    fields.insert(compiled->roamingNames.begin(), compiled->roamingNames.end());
    return fields;
}
Triple AnimationSampler::VectorExpression::sample(MolangContext& context, MolangValue& input, Triple const& current, double fallback) const {
    Triple result;
    int axes = uniform ? 1 : 3;

    if (finiteLiterals && context.programDepth == 0 && context.localVariables.empty() && context.remainingSteps >= axes) {
        context.remainingSteps -= axes;
        input = current[axes - 1];
        if (uniform) result.fill(*values[0].numericLiteral());
        else for (int axis = 0; axis < 3; ++axis) result[axis] = *values[axis].numericLiteral();
        return result;
    }
    for (int axis = 0; axis < axes; ++axis) {
        input = current[axis];
        auto failures = context.failures;
        double value = values[axis].evaluate(context).number();
        result[axis] = context.failures == failures ? value : fallback;
    }
    if (uniform) result[1] = result[2] = result[0];
    return result;
}
Triple AnimationSampler::Track::sample(double time, MolangContext& context, MolangValue& input, Triple const& current, double fallback) const {

    if (time < times.front()) return keys.front().pre.sample(context, input, current, fallback);
    if (time >= times.back()) return keys.back().post.sample(context, input, current, fallback);
    auto upper = std::upper_bound(times.begin(), times.end(), time);
    auto const position = static_cast<std::size_t>(upper - times.begin());
    auto const& right = keys[position];
    auto const& left = keys[position - 1];
    double alpha = (time - left.time) / (right.time - left.time);

    if (alpha < 0.00001f) return left.post.sample(context, input, current, fallback);
    if (alpha > 0.99999f) return right.post.sample(context, input, current, fallback);
    Triple result;
    if (left.curved || right.curved) {
        auto const& previousKey = position == 1 ? left : keys[position - 2];
        auto const& nextKey = position + 1 == keys.size() ? right : keys[position + 1];
        auto previous = previousKey.post.sample(context, input, current, fallback);
        auto a = left.post.sample(context, input, current, fallback);
        auto b = right.pre.sample(context, input, current, fallback);
        auto next = nextKey.pre.sample(context, input, current, fallback);
        for (int axis = 0; axis < 3; ++axis)
            result[axis] = 0.5 * ((2*a[axis]) + (-previous[axis]+b[axis])*alpha
                + (2*previous[axis]-5*a[axis]+4*b[axis]-next[axis])*alpha*alpha
                + (-previous[axis]+3*a[axis]-3*b[axis]+next[axis])*alpha*alpha*alpha);
    } else {
        auto a = left.post.sample(context, input, current, fallback), b = right.pre.sample(context, input, current, fallback);
        for (int axis = 0; axis < 3; ++axis) result[axis] = a[axis] + (b[axis]-a[axis])*alpha;
    }
    return result;
}
void AnimationSampler::layer(Pose& pose, std::string const& name, double time, MolangContext& context, bool additiveRotation, AnimationLoop loop) const {
    auto info = clipInfo(name, loop);
    if (!info) return;
    auto const& clip = *info;
    if (clip.loop && clip.length > 0) time = std::fmod(std::max(0.0, time), clip.length);
    else if (clip.length > 0) {
        if (clip.hold) time = std::min(time, clip.length);
        else if (time > clip.length) return;
    }
    double weight = blendWeight(name, time, context);

    static thread_local ClipPose sampledScratch;
    auto const& clipBones = findClip(name)->bones;
    if (sampledScratch.capacity() < clipBones.size()) sampledScratch.reserve(clipBones.size());
    auto& sampled = sampledScratch;
    sampleRawClip(sampled, pose, name, time, context);
    for (auto const& [bone, value] : sampled) {
        auto& target = pose[*bone];
        for (int channel = 0; channel < 3; ++channel) if (value.driven[channel]) {
            auto const& source = channel == 0 ? value.position : channel == 1 ? value.rotation : value.scale;
            auto& output = channel == 0 ? target.position : channel == 1 ? target.rotation : target.scale;
            target.driven[channel] = true;
            for (int axis = 0; axis < 3; ++axis) {
                double weighted = channel == 2 ? 1 + (source[axis] - 1) * weight : source[axis] * weight;
                if (channel == 1 && additiveRotation) output[axis] += weighted;
                else output[axis] = weighted;
            }
        }
    }
}
void AnimationSampler::sampleRawClip(ClipPose& sampled, Pose const& lower,
    std::string const& name, double time, MolangContext& context, bool transitionEntry) const {
    sampled.clear();
    MolangActionScope permission(context, false);
    auto clipPointer = findClip(name);
    if (!clipPointer) return;
    if (!std::isfinite(time) || time < 0) throw std::runtime_error("Invalid clip time");
    context.queries["query.anim_time"] = time;
    auto const& clip = *clipPointer;
    sampled.reserve(clip.bones.size());
    MolangValue* input = nullptr;
    auto previous = lower.begin();
    bool dense = clip.bones.size() >= lower.size() / 4;
    for (auto const& boneEntry : clip.bones) {
        auto const& bone = boneEntry.first;
        auto const& channels = boneEntry.second;
        if (context.remainingSteps == 0) { context.diagnose("Animation expression budget exceeded"); break; }
        if (dense) {
            while (previous != lower.end() && previous->first < bone) ++previous;
        } else previous = lower.find(bone);

        if (previous != lower.end() && previous->first == bone) {
            sampled.emplace_back(&bone, previous->second);
            sampled.back().second.driven = {};
        } else sampled.emplace_back(&bone, BonePose{});
        auto& target = sampled.back().second;
        bool anyDriven = false;
        for (int channel = 0; channel < 3; ++channel) {
            if (!channels.values[channel]) continue;
            if (!input) input = &context.queries["this"];
            auto& output = poseChannel(target, channel);
            auto const& track = *channels.values[channel];
            output = transitionEntry ? track.keys.front().pre.sample(context, *input, output, channel == 2 ? 1 : 0)
                                     : track.sample(time, context, *input, output, channel == 2 ? 1 : 0);
            target.driven[channel] = true;
            anyDriven = true;
        }
        if (!anyDriven) sampled.pop_back();
    }
}
double AnimationSampler::blendWeight(std::string const& name, double time, MolangContext& context) const {
    MolangActionScope permission(context, false);
    auto clip = findClip(name);
    if (!clip) return 0;
    context.queries["query.anim_time"] = time;
    double weight = clip->weight ? clip->weight->evaluate(context).number() : 1.0;
    return weight > 0 ? weight : 0;
}
Pose AnimationSampler::sample(std::string const& state, double time) const {
    AnimationEvaluation evaluation;
    return sample(state, time, time, evaluation);
}
Pose AnimationSampler::sample(std::string const& state, double stateTime, double parallelTime, AnimationEvaluation& evaluation,
    std::span<AnimationLayer const> overlays) const {
    if (!std::isfinite(stateTime) || stateTime < 0)
        throw std::runtime_error("Invalid animation time");
    beginFrame(parallelTime, evaluation);
    bindFunctions(evaluation);

    static thread_local std::vector<AnimationLayer> activeScratch;
    if (activeScratch.capacity() < 17) activeScratch.reserve(17);
    auto& active = activeScratch;
    active.clear();
    for (int i = 0; i < 8; ++i) active.push_back({"pre_parallel" + std::to_string(i), parallelTime, false, {}, false});
    auto const& base = state;
    if (base != evaluation.activeBase) {
        evaluation.retireTimelines([&](auto const& cursor) {
            return cursor.first == evaluation.activeBase || cursor.first == base;
        });
        evaluation.activeBase = base;
    }
    active.push_back({base, stateTime, false, {}, false});
    for (auto const& overlay : overlays) {
        if (!std::isfinite(overlay.time) || overlay.time < 0) throw std::runtime_error("Invalid overlay time");
        active.push_back(overlay);
    }
    for (int i = 0; i < 8; ++i) active.push_back({"parallel" + std::to_string(i), parallelTime, true, {}, false});
    Pose result;
    applyLayers(result, active, parallelTime, evaluation);
    resetUndriven(result, parallelTime, evaluation.poseHistory);
    finishPose(result, evaluation.expressions);
    evaluation.expressions.finishFrame();
    return result;
}
void AnimationSampler::bindFunctions(AnimationEvaluation& evaluation) const {
    auto const& data = *compiled;
    if (evaluation.expressions.library != data.functions) {
        evaluation.expressions.library = data.functions;
        evaluation.expressions.legacyMolang = data.legacyMolang;
        evaluation.expressions.boneRig = data.boneRig;
        auto& channels = evaluation.expressions.boneChannels;
        channels.clear();
        evaluation.expressions.invalidateBonePivots();
        auto const& initialRotations = data.initialRotations;
        for (std::size_t index = 0; index < initialRotations.size(); ++index)
            channels.emplace_hint(channels.end(), initialRotations.names[index],
                MolangContext::BoneChannels{initialRotations.rotations[index]});
        evaluation.expressions.boneVisuals = data.initialVisuals;
        evaluation.functionsInitialized = false;
    }
}
void AnimationSampler::beginFrame(double time, AnimationEvaluation& evaluation) {
    if (!std::isfinite(time) || time < 0) throw std::runtime_error("Invalid animation time");
    double delta = evaluation.lastTime < 0 ? 0 : std::max(0.0, time - evaluation.lastTime);
    evaluation.expressions.beginFrame(delta, time);
    evaluation.remainingTimelineEvents = 4096;
    evaluation.remainingInstructionSteps = AnimationEvaluation::InstructionStepsPerFrame;
    evaluation.lastTime = time;
    evaluation.expressions.queries["query.life_time"] = time;
    evaluation.expressions.queries["query.delta_time"] = delta;
    evaluation.expressions.queries["ysm.time_delta"] = delta;
}
std::uint64_t AnimationSampler::advanceCycle(std::uint64_t current, double loops, MolangContext& context) {
    long double target = static_cast<long double>(current) + std::floor(static_cast<long double>(loops));
    if (!std::isfinite(target) || target >= static_cast<long double>(std::numeric_limits<std::uint64_t>::max())) {
        context.diagnose("Animation cycle count exceeded");
        return std::numeric_limits<std::uint64_t>::max();
    }
    return static_cast<std::uint64_t>(std::max(0.0L, target));
}
void AnimationSampler::applyLayers(Pose& pose, std::span<AnimationLayer const> active, double parallelTime,
    AnimationEvaluation& evaluation) const {
    for (auto const& selected : active) {
        MolangDeferredScope deferred(evaluation.expressions, &selected);
        advanceEvents(std::span<AnimationLayer const>(&selected, 1), parallelTime, evaluation);
        sampleClip(pose, selected, evaluation.expressions);
    }
}
void AnimationSampler::advanceEvents(std::span<AnimationLayer const> active, double parallelTime,
    AnimationEvaluation& evaluation) const {
    auto& context = evaluation.expressions;

    static thread_local std::vector<ScheduledEvent> scheduledScratch;
    static thread_local bool scheduledInUse = false;
    std::vector<ScheduledEvent> scheduledLocal;
    bool const reuseScheduled = !scheduledInUse;
    if (reuseScheduled) scheduledInUse = true;
    auto& scheduled = reuseScheduled ? scheduledScratch : scheduledLocal;
    scheduled.clear();
    for (std::size_t order = 0; order < active.size(); ++order) {
        auto const& selected = active[order];
        if (!std::isfinite(selected.time) || selected.time < 0) throw std::runtime_error("Invalid overlay time");
        auto clipPointer = findClip(selected.name);
        if (!clipPointer || (clipPointer->events.empty() && clipPointer->sounds.empty())) continue;
        auto const& clip = *clipPointer;

        AnimationClipInfo playback{clip.length,
            selected.loop == AnimationLoop::Loop || (selected.loop == AnimationLoop::Authored && clip.loop),
            selected.loop == AnimationLoop::Hold || (selected.loop == AnimationLoop::Authored && clip.hold)};
        auto const& owner = selected.timelineId.empty() ? selected.name : selected.timelineId;
        auto& cursors = evaluation.timelineCursors;
        auto ownerCursor = cursors.find(owner);
        bool restarted = selected.restart && ownerCursor != cursors.end();
        if (restarted) {
            evaluation.retireTimelines([&](auto const& entry) { return entry.first == owner; });
            ownerCursor = cursors.end();
        }
        AnimationEventPosition position{0, playback.hold ? std::min(selected.time, clip.length) : selected.time};
        if (selected.eventPosition) position = *selected.eventPosition;
        else if (playback.loop && clip.length > 0) {
            position.clock = std::fmod(selected.time, clip.length);
            position.cycle = advanceCycle(0, std::round((selected.time - position.clock) / clip.length), context);
        }
        if (!std::isfinite(position.clock) || position.clock < 0) throw std::runtime_error("Invalid event clock");
        if (selected.finishEvents) position.clock = clip.length;
        auto instructionCycle = position.instructionCycle.value_or(position.cycle);
        auto& cursor = ownerCursor != cursors.end()
            ? ownerCursor->second : cursors.try_emplace(owner).first->second;
        if (cursor.animation != selected.name || cursor.loop != selected.loop || selected.time < cursor.time
            || instructionCycle < cursor.cycle) {
            if (cursor.ownsSounds && evaluation.expressions.soundCues.size() < 4096) context.emitSound({owner, {}});
            cursor = AnimationTimelineCursor{selected.name, selected.loop};
        }
        cursor.time = selected.time;
        if (selected.skipPastEvents) {
            cursor.cycle = instructionCycle;
            cursor.soundCycle = position.cycle;
            cursor.next = std::upper_bound(clip.events.begin(), clip.events.end(), position.clock,
                [](double t, Event const& event) { return t < event.time; }) - clip.events.begin();
            cursor.nextSound = std::upper_bound(clip.sounds.begin(), clip.sounds.end(), position.clock,
                [](double t, auto const& sound) { return t < sound.first; }) - clip.sounds.begin();
            continue;
        }
        cursor.ownsSounds = true;
        if (selected.finishEvents || cursor.soundCycle != position.cycle) {
                if (!selected.finishEvents) context.emitSound({owner, {}});
                cursor.nextSound = 0;
                cursor.soundCycle = position.cycle;
        }
        if (!clip.sounds.empty()) {

            while (cursor.nextSound < clip.sounds.size() && clip.sounds[cursor.nextSound].first <= position.clock) {
                auto const& sound = clip.sounds[cursor.nextSound++].second;
                if (selected.emitEvents && !selected.finishEvents && evaluation.expressions.soundCues.size() < 4096)
                    context.emitSound({owner, sound});
            }
        }
        if (!selected.emitEvents || clip.events.empty()) continue;
        bool exhausted = false;
        while (true) {
            bool completedCycle = cursor.cycle < instructionCycle;
            while (cursor.next < clip.events.size()) {
                auto const& event = clip.events[cursor.next];
                if (!completedCycle && !selected.finishEvents && event.time > position.clock) break;
                if (evaluation.remainingTimelineEvents == 0) { exhausted = true; break; }
                --evaluation.remainingTimelineEvents;

                double local = completedCycle || selected.finishEvents ? std::min(event.time, clip.length) : event.time;
                double absolute = cursor.cycle == 0 || !playback.loop
                    ? local : static_cast<double>(cursor.cycle) * clip.length + local;
                double contextTime = completedCycle || selected.finishEvents ? clip.length : position.clock;
                scheduled.push_back({absolute + parallelTime - selected.time, contextTime, order, cursor.cycle, &event});
                ++cursor.next;
            }
            if (exhausted || !completedCycle) break;
            ++cursor.cycle;
            cursor.next = 0;
        }
        if (exhausted) {
            context.diagnose("Timeline catch-up budget exceeded: " + selected.name);

            cursor.cycle = instructionCycle;
            cursor.next = selected.finishEvents ? clip.events.size() : static_cast<std::size_t>(std::upper_bound(
                clip.events.begin(), clip.events.end(), position.clock,
                [](double time, Event const& event) { return time < event.time; }) - clip.events.begin());
        }
    }
    std::stable_sort(scheduled.begin(), scheduled.end(), [](auto const& a, auto const& b) {
        return std::tie(a.time, a.layer, a.cycle) < std::tie(b.time, b.layer, b.cycle);
    });
    for (auto const& event : scheduled) {
        auto const& selected = active[event.layer];
        MolangSoundScope sounds(context, selected.timelineId.empty() ? selected.name : selected.timelineId);
        MolangActionScope permission(context, true);
        context.queries["query.anim_time"] = event.local;
        for (auto const& program : event.event->programs) {
            if (evaluation.remainingInstructionSteps == 0) {
                ++context.failures;
                context.diagnose("Animation instruction budget exceeded: " + selected.name);
                break;
            }

            InstructionBudget budget(evaluation);
            program.evaluate(context);
        }
    }

    for (auto const& selected : active) if (selected.finishEvents) {
        auto const& owner = selected.timelineId.empty() ? selected.name : selected.timelineId;
        if (auto found = evaluation.timelineCursors.find(owner);
            found != evaluation.timelineCursors.end() && found->second.ownsSounds)
            context.emitSound({owner, {}});
    }
    if (reuseScheduled) scheduledInUse = false;
}
void AnimationSampler::sampleClip(Pose& pose, AnimationLayer const& selected, MolangContext& context) const {
    if (selected.apply) layer(pose, selected.name, selected.time, context, selected.additiveRotation, selected.loop);
}
std::optional<AnimationClipInfo> AnimationSampler::clipInfo(std::string const& name, AnimationLoop loop) const {
    auto clip = findClip(name);
    if (!clip) return {};
    return AnimationClipInfo{clip->length, loop == AnimationLoop::Loop || (loop == AnimationLoop::Authored && clip->loop),
        loop == AnimationLoop::Hold || (loop == AnimationLoop::Authored && clip->hold), clip->explicitOnce};
}
std::size_t AnimationSampler::compiledTrackBytes() const {
    std::size_t bytes = sizeof(Compiled);
    for (auto const& [name, clip] : compiled->clips) {
        bytes += name.capacity() + sizeof(Clip) + clip.bones.capacity() * sizeof(decltype(clip.bones)::value_type);
        for (auto const& [bone, channels] : clip.bones) {
            bytes += bone.capacity();
            for (auto const& track : channels.values) if (track)
                bytes += track->keys.capacity() * sizeof(Key) + track->times.capacity() * sizeof(double);
        }
        bytes += clip.events.capacity() * sizeof(Event) + clip.sounds.capacity() * sizeof(decltype(clip.sounds)::value_type);
        for (auto const& event : clip.events) bytes += event.programs.capacity() * sizeof(MolangProgram);
    }
    return bytes;
}
bool AnimationSampler::hasNonemptyClip(std::string const& name) const {
    auto clip = findClip(name);
    return clip && (!clip->bones.empty() || !clip->events.empty() || !clip->sounds.empty());
}
void AnimationSampler::recoverHeadPose(Pose const& authored, MolangContext& context) const {

    if (!compiled->headBones.empty()) context.invalidateBonePivots();
    for (auto const& name : compiled->headBones) {
        auto initial = compiled->initialRotations.find(name);
        Triple rotation = initial ? *initial : Triple{};
        if (auto found = authored.find(name); found != authored.end())
            for (std::size_t axis = 0; axis < rotation.size(); ++axis) rotation[axis] += found->second.rotation[axis];
        auto& completed = context.boneChannels.try_emplace(name, MolangContext::BoneChannels{rotation}).first->second;
        completed.rotation[0] = rotation[0];
        completed.rotation[1] = rotation[1];
    }
}
void AnimationSampler::finishPose(Pose& result, MolangContext& context, bool codedHead) const {

    double pitch = -context.read("ysm.head_pitch").number();
    double yaw = -context.read("ysm.head_yaw").number();
    if (codedHead) for (auto const& name : compiled->headBones) {
        result[name].rotation[0] += pitch;
        result[name].rotation[1] += yaw;
        result[name].driven[1] = true;
    }

    if (!result.empty()) context.invalidateBonePivots();
    auto const& initialRotations = compiled->initialRotations;
    std::size_t base = 0;
    auto output = context.boneChannels.begin();
    bool dense = result.size() >= initialRotations.size() / 4
        && result.size() >= context.boneChannels.size() / 4;
    for (auto const& [name, pose] : result) {
        auto rotation = pose.rotation;
        if (dense) {
            while (base < initialRotations.size() && initialRotations.names[base] < name) ++base;
        } else base = initialRotations.indexOf(name);
        if (base < initialRotations.size() && initialRotations.names[base] == name)
            for (std::size_t axis = 0; axis < rotation.size(); ++axis) rotation[axis] += initialRotations.rotations[base][axis];
        if (dense) {
            while (output != context.boneChannels.end() && output->first < name) ++output;
            if (output == context.boneChannels.end() || output->first != name)
                output = context.boneChannels.try_emplace(output, name);
            (output++)->second = {rotation, pose.scale, pose.position};
        } else context.boneChannels[name] = {rotation, pose.scale, pose.position};
    }
}
void AnimationSampler::resetUndriven(Pose& pose, double time, BonePoseHistory& history, double resetSeconds) const {
    history.apply(pose, time, compiled->initialRotations, resetSeconds);
}
Json AnimationSampler::report(Pose const& pose) {
    Json result = Json::object();
    for (auto const& [bone, value] : pose) result[bone] = Json{{"position", value.position}, {"rotation", value.rotation}, {"scale", value.scale}};
    return result;
}
}
