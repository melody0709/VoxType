#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "text_injector.h"
#include "selection_context.h"
#include "config_store.h"
#include "app_messages.h"
#include "app_state.h"
#include "debug_logger.h"
#include "injection_ledger.h"

#include <imm.h>
#include <shellapi.h>
#include <winternl.h>
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <memory>
#include <ranges>
#include <string_view>
#include <utility>
#include <vector>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "imm32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "shell32.lib")

namespace platform {

namespace {

// Preserve the shortcut behavior used before the clipboard refactor. Some
// targets route Ctrl+V through the active IME rather than the editor.
struct ImeStateGuard {
    HWND targetWnd = nullptr;
    HIMC context = nullptr;
    DWORD conversion = 0;
    DWORD sentence = 0;
    BOOL wasOpen = FALSE;
    bool changed = false;

    void Disable() {
        targetWnd = GetForegroundWindow();
        if (!targetWnd) return;
        context = ImmGetContext(targetWnd);
        if (!context) return;
        if (!ImmGetConversionStatus(context, &conversion, &sentence)) {
            ImmReleaseContext(targetWnd, context);
            context = nullptr;
            return;
        }
        wasOpen = ImmGetOpenStatus(context);
        if (conversion == IME_CMODE_ALPHANUMERIC && !wasOpen) return;
        ImmSetOpenStatus(context, FALSE);
        ImmSetConversionStatus(context, IME_CMODE_ALPHANUMERIC, 0);
        Sleep(15);
        changed = true;
    }

    ~ImeStateGuard() {
        if (!context) return;
        if (changed) {
            ImmSetConversionStatus(context, conversion, sentence);
            ImmSetOpenStatus(context, wasOpen);
        }
        ImmReleaseContext(targetWnd, context);
    }
};

// Clipboard paste is also supported by Scintilla; the native selection reader
// in selection_context.h deliberately supports only Edit/RichEdit (UTF-16).
static bool ReadWindowClassName(HWND hwnd, wchar_t (&buffer)[64]) {
    buffer[0] = L'\0';
    return hwnd && GetClassNameW(hwnd, buffer, 64) > 0;
}

static bool IsStandardEditControl(HWND hwnd) {
    wchar_t cls[64] = {};
    if (!ReadWindowClassName(hwnd, cls)) return false;
    return selection_context::IsNativeEditClass(cls) ||
           _wcsicmp(cls, L"Scintilla") == 0;
}

static bool IsWin32PasswordControl(HWND hwnd) {
    if (!selection_context::IsNativeEditWindow(hwnd)) return false;
    return (GetWindowLongPtrW(hwnd, GWL_STYLE) & ES_PASSWORD) != 0;
}

static bool IsWin32ReadOnlyEditControl(HWND hwnd) {
    if (!selection_context::IsNativeEditWindow(hwnd)) return false;
    return (GetWindowLongPtrW(hwnd, GWL_STYLE) & ES_READONLY) != 0;
}

struct ScopedWin32Handle {
    HANDLE handle = nullptr;
    ScopedWin32Handle() = default;
    explicit ScopedWin32Handle(HANDLE h) : handle(h) {}
    ~ScopedWin32Handle() {
        if (handle) CloseHandle(handle);
    }
    ScopedWin32Handle(const ScopedWin32Handle&) = delete;
    ScopedWin32Handle& operator=(const ScopedWin32Handle&) = delete;
};

static bool IsHigherIntegrityBlocked(DWORD targetIntegrityLevel,
                                     DWORD currentIntegrityLevel,
                                     bool currentHasUiAccess) {
    return targetIntegrityLevel > currentIntegrityLevel && !currentHasUiAccess;
}

static bool QueryTokenIntegrityLevel(HANDLE token, DWORD& outIntegrityLevel) {
    DWORD needed = 0;
    GetTokenInformation(token, TokenIntegrityLevel, nullptr, 0, &needed);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || needed == 0) {
        return false;
    }
    std::vector<BYTE> buffer(needed);
    if (!GetTokenInformation(token, TokenIntegrityLevel, buffer.data(), needed, &needed)) {
        return false;
    }
    const auto* mandatoryLabel = reinterpret_cast<const TOKEN_MANDATORY_LABEL*>(buffer.data());
    if (!mandatoryLabel || !mandatoryLabel->Label.Sid) {
        return false;
    }
    const UCHAR subAuthCount = *GetSidSubAuthorityCount(mandatoryLabel->Label.Sid);
    if (subAuthCount == 0) {
        return false;
    }
    outIntegrityLevel = *GetSidSubAuthority(mandatoryLabel->Label.Sid, subAuthCount - 1);
    return true;
}

static bool IsBlockedByUipi(HWND targetWindow) {
    if (!targetWindow) return false;
    DWORD targetPid = 0;
    GetWindowThreadProcessId(targetWindow, &targetPid);
    if (targetPid == 0 || targetPid == GetCurrentProcessId()) {
        return false;
    }
    ScopedWin32Handle targetProcess(
        OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, targetPid));
    if (!targetProcess.handle) {
        return GetLastError() == ERROR_ACCESS_DENIED;
    }
    HANDLE rawTargetToken = nullptr;
    if (!OpenProcessToken(targetProcess.handle, TOKEN_QUERY, &rawTargetToken)) {
        return GetLastError() == ERROR_ACCESS_DENIED;
    }
    ScopedWin32Handle targetToken(rawTargetToken);

    HANDLE rawSelfToken = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &rawSelfToken)) {
        return false;
    }
    ScopedWin32Handle selfToken(rawSelfToken);

    DWORD targetIl = 0;
    DWORD selfIl = 0;
    if (!QueryTokenIntegrityLevel(targetToken.handle, targetIl) ||
        !QueryTokenIntegrityLevel(selfToken.handle, selfIl)) {
        return false;
    }
    DWORD uiAccess = 0;
    DWORD uiAccessLen = sizeof(uiAccess);
    const bool hasUiAccess =
        GetTokenInformation(selfToken.handle, TokenUIAccess, &uiAccess,
                            sizeof(uiAccess), &uiAccessLen) &&
        uiAccess != 0;
    return IsHigherIntegrityBlocked(targetIl, selfIl, hasUiAccess);
}

