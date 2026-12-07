#pragma once

#include "ModelLocalization.h"
#include "ui/UiJson.h"
#include "ui/UiScene.h"
#include <string>
#include <vector>

namespace ysm::ui {

inline constexpr std::size_t wheelSlots = 8;
inline constexpr std::size_t maxWheelDepth = 5;

struct WheelEntry {
    std::string key, label, description, form;
};

inline std::vector<WheelEntry> wheelEntries(UiSnapshot const& data, std::string const& category) {
    auto const& properties = props(data.descriptor);
    auto list = properties.value("extra_animation", Json::object());
    if (!category.empty()) {
        for (auto const& group : properties.value("extra_animation_classify", Json::array())) {
            if (str(group, "id") == category) {
                list = group.value("extra_animation", Json::object());
                break;
            }
        }
    }
    std::vector<WheelEntry> result;
    if (list.is_object()) {
        for (auto const& [key, label] : list.items()) {
            if (!label.is_string()) continue;
            std::string text = label.get<std::string>();
            std::string form;
            if (text.starts_with('#')) {
                for (auto const& button : buttons(data.descriptor)) {
                    if (str(button, "id") == text.substr(1)) {
                        form = str(button, "id");
                        text = str(button, "name", key);
                        break;
                    }
                }
            }
            auto translationKey = "properties.extra_animation." + key;
            result.push_back({key,
                localizedEmote(data.descriptor, data.language, data.locale, key, std::move(text)),
                localizedModelText(data.language, data.locale, translationKey + ".desc", {}),
                form});
        }
    }
    return result;
}
}
