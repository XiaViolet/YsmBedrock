#pragma once
#include <optional>

class Actor;
class AnimationComponent;
class RenderParams;

namespace ysm {
enum EquipmentChannel : unsigned { RightShoulder = 1, LeftShoulder = 2, RightWrist = 4, LeftWrist = 8 };

unsigned evaluatedEquipmentChannels(AnimationComponent& component, RenderParams& params);
#ifdef YSM_COMPARE_EQUIPMENT
struct EquipmentObservationCost { long long ns{}; unsigned states{}, clips{}; };
EquipmentObservationCost lastEquipmentObservation();

// Scope each observation to one actor draw. Nested actors and repeated
// evaluations cannot borrow each other's equipment channels.
struct NativeEquipmentPass {
    static thread_local NativeEquipmentPass* active;
    NativeEquipmentPass* previous;
    Actor* actor;
    AnimationComponent* component;
    RenderParams const* params{};
    unsigned mask{};
    unsigned states{};
    unsigned clips{};
    long long observationNs{};
    explicit NativeEquipmentPass(Actor* actor);
    ~NativeEquipmentPass();
    NativeEquipmentPass(NativeEquipmentPass const&) = delete;
    static NativeEquipmentPass* match(RenderParams& params);
    static std::optional<unsigned> take(RenderParams& params);
};
void installEquipmentEvaluation();
void removeEquipmentEvaluation();
#endif
}
