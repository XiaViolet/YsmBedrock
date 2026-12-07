#include "molang/MolangInternal.h"
#include "JavaRandomMath.h"

#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string>

namespace ysm {
namespace {

static float legacyTableTrig(float degrees, bool cosine) {
    static const auto sines = [] {
        std::vector<float> table(65536);
        for (std::size_t i = 0; i < table.size(); ++i)
            table[i] = static_cast<float>(std::sin(static_cast<double>(i) * 2.0 * std::numbers::pi / 65536.0));
        return table;
    }();
    float radians = degrees / 180.0f * std::numbers::pi_v<float>;
    float position = radians * 10430.378f;
    if (cosine) position += 16384.0f;

    if (!(position > static_cast<float>(std::numeric_limits<std::int32_t>::min()))) return sines.front();
    if (position >= static_cast<float>(std::numeric_limits<std::int32_t>::max())) return sines.back();
    return sines[static_cast<std::uint32_t>(static_cast<std::int32_t>(position)) & 65535u];
}
}

MolangValue evaluateSourceMath(SourceMath op, std::string const& name, std::span<MolangValue const> args, bool legacyMolang) {
    std::array<float, 3> values{};
    for (std::size_t i = 0; i < args.size(); ++i) {
        values[i] = static_cast<float>(args[i].number());
        if (!std::isfinite(values[i])) throw std::runtime_error("Non-finite math argument: " + name);
    }
    auto a = values[0], b = values[1], c = values[2];
    auto minimum = [](float x, float y) {
        if (x == 0 && y == 0) return std::signbit(x) || std::signbit(y) ? -0.0f : 0.0f;
        return std::min(x, y);
    };
    auto maximum = [](float x, float y) {
        if (x == 0 && y == 0) return std::signbit(x) && std::signbit(y) ? -0.0f : 0.0f;
        return std::max(x, y);
    };
    float result = 0;
    if (legacyMolang && op == SourceMath::Sqrt && a < 0) return MolangValue::legacyNaN();
    if (op == SourceMath::Abs) result = std::abs(a);
    else if (op == SourceMath::Clamp) result = minimum(maximum(a, b), c);
    else if (op == SourceMath::Cos) result = legacyMolang ? legacyTableTrig(a, true)
        : static_cast<float>(std::cos(static_cast<double>(a) / 180.0 * std::numbers::pi));
    else if (op == SourceMath::Exp) result = static_cast<float>(std::exp(static_cast<double>(a)));
    else if (op == SourceMath::Floor) result = std::floor(a);
    else if (op == SourceMath::Lerp) { float delta = b - a; float product = delta * c; result = a + product; }
    else if (op == SourceMath::Max) result = maximum(a, b);
    else if (op == SourceMath::Min) result = minimum(a, b);
    else if (op == SourceMath::Mod) result = std::fmod(a, b);
    else if (op == SourceMath::Pow) result = static_cast<float>(std::pow(static_cast<double>(a), static_cast<double>(b)));
    else if (op == SourceMath::Round) result = static_cast<float>(std::clamp(std::floor(static_cast<double>(a) + 0.5),
        static_cast<double>(std::numeric_limits<int>::min()), static_cast<double>(std::numeric_limits<int>::max())));
    else if (op == SourceMath::Sin) result = legacyMolang ? legacyTableTrig(a, false)
        : static_cast<float>(std::sin(static_cast<double>(a) / 180.0 * std::numbers::pi));
    else if (op == SourceMath::Sqrt) result = a < 0 ? 0.0f : static_cast<float>(std::sqrt(static_cast<double>(a)));
    else {
        result = std::fmod(a, 360.0f);
        if (result >= 180) result -= 360;
        else if (result < -180) result += 360;
    }
    if (!std::isfinite(result)) throw std::runtime_error("Non-finite math result: " + name);
    return static_cast<double>(result);
}

MolangValue callMathBuiltin(MolangContext& context, std::string const& name, std::span<MolangValue const> args) {
    if (!name.starts_with("math.")) {
        if (args.empty()) return context.read(name);
        context.diagnose("Unbound function: " + name);
        return {};
    }
    auto fn = name.substr(5);
    auto angle = [](double a) { return a - std::floor((a + 180) / 360) * 360; };
    if (auto op = sourceMathOperation(name); op != SourceMath::None) {
        requireArgumentCount(name, args, builtinSignature(name)->minimum);
        return evaluateSourceMath(op, name, args, context.legacyMolang);
    }
    constexpr double Degrees = std::numbers::pi / 180;
    if (fn == "pi") { requireArgumentCount(name, args, 0); return std::numbers::pi; }
    if (fn == "tan") { requireArgumentCount(name, args, 1); return std::tan(argumentNumber(args, 0) * Degrees); }

    double inverseUnit = context.legacyMolang ? 1.0 : Degrees;
    if (fn == "asin" || fn == "acos") {
        requireArgumentCount(name, args, 1);
        auto input = argumentNumber(args, 0);
        if (context.legacyMolang && std::abs(input) > 1) return MolangValue::legacyNaN();
        return (fn == "asin" ? std::asin(input) : std::acos(input)) / inverseUnit;
    }
    if (fn == "atan") { requireArgumentCount(name, args, 1); return std::atan(argumentNumber(args, 0)) / inverseUnit; }
    if (fn == "atan2") { requireArgumentCount(name, args, 2); return std::atan2(argumentNumber(args, 0), argumentNumber(args, 1)) / inverseUnit; }
    if (fn == "ceil") { requireArgumentCount(name, args, 1); return std::ceil(argumentNumber(args, 0)); }
    if (fn == "trunc") { requireArgumentCount(name, args, 1); return std::trunc(argumentNumber(args, 0)); }
    if (fn == "ln") { requireArgumentCount(name, args, 1); return std::log(argumentNumber(args, 0)); }
    if (fn == "lerprotate" || fn == "lerp_rotate") { requireArgumentCount(name, args, 3); return argumentNumber(args, 0) + angle(argumentNumber(args, 1) - argumentNumber(args, 0)) * std::clamp(argumentNumber(args, 2), 0.0, 1.0); }
    if (fn == "hermite_blend") { requireArgumentCount(name, args, 1); double t = std::clamp(argumentNumber(args, 0), 0.0, 1.0); return t * t * (3 - 2 * t); }

    auto info = builtinInfo(name);
    if (info && info->javaRandom) {
        if (args.size() < info->signature.minimum || args.size() > info->signature.maximum)
            throw std::runtime_error("Invalid argument count for " + name);
        return evaluateJavaRandom(fn, argumentNumber(args, 0), argumentNumber(args, 1),
            args.size() == 3 ? argumentNumber(args, 2) : 0., context.random);
    }
    throw std::runtime_error("Unknown math function: " + name);
}
}
