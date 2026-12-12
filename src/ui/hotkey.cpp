#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "hotkey.h"
#include "path_service.h"
#include "ui_utils.h"
#include "ui_theme.h"
#include "ui_strings.h"
#include "settings.h"
#include "utils.h"
#include "config_store.h"
#include "app_state.h"

#include <algorithm>
#include <cwctype>
#include <imm.h>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "imm32.lib")

bool IsModifierKey(UINT vk) {
    return vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL ||
           vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU ||
           vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT ||
           vk == VK_LWIN || vk == VK_RWIN;
}

UINT NormalizedKeyFromWParam(WPARAM wParam) {
    return NormalizedKeyFromKeyMessage(wParam, 0);
}

UINT NormalizedKeyFromKeyMessage(WPARAM wParam, LPARAM lParam) {
    UINT vk = static_cast<UINT>(wParam);
    if (vk == VK_MENU && (lParam & (1LL << 24)) != 0) return VK_RMENU;
    UINT ch = MapVirtualKeyW(vk, MAPVK_VK_TO_CHAR);
    if (ch != 0) {
        UINT key = ch & 0xFFFF;
        if (key >= L'a' && key <= L'z') key -= 32;
        if ((key >= L'A' && key <= L'Z') || (key >= L'0' && key <= L'9')) return key;
    }
    return vk;
}

std::wstring KeyName(UINT key) {
    if (key >= L'A' && key <= L'Z') return std::wstring(1, static_cast<wchar_t>(key));
    if (key >= L'0' && key <= L'9') return std::wstring(1, static_cast<wchar_t>(key));
    if (key >= VK_F1 && key <= VK_F24) return L"F" + std::to_wstring(key - VK_F1 + 1);
    switch (key) {
    case VK_LMENU: return L"LeftAlt";
    case VK_RMENU: return L"RightAlt";
    case VK_CAPITAL: return L"CapsLock";
    case VK_SPACE: return L"Space";
    case VK_TAB: return L"Tab";
    case VK_RETURN: return L"Enter";
    case VK_ESCAPE: return L"Esc";
    case VK_BACK: return L"Backspace";
    case VK_DELETE: return L"Delete";
    case VK_INSERT: return L"Insert";
    case VK_HOME: return L"Home";
    case VK_END: return L"End";
    case VK_PRIOR: return L"Page Up";
    case VK_NEXT: return L"Page Down";
    case VK_LEFT: return L"Left";
    case VK_UP: return L"Up";
    case VK_RIGHT: return L"Right";
    case VK_DOWN: return L"Down";
    case VK_OEM_1: return L";";
    case VK_OEM_PLUS: return L"=";
    case VK_OEM_COMMA: return L",";
    case VK_OEM_MINUS: return L"-";
    case VK_OEM_PERIOD: return L".";
    case VK_OEM_2: return L"/";
    case VK_OEM_3: return L"`";
    case VK_OEM_4: return L"[";
    case VK_OEM_5: return L"\\";
    case VK_OEM_6: return L"]";
    case VK_OEM_7: return L"'";
    default:
        wchar_t buf[16] = {};
        swprintf_s(buf, L"0x%02X", key);
        return buf;
    }
}

std::wstring HotkeyToString(const HotkeyConfig& hotkey) {
    if (hotkey.IsEmpty()) return L"(None)";
    std::wstring result;
    if (hotkey.ctrl) result += L"Ctrl + ";
    if (hotkey.alt) result += L"Alt + ";
    if (hotkey.shift) result += L"Shift + ";
    if (hotkey.win) result += L"Win + ";
    result += KeyName(hotkey.key);
    return result;
}

