#ifdef NDEBUG
#undef NDEBUG
#endif
#include "hotkey.h"
#include "config_store.h"
#include <cassert>
#include <cstdio>
#include <vector>

HINSTANCE g_instance = GetModuleHandleW(nullptr);
HWND g_mainWindow = nullptr;
Config g_config;

// Call the production hook directly without installing it or injecting keys.
static DWORD nowMs;
static int toggles;
static UINT CountTap(UINT count, INPUT* input, int) {
    assert(count == 2 && input[0].ki.wVk == VK_CAPITAL);
    assert(input[1].ki.wVk == VK_CAPITAL && (input[1].ki.dwFlags & KEYEVENTF_KEYUP));
    ++toggles;
    return count;
}

#define SendInput CountTap
#define GetTickCount() nowMs
#define GetAsyncKeyState(key) 0
#include "../src/ui/hotkey.cpp"
#undef GetAsyncKeyState
#undef GetTickCount
#undef SendInput

static void Key(WPARAM kind, DWORD time) {
    KBDLLHOOKSTRUCT event{};
    event.vkCode = VK_CAPITAL;
    event.time = time;
    assert(LowLevelKeyboardProc(HC_ACTION, kind, reinterpret_cast<LPARAM>(&event)) == 1);
}

static void CheckCommands(std::vector<WPARAM> expected, int expectedToggles) {
    MSG msg{};
    std::vector<WPARAM> commands;
    while (PeekMessageW(&msg, g_mainWindow, kHotkeyRecordingMessage, kHotkeyRecordingMessage, PM_REMOVE)) {
        commands.push_back(msg.wParam);
    }
    assert(commands == expected && toggles == expectedToggles);
    toggles = 0;
}

static void CheckThresholdLabel() {
    using namespace ui_strings;
    HDC dc = CreateCompatibleDC(nullptr);
    assert(dc);
    for (UINT dpi : {96u, 144u, 192u, 288u}) {
        const auto old = SelectObject(dc, ui_theme::UiFontForDpi(dpi));
        for (auto language : {UiLanguage::En, UiLanguage::Zh}) {
            SetUiLanguage(language);
            RECT bounds{};
            assert(DrawTextW(dc, UiText().generalLongPressLabel, -1, &bounds,
                             DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX));
            const float scale = static_cast<float>(dpi) / 144.0f;
            assert(bounds.right <= DipToPx(UiStyle::GeneralLongPressLabelW, scale));
            assert(bounds.bottom <= DipToPx(UiStyle::LabelH, scale));
        }
        SelectObject(dc, old);
    }
    DeleteDC(dc);
    ui_theme::CleanupTheme();
}

int main() {
    CheckThresholdLabel();
    g_mainWindow = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE,
                                  nullptr, g_instance, nullptr);
    assert(g_mainWindow);
    for (DWORD duration : {80u, 199u, 200u, 201u}) {
        nowMs = 1000;
        Key(WM_KEYDOWN, nowMs);
        nowMs += 40;
        ActivateCapsLockLongPress(); // An old WM_TIMER cannot activate this press.
        nowMs = 1000 + duration + 180;
        Key(WM_KEYUP, 1000 + duration);
        if (duration < 200) CheckCommands({kHotkeyCaptureBegin, kHotkeyCaptureDiscard}, 1);
        else CheckCommands({kHotkeyCaptureBegin, kHotkeyRecordingStart, kHotkeyCapsLockRecordingStop}, 0);
    }
    nowMs = 0xffffffc0u;
    Key(WM_KEYDOWN, nowMs);
    nowMs += 100;
    Key(WM_KEYDOWN, nowMs); // Auto-repeat must preserve the original timestamp.
    g_config.capsLockLongPressMs = 2000;
    nowMs += 100;
    ActivateCapsLockLongPress();
    CheckCommands({kHotkeyCaptureBegin, kHotkeyRecordingStart}, 0);
    Key(WM_KEYUP, nowMs);
    CheckCommands({kHotkeyCapsLockRecordingStop}, 0);
    Key(WM_KEYDOWN, nowMs);
    ResetCapsLockHotkeyState();
    CheckCommands({kHotkeyCaptureBegin, kHotkeyCaptureDiscard}, 0);
    DestroyWindow(g_mainWindow);
    std::puts("hotkey_test: PASS");
}
