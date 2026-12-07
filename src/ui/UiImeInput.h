#pragma once
#include <Windows.h>
#include <imm.h>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>

namespace ysm::ui {
namespace ime {
inline constexpr std::size_t searchBytes = 256;
enum class KeyRoute { None, Ime, Clipboard, RawText };

class SearchInput {
public:
    void setActive(bool active) {
        if (active_ == active) return;
        active_ = active;
        reset();
    }
    void reset() {
        resetComposition();
        pending_.clear();
    }
    void resetComposition() {
        composing_ = imeKey_ = false;
        clearEcho();
        high_ = 0;
    }
    void composition(bool open) { composing_ = active_ && open; }
    void keyDown(WPARAM key) {
        imeKey_ = active_ && (composing_ || key == VK_PROCESSKEY);

        clearEcho();
    }
    void keyUp() { imeKey_ = false; }
    KeyRoute route(bool installed, int key, bool control) const {
        if (!active_) return KeyRoute::None;
        if (composing_ || imeKey_ || key == VK_PROCESSKEY) return KeyRoute::Ime;
        if (control && key == 'V') return KeyRoute::Clipboard;
        return installed || control ? KeyRoute::None : KeyRoute::RawText;
    }
    void result(std::wstring_view text) {
        if (!active_ || text.empty()) return;
        high_ = 0;
        append(text);
        echo_ = text;
        echoOffset_ = 0;
    }

    bool character(wchar_t c, bool imeChar, unsigned repeat = 1) {
        if (!active_) return false;
        if (c < L' ' || c == 0x7f) return imeChar;
        if (consumeEcho(c)) return imeChar;
        if (!imeChar && composing_) return false;
        if (c >= 0xd800 && c <= 0xdbff) high_ = c;
        else if (c >= 0xdc00 && c <= 0xdfff) {
            if (high_) {
                wchar_t pair[]{std::exchange(high_, 0), c};
                append({pair, 2});
            }
        } else {
            high_ = 0;
            while (repeat-- && pending_.size() < searchBytes) append({&c, 1});
        }
        return imeChar;
    }
    std::string take() { return std::exchange(pending_, {}); }

private:
    void clearEcho() { echo_.clear(); echoOffset_ = 0; }
    bool consumeEcho(wchar_t c) {
        bool const matches = echoOffset_ < echo_.size() && echo_[echoOffset_] == c;
        if (!matches || ++echoOffset_ == echo_.size()) clearEcho();
        return matches;
    }
    void append(std::wstring_view text) {
        auto const count = static_cast<int>(text.size());
        int const bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), count,
                                              nullptr, 0, nullptr, nullptr);
        if (bytes <= 0 || pending_.size() + bytes > searchBytes) return;
        auto const writeAt = pending_.size();
        pending_.resize(writeAt + bytes);
        WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), count,
                            pending_.data() + writeAt, bytes, nullptr, nullptr);
    }

    bool active_ = false, composing_ = false, imeKey_ = false;
    wchar_t high_ = 0;
    std::string pending_;
    std::wstring echo_;
    std::size_t echoOffset_ = 0;
};
}

class ImeTextCapture {
public:
    static ImeTextCapture& instance() {
        static ImeTextCapture capture;
        return capture;
    }
    ImeTextCapture(ImeTextCapture const&) = delete;
    ImeTextCapture& operator=(ImeTextCapture const&) = delete;

    void setActive(bool active) {
        std::scoped_lock lock(mutex_);
        input_.setActive(active);
    }
    void open(HWND window = focusedWindow()) {
        if (!window) return;
        DWORD process = 0;
        if (!GetWindowThreadProcessId(window, &process) || process != GetCurrentProcessId()) return;
        std::scoped_lock lock(mutex_);
        if (window_ == window) { focused_ = true; return; }
        restoreLocked();
        input_.resetComposition();
        if (window_ || !IsWindowUnicode(window)) return;
        auto previous = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(
            window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&ImeTextCapture::windowProc)));
        if (!previous) return;
        window_ = window;
        previous_ = previous;
        focused_ = true;
        input_.resetComposition();
    }
    void close() {
        std::scoped_lock lock(mutex_);
        input_.setActive(false);
        restoreLocked();
    }
    std::string take() {
        std::scoped_lock lock(mutex_);
        return input_.take();
    }
    ime::KeyRoute route(int key, bool control = false) {
        std::scoped_lock lock(mutex_);
        return input_.route(window_ && focused_, key, control);
    }

