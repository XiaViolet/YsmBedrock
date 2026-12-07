#include "mod/ModCore.h"
#include "mod/RenderSupport.h"

namespace ysm {

void Mod::applyInputSettings() {
    auto bind = [&](char const* key, KeyAction action) {
        auto fallback = KeyBindings::defaultChord(action);
        Json stored = uiSettings.value(key, Json(fallback.text()));
        auto chord = stored.is_string() ? KeyChord::parse(stored.get<std::string>()) : std::nullopt;
        input.keys.bind(action, chord ? *chord : fallback);
    };
    bind("key_model_menu", KeyAction::ModelMenu);
    bind("key_roulette", KeyAction::Roulette);
    tacz::configure(uiSettings.value("tacz_compat", true), uiSettings.value("tacz_clips", true),
        uiSettings.value("tacz_arm_pose", true));
}

}
