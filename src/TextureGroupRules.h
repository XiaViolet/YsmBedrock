#pragma once
#include "PbrChannels.h"
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ysm::textureRules {

inline bool isBlankPath(std::string_view value) {
    return value.find_first_not_of(" \t\r\n\f\v") == std::string_view::npos;
}

inline std::string normalizeDeclaredPath(std::string_view path) {
    std::string normalized(path);
    for (auto& ch : normalized) if (ch == '\\') ch = '/';
    normalized.erase(0, normalized.find_first_not_of('/'));
    while (normalized.size() > 1 && normalized.back() == '/') normalized.pop_back();
    return normalized;
}

inline std::string textureGroupName(std::string_view declaredUvPath) {
    auto normalized = normalizeDeclaredPath(declaredUvPath);
    auto slash = normalized.find_last_of('/');
    std::string name = slash == std::string::npos ? normalized : normalized.substr(slash + 1);
    auto dot = name.find_last_of('.');
    if (dot != std::string::npos) name.resize(dot);
    return name;
}

struct ChannelDeclarations {
    std::string uv;
    std::optional<std::string> normal;
    std::optional<std::string> specular;
};

enum class DeclarationError { None, MissingUv };

inline DeclarationError validateChannelDeclarations(ChannelDeclarations const& declarations) {
    return isBlankPath(declarations.uv) ? DeclarationError::MissingUv : DeclarationError::None;
}

inline bool hasDeclaredChannel(std::optional<std::string> const& channel) {
    return channel.has_value() && !isBlankPath(*channel);
}

struct MergedGroup {
    std::string name;
    std::size_t firstIndex = 0;
    std::size_t finalIndex = 0;
    std::size_t declarations = 0;
};

inline std::vector<MergedGroup> mergeTextureGroups(std::vector<std::string> const& declaredNames) {
    std::vector<MergedGroup> merged;
    std::map<std::string, std::size_t> slots;
    for (std::size_t index = 0; index < declaredNames.size(); ++index) {
        auto const& name = declaredNames[index];
        auto found = slots.find(name);
        if (found != slots.end()) {
            auto& group = merged[found->second];
            group.finalIndex = index;
            ++group.declarations;
            continue;
        }
        slots.emplace(name, merged.size());
        merged.push_back({name, index, index, 1});
    }
    return merged;
}

inline std::ptrdiff_t findTextureGroup(std::vector<std::string> const& groupNames, std::string_view name) {
    for (std::size_t index = 0; index < groupNames.size(); ++index)
        if (groupNames[index] == name) return static_cast<std::ptrdiff_t>(index);
    return -1;
}

struct DefaultTextureChoice {
    std::size_t index = 0;
    bool configured = false;
    bool configuredMatched = false;
};

inline DefaultTextureChoice chooseDefaultTexture(std::vector<std::string> const& groupNames,
    std::string_view configured) {
    DefaultTextureChoice choice;
    choice.configured = !configured.empty();
    auto found = choice.configured ? findTextureGroup(groupNames, configured) : -1;
    choice.configuredMatched = found >= 0;
    choice.index = choice.configuredMatched ? static_cast<std::size_t>(found) : 0;
    return choice;
}

enum class TextureSuffixConvention { None, Normal, Specular, Emissive, Material, MaterialSubsurface, Height };

inline std::string_view textureSuffixConventionName(TextureSuffixConvention convention) {
    switch (convention) {
        case TextureSuffixConvention::Normal: return "_n";
        case TextureSuffixConvention::Specular: return "_s";
        case TextureSuffixConvention::Emissive: return "_e";
        case TextureSuffixConvention::Material: return "_mer";
        case TextureSuffixConvention::MaterialSubsurface: return "_mers";
        case TextureSuffixConvention::Height: return "_height";
        case TextureSuffixConvention::None: break;
    }
    return {};
}

inline TextureSuffixConvention classifyTextureSuffixConvention(std::string_view groupName) {
    struct Entry { std::string_view suffix; TextureSuffixConvention convention; };
    static constexpr Entry conventions[]{
        {"_mers", TextureSuffixConvention::MaterialSubsurface},
        {"_height", TextureSuffixConvention::Height},
        {"_mer", TextureSuffixConvention::Material},
        {"_n", TextureSuffixConvention::Normal},
        {"_s", TextureSuffixConvention::Specular},
        {"_e", TextureSuffixConvention::Emissive},
    };
    for (auto const& entry : conventions)
        if (groupName.size() > entry.suffix.size() && groupName.ends_with(entry.suffix))
            return entry.convention;
    return TextureSuffixConvention::None;
}

struct PbrEncodingDeclaration {
    PbrEncoding encoding = PbrEncoding::OldPbr;
    bool declared = false;
    bool unrecognizedVersion = false;
    std::string declaredFormat;
};

inline std::string_view trimAsciiSpace(std::string_view value) {
    auto begin = value.find_first_not_of(" \t\r\n\f\v");
    if (begin == std::string_view::npos) return {};
    auto end = value.find_last_not_of(" \t\r\n\f\v");
    return value.substr(begin, end - begin + 1);
}

inline PbrEncodingDeclaration parsePbrEncodingDeclaration(std::string_view textureProperties) {
    PbrEncodingDeclaration declaration;

    std::string_view text = textureProperties;
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
    std::size_t offset = 0;
    while (offset <= text.size()) {
        auto end = text.find_first_of("\r\n", offset);
        auto line = text.substr(offset, end == std::string_view::npos ? std::string_view::npos : end - offset);
        offset = end == std::string_view::npos ? text.size() + 1 : end + 1;
        line = trimAsciiSpace(line);
        if (line.empty() || line.front() == '#' || line.front() == '!') continue;
        auto separator = line.find_first_of("=: \t");
        if (separator == std::string_view::npos) continue;
        if (trimAsciiSpace(line.substr(0, separator)) != "format") continue;
        auto valueStart = line.find_first_not_of("=: \t", separator);
        auto value = valueStart == std::string_view::npos ? std::string_view{} : trimAsciiSpace(line.substr(valueStart));
        if (value.empty()) continue;
        declaration.declaredFormat.assign(value);
        declaration.declared = true;
        declaration.encoding = PbrEncoding::OldPbr;
        declaration.unrecognizedVersion = false;
        if (value == "lab-pbr") {
            declaration.encoding = PbrEncoding::LabPbr13;
        } else if (value.starts_with("lab-pbr/")) {

            declaration.encoding = PbrEncoding::LabPbr13;
            declaration.unrecognizedVersion = value.substr(8) != "1.3";
        }
    }
    return declaration;
}
}