static bool IsShellNonEditableSurface(HWND currentRoot, HWND fg, HWND focus) {
    wchar_t rootCls[64] = {};
    wchar_t fgCls[64] = {};
    wchar_t focusCls[64] = {};
    ReadWindowClassName(currentRoot, rootCls);
    ReadWindowClassName(fg, fgCls);
    ReadWindowClassName(focus, focusCls);

    if (_wcsicmp(rootCls, kMainClass) == 0 || _wcsicmp(rootCls, kHudClass) == 0 ||
        _wcsicmp(fgCls, kMainClass) == 0 || _wcsicmp(fgCls, kHudClass) == 0) {
        return true;
    }

    const bool focusIsStandardEdit = focus && IsStandardEditControl(focus);

    // Desktop (Progman / WorkerW): allow only if renaming an icon (Edit).
    if (_wcsicmp(rootCls, L"Progman") == 0) {
        return !focusIsStandardEdit;
    }
    if (_wcsicmp(rootCls, L"WorkerW") == 0) {
        if (focusIsStandardEdit) return false;
        return _wcsicmp(focusCls, L"WorkerW") == 0 ||
               _wcsicmp(focusCls, L"SHELLDLL_DefView") == 0 ||
               _wcsicmp(focusCls, L"SysListView32") == 0;
    }

    // Taskbar & system switchers / lock screen.
    if (_wcsicmp(rootCls, L"Shell_TrayWnd") == 0 ||
        _wcsicmp(rootCls, L"Shell_SecondaryTrayWnd") == 0) {
        return !focusIsStandardEdit;
    }
    if (_wcsicmp(rootCls, L"NotifyIconOverflowWindow") == 0 ||
        _wcsicmp(rootCls, L"TaskListThumbnailWnd") == 0 ||
        _wcsicmp(rootCls, L"MultitaskingViewFrame") == 0 ||
        _wcsicmp(rootCls, L"TaskSwitcherWnd") == 0 ||
        _wcsicmp(rootCls, L"ForegroundStaging") == 0 ||
        _wcsicmp(rootCls, L"XamlExplorerHostPopupWindow") == 0 ||
        _wcsicmp(rootCls, L"LockApp") == 0) {
        return true;
    }

    // Explorer non-editable views (renaming a file uses Edit -> allowed).
    if (_wcsicmp(rootCls, L"CabinetWClass") == 0) {
        if (focusIsStandardEdit) return false;
        return _wcsicmp(focusCls, L"CabinetWClass") == 0 ||
               _wcsicmp(focusCls, L"DirectUIHWND") == 0 ||
               _wcsicmp(focusCls, L"SysListView32") == 0 ||
               _wcsicmp(focusCls, L"SysTreeView32") == 0 ||
               _wcsicmp(focusCls, L"SHELLDLL_DefView") == 0 ||
               _wcsicmp(focusCls, L"ToolbarWindow32") == 0 ||
               _wcsicmp(focusCls, L"ReBarWindow32") == 0;
    }

    return false;
}

enum class PasteShortcut { CtrlV, LeftAltV, Unsupported };

struct ScrcpyPasteOptions {
    PasteShortcut shortcut = PasteShortcut::CtrlV;
    bool autosyncDisabled = false;
    bool legacyPaste = false;

    InjectionFailureReason Check(std::wstring_view text) const {
        if (legacyPaste && std::ranges::any_of(text, [](wchar_t ch) { return ch > 0x7F; })) {
            return InjectionFailureReason::ScrcpyLegacyPaste;
        }
        return shortcut == PasteShortcut::Unsupported
            ? InjectionFailureReason::UnsupportedScrcpyPasteShortcut
            : InjectionFailureReason::None;
    }
};

ScrcpyPasteOptions ScrcpyPasteOptionsFromCommandLine(const std::wstring& commandLine) {
    int count = 0;
    const std::unique_ptr<wchar_t*[], decltype(&LocalFree)> args(
        CommandLineToArgvW(commandLine.c_str(), &count), &LocalFree);
    if (!args) return {};

    ScrcpyPasteOptions options;
    std::wstring_view modifiers = L"lalt,lsuper";
    constexpr std::wstring_view modifierOption = L"--shortcut-mod=";
    for (int i = 1; i < count; ++i) {
        const std::wstring_view arg = args[i];
        if (arg == L"--") break;
        if (arg == L"--no-clipboard-autosync") {
            // Fail closed if a separate argument to an option could look like our flag.
            const std::wstring_view previous = i == 1 ? L"" : args[i - 1];
            options.autosyncDisabled |= !previous.starts_with(L'-') || previous.contains(L'=') ||
                previous.starts_with(L"--no-") || previous == L"--stay-awake" ||
                previous == L"--window-borderless" || previous == L"--legacy-paste";
        } else if (arg == L"--legacy-paste") {
            options.legacyPaste = true;
        } else if (arg.starts_with(modifierOption)) {
            modifiers = arg.substr(modifierOption.size());
        } else if (arg == L"--shortcut-mod" && i + 1 < count) {
            modifiers = args[++i];
        }
    }
    if (!options.autosyncDisabled) return options;
    options.shortcut = PasteShortcut::Unsupported;
    for (const auto key : modifiers | std::views::split(L',')) {
        const std::wstring_view name(key.begin(), key.end());
        if (name == L"lalt") {
            options.shortcut = PasteShortcut::LeftAltV;
            break;
        }
        if (name == L"lctrl") options.shortcut = PasteShortcut::CtrlV;
    }
    return options;
}

ScrcpyPasteOptions ReadScrcpyPasteOptions(HANDLE process) {
    // Windows does not expose another process's command line through GetProcessInformation.
    // If the optional query fails, use the default Ctrl+V and autosync timing.
    using QueryProcess = NTSTATUS (NTAPI*)(HANDLE, PROCESSINFOCLASS, PVOID, ULONG, PULONG);
    const auto query = reinterpret_cast<QueryProcess>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess"));
    if (!process || !query) return {};

    constexpr auto commandLineClass = static_cast<PROCESSINFOCLASS>(60);
    constexpr ULONG maxBytes = sizeof(UNICODE_STRING) + 32768 * sizeof(wchar_t);
    ULONG bytes = 0;
    query(process, commandLineClass, nullptr, 0, &bytes);
    if (bytes < sizeof(UNICODE_STRING) || bytes > maxBytes) return {};

    std::vector<std::byte> buffer(bytes);
    if (query(process, commandLineClass, buffer.data(), bytes, nullptr) < 0) {
        return {};
    }
    UNICODE_STRING text{};
    std::memcpy(&text, buffer.data(), sizeof(text));
    const auto begin = reinterpret_cast<uintptr_t>(buffer.data());
    const auto address = reinterpret_cast<uintptr_t>(text.Buffer);
    if (address < begin + sizeof(text) || address > begin + bytes ||
        text.Length % sizeof(wchar_t) || text.Length > begin + bytes - address) {
        return {};
    }
    std::wstring commandLine(text.Length / sizeof(wchar_t), L'\0');
    std::memcpy(commandLine.data(), text.Buffer, text.Length);
    return ScrcpyPasteOptionsFromCommandLine(commandLine);
}

