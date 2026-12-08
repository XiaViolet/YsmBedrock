#pragma once
#include "ModelPack.h"
#include "ConditionalClips.h"
#include "ArmorCondition.h"
#include "Molang.h"
#include <algorithm>
#include <array>
#include <map>
#include <memory>
#include <optional>
#include <cstdint>
#include <string_view>

namespace ysm {
using Triple = std::array<double, 3>;
Triple sourceRotationLerp(Triple const& begin, Triple const& end, Triple const& initial, double progress);
struct BonePose {
    Triple position{};
    Triple rotation{};
    Triple scale{1, 1, 1};
    std::array<bool, 3> driven{};
};
using Pose = std::map<std::string, BonePose>;

using ClipPose = std::vector<std::pair<std::string const*, BonePose>>;

struct InitialRotationTable {
    std::vector<std::string> names;
    std::vector<Triple> rotations;
    std::size_t size() const { return names.size(); }
    bool empty() const { return names.empty(); }

    std::size_t indexOf(std::string_view name) const {
        auto found = std::lower_bound(names.begin(), names.end(), name,
            [](std::string const& entry, std::string_view wanted) { return std::string_view(entry) < wanted; });
        auto index = static_cast<std::size_t>(found - names.begin());
        return index < names.size() && std::string_view(names[index]) == name ? index : names.size();
    }
    Triple const* find(std::string_view name) const {
        auto index = indexOf(name);
        return index < names.size() ? &rotations[index] : nullptr;
    }
};
class BonePoseHistory {
    struct Snapshot {
        BonePose origin;
        std::array<double, 3> updated{-1, -1, -1};
        std::array<bool, 3> active{};
    };
    std::map<std::string, Snapshot> snapshots;
    double lastTime = -1;
public:
    void apply(Pose& pose, double time, InitialRotationTable const& initialRotations,
        double resetSeconds = 3.0 / 20.0);
    void reset() { snapshots.clear(); lastTime = -1; }
};
enum class AnimationLoop { Authored, Loop, Once, Hold };
struct AnimationEventPosition {
    std::uint64_t cycle = 0;
    double clock = 0;

    std::optional<std::uint64_t> instructionCycle = {};
};
struct AnimationLayer {
    std::string name;
    double time = 0;
    bool additiveRotation = false;
    std::string timelineId;
    bool restart = false;
    bool apply = true;
    bool emitEvents = true;
    bool finishEvents = false;
    AnimationLoop loop = AnimationLoop::Authored;
    std::optional<AnimationEventPosition> eventPosition = {};
    bool seekOnStart = false, skipPastEvents = false;
};
struct AnimationClipInfo { double length; bool loop, hold; bool explicitOnce = false; };
struct AnimationTimelineCursor {
    std::string animation;
    AnimationLoop loop = AnimationLoop::Authored;
    double time = -1;
    std::uint64_t cycle = 0;
    std::size_t next = 0;
    std::uint64_t soundCycle = 0;
    std::size_t nextSound = 0;
    bool ownsSounds = false;
};
struct AnimationEvaluation {
    static constexpr std::size_t InstructionStepsPerFrame = 600000;
    MolangContext expressions;
    std::map<std::string, AnimationTimelineCursor> timelineCursors;
    template<class Match> void retireTimelines(Match match) {
        std::erase_if(timelineCursors, [&](auto const& entry) {
            if (!match(entry)) return false;
            if (entry.second.ownsSounds) expressions.emitSound({entry.first, {}});
            return true;
        });
    }
    std::size_t remainingTimelineEvents = 4096;
    std::size_t remainingInstructionSteps = InstructionStepsPerFrame;
    std::string activeBase;
    double lastTime = -1;
    BonePoseHistory poseHistory;
    bool functionsInitialized = false;
};
class AnimationSampler {
    struct VectorExpression {
        std::array<MolangProgram, 3> values;
        bool uniform = false;
        bool finiteLiterals = false;
        Triple sample(MolangContext& context, MolangValue& input, Triple const& current, double fallback) const;
    };
    struct Key { double time; VectorExpression pre, post; bool curved; };
    struct Track {
        std::vector<Key> keys;

        std::vector<double> times;
        Triple sample(double time, MolangContext& context, MolangValue& input, Triple const& current, double fallback) const;
    };
    struct Channels { std::array<std::optional<Track>, 3> values; };
    struct Event { double time; std::vector<MolangProgram> programs; };

    struct ScheduledEvent { double time, local; std::size_t layer; std::uint64_t cycle; Event const* event; };
    struct Clip {
        double length = 0;
        bool loop = false, hold = false, explicitOnce = false;

