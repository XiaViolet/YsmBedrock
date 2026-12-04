#pragma once

#include "NativeAddonHands.h"
#include "NativeEquipmentEvaluation.h"
#include <string_view>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <mutex>

// Used only by the compare build. Each pair sees the same evaluated actor pose.
namespace ysm::equipment_ab {
using Clock = std::chrono::steady_clock;

inline double difference(glm::vec3 const& a, glm::vec3 const& b) {
    auto delta = glm::abs(a - b);
    if (!std::isfinite(delta.x) || !std::isfinite(delta.y) || !std::isfinite(delta.z)) return 1e10;
    return std::max({delta.x, delta.y, delta.z});
}

inline double difference(AddonEquipmentPose const& a, AddonEquipmentPose const& b) {
    if (a.nativeFrames != b.nativeFrames) return 1e10;
    double maximum = 0;
    for (unsigned side = 0; side < 2; ++side) {
        auto compare = [&](AddonLimbPose const& x, AddonLimbPose const& y) {
            if (x.driven != y.driven) return 1e10;
            return std::max(difference(x.position, y.position), difference(x.rotation, y.rotation));
        };
        maximum = std::max({maximum, compare(a.shoulders[side], b.shoulders[side]),
            compare(a.wrists[side], b.wrists[side])});
    }
    return maximum;
}

inline std::array<float, 6> sample(glm::vec3 const& v) { return {v.x, v.y, v.z}; }
inline double difference(unsigned a, unsigned b) { return a == b ? 0. : 1.; }
inline std::array<float, 6> sample(unsigned mask) { return {static_cast<float>(mask)}; }
inline std::array<float, 6> sample(AddonEquipmentPose const& pose) {
    auto const& r = pose.shoulders[0].rotation;
    auto const& l = pose.shoulders[1].rotation;
    return {r.x,r.y,r.z,l.x,l.y,l.z};
}

struct Trace {
    std::mutex mutex;
    std::FILE* stream = std::fopen("mods/YsmBedrock/equipment-ab.csv", "w");
    unsigned rows{};
    Trace() {
        if (stream) std::fputs("epoch_ms,route,legacy_ns,native_ns,legacy_present,native_present,max_error,native_first,x,y,z,left_x,left_y,left_z,observer_ns,states,clips,old_mask\n", stream);
    }
    ~Trace() { if (stream) std::fclose(stream); }
};
inline Trace& output() {
    static Trace trace;
    return trace;
}
template<class Legacy, class Native>
auto measure(char const* route, Legacy legacy, Native native) {
    static thread_local bool nativeFirst = false;
    nativeFirst = !nativeFirst;
    auto begin = Clock::now();
    auto a = nativeFirst ? native() : legacy();
    auto middle = Clock::now();
    auto b = nativeFirst ? legacy() : native();
    auto end = Clock::now();
    auto const& old = nativeFirst ? b : a;
    auto const& next = nativeFirst ? a : b;
    auto ns = [](auto duration) { return std::chrono::duration_cast<std::chrono::nanoseconds>(duration).count(); };
    double error = old.has_value() != next.has_value() ? 1e10 : old ? difference(*old, *next) : 0.;
    const auto v = next ? sample(*next) : std::array<float,6>{};
    auto& trace = output();
    std::lock_guard lock(trace.mutex);
    if (trace.stream) {
        auto epoch = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        auto first = ns(middle-begin), second = ns(end-middle);
        bool isMask = std::string_view(route) == "controller_mask";
        auto work = isMask ? lastEquipmentObservation() : EquipmentObservationCost{};
        auto oldMask = isMask && old ? static_cast<unsigned>(sample(*old)[0]) : 0u;
        std::fprintf(trace.stream, "%lld,%s,%lld,%lld,%d,%d,%.9g,%d,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%lld,%u,%u,%u\n",
            static_cast<long long>(epoch), route, static_cast<long long>(nativeFirst ? second : first),
            static_cast<long long>(nativeFirst ? first : second), (int)old.has_value(), (int)next.has_value(),
            error, (int)nativeFirst, v[0],v[1],v[2],v[3],v[4],v[5],work.ns,work.states,work.clips,oldMask);
        if (++trace.rows % 128 == 0) std::fflush(trace.stream);
    }
    return next;
}
}