static bool SendPasteShortcut(PasteShortcut shortcut) {
    INPUT inputs[4] = {};
    inputs[0].type = INPUT_KEYBOARD;
    if (shortcut == PasteShortcut::LeftAltV) {
        // SDL identifies left Alt by its scan code in WM_SYSKEYDOWN.
        inputs[0].ki.wScan = static_cast<WORD>(MapVirtualKeyW(VK_LMENU, MAPVK_VK_TO_VSC));
        if (!inputs[0].ki.wScan) return false;
        inputs[0].ki.dwFlags = KEYEVENTF_SCANCODE;
    } else {
        if (shortcut != PasteShortcut::CtrlV) return false;
        inputs[0].ki.wVk = VK_CONTROL;
    }
    inputs[1].type = INPUT_KEYBOARD;
    inputs[1].ki.wVk = 'V';
    inputs[2].type = INPUT_KEYBOARD;
    inputs[2].ki.wVk = 'V';
    inputs[2].ki.dwFlags = KEYEVENTF_KEYUP;
    inputs[3] = inputs[0];
    inputs[3].ki.dwFlags |= KEYEVENTF_KEYUP;
    if (SendInput(4, inputs, sizeof(INPUT)) == 4) return true;
    INPUT release[2] = {inputs[2], inputs[3]};
    SendInput(2, release, sizeof(INPUT));
    return false;
}

static HWND GetFocusedWindowForForeground(HWND fg) {
    if (!fg) return nullptr;
    DWORD threadId = GetWindowThreadProcessId(fg, nullptr);
    GUITHREADINFO gti = { sizeof(gti) };
    if (GetGUIThreadInfo(threadId, &gti) && gti.hwndFocus) {
        return gti.hwndFocus;
    }
    return fg;
}

static bool MatchesRequiredFocus(HWND foreground, HWND requiredFocus) {
    return !requiredFocus || (GetForegroundWindow() == foreground &&
                              GetFocusedWindowForForeground(foreground) == requiredFocus);
}

struct PendingFallbackCopy {
    bool active = false;
    std::wstring text;
    bool excludeFromHistory = true;
};

static std::unique_ptr<selection_context::ClipboardSnapshot> s_pendingClipboardRestore;
static PendingFallbackCopy s_pendingFallbackCopy;
static std::wstring s_cancelledCopy;
static LPARAM s_cancelledCopyToken = 0;
static DWORD s_expectedClipboardSeq = 0;
static bool s_clipboardPastePending = false;
static bool s_restoreAfterPaste = true;
static ULONG_PTR s_clipboardPasteToken = 0;
static UINT s_clipboardRestoreFailures = 0;
static ULONGLONG s_lastClipboardRestoreLogTick = 0;
static ULONGLONG s_clipboardPasteStartTick = 0;
static ULONGLONG s_lastClipboardPasteLogTick = 0;
static bool s_clipboardPasteWaitLogged = false;

constexpr UINT kProtectedShortcutReadMs = 500;
constexpr UINT kScrcpyClipboardEchoWaitMs = 500;

struct ProtectedShortcutPaste {
    HWND foreground = nullptr;
    HWND focus = nullptr;
    DWORD processId = 0;
    uint64_t attemptId = 0;
    ULONGLONG restoreAfterReadAt = 0;
    HGLOBAL delayedText = nullptr;
    bool sent = false;
    bool copyOnFailure = false;
    bool waitForClipboardEcho = false;
};

static ProtectedShortcutPaste s_shortcutPaste;

bool IsPendingClipboardStillOurs() {
    if (s_pendingClipboardRestore && s_pendingClipboardRestore->FlushPending()) {
        return s_pendingClipboardRestore->IsCurrentOleClipboard();
    }
    return s_expectedClipboardSeq != 0 &&
           GetClipboardOwner() == g_mainWindow &&
           GetClipboardSequenceNumber() == s_expectedClipboardSeq;
}

bool WriteClipboardFallbackTextImmediate(const std::wstring& text, bool excludeFromHistory,
                                         DWORD* expectedSequence = nullptr) {
    if (!g_mainWindow || text.empty()) return false;
    for (int attempt = 0; attempt < 3; ++attempt) {
        const DWORD seq = GetClipboardSequenceNumber();
        if (!seq || (expectedSequence && seq != *expectedSequence)) return false;
        const auto write = selection_context::SetClipboardText(
            text, g_mainWindow, seq, excludeFromHistory);
        if (write.written) return true;
        if (expectedSequence && write.changed && write.sequence) *expectedSequence = write.sequence;
        // An unchanged sequence also covers OpenClipboard/EmptyClipboard
        // contention. Retrying only after a sequence change abandoned exactly
        // the transient failures that the fallback is supposed to survive.
        if (attempt + 1 < 3) Sleep(10);
    }
    return false;
}

void ReportClipboardRestoreFailure() {
    const ULONGLONG now = GetTickCount64();
    if (s_clipboardRestoreFailures < UINT_MAX) ++s_clipboardRestoreFailures;
    if (s_clipboardRestoreFailures == 1 || now - s_lastClipboardRestoreLogTick >= 60000) {
        s_lastClipboardRestoreLogTick = now;
        PostMessageW(g_mainWindow, kClipboardDiagnosticMessage, kClipboardRestoreFailed,
                     static_cast<LPARAM>(s_clipboardRestoreFailures));
    }
}

bool RestorePendingClipboard() {
    // Clipboard ownership can change without consuming the queued WM_PASTE.
    if (s_clipboardPastePending) return false;
    if (!s_pendingClipboardRestore && !s_pendingFallbackCopy.active) return true;
    const bool stillOurs = IsPendingClipboardStillOurs();
    if (!stillOurs) {
        if (s_pendingFallbackCopy.active && g_mainWindow) {
            // Match the notification to the queued text even if another result
            // has replaced the tray cache before the UI handles this message.
            s_cancelledCopy = std::move(s_pendingFallbackCopy.text);
            if (!PostMessageW(g_mainWindow, kClipboardDiagnosticMessage,
                              kClipboardFallbackCancelled, ++s_cancelledCopyToken)) {
                s_cancelledCopy.clear();
            }
        }
        if (s_pendingClipboardRestore) {
            s_pendingClipboardRestore->Dismiss();
            s_pendingClipboardRestore.reset();
        }
        s_pendingFallbackCopy = {};
        s_clipboardPastePending = false;
        ++s_clipboardPasteToken;
        s_clipboardRestoreFailures = 0;
    } else if (s_pendingFallbackCopy.active) {
        if (!WriteClipboardFallbackTextImmediate(s_pendingFallbackCopy.text,
                                                s_pendingFallbackCopy.excludeFromHistory,
                                                &s_expectedClipboardSeq)) {
            ReportClipboardRestoreFailure();
            return false;
        }
        if (s_pendingClipboardRestore) {
            s_pendingClipboardRestore->Dismiss();
            s_pendingClipboardRestore.reset();
        }
        s_pendingFallbackCopy = {};
        s_clipboardRestoreFailures = 0;
        if (g_mainWindow) {
            PostMessageW(g_mainWindow, kClipboardDiagnosticMessage, kClipboardFallbackCopied, 0);
        }
    } else if (!s_pendingClipboardRestore->Restore()) {
        ReportClipboardRestoreFailure();
        return false;
    } else {
        s_pendingClipboardRestore.reset();
        s_clipboardRestoreFailures = 0;
    }
    if (g_mainWindow) KillTimer(g_mainWindow, kClipboardRestoreTimer);
    return true;
}