        std::vector<std::pair<std::string, Channels>> bones;
        std::vector<Event> events;
        std::vector<std::pair<double, std::string>> sounds;
        std::optional<MolangProgram> weight;
    };
public:

    struct Compiled {
        std::map<std::string, Clip, std::less<>> clips;
        ConditionalClips conditions;

        ArmorCondition armorConditions;
        std::set<std::string> headBones;
        InitialRotationTable initialRotations;
        std::shared_ptr<MolangContext::BoneRig const> boneRig;
        BoneVisuals initialVisuals;
        std::size_t unsupported = 0;
        std::vector<std::string> diagnostics;
        std::shared_ptr<MolangFunctionLibrary const> functions;
        bool controllerActions = false;
        std::set<std::string> roamingNames;
        bool legacyMolang = false;

        std::uint64_t identity = 0;
    };

    struct ClipLookup {
        std::uint64_t identity = 0;
        std::string name;
        Clip const* clip = nullptr;
    };
private:
    std::shared_ptr<Compiled const> compiled;
    static std::shared_ptr<Compiled const> compile(Json const& document, Json const& geometry);
    Clip const* findClip(std::string const& name) const;
    void layer(Pose& pose, std::string const& name, double time, MolangContext& context, bool additiveRotation, AnimationLoop loop) const;
public:
    explicit AnimationSampler(Json const& document, Json const& geometry = Json());
    Pose sample(std::string const& state, double time) const;
    Pose sample(std::string const& state, double stateTime, double parallelTime, AnimationEvaluation& evaluation,
        std::span<AnimationLayer const> overlays = {}) const;
    static void beginFrame(double time, AnimationEvaluation& evaluation);
    void bindFunctions(AnimationEvaluation& evaluation) const;
    std::shared_ptr<MolangFunctionLibrary const> functionLibrary() const { return compiled->functions; }
    bool needsControllerActions() const { return compiled->controllerActions; }
    BoneVisuals const& declaredVisuals() const { return compiled->initialVisuals; }

    bool sharesCompiledProgramsWith(AnimationSampler const& other) const { return compiled == other.compiled; }
    std::set<std::string> roamingFields(bool firstPerson = false) const;
    static std::uint64_t advanceCycle(std::uint64_t current, double loops, MolangContext& context);
    void applyLayers(Pose& pose, std::span<AnimationLayer const> layers, double time, AnimationEvaluation& evaluation) const;
    void advanceEvents(std::span<AnimationLayer const> layers, double time, AnimationEvaluation& evaluation) const;
    void sampleClip(Pose& pose, AnimationLayer const& selected, MolangContext& context) const;
    void sampleRawClip(ClipPose& sampled, Pose const& lower, std::string const& name,
        double time, MolangContext& context, bool transitionEntry = false) const;
    double blendWeight(std::string const& name, double time, MolangContext& context) const;
    Triple blendRotation(std::string const& bone, Triple const& begin, Triple const& end, double progress) const {
        auto found = compiled->initialRotations.find(bone);
        return sourceRotationLerp(begin, end, found ? *found : Triple{}, progress);
    }
    void finishPose(Pose& pose, MolangContext& context, bool codedHead = true) const;
    void recoverHeadPose(Pose const& authored, MolangContext& context) const;
    ConditionalClips const& conditionalClips() const { return compiled->conditions; }
    ArmorCondition const& armorCondition() const { return compiled->armorConditions; }
    void resetUndriven(Pose& pose, double time, BonePoseHistory& history, double resetSeconds = 3.0 / 20.0) const;
    std::optional<AnimationClipInfo> clipInfo(std::string const& name, AnimationLoop loop = AnimationLoop::Authored) const;
    std::size_t compiledTrackBytes() const;
    bool hasClip(std::string const& name) const { return compiled->clips.contains(name); }
    bool hasClipPrefix(std::string_view prefix) const {
        auto found = compiled->clips.lower_bound(prefix);
        return found != compiled->clips.end() && found->first.starts_with(prefix);
    }
    bool hasNonemptyClip(std::string const& name) const;
    std::size_t unsupportedChannels() const { return compiled->unsupported; }
    std::size_t compileFailures() const { return compiled->unsupported + compiled->functions->compileDiagnostics().size(); }
    std::vector<std::string> const& compileDiagnostics() const { return compiled->diagnostics; }
    static std::string normalized(std::string name);
    static Json report(Pose const& pose);
};
}
