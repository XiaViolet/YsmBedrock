#pragma once
#include <array>
#include <cctype>
#include <cstddef>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>

namespace ysm {
enum class KeyAction { None, ModelMenu, Roulette };

namespace keybind {
struct NamedKey {
    int code;
    char const* token;
    char const* name;
};
// Tokens that are not a single letter or digit. "+" stays out: it is the
// modifier separator, so a chord could not express that key unambiguously.
inline constexpr NamedKey kNamedKeys[] = {
    {8, "backspace", "Backspace"}, {9, "tab", "Tab"}, {13, "enter", "Enter"}, {27, "esc", "Esc"},
    {32, "space", "Space"}, {33, "pageup", "Page Up"}, {34, "pagedown", "Page Down"}, {35, "end", "End"},
    {36, "home", "Home"}, {37, "left", "Left"}, {38, "up", "Up"}, {39, "right", "Right"}, {40, "down", "Down"},
    {45, "insert", "Insert"}, {46, "delete", "Delete"}, {106, "numpadmul", "Num *"}, {107, "numpadadd", "Num +"},
    {109, "numpadsub", "Num -"}, {110, "numpaddecimal", "Num ."}, {111, "numpaddiv", "Num /"},
    {186, ";", ";"}, {188, ",", ","}, {189, "-", "-"}, {190, ".", "."}, {191, "/", "/"}, {192, "`", "`"},
    {219, "[", "["}, {220, "\\", "\\"}, {221, "]", "]"}, {222, "'", "'"}};
inline bool digit(char c) { return c >= '0' && c <= '9'; }
inline char lower(char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); }
}

// One key assignment: a Windows virtual-key code plus the modifiers that must
// be held. ui-settings.json stores it as "alt+shift+f"; an empty value leaves
// the action unbound.
struct KeyChord {
    int key = 0;
    bool alt = false, control = false, shift = false;
    bool empty() const { return key == 0; }
    bool operator==(KeyChord const&) const = default;
    // A captured chord travels through UiCommand as a key code plus these bits.
    unsigned modifiers() const { return (alt ? 4u : 0u) | (control ? 2u : 0u) | (shift ? 1u : 0u); }
    static KeyChord captured(int code, unsigned modifiers) {
        return {code, (modifiers & 4u) != 0, (modifiers & 2u) != 0, (modifiers & 1u) != 0};
    }
    static bool modifierKey(int code) {
        return code == 16 || code == 17 || code == 18 || (code >= 160 && code <= 165) || code == 0x5B || code == 0x5C;
    }
    // Shift is an optional extra so sneaking never blocks a menu key; the other
    // modifiers must match exactly, which keeps plain keys out of Ctrl/Alt combos.
    bool matches(int code, bool altDown, bool controlDown, bool shiftDown) const {
        if (key != code || alt != altDown || control != controlDown) return false;
        return !shift || shiftDown;
    }
    // Round-trip token for ui-settings.json, and the display form for the menu.
    static std::string token(int code) {
        if (code >= 'A' && code <= 'Z') return std::string(1, keybind::lower(static_cast<char>(code)));
        if (code >= '0' && code <= '9') return std::string(1, static_cast<char>(code));
        if (code >= 112 && code <= 135) return "f" + std::to_string(code - 111);
        if (code >= 96 && code <= 105) return "numpad" + std::to_string(code - 96);
        for (auto const& entry : keybind::kNamedKeys)
            if (entry.code == code) return entry.token;
        return {};
    }
    static std::string name(int code) {
        if ((code >= 'A' && code <= 'Z') || (code >= '0' && code <= '9')) return std::string(1, static_cast<char>(code));
        if (code >= 112 && code <= 135) return "F" + std::to_string(code - 111);
        if (code >= 96 && code <= 105) return "Num " + std::to_string(code - 96);
        for (auto const& entry : keybind::kNamedKeys)
            if (entry.code == code) return entry.name;
        return {};
    }
    std::string text() const {
        auto code = token(key);
        if (code.empty()) return {};
        std::string result;
        if (alt) result += "alt+";
        if (control) result += "ctrl+";
        if (shift) result += "shift+";
        return result + code;
    }
    std::string label() const {
        auto code = name(key);
        if (code.empty()) return {};
        std::string result;
        if (alt) result += "Alt + ";
        if (control) result += "Ctrl + ";
        if (shift) result += "Shift + ";
        return result + code;
    }
    static std::optional<KeyChord> parse(std::string_view input) {
        std::string text(input);
        auto begin = text.find_first_not_of(" \t\r\n");
        if (begin == std::string::npos) return std::nullopt;
        text = text.substr(begin, text.find_last_not_of(" \t\r\n") - begin + 1);
        for (auto& c : text) c = keybind::lower(c);
        KeyChord result;
        std::size_t start = 0;
        std::string_view code;
        auto trim = [](std::string_view value) {
            auto begin = value.find_first_not_of(" \t\r\n");
            if (begin == std::string_view::npos) return std::string_view{};
            return value.substr(begin, value.find_last_not_of(" \t\r\n") - begin + 1);
        };
        while (true) {
            auto plus = text.find('+', start);
            auto part = std::string_view(text).substr(start, plus == std::string::npos ? std::string::npos : plus - start);
            if (plus == std::string::npos) { code = trim(part); break; }
            part = trim(part);
            if (part == "alt") result.alt = true;
            else if (part == "ctrl" || part == "control") result.control = true;
            else if (part == "shift") result.shift = true;
            else return std::nullopt;
            start = plus + 1;
        }
        if (code.empty()) return std::nullopt;
        if (code.size() == 1) {
            auto c = code[0];
            if (c >= 'a' && c <= 'z') result.key = c - 'a' + 'A';
            else if (keybind::digit(c)) result.key = c;
            else for (auto const& entry : keybind::kNamedKeys)
                if (code == entry.token) { result.key = entry.code; break; }
        } else {
            bool numeric = code.size() <= 3 && code[0] == 'f';
            for (std::size_t i = 1; numeric && i < code.size(); ++i) numeric = keybind::digit(code[i]);
            if (numeric && code.size() > 1) {
                int number = 0;
                for (std::size_t i = 1; i < code.size(); ++i) number = number * 10 + (code[i] - '0');
                if (number >= 1 && number <= 24) result.key = 111 + number;
            } else if (code.starts_with("numpad") && code.size() == 7 && keybind::digit(code[6])) {
                result.key = 96 + (code[6] - '0');
            } else {
                for (auto const& entry : keybind::kNamedKeys)
                    if (code == entry.token) { result.key = entry.code; break; }
            }
        }
        if (!result.key || modifierKey(result.key)) return std::nullopt;
        return result;
    }
};

