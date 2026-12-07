#pragma once

#include "ModelTypes.h"
#include <string>

namespace ysm::ui {

inline std::string str(Json const& object, char const* key, std::string fallback = {}) {
    auto it = object.find(key);
    return it != object.end() && it->is_string() ? it->get<std::string>() : fallback;
}

inline Json const& props(Json const& descriptor) {
    static Json const empty = Json::object();
    auto it = descriptor.find("properties");
    return it != descriptor.end() && it->is_object() ? *it : empty;
}

inline Json const& buttons(Json const& descriptor) {
    static Json const empty = Json::array();
    auto const& info = props(descriptor);
    auto it = info.find("extra_animation_buttons");
    return it != info.end() && it->is_array() ? *it : empty;
}
}
