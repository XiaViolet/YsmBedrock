#pragma once

#include <nlohmann/json.hpp>
#include <string_view>

namespace ysm {
using Json = nlohmann::ordered_json;

enum class ReplacedModelKind { Vehicle, Projectile };
inline std::string_view replacedModelKindName(ReplacedModelKind kind) {
    return kind == ReplacedModelKind::Vehicle ? "vehicle" : "projectile";
}
}