// Consume ordered game input events. Reading Windows' asynchronous key state
// here races quick press/release pairs that are already queued by the game.
class KeyBindings {
    std::array<bool, 256> held{};
    mutable std::mutex mutex;
    KeyChord menu{'Y', true, false, false};
    KeyChord roulette{'Z', false, false, false};
    bool altHeld() const { return held[0x12] || held[0xA4] || held[0xA5]; }
    bool controlHeld() const { return held[0x11] || held[0xA2] || held[0xA3]; }
    bool shiftHeld() const { return held[0x10] || held[0xA0] || held[0xA1]; }
public:
    static int glfwKey(int key) {
        if (key == 32 || (key >= 48 && key <= 57) || (key >= 65 && key <= 90)) return key;
        if (key >= 112 && key <= 135) return 290 + key - 112;
        if (key >= 96 && key <= 105) return 320 + key - 96;
        switch (key) {
        case 27: return 256; case 13: return 257; case 9: return 258; case 8: return 259;
        case 45: return 260; case 46: return 261; case 39: return 262; case 37: return 263;
        case 40: return 264; case 38: return 265; case 33: return 266; case 34: return 267;
        case 36: return 268; case 35: return 269;
        case 20: return 280; case 145: return 281; case 144: return 282; case 44: return 283; case 19: return 284;
        case 110: return 330; case 111: return 331; case 106: return 332; case 109: return 333; case 107: return 334;
        case 16: case 160: return 340; case 17: case 162: return 341; case 18: case 164: return 342;
        case 91: return 343; case 161: return 344; case 163: return 345; case 165: return 346;
        case 92: return 347; case 93: return 348;
        case 186: return 59; case 187: return 61; case 188: return 44; case 189: return 45;
        case 190: return 46; case 191: return 47; case 192: return 96;
        case 219: return 91; case 220: return 92; case 221: return 93; case 222: return 39;
        default: return -1;
        }
    }
    // Defaults keep the shipped Alt+Y / Z shortcuts working when a setting is missing.
    static KeyChord defaultChord(KeyAction action) {
        return action == KeyAction::ModelMenu ? KeyChord{'Y', true, false, false} : KeyChord{'Z', false, false, false};
    }
    void bind(KeyAction action, KeyChord const& chord) {
        std::scoped_lock lock(mutex);
        (action == KeyAction::ModelMenu ? menu : roulette) = chord;
    }
    KeyChord chord(KeyAction action) const {
        std::scoped_lock lock(mutex);
        return action == KeyAction::ModelMenu ? menu : roulette;
    }
    unsigned modifiers() const {
        std::scoped_lock lock(mutex);
        return KeyChord{0, altHeld(), controlHeld(), shiftHeld()}.modifiers();
    }
    std::set<int> glfwKeys() const {
        std::scoped_lock lock(mutex);
        std::set<int> result;
        for (int key = 0; key < static_cast<int>(held.size()); ++key)
            if (held[key]) if (auto translated = glfwKey(key); translated >= 32) result.insert(translated);
        return result;
    }
    KeyAction feed(int key, bool down) {
        std::scoped_lock lock(mutex);
        if (key < 0 || key >= static_cast<int>(held.size())) return KeyAction::None;
        auto previous = held[key];
        held[key] = down;
        if (!down || previous) return KeyAction::None;
        // The Windows key opens the start menu; never claim chords pressed with it.
        if (held[0x5B] || held[0x5C]) return KeyAction::None;
        bool alt = altHeld(), control = controlHeld(), shift = shiftHeld();
        bool menuMatches = !menu.empty() && menu.matches(key, alt, control, shift);
        bool wheelMatches = !roulette.empty() && roulette.matches(key, alt, control, shift);
        // A deliberate Shift binding takes priority over the sneak-friendly fallback.
        if (wheelMatches && (!menuMatches || (roulette.shift && !menu.shift))) return KeyAction::Roulette;
        if (menuMatches) return KeyAction::ModelMenu;
        return KeyAction::None;
    }
    void reset() {
        std::scoped_lock lock(mutex);
        held.fill(false);
    }
};
}