HotkeyConfig HotkeyFromString(const std::wstring& text) {
    HotkeyConfig hotkey;
    hotkey.key = 0;
    if (Trim(text).empty() || EqualsIgnoreCase(Trim(text), L"(None)")) return hotkey;
    size_t start = 0;
    while (start <= text.size()) {
        size_t plus = text.find(L'+', start);
        std::wstring token = Trim(text.substr(start, plus == std::wstring::npos ? std::wstring::npos : plus - start));
        if (EqualsIgnoreCase(token, L"Ctrl") || EqualsIgnoreCase(token, L"Control")) hotkey.ctrl = true;
        else if (EqualsIgnoreCase(token, L"Alt")) hotkey.alt = true;
        else if (EqualsIgnoreCase(token, L"Shift")) hotkey.shift = true;
        else if (EqualsIgnoreCase(token, L"Win") || EqualsIgnoreCase(token, L"Windows")) hotkey.win = true;
        else if (EqualsIgnoreCase(token, L"LeftAlt") || EqualsIgnoreCase(token, L"LAlt")) hotkey.key = VK_LMENU;
        else if (EqualsIgnoreCase(token, L"RightAlt") || EqualsIgnoreCase(token, L"RAlt")) hotkey.key = VK_RMENU;
        else if (EqualsIgnoreCase(token, L"CapsLock")) hotkey.key = VK_CAPITAL;
        else if (EqualsIgnoreCase(token, L"Space")) hotkey.key = VK_SPACE;
        else if (EqualsIgnoreCase(token, L"Tab")) hotkey.key = VK_TAB;
        else if (EqualsIgnoreCase(token, L"Enter")) hotkey.key = VK_RETURN;
        else if (EqualsIgnoreCase(token, L"Esc") || EqualsIgnoreCase(token, L"Escape")) hotkey.key = VK_ESCAPE;
        else if (EqualsIgnoreCase(token, L"Backspace")) hotkey.key = VK_BACK;
        else if (EqualsIgnoreCase(token, L"Delete")) hotkey.key = VK_DELETE;
        else if (EqualsIgnoreCase(token, L"Insert")) hotkey.key = VK_INSERT;
        else if (EqualsIgnoreCase(token, L"Home")) hotkey.key = VK_HOME;
        else if (EqualsIgnoreCase(token, L"End")) hotkey.key = VK_END;
        else if (EqualsIgnoreCase(token, L"Page Up")) hotkey.key = VK_PRIOR;
        else if (EqualsIgnoreCase(token, L"Page Down")) hotkey.key = VK_NEXT;
        else if (EqualsIgnoreCase(token, L"Left")) hotkey.key = VK_LEFT;
        else if (EqualsIgnoreCase(token, L"Up")) hotkey.key = VK_UP;
        else if (EqualsIgnoreCase(token, L"Right")) hotkey.key = VK_RIGHT;
        else if (EqualsIgnoreCase(token, L"Down")) hotkey.key = VK_DOWN;
        else if (token.size() == 1) {
            wchar_t c = token[0];
            if (c >= L'a' && c <= L'z') c = static_cast<wchar_t>(c - 32);
            hotkey.key = static_cast<UINT>(c);
        } else if (token.size() > 1 && (token[0] == L'F' || token[0] == L'f')) {
            int f = _wtoi(token.c_str() + 1);
            if (f >= 1 && f <= 24) hotkey.key = VK_F1 + f - 1;
        } else if (token.rfind(L"0x", 0) == 0 || token.rfind(L"0X", 0) == 0) {
            wchar_t* end = nullptr;
            unsigned long hex = wcstoul(token.c_str(), &end, 16);
            if (hex > 0 && hex <= 0xFF && hex != 0xE5) {
                hotkey.key = static_cast<UINT>(hex);
            }
        }
        if (plus == std::wstring::npos) break;
        start = plus + 1;
    }
    return hotkey;
}

HotkeyConfig ConfiguredHotkeyOrDefault(const std::wstring& text) {
    HotkeyConfig cfg = HotkeyFromString(text);
    if (cfg.key == 0xE5 || cfg.IsEmpty()) {
        cfg.key = VK_CAPITAL;
    }
    return cfg;
}

HotkeyConfig CurrentConfiguredHotkey() {
    return ConfiguredHotkeyOrDefault(g_config.hotkey);
}