void CALLBACK ClipboardPasteComplete(HWND, UINT, ULONG_PTR token, LRESULT) {
    if (token != s_clipboardPasteToken) return;
    s_clipboardPastePending = false;
    if (!s_restoreAfterPaste && !s_pendingFallbackCopy.active && s_pendingClipboardRestore) {
        s_pendingClipboardRestore->Dismiss();
        s_pendingClipboardRestore.reset();
        s_clipboardRestoreFailures = 0;
        if (g_mainWindow) KillTimer(g_mainWindow, kClipboardRestoreTimer);
        return;
    }
    if (!RestorePendingClipboard() && g_mainWindow)
        SetTimer(g_mainWindow, kClipboardRestoreTimer, 50, nullptr);
}

void RestoreOrRetry(std::unique_ptr<selection_context::ClipboardSnapshot> snapshot,
                    DWORD expectedSequence) {
    if (!snapshot) return;
    if (!expectedSequence || GetClipboardOwner() != g_mainWindow ||
        GetClipboardSequenceNumber() != expectedSequence) {
        snapshot->Dismiss();
        return;
    }
    if (snapshot->Restore()) return;
    if (snapshot->FlushPending() && !snapshot->IsCurrentOleClipboard()) {
        snapshot->Dismiss();
        return;
    }
    s_clipboardRestoreFailures = 0;
    ReportClipboardRestoreFailure();
    s_restoreAfterPaste = true;
    s_expectedClipboardSeq = GetClipboardSequenceNumber();
    s_pendingClipboardRestore = std::move(snapshot);
    if (g_mainWindow) SetTimer(g_mainWindow, kClipboardRestoreTimer, 50, nullptr);
}

bool IsShortcutTargetFocused() {
    DWORD pid = 0;
    return GetForegroundWindow() == s_shortcutPaste.foreground &&
           GetWindowThreadProcessId(s_shortcutPaste.foreground, &pid) &&
           pid == s_shortcutPaste.processId &&
           GetFocusedWindowForForeground(s_shortcutPaste.foreground) == s_shortcutPaste.focus;
}

void FinishProtectedShortcutPaste(bool notify) {
    const bool read = s_shortcutPaste.sent && !s_shortcutPaste.delayedText;
    if (s_shortcutPaste.delayedText) {
        if (notify && s_shortcutPaste.copyOnFailure && !s_pendingFallbackCopy.active &&
            IsPendingClipboardStillOurs() && IsShortcutTargetFocused() &&
            !IsCurrentFocusWin32Password()) {
            const auto* text = static_cast<const wchar_t*>(GlobalLock(s_shortcutPaste.delayedText));
            if (text) {
                s_pendingFallbackCopy = {true, text, true};
                GlobalUnlock(s_shortcutPaste.delayedText);
            }
        }
        GlobalFree(s_shortcutPaste.delayedText);
    }
    if (notify && g_mainWindow) {
        PostMessageW(g_mainWindow, kClipboardDiagnosticMessage,
                     read ? kClipboardShortcutRead : kClipboardShortcutUnread,
                     static_cast<LPARAM>(s_shortcutPaste.attemptId));
    }
    s_shortcutPaste = {};
    s_clipboardPastePending = false;
}

}  // namespace

void OnClipboardRenderFormat(UINT format) {
    if (format != CF_UNICODETEXT || !s_shortcutPaste.delayedText || !s_shortcutPaste.sent ||
        !IsPendingClipboardStillOurs() || !IsShortcutTargetFocused()) return;

    // SDL opens the clipboard with its window, so background readers cannot take
    // the temporary text or make an unread shortcut look successful.
    const HWND reader = GetOpenClipboardWindow();
    DWORD readerPid = 0;
    if (!reader || selection_context::TopLevelWindow(reader) != s_shortcutPaste.foreground ||
        !GetWindowThreadProcessId(reader, &readerPid) || readerPid != s_shortcutPaste.processId) return;

    if (SetClipboardData(CF_UNICODETEXT, s_shortcutPaste.delayedText)) {
        s_shortcutPaste.delayedText = nullptr;
        s_expectedClipboardSeq = GetClipboardSequenceNumber();
        // shortcut: scrcpy skips an equal clipboard echo within this window. A
        // later independent write needs scrcpy's --no-clipboard-autosync to prevent it.
        const UINT delay = s_shortcutPaste.waitForClipboardEcho ? kScrcpyClipboardEchoWaitMs
                                                               : USER_TIMER_MINIMUM;
        s_shortcutPaste.restoreAfterReadAt = GetTickCount64() + delay;
        SetTimer(g_mainWindow, kClipboardRestoreTimer, delay, nullptr);
    }
}

void OnClipboardRestoreTimer() {
    if (s_shortcutPaste.foreground) {
        if (IsPendingClipboardStillOurs()) {
            const auto now = GetTickCount64();
            if (s_shortcutPaste.delayedText) {
                if (now - s_clipboardPasteStartTick < kProtectedShortcutReadMs &&
                    IsShortcutTargetFocused()) return;
            } else if (now < s_shortcutPaste.restoreAfterReadAt) {
                return;
            }
        }
        FinishProtectedShortcutPaste(true);
    }
    if (RestorePendingClipboard()) return;
    if (s_clipboardPastePending) {
        const ULONGLONG now = GetTickCount64();
        if (now - s_clipboardPasteStartTick >= 10000 &&
            (!s_clipboardPasteWaitLogged || now - s_lastClipboardPasteLogTick >= 60000)) {
            s_clipboardPasteWaitLogged = true;
            s_lastClipboardPasteLogTick = now;
            PostMessageW(g_mainWindow, kClipboardDiagnosticMessage, kClipboardPasteStillPending,
                         static_cast<LPARAM>(now - s_clipboardPasteStartTick));
        }
    }
    if (g_mainWindow)
        SetTimer(g_mainWindow, kClipboardRestoreTimer, s_clipboardPastePending ? 1000 : 250, nullptr);
}

void CleanupClipboardOnExit() {
    if (g_mainWindow) KillTimer(g_mainWindow, kClipboardRestoreTimer);
    if (s_shortcutPaste.foreground) FinishProtectedShortcutPaste(false);
    if (s_clipboardPastePending) {
        // Exiting cannot cancel another thread's WM_PASTE; leave its data untouched.
        if (s_pendingClipboardRestore) {
            s_pendingClipboardRestore->Dismiss();
            s_pendingClipboardRestore.reset();
        }
        s_pendingFallbackCopy = {};
        s_clipboardPastePending = false;
        ++s_clipboardPasteToken;
        return;
    }
    s_clipboardPastePending = false;
    ++s_clipboardPasteToken;
    if (!s_restoreAfterPaste && !s_pendingFallbackCopy.active && s_pendingClipboardRestore) {
        s_pendingClipboardRestore->Dismiss();
        s_pendingClipboardRestore.reset();
    }
    for (int attempt = 0;
         attempt < 5 && (s_pendingClipboardRestore || s_pendingFallbackCopy.active);
         ++attempt) {
        if (RestorePendingClipboard()) break;
        Sleep(50);
    }
    s_pendingFallbackCopy = {};
    if (s_pendingClipboardRestore) {
        debug_log::Write("[Clipboard] Restore failed during shutdown");
        s_pendingClipboardRestore->Dismiss();
        s_pendingClipboardRestore.reset();
    }
}

