#pragma once
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <random>
#include <stdexcept>
#include <string_view>

namespace ysm {

inline std::int32_t javaRandomInt(double value) {
    if (std::isnan(value)) return 0;
    return static_cast<std::int32_t>(std::clamp(value,
        double(std::numeric_limits<std::int32_t>::min()), double(std::numeric_limits<std::int32_t>::max())));
}

inline double evaluateJavaRandom(std::string_view fn, double a, double b, double c, std::mt19937& random) {
    auto unit = [&] { return std::ldexp(static_cast<float>(random() >> 8), -24); };
    auto bounds = [](float x, float y) { return std::pair{std::min(x, y), std::max(x, y)}; };
    auto [lo, hi] = bounds(static_cast<float>(a), static_cast<float>(b));
    if (fn == "random") {
        if (lo == hi) return lo;
        auto const width = hi - lo;
        auto const draw = unit();
        return std::isfinite(width) ? lo + draw * width : static_cast<float>(lo + draw * (double(hi) - lo));
    }
    if (fn == "random_integer" || fn == "randomi") {
        auto const lower = javaRandomInt(lo), upper = javaRandomInt(hi);
        if (lower == upper) return static_cast<float>(lower);
        return static_cast<float>(std::uniform_int_distribution<std::int32_t>(lower, upper - 1)(random));
    }
    bool const integer = fn == "die_roll_integer" || fn == "rolli";
    double const count = static_cast<float>(a);
    auto const rolls = javaRandomInt(integer ? std::floor(count + 0.5) : count);
    if (rolls <= 0) return 0;

    constexpr int MaxRollsPerCall = 4096;
    if (rolls > MaxRollsPerCall) throw std::runtime_error("Molang dice roll limit exceeded");
    auto const [min, max] = bounds(static_cast<float>(b), static_cast<float>(c));
    if (!integer) {
        float total = 0;
        for (int i = 0; i < rolls; ++i) total += min + unit() * (max - min);
        return std::isfinite(total) ? total : 0;
    }
    auto const lower = javaRandomInt(min), upper = javaRandomInt(max);
    auto const width = std::int64_t(upper) - lower;
    if (width <= 0 || width > std::numeric_limits<std::int32_t>::max()) return 0;
    std::uniform_int_distribution<std::int32_t> draw(lower, upper - 1);
    std::uint32_t total = 0;
    for (int i = 0; i < rolls; ++i) total += static_cast<std::uint32_t>(draw(random));
    return static_cast<float>(std::bit_cast<std::int32_t>(total));
}
}