bool ModifiersMatch(const HotkeyConfig& hotkey) {
    // On layouts with AltGr, Windows synthesizes Ctrl while the right Alt
    // key is held.  A side-Alt hotkey is still a standalone key binding, so
    // that synthetic Ctrl must not make the modifier comparison fail.
    const bool standaloneSideAlt =
        (hotkey.key == VK_LMENU || hotkey.key == VK_RMENU) &&
        !hotkey.ctrl && !hotkey.alt && !hotkey.shift && !hotkey.win;
    const bool ctrl = standaloneSideAlt
        ? false
        : (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool alt = standaloneSideAlt
        ? false
        : ((GetAsyncKeyState(VK_MENU) & 0x8000) != 0);
    const bool shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
    const bool win = (GetAsyncKeyState(VK_LWIN) & 0x8000) != 0 || (GetAsyncKeyState(VK_RWIN) & 0x8000) != 0;
    return ctrl == hotkey.ctrl && alt == hotkey.alt && shift == hotkey.shift && win == hotkey.win;
}

#include "config_store.h"

namespace {
HWND s_targetWindow = nullptr;
HHOOK s_keyboardHook = nullptr;
UINT s_activeHotkeyKey = 0;
bool s_capsLockHotkeyPending = false;
bool s_capsLockLongPressActive = false;
bool s_capsLockWasOn = false;
// Tick of the KEYDOWN that opened the current CapsLock press. The verdict timer is a
// lowest-priority WM_TIMER on the UI thread, so KEYUP can beat it; the measured hold
// is what actually decides long press vs. tap.
ULONGLONG s_capsLockPressStartTick = 0;
HFONT s_defaultFont = nullptr;
bool s_listenerSuspended = false;
// Main key just recorded in the shortcut field. It may still be physically held, and
// Save can promote it to the configured hotkey, so it blocks a resume until released.
UINT s_recordedHotkeyKey = 0;
// A resume was requested while a blocking key was still down; withheld until release.
bool s_resumeDeferred = false;

HWND EffectiveTargetWindow() {
    return s_targetWindow ? s_targetWindow : g_mainWindow;
}

bool IsHotkeyEditWindow(HWND hwnd) {
    if (!hwnd) return false;
    wchar_t cls[64] = {};
    if (GetClassNameW(hwnd, cls, 64) <= 0) return false;
    return _wcsicmp(cls, kHotkeyEditClass) == 0;
}

// User-tunable long-press threshold, clamped so a hand-edited config can neither
// turn every tap into a recording nor make the hotkey unusable.
UINT CapsLockLongPressThresholdMs() {
    return static_cast<UINT>(std::clamp(g_config.capsLockLongPressMs,
                                        caps_lock_press::kMinLongPressMs,
                                        caps_lock_press::kMaxLongPressMs));
}

// A resume must be withheld while a held key could still be matched as the hotkey:
// the key just recorded in the field (Save may promote it to the configured hotkey)
// and the currently configured main key. Only main keys matter: matching always runs
// on a main-key KEYDOWN, so a held modifier alone cannot start a recording.
bool AnyResumeBlockingKeyDown() {
    if (s_recordedHotkeyKey != 0 &&
        (GetAsyncKeyState(static_cast<int>(s_recordedHotkeyKey)) & 0x8000) != 0) {
        return true;
    }
    const HotkeyConfig hotkey = CurrentConfiguredHotkey();
    return !hotkey.IsEmpty() &&
           (GetAsyncKeyState(static_cast<int>(hotkey.key)) & 0x8000) != 0;
}
} // namespace

void SetHotkeyTargetWindow(HWND hwnd) { s_targetWindow = hwnd; }
HWND GetHotkeyTargetWindow() { return s_targetWindow; }
UINT GetActiveHotkeyKey() { return s_activeHotkeyKey; }
void SetActiveHotkeyKey(UINT key) { s_activeHotkeyKey = key; }
bool WasCapsLockOn() { return s_capsLockWasOn; }
void SetCapsLockWasOn(bool wasOn) { s_capsLockWasOn = wasOn; }
void SetDefaultUiFont(HFONT font) { s_defaultFont = font; }

void PostHotkeyRecordingCommand(WPARAM command) {
    HWND target = EffectiveTargetWindow();
    if (target) {
        PostMessageW(target, kHotkeyRecordingMessage, command, 0);
    }
}

void ResetCapsLockHotkeyState() {
    HWND target = EffectiveTargetWindow();
    if (target) KillTimer(target, kCapsLockLongPressTimer);
    if (s_capsLockHotkeyPending) {
        // The hook is going away mid-press (e.g. settings window opened), so
        // the long-press verdict will never arrive.  Make sure the
        // capture-only phase started on KEYDOWN cannot be orphaned.
        PostHotkeyRecordingCommand(kHotkeyCaptureDiscard);
    }
    s_activeHotkeyKey = 0;
    s_capsLockHotkeyPending = false;
    s_capsLockLongPressActive = false;
    s_capsLockPressStartTick = 0;
}

bool IsCapsLockOn() {
    return (GetKeyState(VK_CAPITAL) & 0x0001) != 0;
}

void SetHotkeyListenerSuspended(bool suspended) {
    if (suspended) {
        s_resumeDeferred = false;
        s_recordedHotkeyKey = 0;
        if (s_listenerSuspended) return;
        s_listenerSuspended = true;
        // A recording may already be in flight when the shortcut field takes focus
        // (hotkey held, then the field is clicked). From here on the matching KEYUP is
        // passed through, so the recording would never be stopped: terminate it here.
        const bool capsLockRecording = s_capsLockLongPressActive;
        const bool plainRecording = s_activeHotkeyKey != 0 && s_activeHotkeyKey != VK_CAPITAL;
        ResetCapsLockHotkeyState();   // drops a pending CapsLock capture if any
        if (capsLockRecording) {
            PostHotkeyRecordingCommand(kHotkeyCapsLockRecordingStop);
        } else if (plainRecording) {
            PostHotkeyRecordingCommand(kHotkeyRecordingStop);
        }
        return;
    }
    if (!s_listenerSuspended) return;
    // The field moves focus away on the same KEYDOWN that records the key, so that key
    // is usually still held — and Save can promote it to the configured hotkey. Keep
    // passing events through until no blocking key is down, otherwise an auto-repeat
    // would be matched and start a recording.
    if (AnyResumeBlockingKeyDown()) {
        s_resumeDeferred = true;
        return;
    }
    s_listenerSuspended = false;
}

void SendCapsLockTap() {
    INPUT inputs[2] = {};
    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wVk = VK_CAPITAL;
    inputs[1].type = INPUT_KEYBOARD;
    inputs[1].ki.wVk = VK_CAPITAL;
    inputs[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, inputs, sizeof(INPUT));
}

void StartCapsLockHotkeyPress() {
    if (s_activeHotkeyKey == VK_CAPITAL) return;
    s_activeHotkeyKey = VK_CAPITAL;
    s_capsLockHotkeyPending = true;
    s_capsLockLongPressActive = false;
    s_capsLockWasOn = IsCapsLockOn();
    s_capsLockPressStartTick = GetTickCount64();
    HWND target = EffectiveTargetWindow();
    if (target) SetTimer(target, kCapsLockLongPressTimer, CapsLockLongPressThresholdMs(), nullptr);
    // Capture starts immediately; the timer only decides whether the
    // collected PCM becomes a recording (long press) or is discarded (tap).
    PostHotkeyRecordingCommand(kHotkeyCaptureBegin);
}

void ActivateCapsLockLongPress() {
    if (s_activeHotkeyKey != VK_CAPITAL || !s_capsLockHotkeyPending || s_capsLockLongPressActive) return;
    const UINT threshold = CapsLockLongPressThresholdMs();
    const ULONGLONG held = GetTickCount64() - s_capsLockPressStartTick;
    if (held < threshold) {
        // A verdict queued for an earlier press (the timer message outlives the press
        // that armed it, and the caller already killed that timer) must not activate a
        // new press before it has been held long enough: re-arm for the remainder.
        HWND target = EffectiveTargetWindow();
        if (target) SetTimer(target, kCapsLockLongPressTimer, threshold - static_cast<UINT>(held), nullptr);
        return;
    }
    s_capsLockHotkeyPending = false;
    s_capsLockLongPressActive = true;
    PostHotkeyRecordingCommand(kHotkeyRecordingStart);
}

void FinishCapsLockHotkeyPress() {
    if (s_activeHotkeyKey != VK_CAPITAL) return;
    HWND target = EffectiveTargetWindow();
    if (target) KillTimer(target, kCapsLockLongPressTimer);

    // The verdict is a lowest-priority WM_TIMER on the UI thread, so KEYUP can arrive
    // before it even though the key was already held past the threshold. Decide by the
    // measured hold here: otherwise such a press is misread as a tap, the pending
    // capture is discarded and a CapsLock toggle is sent instead of a recording.
    if (s_capsLockHotkeyPending && !s_capsLockLongPressActive &&
        (GetTickCount64() - s_capsLockPressStartTick) >= CapsLockLongPressThresholdMs()) {
        ActivateCapsLockLongPress();
    }

    const bool wasLongPress = s_capsLockLongPressActive;
    const bool wasShortPress = s_capsLockHotkeyPending && !s_capsLockLongPressActive;
    ResetCapsLockHotkeyState();

    if (wasLongPress) {
        PostHotkeyRecordingCommand(kHotkeyCapsLockRecordingStop);
    } else if (wasShortPress) {
        // The capture started on KEYDOWN produced nothing useful; have the
        // main thread discard it, then perform the plain CapsLock toggle.
        PostHotkeyRecordingCommand(kHotkeyCaptureDiscard);
        SendCapsLockTap();
    }
}

static bool s_learningEditNotifications = false;

void SetLearningEditNotifications(bool enabled) {
    s_learningEditNotifications = enabled;
}

static bool IsLearningEditKey(UINT key) {
    if ((GetAsyncKeyState(VK_LWIN) & 0x8000) || (GetAsyncKeyState(VK_RWIN) & 0x8000)) return false;
    const bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
    if (alt && !(GetAsyncKeyState(VK_RMENU) & 0x8000)) return false;
    if (ctrl && !alt) {
        return key == 'V' || key == 'X' || key == 'Z' || key == 'Y' ||
               key == VK_BACK || key == VK_DELETE;
    }
    return (key >= '0' && key <= '9') || (key >= 'A' && key <= 'Z') ||
           (key >= VK_NUMPAD0 && key <= VK_DIVIDE) ||
           (key >= VK_OEM_1 && key <= VK_OEM_3) ||
           (key >= VK_OEM_4 && key <= VK_OEM_8) ||
           key == VK_OEM_102 || key == VK_PROCESSKEY || key == VK_SPACE ||
           key == VK_BACK || key == VK_DELETE ||
           (key == VK_INSERT && (GetAsyncKeyState(VK_SHIFT) & 0x8000));
}

LRESULT CALLBACK LowLevelKeyboardProc(int code, WPARAM wParam, LPARAM lParam) {
    if (code == HC_ACTION && s_resumeDeferred) {
        const bool isKeyUp = (wParam == WM_KEYUP || wParam == WM_SYSKEYUP);
        if (isKeyUp) {
            if (!AnyResumeBlockingKeyDown()) {
                s_resumeDeferred = false;
                s_listenerSuspended = false;
            }
            // While a resume is deferred no KEYDOWN was matched (the hook has been
            // passing events through ever since the field took focus), so no KEYUP may
            // be matched either: matching it would post a stop for a recording that was
            // never started. This also avoids depending on the KEYUP carrying the same
            // vkCode as the recorded key (side-Alt arrives as VK_MENU + extended).
            // NOTE: Windows updates the async key state only after this callback
            // returns, so the check above usually still sees the key as down here; the
            // reliable confirmation is the next keyboard event (self-heal below). The
            // next press still triggers normally because the heal runs before matching.
            return CallNextHookEx(s_keyboardHook, code, wParam, lParam);
        }
        if (!AnyResumeBlockingKeyDown()) {
            // Self-heal when the releasing KEYUP was never observed (e.g. swallowed by
            // another hook): resume once no blocking key is down.
            s_resumeDeferred = false;
            s_listenerSuspended = false;
        }
    }
    if (code == HC_ACTION && s_listenerSuspended) {
        // A shortcut field is being recorded, or a deferred resume is still waiting for
        // the recorded key to be released: pass every event through so the key reaches
        // the control instead of being consumed by the hotkey.
        return CallNextHookEx(s_keyboardHook, code, wParam, lParam);
    }
    if (code == HC_ACTION) {
        const auto* event = reinterpret_cast<KBDLLHOOKSTRUCT*>(lParam);
        const HotkeyConfig hotkey = CurrentConfiguredHotkey();
        if (event && event->vkCode == VK_CAPITAL && (event->flags & LLKHF_INJECTED)) {
            return CallNextHookEx(s_keyboardHook, code, wParam, lParam);
        }
        const bool rightAltMatch = event && hotkey.key == VK_RMENU &&
            (event->vkCode == VK_RMENU ||
             (event->vkCode == VK_MENU && (event->flags & LLKHF_EXTENDED) != 0));
        const bool leftAltMatch = event && hotkey.key == VK_LMENU &&
            (event->vkCode == VK_LMENU ||
             (event->vkCode == VK_MENU && (event->flags & LLKHF_EXTENDED) == 0));
        const bool keyMatch = event &&
            (event->vkCode == hotkey.key || rightAltMatch || leftAltMatch);
        if (keyMatch && (ModifiersMatch(hotkey) || s_activeHotkeyKey == hotkey.key)) {
            if (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN) {
                if (hotkey.key == VK_CAPITAL) {
                    StartCapsLockHotkeyPress();
                    return 1;
                }
                if (s_activeHotkeyKey != hotkey.key) {
                    s_activeHotkeyKey = hotkey.key;
                    PostHotkeyRecordingCommand(kHotkeyRecordingStart);
                }
                return 1;
            }
            if (wParam == WM_KEYUP || wParam == WM_SYSKEYUP) {
                if (hotkey.key == VK_CAPITAL) {
                    FinishCapsLockHotkeyPress();
                    return 1;
                }
                s_activeHotkeyKey = 0;
                PostHotkeyRecordingCommand(kHotkeyRecordingStop);
                return 1;
            }
        }
        if (s_learningEditNotifications && event &&
            (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN) && !(event->flags & LLKHF_INJECTED) &&
            (event->vkCode == VK_RETURN || IsLearningEditKey(event->vkCode))) {
            PostMessageW(GetHotkeyTargetWindow(), kLearningEditMessage,
                         event->vkCode == VK_RETURN && !(GetAsyncKeyState(VK_SHIFT) & 0x8000), 0);
        }
    }
    return CallNextHookEx(s_keyboardHook, code, wParam, lParam);
}

void InstallKeyboardHook() {
    if (!s_keyboardHook) {
        s_keyboardHook = SetWindowsHookExW(WH_KEYBOARD_LL, LowLevelKeyboardProc, GetModuleHandleW(nullptr), 0);
    }
}

void UninstallKeyboardHook() {
    if (s_keyboardHook) {
        UnhookWindowsHookEx(s_keyboardHook);
        s_keyboardHook = nullptr;
    }
    ResetCapsLockHotkeyState();
}

void ApplyUiFont(HWND hwnd, HFONT font) {
    if (!hwnd) return;
    HFONT target = font;
    if (!target) {
        if (s_defaultFont) {
            target = s_defaultFont;
        } else {
            UINT dpi = GetDpiForWindow(hwnd);
            target = ui_theme::UiFontForDpi(dpi);
        }
    }
    if (!target) {
        target = reinterpret_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    }
    if (target) {
        SendMessageW(hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(target), TRUE);
    }
}

LRESULT CALLBACK HotkeyEditWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* state = reinterpret_cast<HotkeyEditState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    switch (msg) {
    case WM_NCCREATE:
        ImmAssociateContext(hwnd, nullptr);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(new HotkeyEditState()));
        return TRUE;
    case WM_NCDESTROY:
        delete state;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTALLKEYS;
    case WM_SETFOCUS:
        ImmAssociateContext(hwnd, nullptr);
        if (state) {
            state->capturing = true;
            state->original = state->hotkey;
            InvalidateRect(hwnd, nullptr, TRUE);
        }
        SetHotkeyListenerSuspended(true);
        return 0;
    case WM_KILLFOCUS:
        if (state) {
            state->capturing = false;
            InvalidateRect(hwnd, nullptr, TRUE);
        }
        // WM_KILLFOCUS wParam is the window receiving focus (may be NULL). Use the
        // documented contract rather than GetFocus(), whose value is unspecified
        // while this message is handled, to tell whether focus moved between
        // shortcut fields.
        if (!IsHotkeyEditWindow(reinterpret_cast<HWND>(wParam))) {
            SetHotkeyListenerSuspended(false);
        }
        return 0;
    case WM_LBUTTONDOWN:
        SetFocus(hwnd);
        return 0;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: {
        if (!state) break;
        if (wParam == VK_PROCESSKEY) {
            wParam = ImmGetVirtualKey(hwnd);
        }
        if (wParam == VK_PROCESSKEY || wParam == 0xE5) {
            return 0;
        }
        if (wParam == VK_ESCAPE) {
            state->hotkey = state->original;
            state->capturing = false;
            s_recordedHotkeyKey = 0;
            SetFocus(GetParent(hwnd));
            InvalidateRect(hwnd, nullptr, TRUE);
            return 0;
        }
        if (wParam == VK_BACK || wParam == VK_DELETE) {
            state->hotkey = HotkeyConfig{};
            state->hotkey.key = 0;
            s_recordedHotkeyKey = 0;
            InvalidateRect(hwnd, nullptr, TRUE);
            return 0;
        }
        const bool altKey = wParam == VK_MENU;
        const bool rightAlt = altKey && (lParam & (1LL << 24)) != 0;
        if (IsModifierKey(static_cast<UINT>(wParam)) && !altKey) return 0;
        {
            HotkeyConfig hotkey;
            if (altKey) {
                hotkey.key = rightAlt ? VK_RMENU : VK_LMENU;
            } else {
                hotkey.ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
                hotkey.alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
                hotkey.shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
                hotkey.win = (GetAsyncKeyState(VK_LWIN) & 0x8000) != 0 || (GetAsyncKeyState(VK_RWIN) & 0x8000) != 0;
                hotkey.key = NormalizedKeyFromKeyMessage(wParam, lParam);
            }
            state->hotkey = hotkey;
            state->capturing = false;
            InvalidateRect(hwnd, nullptr, TRUE);
            // Remembered so a resume stays withheld while this key is still held: Save
            // may promote it to the configured hotkey before the key is released.
            s_recordedHotkeyKey = hotkey.key;
            SetFocus(GetParent(hwnd));
        }
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);

        HBRUSH bg = state && state->capturing
            ? CreateSolidBrush(RGB(255, 252, 223))
            : GetSysColorBrush(COLOR_WINDOW);
        FillRect(hdc, &rc, bg);
        if (state && state->capturing) DeleteObject(bg);

        std::wstring text = L"CapsLock";
        COLORREF color = RGB(25, 31, 40);
        if (state) {
            text = state->capturing && state->hotkey.IsEmpty() ? ui_strings::UiText().hotkeyPressShortcut : HotkeyToString(state->hotkey);
            if (state->capturing) color = RGB(80, 92, 108);
        }
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, color);
        HFONT font = reinterpret_cast<HFONT>(SendMessageW(hwnd, WM_GETFONT, 0, 0));
        HGDIOBJ oldFont = font ? SelectObject(hdc, font) : nullptr;
        RECT textRc = rc;
        textRc.left += 10;
        textRc.right -= 10;
        DrawTextW(hdc, text.c_str(), -1, &textRc, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        if (oldFont) SelectObject(hdc, oldFont);
        EndPaint(hwnd, &ps);
        return 0;
    }
    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

HWND CreateHotkeyEdit(HWND parent, int id, int x, int y, int w, int h, const HotkeyConfig& initial) {
    HWND edit = CreateWindowExW(WS_EX_CLIENTEDGE, kHotkeyEditClass, nullptr, WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                                x, y, w, h, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), g_instance, nullptr);
    auto* state = reinterpret_cast<HotkeyEditState*>(GetWindowLongPtrW(edit, GWLP_USERDATA));
    if (state) {
        state->hotkey = initial;
        state->original = initial;
    }
    ApplyUiFont(edit);
    return edit;
}

HotkeyConfig GetHotkeyFromEdit(HWND parent, int id) {
    HWND edit = GetDlgItem(parent, id);
    auto* state = edit ? reinterpret_cast<HotkeyEditState*>(GetWindowLongPtrW(edit, GWLP_USERDATA)) : nullptr;
    return state ? state->hotkey : CurrentConfiguredHotkey();
}
