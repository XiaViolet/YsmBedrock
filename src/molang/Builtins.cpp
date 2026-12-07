#include "molang/MolangInternal.h"

#include <map>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace ysm {
namespace {

std::map<std::string, BuiltinInfo, std::less<>> const& builtinTable() {

    static auto const equipmentSelection = [] {
        MolangCallSignature signature{2, 255};
        signature.stringParameters.set();
        return signature;
    }();
    static auto const blockSelection = [](std::size_t maximum) {
        MolangCallSignature signature{4, maximum};
        signature.stringParameters.set().reset(0).reset(1).reset(2);
        return signature;
    };
    static auto const biomeSelection = [] {
        MolangCallSignature signature{1, 255};
        signature.stringParameters.set();
        return signature;
    }();
    static std::map<std::string, BuiltinInfo, std::less<>> const table{
        {"ysm.defer", {{1, 255}}}, {"ysm.sync", {{0, 16}}}, {"ysm.keyboard", {{1, 255}}}, {"ysm.mod_version", {{1, 1, {0}}}},
        {"ysm.first_order", {{2, 255, {0}}}}, {"ysm.second_order", {{2, 255, {0}}}}, {"ysm.bone_rot", {{1, 1, {0}}}}, {"ysm.bone_scale", {{1, 1, {0}}}},
        {"ysm.bone_pivot_abs", {{1, 1, {0}}}}, {"ysm.bone_pos", {{1, 1, {0}}}}, {"query.position", {{1, 1}}}, {"query.position_delta", {{1, 1}}},
        {"query.rotation_to_camera", {{1, 1}}}, {"query.biome_has_any_tag", {biomeSelection}}, {"query.biome_has_all_tags", {biomeSelection}}, {"ysm.shoot_item_id", {{0, 0}}},
        {"ysm.relative_block_name", {{3, 3}}}, {"query.relative_block_has_any_tag", {blockSelection(255)}}, {"query.relative_block_has_all_tags", {blockSelection(8)}}, {"ysm.relative_block_name_any", {blockSelection(255)}},
        {"query.is_item_name_any", {equipmentSelection}}, {"query.equipped_item_any_tag", {equipmentSelection}}, {"query.equipped_item_all_tags", {equipmentSelection}}, {"ysm.equipped_enchantment_level", {equipmentSelection}},
        {"query.max_durability", {{1, 1, {0}}}}, {"query.remaining_durability", {{1, 1, {0}}}}, {"ysm.bone_color", {{4, 4, {0}}}}, {"ysm.bone_transparency", {{2, 2, {0}}}},
        {"ysm.bone_glow", {{2, 2, {0}}}}, {"ysm.play_sound", {{2, 5, {1}}}}, {"ysm.stop_sound", {{1, 2}}}, {"ysm.stop_all_sounds", {{0, 1}}},
        {"ysm.particle", {{1, 255, {0}}}}, {"ysm.abs_particle", {{1, 255, {0}}}}, {"query.any_animation_finished", {{0, 0}}}, {"query.all_animations_finished", {{0, 0}}},
        {"ctrl.set_animation", {{1, 2, {0}}}}, {"ctrl.set_beginning_transition_length", {{1, 1}}}, {"ctrl.indicate_reload", {{0, 0}}}, {"ctrl.reset", {{0, 0}}},
        {"ctrl.hold", {{2, 3, {0, 1}}}}, {"ctrl.use", {{2, 3, {0, 1}}}}, {"ctrl.swing", {{2, 3, {0, 1}}}}, {"ctrl.armor", {{2, 3, {0, 1}}}},
        {"math.abs", {{1, 1}, SourceMath::Abs}}, {"math.clamp", {{3, 3}, SourceMath::Clamp}}, {"math.cos", {{1, 1}, SourceMath::Cos}}, {"math.exp", {{1, 1}, SourceMath::Exp}},
        {"math.floor", {{1, 1}, SourceMath::Floor}}, {"math.lerp", {{3, 3}, SourceMath::Lerp}}, {"math.max", {{2, 2}, SourceMath::Max}}, {"math.min", {{2, 2}, SourceMath::Min}},
        {"math.mod", {{2, 2}, SourceMath::Mod}}, {"math.pow", {{2, 2}, SourceMath::Pow}}, {"math.round", {{1, 1}, SourceMath::Round}}, {"math.sin", {{1, 1}, SourceMath::Sin}},
        {"math.sqrt", {{1, 1}, SourceMath::Sqrt}}, {"math.min_angle", {{1, 1}, SourceMath::MinAngle}}, {"math.pi", {{0, 0}}}, {"math.tan", {{1, 1}}},
        {"math.asin", {{1, 1}}}, {"math.acos", {{1, 1}}}, {"math.atan", {{1, 1}}}, {"math.atan2", {{2, 2}}},
        {"math.ceil", {{1, 1}}}, {"math.trunc", {{1, 1}}}, {"math.ln", {{1, 1}}}, {"math.lerprotate", {{3, 3}}},
        {"math.lerp_rotate", {{3, 3}}}, {"math.hermite_blend", {{1, 1}}}, {"math.random", {{2, 3}, SourceMath::None, true}}, {"math.random_integer", {{2, 2}, SourceMath::None, true}},
        {"math.randomi", {{2, 2}, SourceMath::None, true}}, {"math.die_roll", {{3, 3}, SourceMath::None, true}}, {"math.roll", {{3, 3}, SourceMath::None, true}}, {"math.die_roll_integer", {{3, 3}, SourceMath::None, true}},
        {"math.rolli", {{3, 3}, SourceMath::None, true}},
    };
    return table;
}
}

BuiltinInfo const* builtinInfo(std::string const& name) {
    auto const& table = builtinTable();
    auto found = table.find(name);
    return found != table.end() ? &found->second : nullptr;
}

MolangCallSignature const* builtinSignature(std::string const& name) {
    auto info = builtinInfo(name);
    return info ? &info->signature : nullptr;
}

SourceMath sourceMathOperation(std::string_view name) {
    if (!name.starts_with("math.")) return SourceMath::None;
    auto const& table = builtinTable();
    auto found = table.find(std::string(name));
    return found != table.end() ? found->second.math : SourceMath::None;
}

void requireArgumentCount(std::string const& name, std::span<MolangValue const> arguments, std::size_t count) {
    if (arguments.size() != count) throw std::runtime_error("Wrong argument count: " + name);
}

double argumentNumber(std::span<MolangValue const> arguments, std::size_t index) {
    return index < arguments.size() ? arguments[index].number() : 0.0;
}
}
