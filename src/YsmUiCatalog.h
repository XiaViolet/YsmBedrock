#pragma once
#include "ModelLocalization.h"
#include "YsmUi.h"
#include <algorithm>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace ysm::ui_catalog {

inline std::string foldAscii(std::string_view text) {
    std::string folded(text);
    for (auto& c : folded) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
    return folded;
}

inline std::string displayId(std::string const& source) {
    auto name = source.substr(source.find_last_of("/\\") + 1);
    auto dot = name.find_last_of('.');
    if (dot != std::string::npos && dot != 0) {
        auto extension = foldAscii(std::string_view(name).substr(dot));
        if (extension == ".zip" || extension == ".7z" || extension == ".ysm" || extension == ".mxc") name.resize(dot);
    }
    return name;
}

struct Query {
    std::string needle;
    bool authorOnly = false;

    bool packOnly = false;

    explicit Query(std::string_view text) {
        constexpr std::string_view whitespace = " \t\r\n\f\v";
        auto first = text.find_first_not_of(whitespace);
        if (first == std::string_view::npos) return;
        needle = foldAscii(text.substr(first, text.find_last_not_of(whitespace) - first + 1));
        authorOnly = needle.starts_with('@');
        packOnly = needle.starts_with('#');
        if (authorOnly || packOnly) needle.erase(0, 1);
    }

    bool blank() const { return needle.empty() && !authorOnly && !packOnly; }
    bool matches(std::string_view text) const { return foldAscii(text).find(needle) != std::string::npos; }
};

inline bool matchesAuthor(Query const& query, Json const& row, Json const& metadata,
                          Json const& strings, std::string_view locale) {
    auto const base = metadata.find("authors");
    if (base != metadata.end() && base->is_array()) {
        for (std::size_t i = 0; i < base->size(); ++i) {
            auto key = "metadata.authors." + std::to_string(i) + ".name";
            auto name = localizedModelText(strings, locale, key, textField((*base)[i], "name"));
            if (!name.empty() && query.matches(name)) return true;
        }
    }
    auto first = localizedModelText(strings, locale, "metadata.authors.0.name",
                                    textField(row, "kind") == "server" ? std::string{} : textField(row, "author"));
    if (!first.empty() && query.matches(first)) return true;
    for (auto it = strings.begin(); strings.is_object() && it != strings.end(); ++it) {
        std::string_view key = it.key();
        if (!key.starts_with("metadata.authors.") || !key.ends_with(".name") || !it->is_string()) continue;
        auto const& name = it->get_ref<std::string const&>();
        if (!name.empty() && query.matches(name)) return true;
    }
    return false;
}

struct Card {
    Json const* row;
    std::string source, name;
    bool starred;
};

struct PackEntry {
    std::string path, label;
    std::size_t count = 1;
};

inline std::string catalogPath(std::string source) {
    std::replace(source.begin(), source.end(), '\\', '/');
    return source;
}

inline bool directInPack(std::string const& source, std::string const& current) {
    auto path = catalogPath(source);
    auto slash = path.rfind('/');
    return slash == path.npos ? current.empty() : path.substr(0, slash) == current;
}

// Search includes synthetic ancestors, even when a directory only contains deeper packs.
inline std::vector<PackEntry> childPacks(std::vector<Card> const& cards, std::string const& current, bool allLevels) {
    std::map<std::string, std::size_t> counts;
    auto prefix = current.empty() || allLevels ? std::string{} : current + "/";
    for (auto const& card : cards) {
        auto path = catalogPath(card.source);
        if (!path.starts_with(prefix)) continue;
        for (auto pos = path.find('/', prefix.size()); pos != path.npos; pos = path.find('/', pos + 1)) {
            ++counts[path.substr(0, pos)];
            if (!allLevels) break;
        }
    }
    std::vector<PackEntry> result;
    for (auto const& [path, count] : counts)
        result.push_back({path, path.substr(path.rfind('/') + 1), count});
    return result;
}

inline std::vector<Card> cards(UiSnapshot const& data, std::string const& search, bool favoritesOnly) {
    static Json const empty = Json::object();
    auto const favorites = data.settings.value("favorites", Json::array());
    Query query(search);
    std::vector<Card> result;
    for (auto const& row : data.catalog) {
        auto source = textField(row, "source");
        if (source.empty()) continue;
        bool starred = std::find(favorites.begin(), favorites.end(), source) != favorites.end();
        if (favoritesOnly && !starred) continue;
        auto languages = row.find("languages");
        auto const* candidate = data.browsing && data.browsing->source == source ? data.browsing.get() : nullptr;
        auto const& strings = languages != row.end() ? modelLanguage(*languages, data.locale)
            : candidate ? modelLanguage(candidate->languages, data.locale) : source == data.source ? data.language : empty;
        auto const& descriptor = candidate ? candidate->descriptor : source == data.source ? data.descriptor : empty;
        auto metadata = descriptor.find("metadata");
        auto const& info = metadata != descriptor.end() ? *metadata : empty;
        auto name = localizedModelText(strings, data.locale, "metadata.name", textField(row, "name", source));
        bool failed = textField(row, "status") == "invalid";
        bool match = !query.authorOnly && query.matches(source);
        if (!match && !failed) {
            auto tips = localizedModelText(strings, data.locale, "metadata.tips", textField(info, "tips", textField(row, "tips")));
            match = (!query.authorOnly && (query.matches(name) || query.matches(tips)))
                || matchesAuthor(query, row, info, strings, data.locale);
        }
        if (match)
            result.push_back({&row, std::move(source), std::move(name), starred});
    }
    std::stable_sort(result.begin(), result.end(), [](Card const& a, Card const& b) { return a.source < b.source; });
    return result;
}
}
