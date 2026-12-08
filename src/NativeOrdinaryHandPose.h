#pragma once
#include "HandSlotBinding.h"
#include <utility>

class Item;

namespace ysm {

struct NativeOrdinaryHandPose {
    static inline thread_local NativeOrdinaryHandPose* current = nullptr;
    Item const* item;
    OrdinaryHandModel kind;
    glm::mat4 matrix;
    bool portrait = false;
    bool keepNativeDisplay = false;

    class Scope {
        NativeOrdinaryHandPose* previous;
    public:
        explicit Scope(NativeOrdinaryHandPose* pose) : previous(std::exchange(current, pose)) {}
        ~Scope() { current = previous; }
        Scope(Scope const&) = delete;
        Scope& operator=(Scope const&) = delete;
        NativeOrdinaryHandPose* suspended() const { return previous; }
    };
};
}