namespace {

// Records the successful injection so the undo/organize/learning consumers can
// line up with what the host application now contains.
uint64_t RecordCompletedInjection(const std::wstring& text,
                              injection_ledger::InjectionMethod method,
                              HWND foreground,
                              HWND focusWindow,
                              bool hasPreSelection,
                              const std::wstring& preSelectionText,
                              const platform::InjectionContext* context) {
    injection_ledger::Record record;
    record.injectedText = text;
    record.method = method;
    record.targetWindow = selection_context::TopLevelWindow(foreground);
    record.focusWindow = focusWindow;
    if (focusWindow) GetWindowThreadProcessId(focusWindow, &record.focusProcessId);
    record.tickMs = GetTickCount();
    record.hasPreSelection = hasPreSelection;
    record.preSelectionText = preSelectionText;
    if (context) {
        record.sourceText = context->sourceText;
        record.sensitive = context->sensitive;
        record.llmApplied = context->llmApplied;
    }
    return injection_ledger::RecordInjection(std::move(record));
}

}  // namespace

bool SendUnicodeText(const std::wstring& text, HWND expectedForeground, HWND requiredFocus) {
    const HWND fg = GetForegroundWindow();
    if (!text.empty() && !fg) return false;
    if (expectedForeground != nullptr && fg != expectedForeground) return false;
    const HWND target = expectedForeground ? expectedForeground : fg;
    for (wchar_t ch : text) {
        if (GetForegroundWindow() != target || !MatchesRequiredFocus(target, requiredFocus)) return false;
        INPUT inputs[2] = {};
        inputs[0].type = INPUT_KEYBOARD;
        inputs[0].ki.wScan = ch;
        inputs[0].ki.dwFlags = KEYEVENTF_UNICODE;
        inputs[1].type = INPUT_KEYBOARD;
        inputs[1].ki.wScan = ch;
        inputs[1].ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
        const UINT sent = SendInput(2, inputs, sizeof(INPUT));
        if (sent != 2) {
            if (sent == 1) SendInput(1, &inputs[1], sizeof(INPUT));
            return false;
        }
        Sleep(1);
    }
    return true;
}

bool PasteViaClipboard(HWND focus, const std::wstring& text, bool restoreClipboard,
                       bool* shortcutAttempted = nullptr,
                       PasteShortcut shortcut = PasteShortcut::CtrlV,
                       HWND requiredFocus = nullptr) {
    if (shortcutAttempted) *shortcutAttempted = false;
    if (!g_mainWindow || !RestorePendingClipboard()) return false;
    const HWND root = selection_context::TopLevelWindow(focus);
    if (!MatchesRequiredFocus(root, requiredFocus)) return false;
    const DWORD originalSequence = GetClipboardSequenceNumber();
    if (!originalSequence) return false;

    // Fast mode deliberately follows the legacy delivery contract: write the
    // transcript once and paste it as a block. Do not enumerate/materialize
    // every existing clipboard format first. Rich, delayed-rendered, or
    // application-private formats are allowed to be present; requiring a
    // complete rollback snapshot here made ordinary browser pastes fall back
    // to slow Unicode input before the write was even attempted.
    if (!restoreClipboard) {
        const auto write = selection_context::SetClipboardText(
            text, g_mainWindow, originalSequence, false);
        if (!write.written) return false;
        if (GetForegroundWindow() != root ||
            GetClipboardOwner() != g_mainWindow ||
            GetClipboardSequenceNumber() != write.sequence) {
            return false;
        }
        ImeStateGuard ime;
        ime.Disable();
        // Switching the IME can yield to the target's message loop. Recheck
        // before submitting a shortcut that might paste into another window.
        if (GetForegroundWindow() != root || !MatchesRequiredFocus(root, requiredFocus) ||
            GetClipboardOwner() != g_mainWindow ||
            GetClipboardSequenceNumber() != write.sequence) return false;
        if (shortcutAttempted) *shortcutAttempted = true;
        return SendPasteShortcut(shortcut);
    }

    auto snapshot = std::make_unique<selection_context::ClipboardSnapshot>();
    if (!snapshot->Readable() || GetClipboardSequenceNumber() != originalSequence) {
        snapshot->Dismiss();
        return false;
    }

    const auto write = selection_context::SetClipboardText(
        text, g_mainWindow, originalSequence, restoreClipboard);
    if (!write.written) {
        if (write.changed) RestoreOrRetry(std::move(snapshot), write.sequence);
        else snapshot->Dismiss();
        return false;
    }

    s_expectedClipboardSeq = write.sequence;
    s_pendingClipboardRestore = std::move(snapshot);
    s_clipboardPastePending = true;
    s_restoreAfterPaste = restoreClipboard;
    s_clipboardRestoreFailures = 0;
    s_clipboardPasteStartTick = GetTickCount64();
    s_clipboardPasteWaitLogged = false;
    const ULONG_PTR token = ++s_clipboardPasteToken;
    SetTimer(g_mainWindow, kClipboardRestoreTimer, 10000, nullptr);
    if (!MatchesRequiredFocus(root, requiredFocus) ||
        !SendMessageCallbackW(focus, WM_PASTE, 0, 0, ClipboardPasteComplete, token)) {
        s_clipboardPastePending = false;
        s_restoreAfterPaste = true;
        if (!RestorePendingClipboard() && g_mainWindow)
            SetTimer(g_mainWindow, kClipboardRestoreTimer, 50, nullptr);
        return false;
    }
    return true;
}

static bool PasteViaProtectedShortcut(HWND foreground, HWND focus, DWORD pid,
                                      const std::wstring& text, const InjectionContext* context,
                                      const ScrcpyPasteOptions& options) {
    if (!g_mainWindow || !RestorePendingClipboard()) return false;
    const DWORD originalSequence = GetClipboardSequenceNumber();
    if (!originalSequence) return false;
    auto snapshot = std::make_unique<selection_context::ClipboardSnapshot>();
    if (!snapshot->Readable() || GetClipboardSequenceNumber() != originalSequence) return false;

    s_shortcutPaste = {
        .foreground = foreground,
        .focus = focus,
        .processId = pid,
        .attemptId = context ? context->attemptId : 0,
        .copyOnFailure = context ? context->copyToClipboardOnFailure : g_config.copyToClipboardOnFailure,
        .waitForClipboardEcho = !options.autosyncDisabled,
    };
    const auto write = selection_context::SetClipboardText(
        text, g_mainWindow, originalSequence, true, &s_shortcutPaste.delayedText);
    if (!write.written) {
        FinishProtectedShortcutPaste(false);
        if (write.changed) RestoreOrRetry(std::move(snapshot), write.sequence);
        return false;
    }

    s_expectedClipboardSeq = write.sequence;
    s_pendingClipboardRestore = std::move(snapshot);
    s_restoreAfterPaste = true;
    s_clipboardPastePending = true;
    s_clipboardRestoreFailures = 0;
    s_clipboardPasteStartTick = GetTickCount64();
    ImeStateGuard ime;
    ime.Disable();
    if (IsShortcutTargetFocused() && IsPendingClipboardStillOurs() &&
        SetTimer(g_mainWindow, kClipboardRestoreTimer, kProtectedShortcutReadMs, nullptr)) {
        s_shortcutPaste.sent = true;
        if (SendPasteShortcut(options.shortcut)) return true;
    }
    FinishProtectedShortcutPaste(false);
    if (!RestorePendingClipboard()) SetTimer(g_mainWindow, kClipboardRestoreTimer, 50, nullptr);
    return false;
}

