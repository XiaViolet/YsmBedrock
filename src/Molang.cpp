#include "Molang.h"
#include "molang/MolangInternal.h"

#include <algorithm>
#include <cctype>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace ysm {

MolangProgram::MolangProgram(double value) : literalValue(value) {}
MolangProgram::MolangProgram(std::string const& source, MolangDialect dialect) : MolangProgram(source, dialect, false) {}

MolangValue MolangProgram::evaluate(MolangContext& context) const {
    try {
        return invoke(context);
    } catch (std::exception const& error) {
        context.recordFailure(error);
        return 0.0;
    }
}
MolangValue MolangProgram::evaluate(MolangContext& context, MolangValue const& arguments) const {
    try { return invoke(context, arguments); }
    catch (std::exception const& error) { context.recordFailure(error); return 0.0; }
}

bool MolangProgram::hasControllerActions() const {
    return impl && std::any_of(impl->nodes.begin(), impl->nodes.end(), [](auto const& node) {
        return node.kind == MolangKind::Call && node.action;
    });
}
bool MolangProgram::hasBoneVisualActions() const {
    return impl && std::any_of(impl->nodes.begin(), impl->nodes.end(), [](auto const& node) {
        return node.kind == MolangKind::Call && (node.text == "ysm.bone_color"
            || node.text == "ysm.bone_transparency" || node.text == "ysm.bone_glow");
    });
}
bool MolangProgram::hasBoneTransparency() const {
    return impl && std::any_of(impl->nodes.begin(), impl->nodes.end(), [](auto const& node) {
        return node.kind == MolangKind::Call && node.text == "ysm.bone_transparency";
    });
}
std::set<std::string> MolangProgram::assignedModelVariables() const {
    std::set<std::string> fields;
    if (impl) for (auto const& node : impl->nodes) {
        if (node.kind != MolangKind::Assign) continue;
        auto const& target = impl->nodes[node.children.front()];
        if (target.kind == MolangKind::Variable && target.text.starts_with("variable.")
            && !target.text.starts_with(roamingPrefix)) fields.insert(target.text);
    }
    return fields;
}
std::set<std::string> MolangProgram::roamingFields() const {
    std::set<std::string> fields;
    if (!impl) return fields;
    for (auto const& node : impl->nodes)
        if (node.kind == MolangKind::Variable && node.text.starts_with(roamingPrefix))
            fields.insert(node.text.substr(roamingPrefix.size()));
    return fields;
}

MolangFunctionLibrary::MolangFunctionLibrary(std::vector<std::pair<std::string, std::string>> const& sources) {
    if (sources.size() > 4096) throw std::runtime_error("Too many Molang function files");
    std::size_t bytes = 0;
    for (auto const& [rawName, source] : sources) {
        bytes += source.size();
        if (bytes > 16 * 1024 * 1024) throw std::runtime_error("Molang function library budget exceeded");
        auto name = rawName;
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        auto separator = name.find('@');
        MolangProgram program;
        try { program = MolangProgram(source, MolangDialect::Strict, true); }
        catch (std::exception const& error) { diagnostics.push_back("Function " + rawName + ": " + error.what()); }
        if (separator != 0) {
            auto callable = name.substr(0, separator);
            if (!callables.emplace(callable, program).second) throw std::runtime_error("Duplicate Molang function: " + callable);
        }
        if (separator != std::string::npos) {
            auto event = name.substr(separator + 1);
            bool coded = event.find("_ctrl_") != std::string::npos && event.find("_ctrl_") > 0
                && !event.ends_with("_ctrl_") && std::all_of(event.begin(), event.end(), [](unsigned char c) {
                    return std::islower(c) || std::isdigit(c) || c == '_'; });
            if (event == "player_init" || event == "player_update" || event == "sync" || event == "defer" || coded)
                handlers[event].push_back(program);
            else diagnostics.push_back("Unknown Molang event: " + event);
        }
    }
}
MolangValue MolangFunctionLibrary::call(std::string_view name, MolangContext& context, std::span<MolangValue const> arguments) const {
    auto found = callables.find(name);
    if (found == callables.end()) return {};
    return found->second.invoke(context, MolangValue(std::vector<MolangValue>(arguments.begin(), arguments.end())));
}
std::span<MolangProgram const> MolangFunctionLibrary::events(std::string const& name) const {
    auto found = handlers.find(name);
    return found == handlers.end() ? std::span<MolangProgram const>{} : std::span<MolangProgram const>(found->second);
}
std::vector<std::string> MolangFunctionLibrary::eventNames() const {
    std::vector<std::string> names;
    for (auto const& [name, programs] : handlers) names.push_back(name);
    return names;
}
std::set<std::string> MolangFunctionLibrary::roamingFields(bool firstPerson) const {
    std::set<std::string> fields;
    auto include = [&](MolangProgram const& program) {
        auto names = program.roamingFields();
        fields.insert(names.begin(), names.end());
    };
    for (auto const& [name, program] : callables) include(program);
    for (auto const& [name, programs] : handlers) {
        if (firstPerson && name != "defer" && name.find("_ctrl_") == std::string::npos) continue;
        for (auto const& program : programs) include(program);
    }
    return fields;
}
}