private:
    ImeTextCapture() = default;
    static HWND focusedWindow() {
        auto const foreground = GetForegroundWindow();
        DWORD process = 0;
        DWORD const thread = GetWindowThreadProcessId(foreground, &process);
        if (!thread || process != GetCurrentProcessId()) return nullptr;
        GUITHREADINFO gui{};
        gui.cbSize = sizeof(gui);
        if (GetGUIThreadInfo(thread, &gui) && gui.hwndFocus && IsChild(foreground, gui.hwndFocus))
            return gui.hwndFocus;
        return foreground;
    }
    void restoreLocked() {
        if (!window_) return;

        focused_ = false;
        auto const current = GetWindowLongPtrW(window_, GWLP_WNDPROC);
        if (current == reinterpret_cast<LONG_PTR>(&ImeTextCapture::windowProc) &&
            SetWindowLongPtrW(window_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(previous_))) detachLocked();
    }
    using GetCompositionStringW = LONG(WINAPI*)(HIMC, DWORD, LPVOID, DWORD);
    using GetContext = HIMC(WINAPI*)(HWND);
    using ReleaseContext = BOOL(WINAPI*)(HWND, HIMC);
    struct Imm32 {
        GetCompositionStringW composition = nullptr;
        GetContext context = nullptr;
        ReleaseContext release = nullptr;
    };
    static Imm32 const& imm32() {
        static Imm32 api = [] {
            Imm32 loaded;
            if (HMODULE library = LoadLibraryW(L"imm32.dll")) {
                loaded.composition = reinterpret_cast<GetCompositionStringW>(
                    GetProcAddress(library, "ImmGetCompositionStringW"));
                loaded.context = reinterpret_cast<GetContext>(GetProcAddress(library, "ImmGetContext"));
                loaded.release = reinterpret_cast<ReleaseContext>(GetProcAddress(library, "ImmReleaseContext"));
            }
            return loaded;
        }();
        return api;
    }
    static std::wstring compositionResult(HWND window) {
        auto const& api = imm32();
        if (!api.composition || !api.context || !api.release) return {};
        HIMC context = api.context(window);
        if (!context) return {};
        std::wstring result;
        LONG bytes = api.composition(context, GCS_RESULTSTR, nullptr, 0);
        if (bytes > 0) {
            result.resize(static_cast<std::size_t>(bytes) / sizeof(wchar_t) + 1);
            LONG const copied = api.composition(context, GCS_RESULTSTR, result.data(), bytes);
            result.resize(copied > 0 ? static_cast<std::size_t>(copied) / sizeof(wchar_t) : 0);
        }
        api.release(window, context);
        return result;
    }
    void detachLocked() {
        window_ = nullptr;
        previous_ = nullptr;
        focused_ = false;
        input_.resetComposition();
    }
    bool receiveLocked(UINT message, WPARAM wparam, LPARAM lparam, std::wstring_view result) {
        switch (message) {
            case WM_IME_STARTCOMPOSITION:
                if (focused_) input_.composition(true);
                break;
            case WM_IME_SETCONTEXT:
                if (!wparam) input_.resetComposition();
                break;
            case WM_IME_ENDCOMPOSITION: input_.composition(false); break;
            case WM_IME_COMPOSITION:
                if (focused_) {
                    if (lparam & GCS_COMPSTR) input_.composition(true);
                    input_.result(result);
                }
                break;
            case WM_KEYDOWN:
            case WM_SYSKEYDOWN:
                if (focused_) input_.keyDown(wparam);
                break;
            case WM_KEYUP:
            case WM_SYSKEYUP: input_.keyUp(); break;
            case WM_IME_CHAR:
            case WM_CHAR:
                return focused_ && input_.character(static_cast<wchar_t>(wparam), message == WM_IME_CHAR, LOWORD(lparam));
            case WM_SETFOCUS: focused_ = true; break;
            case WM_KILLFOCUS: focused_ = false; input_.resetComposition(); break;
            case WM_INPUTLANGCHANGE: input_.resetComposition(); break;
            case WM_NCDESTROY: detachLocked(); break;
            default: break;
        }
        return false;
    }
    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
        auto& self = instance();

        auto result = message == WM_IME_COMPOSITION && (lparam & GCS_RESULTSTR)
            ? compositionResult(window) : std::wstring{};
        WNDPROC previous;
        {
            std::scoped_lock lock(self.mutex_);
            previous = self.previous_;
            if (self.window_ == window && self.receiveLocked(message, wparam, lparam, result)) return 0;
        }
        return previous ? CallWindowProcW(previous, window, message, wparam, lparam)
                        : DefWindowProcW(window, message, wparam, lparam);
    }

    HWND window_ = nullptr;
    WNDPROC previous_ = nullptr;
    bool focused_ = false;
    std::mutex mutex_;
    ime::SearchInput input_;
};
}