const char* InjectionFailureReasonName(InjectionFailureReason reason) {
    switch (reason) {
    case InjectionFailureReason::None: return "none";
    case InjectionFailureReason::NoForegroundWindow: return "no_foreground_window";
    case InjectionFailureReason::BlockedByUipi: return "blocked_by_uipi";
    case InjectionFailureReason::NonEditableShellSurface: return "non_editable_shell_surface";
    case InjectionFailureReason::DisabledOrReadOnlyControl: return "disabled_or_readonly_control";
    case InjectionFailureReason::WindowSwitchedAfterStop: return "window_switched_after_stop";
    case InjectionFailureReason::SensitiveTarget: return "sensitive_target";
    case InjectionFailureReason::NoTextFocus: return "no_text_focus";
    case InjectionFailureReason::RetryTargetUnverified: return "retry_target_unverified";
    case InjectionFailureReason::UnsupportedScrcpyPasteShortcut: return "unsupported_scrcpy_paste_shortcut";
    case InjectionFailureReason::ScrcpyLegacyPaste: return "scrcpy_legacy_paste";
    case InjectionFailureReason::SelectionRewriteSkipped: return "selection_rewrite_skipped";
    case InjectionFailureReason::DeliveryFailed: return "delivery_failed";
    }
    return "unknown";
}

std::wstring TakeCancelledClipboardCopy(LPARAM token) {
    if (token != s_cancelledCopyToken) return {};
    return std::exchange(s_cancelledCopy, {});
}

void ClearClipboardRecovery() {
    s_cancelledCopy.clear();
    s_pendingFallbackCopy = {};
    s_shortcutPaste.copyOnFailure = false;
}

void InvalidatePendingClipboardRestore() {
    if (s_shortcutPaste.foreground) FinishProtectedShortcutPaste(false);
    s_clipboardPastePending = false;
    ++s_clipboardPasteToken;
    s_pendingFallbackCopy = {};
    if (s_pendingClipboardRestore) {
        s_pendingClipboardRestore->Dismiss();
        s_pendingClipboardRestore.reset();
    }
    s_clipboardRestoreFailures = 0;
    if (g_mainWindow) KillTimer(g_mainWindow, kClipboardRestoreTimer);
}

bool IsCurrentFocusWin32Password() {
    HWND fg = GetForegroundWindow();
    if (!fg || !IsWindow(fg)) return false;
    if (IsWin32PasswordControl(fg)) return true;
    HWND focus = GetFocusedWindowForForeground(fg);
    return focus != fg && IsWin32PasswordControl(focus);
}

ClipboardCopyStatus CopyTextToClipboardFallback(const std::wstring& text,
                                 bool excludeFromHistory,
                                 bool confirmedSensitiveAtStart,
                                 bool* skippedDueToPassword,
                                 bool checkCurrentFocusPassword) {
    if (skippedDueToPassword) *skippedDueToPassword = false;
    if (text.empty()) return ClipboardCopyStatus::Failed;
    if (confirmedSensitiveAtStart ||
        (checkCurrentFocusPassword && IsCurrentFocusWin32Password())) {
        if (skippedDueToPassword) *skippedDueToPassword = true;
        return ClipboardCopyStatus::Failed;
    }
    if (!g_mainWindow) return ClipboardCopyStatus::Failed;
    if (s_clipboardPastePending) {
        s_pendingFallbackCopy.active = true;
        s_pendingFallbackCopy.text = text;
        s_pendingFallbackCopy.excludeFromHistory = excludeFromHistory;
        return ClipboardCopyStatus::Pending;
    }
    InvalidatePendingClipboardRestore();
    return WriteClipboardFallbackTextImmediate(text, excludeFromHistory)
        ? ClipboardCopyStatus::Copied : ClipboardCopyStatus::Failed;
}

namespace {

struct TargetAssessment {
    InjectionFailureReason failure = InjectionFailureReason::None;
    HWND fg = nullptr;
    HWND currentRoot = nullptr;
    HWND focus = nullptr;
};

static bool HasWindowSwitchedAfterStop(const InjectionContext* context, HWND currentRoot) {
    if (!context || !context->fallbackOnWindowSwitch || context->stopRootWindow == nullptr) {
        return false;
    }
    if (!IsWindow(context->stopRootWindow) || currentRoot != context->stopRootWindow) {
        return true;
    }
    if (context->stopRootProcessId != 0) {
        DWORD currentRootPid = 0;
        GetWindowThreadProcessId(currentRoot, &currentRootPid);
        if (currentRootPid != context->stopRootProcessId) {
            return true;
        }
    }
    return false;
}

TargetAssessment AssessInjectionTarget(const InjectionContext* context) {
    TargetAssessment assessment;
    HWND fg = GetForegroundWindow();
    if (!fg || !IsWindow(fg) || IsIconic(fg)) {
        assessment.failure = InjectionFailureReason::NoForegroundWindow;
        return assessment;
    }
    HWND currentRoot = selection_context::TopLevelWindow(fg);
    if (!currentRoot || !IsWindow(currentRoot) || IsIconic(currentRoot)) {
        assessment.failure = InjectionFailureReason::NoForegroundWindow;
        return assessment;
    }

    assessment.fg = fg;
    assessment.currentRoot = currentRoot;

    if (HasWindowSwitchedAfterStop(context, currentRoot)) {
        assessment.failure = InjectionFailureReason::WindowSwitchedAfterStop;
        return assessment;
    }

    // Unknown focus or editability is not proof of a non-editable target.
    if (context && context->confirmedSensitiveAtDelivery) {
        assessment.failure = InjectionFailureReason::SensitiveTarget;
        return assessment;
    }
    if (context && context->confirmedNoTextFocusAtDelivery) {
        assessment.failure = InjectionFailureReason::NoTextFocus;
        return assessment;
    }
    if (context && context->retryTargetUnverified) {
        assessment.failure = InjectionFailureReason::RetryTargetUnverified;
        return assessment;
    }

    HWND focus = GetFocusedWindowForForeground(fg);
    assessment.focus = focus;
    if (context && context->verifiedDeliveryFocus && focus != context->verifiedDeliveryFocus) {
        assessment.failure = InjectionFailureReason::RetryTargetUnverified;
        return assessment;
    }

    if (IsShellNonEditableSurface(currentRoot, fg, focus)) {
        assessment.failure = InjectionFailureReason::NonEditableShellSurface;
        return assessment;
    }

    if (IsBlockedByUipi(fg) || (focus && focus != fg && IsBlockedByUipi(focus))) {
        assessment.failure = InjectionFailureReason::BlockedByUipi;
        return assessment;
    }

    if (!IsWindowEnabled(currentRoot) || !IsWindowEnabled(fg) ||
        (focus && IsWindow(focus) && !IsWindowEnabled(focus)) ||
        IsWin32ReadOnlyEditControl(focus)) {
        assessment.failure = InjectionFailureReason::DisabledOrReadOnlyControl;
        return assessment;
    }

    return assessment;
}

void PopulateFallbackOutcome(InjectionOutcome& outcome,
                             const std::wstring& text,
                             const InjectionContext* context) {
    const bool shouldCopy = context ? context->copyToClipboardOnFailure
                                    : g_config.copyToClipboardOnFailure;
    const bool confirmedSensitive =
        context && (context->confirmedSensitiveAtStart || context->confirmedSensitiveAtDelivery);
    if (!shouldCopy) {
        if (confirmedSensitive || IsCurrentFocusWin32Password()) {
            outcome.skippedDueToPassword = true;
        }
        return;
    }
    const ClipboardCopyStatus copyStatus = CopyTextToClipboardFallback(
        text,
        /*excludeFromHistory=*/g_config.restoreClipboardAfterPaste,
        confirmedSensitive,
        &outcome.skippedDueToPassword,
        /*checkCurrentFocusPassword=*/true);
    outcome.copiedToClipboard = copyStatus == ClipboardCopyStatus::Copied;
    outcome.clipboardCopyPending = copyStatus == ClipboardCopyStatus::Pending;
}

}  // namespace

InjectionOutcome PasteTextImeAwareWithOutcome(const std::wstring& text,
                                              bool forceUnicodeInput,
                                              const InjectionContext* context) {
    InjectionOutcome outcome;
    if (text.empty()) {
        outcome.delivered = true;
        return outcome;
    }

    const TargetAssessment target = AssessInjectionTarget(context);
    if (target.failure != InjectionFailureReason::None) {
        outcome.reason = target.failure;
        PopulateFallbackOutcome(outcome, text, context);
        return outcome;
    }
    const HWND requiredFocus = context ? context->verifiedDeliveryFocus : nullptr;

    bool hasPreSelection = false;
    std::wstring preSelectionText;
    if (context && context->capturePreSelection) {
        // Must run before the text lands: the paste replaces the selection.
        SelectionContext selection = selection_context::Capture();
        if (selection.Usable() && !selection.selectedText.empty()) {
            hasPreSelection = true;
            preSelectionText = selection.selectedText;
        }
    }
    const auto finish = [&](injection_ledger::InjectionMethod method, HWND foreground,
                            HWND focusWindow) {
        outcome.injectionSequence = RecordCompletedInjection(
            text, method, foreground, focusWindow, hasPreSelection, preSelectionText, context);
        outcome.delivered = true;
        outcome.inputUnverified = method != injection_ledger::InjectionMethod::ClipboardPaste;
        outcome.reason = InjectionFailureReason::None;
        return outcome;
    };
    const auto failDelivery = [&](InjectionFailureReason defaultReason) {
        HWND nowFg = GetForegroundWindow();
        if (!nowFg || !IsWindow(nowFg) || IsIconic(nowFg)) {
            outcome.reason = InjectionFailureReason::NoForegroundWindow;
        } else {
            HWND nowRoot = selection_context::TopLevelWindow(nowFg);
            if (HasWindowSwitchedAfterStop(context, nowRoot)) {
                outcome.reason = InjectionFailureReason::WindowSwitchedAfterStop;
            } else if (!MatchesRequiredFocus(target.fg, requiredFocus)) {
                outcome.reason = InjectionFailureReason::RetryTargetUnverified;
            } else {
                outcome.reason = defaultReason;
            }
        }
        PopulateFallbackOutcome(outcome, text, context);
        return outcome;
    };

    if (GetForegroundWindow() != target.fg || !MatchesRequiredFocus(target.fg, requiredFocus)) {
        return failDelivery(InjectionFailureReason::DeliveryFailed);
    }

    if (forceUnicodeInput) {
        if (!SendUnicodeText(text, target.fg, requiredFocus)) {
            return failDelivery(InjectionFailureReason::DeliveryFailed);
        }
        return finish(injection_ledger::InjectionMethod::UnicodeInput, target.fg, target.focus);
    }

    HWND fg = target.fg;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    wchar_t processName[MAX_PATH] = {};
    const ScopedWin32Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    if (process.handle) {
        DWORD size = MAX_PATH;
        QueryFullProcessImageNameW(process.handle, 0, processName, &size);
    }

    bool isWeChat = wcsstr(processName, L"WeChat") || wcsstr(processName, L"wechat") ||
                    wcsstr(processName, L"Weixin") || wcsstr(processName, L"weixin");
    if (isWeChat && !requiredFocus) {
        for (wchar_t ch : text) {
            if (GetForegroundWindow() != fg) {
                return failDelivery(InjectionFailureReason::DeliveryFailed);
            }
            if (!PostMessageW(fg, WM_CHAR, ch, 0)) {
                return failDelivery(InjectionFailureReason::DeliveryFailed);
            }
            Sleep(1);
        }
        return finish(injection_ledger::InjectionMethod::WmChar, fg, nullptr);
    }

    HWND focus = target.focus ? target.focus : GetFocusedWindowForForeground(fg);
    const wchar_t* fileName = wcsrchr(processName, L'\\');
    const bool scrcpy = _wcsicmp(fileName ? fileName + 1 : processName, L"scrcpy.exe") == 0;
    const auto scrcpyOptions = scrcpy ? ReadScrcpyPasteOptions(process.handle) : ScrcpyPasteOptions{};
    if (scrcpy) {
        const auto failure = scrcpyOptions.Check(text);
        if (failure != InjectionFailureReason::None) return failDelivery(failure);
    }
    const PasteShortcut shortcut = scrcpyOptions.shortcut;
    if (!g_config.restoreClipboardAfterPaste) {
        bool shortcutAttempted = false;
        if (PasteViaClipboard(focus, text, false, &shortcutAttempted, shortcut, requiredFocus)) {
            return finish(injection_ledger::InjectionMethod::ClipboardPaste, fg, focus);
        }
        if (shortcutAttempted || GetForegroundWindow() != fg) {
            return failDelivery(InjectionFailureReason::DeliveryFailed);
        }
        if (!SendUnicodeText(text, fg, requiredFocus)) {
            return failDelivery(InjectionFailureReason::DeliveryFailed);
        }
        return finish(injection_ledger::InjectionMethod::UnicodeInput, fg, focus);
    }
    if (!IsStandardEditControl(focus)) {
        if (scrcpy && !(context && context->confirmedSensitiveAtStart) &&
            !IsCurrentFocusWin32Password()) {
            if (!PasteViaProtectedShortcut(fg, focus, pid, text, context, scrcpyOptions)) {
                return failDelivery(InjectionFailureReason::DeliveryFailed);
            }
            outcome.clipboardReadPending = true;
            return outcome;
        }
        if (!SendUnicodeText(text, fg)) {
            return failDelivery(InjectionFailureReason::DeliveryFailed);
        }
        return finish(injection_ledger::InjectionMethod::UnicodeInput, fg, focus);
    }
    if (PasteViaClipboard(focus, text, true, nullptr, PasteShortcut::CtrlV, requiredFocus)) {
        return finish(injection_ledger::InjectionMethod::ClipboardPaste, fg, focus);
    }
    if (GetForegroundWindow() != fg) {
        return failDelivery(InjectionFailureReason::DeliveryFailed);
    }
    if (!SendUnicodeText(text, fg, requiredFocus)) {
        return failDelivery(InjectionFailureReason::DeliveryFailed);
    }
    return finish(injection_ledger::InjectionMethod::UnicodeInput, fg, focus);
}

bool PasteTextImeAware(const std::wstring& text,
                       bool forceUnicodeInput,
                       const InjectionContext* context) {
    const auto outcome = PasteTextImeAwareWithOutcome(text, forceUnicodeInput, context);
    return outcome.delivered || outcome.clipboardReadPending;
}

bool ReplaceSelectionTextImeAware(const SelectionContext& selection,
                                  const std::wstring& text,
                                  std::wstring* error) {
    if (error) error->clear();
    if (text.empty()) {
        if (error) *error = L"empty replacement";
        return false;
    }
    if (!selection.Usable()) {
        if (error) *error = L"selection target unavailable";
        return false;
    }
    if (!selection_context::IsSameForegroundWindow(selection)) {
        if (error) *error = L"selection target is no longer foreground";
        return false;
    }
    if (!selection_context::VerifyCurrentSelection(selection)) {
        if (error) *error = L"selection changed while recognizing";
        return false;
    }
    if (!selection_context::IsSameForegroundWindow(selection)) {
        if (error) *error = L"selection target is no longer foreground";
        return false;
    }

    if (!IsWindow(selection.focusWindow)) {
        if (error) *error = L"selection focus control unavailable";
        return false;
    }
    HWND focus = selection.focusWindow;

    DWORD currentProcessId = 0;
    GetWindowThreadProcessId(selection.targetWindow, &currentProcessId);
    if (selection.processId != 0 && currentProcessId != selection.processId) {
        if (error) *error = L"selection target process changed";
        return false;
    }
    if (selection_context::TopLevelWindow(focus) != selection.targetWindow) {
        if (error) *error = L"selection focus control changed window";
        return false;
    }

    GUITHREADINFO guiInfo = {};
    guiInfo.cbSize = sizeof(guiInfo);
    const DWORD targetThread = GetWindowThreadProcessId(selection.targetWindow, nullptr);
    if (GetGUIThreadInfo(targetThread, &guiInfo) &&
        selection.focusWindow && guiInfo.hwndFocus &&
        guiInfo.hwndFocus != selection.focusWindow) {
        if (error) *error = L"focus changed while recognizing";
        return false;
    }

    DWORD pid = 0;
    GetWindowThreadProcessId(selection.targetWindow, &pid);
    wchar_t processName[MAX_PATH] = {};
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (process) {
        DWORD size = MAX_PATH;
        QueryFullProcessImageNameW(process, 0, processName, &size);
        CloseHandle(process);
    }
    const bool isWeChat = wcsstr(processName, L"WeChat") ||
                          wcsstr(processName, L"wechat") ||
                          wcsstr(processName, L"Weixin") ||
                          wcsstr(processName, L"weixin");
    if (isWeChat) {
        for (wchar_t ch : text) {
            if (!selection_context::IsSameForegroundWindow(selection)) {
                if (error) *error = L"selection target is no longer foreground";
                return false;
            }
            if (!PostMessageW(focus, WM_CHAR, ch, 0)) {
                if (error) *error = L"WeChat WM_CHAR failed";
                return false;
            }
            Sleep(1);
        }
        return true;
    }

    if (g_config.restoreClipboardAfterPaste && !IsStandardEditControl(focus)) {
        if (!SendUnicodeText(text, selection.targetWindow)) {
            if (error) *error = L"Unicode input failed";
            return false;
        }
        return true;
    }
    bool shortcutAttempted = false;
    if (!PasteViaClipboard(focus, text, g_config.restoreClipboardAfterPaste,
                           &shortcutAttempted)) {
        if (shortcutAttempted) {
            if (error) *error = L"paste shortcut failed";
            return false;
        }
        // A previously queued paste can still change this selection. Typing
        // a replacement now would race that paste; fail without a second edit.
        if (s_clipboardPastePending) {
            if (error) *error = L"previous clipboard paste is still pending";
            return false;
        }
        if (!selection_context::VerifyCurrentSelection(selection) ||
            !selection_context::IsSameForegroundWindow(selection) ||
            GetFocusedWindowForForeground(selection.targetWindow) != focus) {
            if (error) *error = L"selection or focus changed before Unicode fallback";
            return false;
        }
        if (!SendUnicodeText(text, selection.targetWindow)) {
            if (error) *error = L"Unicode replacement failed";
            return false;
        }
    }
    return true;
}

InjectionOutcome ReplaceSelectionTextImeAwareWithOutcome(const SelectionContext& selection,
                                                         const std::wstring& text,
                                                         const InjectionContext* context) {
    InjectionOutcome outcome;
    if (text.empty()) {
        outcome.delivered = true;
        return outcome;
    }

    const TargetAssessment target = AssessInjectionTarget(context);
    if (target.failure != InjectionFailureReason::None) {
        outcome.reason = target.failure;
        PopulateFallbackOutcome(outcome, text, context);
        return outcome;
    }

    std::wstring replaceError;
    if (ReplaceSelectionTextImeAware(selection, text, &replaceError)) {
        outcome.delivered = true;
        outcome.reason = InjectionFailureReason::None;
        return outcome;
    }

    outcome.reason = InjectionFailureReason::SelectionRewriteSkipped;
    outcome.detail = std::move(replaceError);
    PopulateFallbackOutcome(outcome, text, context);
    return outcome;
}

bool IsCapsLockOn() {
    return (GetKeyState(VK_CAPITAL) & 0x0001) != 0;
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

void RestoreCapsLockState(bool wasOn) {
    if (IsCapsLockOn() != wasOn) {
        SendCapsLockTap();
    }
}

}  // namespace platform
