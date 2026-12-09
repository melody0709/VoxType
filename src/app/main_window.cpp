#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "main_window.h"
#include "asr_attempt_manager.h"
#include "recording_session_controller.h"
#include "hud_pagination.h"
#include "config_store.h"
#include "audio_capture.h"
#include "audio_diagnostics.h"
#include "asr_diagnostics.h"
#include "asr_result.h"
#include "asr_runtime_log.h"
#include "cloud_asr_common.h"
#include "asr_dispatcher.h"
#include "doubao_ime_asr.h"
#include "volcengine_asr.h"
#include "volcengine_streaming_session.h"
#include "hud.h"
#include "hotkey.h"
#include "settings.h"
#include "text_injector.h"
#include "input_context.h"
#include "browser_bridge.h"
#include "browser_target.h"
#include "injection_ledger.h"
#include "learning_intake.h"
#include "ui_utils.h"
#include "ui_strings.h"
#include "engine_local.h"
#include "path_service.h"
#include "app_state.h"
#include "app_messages.h"
#include "ui_theme.h"
#include "asr_metrics.h"
#include "resource.h"

#include <thread>
#include <cstdio>
#include <algorithm>
#include <wtsapi32.h>

#pragma comment(lib, "wtsapi32.lib")

static UINT g_taskbarCreatedMessage = 0;
static bool s_debugConsoleOpen = false;
static StreamingPartialHudState s_streamingPartialHudState;
static int s_wtsRetryCount = 0;
static bool s_wtsRegistered = false;
static bool s_sessionLocked = false;
static bool s_sessionDisconnected = false;
static std::wstring s_lastCopyableTranscript;
static uint64_t s_lastDeliveryAttemptId = 0;
static bool s_lastDeliveryCanRecover = false;

// Chromium DOM focus and editability are not equivalent: an unanswered or
// unrecognized target is not proof of a non-editable control. Recheck through
// the companion for passwords and explicit lost text focus, then repost.
// Manual retry also verifies native focus because delivery may occur much later.
template<typename Message>
bool DeferDeliveryTargetProbe(std::unique_ptr<Message>& result,
                              UINT messageId,
                              WPARAM wParam) {
    if (!result) return false;
    // Password evidence belongs to the CURRENT foreground target. The stop
    // anchor remains independent and continues to guard window switches. If the
    // foreground changes during an asynchronous probe, discard that answer and
    // fall back once for a retry instead of repeatedly delaying its result.
    const auto anchor = result->manualRetry
        ? input_context::CaptureSensitiveFocusAnchor()
        : input_context::SensitiveFocusAnchor{GetForegroundWindow()};
    const HWND probeRoot = selection_context::TopLevelWindow(anchor.foreground);
    const HWND probeFocus = anchor.focus;
    if (input_context::CanReuseDeliveryProbeAnswer(result->deliveryProbeAnswer,
                                                   result->deliveryProbeRootWindow, probeRoot) &&
        result->deliveryProbeFocusWindow == probeFocus) {
        return false;
    }
    if (result->deliveryProbeAnswer != kDeliveryProbeNotRun) {
        result->deliveryProbeAnswer = kDeliveryProbeNotRun;
        result->deliveryProbeRootWindow = nullptr;
        result->deliveryProbeFocusWindow = nullptr;
        if (result->manualRetry) return false;
    }
    const bool chromium = browser_target::IdentifyWindow(probeRoot).kind == browser_target::Kind::Chromium;
    if (!chromium && !(result->manualRetry && probeRoot == result->stopRootWindow && probeFocus)) return false;
    result->deliveryProbeRootWindow = probeRoot;
    result->deliveryProbeFocusWindow = probeFocus;
    const HWND targetWindow = g_mainWindow;
    if (!targetWindow) return false;

    Message* msg = result.release();
    try {
        const auto nativeProbe = chromium ? nullptr : input_context::BeginSensitiveFocusProbe(anchor);
        std::jthread([msg, targetWindow, messageId, wParam, probeRoot, nativeProbe]() {
            if (nativeProbe) {
                const auto deadline = GetTickCount64() + 200;
                while (input_context::SensitiveFocusAnswer(nativeProbe) ==
                           input_context::kSensitiveProbeUnknownNotStarted &&
                       GetTickCount64() < deadline) {
                    Sleep(10);
                }
                msg->deliveryProbeAnswer = input_context::SensitiveFocusAnswer(nativeProbe);
            } else {
                const auto answer = browser_bridge::Bridge::Instance().Query(
                    probeRoot, browser_bridge::Need::Probe, 0, input_context::kBrowserProbeDeadlineMs);
                msg->deliveryProbeAnswer = input_context::DeliveryProbeAnswerFromBrowser(answer);
            }
            asr_runtime_log::Write(
                "event=delivery_target_probe attempt=%llu answer=%s",
                static_cast<unsigned long long>(msg->attemptId),
                input_context::SensitiveFocusAnswerName(msg->deliveryProbeAnswer));
            if (!PostMessageW(targetWindow, messageId, wParam, reinterpret_cast<LPARAM>(msg))) {
                delete msg;
            }
        }).detach();
    } catch (...) {
        // No worker owns the message when thread construction itself fails.
        // Restore it so the caller can continue through the legacy delivery path.
        result.reset(msg);
        return false;
    }
    return true;
}

static bool CacheTranscriptForRecovery(const std::wstring& text,
                                       const Config& resultConfig,
                                       int deliveryProbeAnswer,
                                       bool skippedDueToPassword = false) {
    const bool sensitiveAtStart =
        input_context::SensitiveFocusAnswer(resultConfig.asrSensitiveProbe) ==
        input_context::kSensitiveProbeSensitive;
    const bool sensitiveAtDelivery =
        input_context::DeliveryTargetActionFromProbe(deliveryProbeAnswer) ==
        input_context::DeliveryTargetAction::RejectSensitive;
    const bool sensitive = sensitiveAtStart || sensitiveAtDelivery || skippedDueToPassword ||
        platform::IsCurrentFocusWin32Password();
    if (!IsTranscriptRecoveryEligible(text, sensitive)) return false;
    s_lastCopyableTranscript = text;
    return true;
}

static HudActionSpec MakeCopyTranscriptHudAction(std::wstring statusText,
                                                 std::wstring transcript,
                                                 UINT autoHideMs) {
    HudActionSpec spec;
    spec.kind = HudActionKind::CopyTranscript;
    spec.statusText = std::move(statusText);
    spec.previewText = std::move(transcript);
    spec.buttonText = ui_strings::UiText().hudActionCopy;
    spec.autoHideMs = autoHideMs;
    spec.clickBodyTriggersAction = true;
    spec.commandId = ID_TRAY_COPY_LAST_TRANSCRIPT;
    return spec;
}

static HudActionSpec MakeRetryAsrHudAction(std::wstring errorDetail) {
    const auto& uiText = ui_strings::UiText();
    HudActionSpec spec;
    spec.kind = HudActionKind::RetryAsr;
    spec.statusText = uiText.hudStatusAsrRetryAvailable;
    spec.previewText = std::move(errorDetail);
    spec.buttonText = uiText.hudActionRetry;
    spec.autoHideMs = kHudActionRetryAutoHideMs;
    spec.clickBodyTriggersAction = false;
    spec.commandId = ID_TRAY_RETRY_LAST_ASR;
    return spec;
}

static bool DeliverFinalTextToTarget(const std::wstring& text,
                                     const Config& resultConfig,
                                     const SelectionContext& selection,
                                     bool hasSelectionRewrite,
                                     bool llmApplied,
                                     HWND stopRootWindow,
                                     DWORD stopRootProcessId,
                                     uint64_t attemptId,
                                     int deliveryProbeAnswer,
                                     bool manualRetry,
                                     HWND retryStopFocus,
                                     HWND deliveryProbeFocus,
                                     double* outPasteMs) {
    const bool confirmedSensitiveAtStart =
        (input_context::SensitiveFocusAnswer(resultConfig.asrSensitiveProbe) ==
         input_context::kSensitiveProbeSensitive);

    InjectionContext injection;
    injection.sourceText = text;
    // Same fail-closed answer history uses: unverified focus stays sensitive
    // for learning_intake, while clipboard fallback only skips explicit passwords.
    injection.sensitive =
        input_context::MustSkipHistoryForFocus(resultConfig.asrSensitiveProbe);
    injection.confirmedSensitiveAtStart = confirmedSensitiveAtStart;
    injection.llmApplied = llmApplied;
    injection.capturePreSelection = !hasSelectionRewrite && resultConfig.asrUndoEnabled;
    injection.stopRootWindow = stopRootWindow;
    injection.stopRootProcessId = stopRootProcessId;
    injection.copyToClipboardOnFailure = resultConfig.copyToClipboardOnFailure;
    injection.attemptId = attemptId;
    injection.fallbackOnWindowSwitch = resultConfig.clipboardFallbackOnWindowSwitch;
    // A browser renderer or a custom editor can share one HWND across fields.
    const bool focusIdentifiesNativeEdit = manualRetry &&
        selection_context::IsNativeEditWindow(deliveryProbeFocus) &&
        !selection_context::IsBrowserTarget(stopRootWindow);
    const auto deliveryAction = manualRetry
        ? input_context::ManualRetryDeliveryAction(
              deliveryProbeAnswer, retryStopFocus && retryStopFocus == deliveryProbeFocus,
              focusIdentifiesNativeEdit)
        : input_context::DeliveryTargetActionFromProbe(deliveryProbeAnswer);
    if (manualRetry && deliveryAction == input_context::DeliveryTargetAction::Deliver) {
        injection.verifiedDeliveryFocus = deliveryProbeFocus;
    }
    injection.confirmedSensitiveAtDelivery =
        deliveryAction == input_context::DeliveryTargetAction::RejectSensitive;
    const bool requiresRecovery = deliveryAction == input_context::DeliveryTargetAction::CopyToClipboard;
    injection.confirmedNoTextFocusAtDelivery = !manualRetry && requiresRecovery;
    injection.retryTargetUnverified = manualRetry && requiresRecovery;

    HiResTimer tPaste;
    const InjectionOutcome outcome = hasSelectionRewrite
        ? ReplaceSelectionTextImeAwareWithOutcome(selection, text, &injection)
        : PasteTextImeAwareWithOutcome(text, resultConfig.forceUnicodeInput, &injection);
    if (outPasteMs) {
        *outPasteMs = tPaste.ElapsedMs();
    }

    s_lastDeliveryAttemptId = attemptId;
    s_lastDeliveryCanRecover = CacheTranscriptForRecovery(
        text, resultConfig, deliveryProbeAnswer, outcome.skippedDueToPassword);

    if (outcome.clipboardReadPending) {
        asr_runtime_log::Write("event=text_delivery attempt=%llu status=clipboard_read_pending",
                               static_cast<unsigned long long>(attemptId));
        if (g_hudWindow) SetTimer(g_hudWindow, kHudHideTimer, 200, nullptr);
        return false;
    }

    if (outcome.delivered) {
        if (!hasSelectionRewrite) {
            learning_intake::BeginObservation(g_mainWindow, outcome.injectionSequence, g_config);
        }
        const bool warnUnverified = g_config.restoreClipboardAfterPaste && outcome.inputUnverified &&
            s_lastDeliveryCanRecover && deliveryProbeAnswer != input_context::kSensitiveProbeSafe &&
            input_context::SensitiveFocusAnswer(resultConfig.asrSensitiveProbe) !=
                input_context::kSensitiveProbeSafe;
        if (warnUnverified) {
            ShowHudAction(MakeCopyTranscriptHudAction(
                ui_strings::UiText().hudStatusInputUnconfirmed,
                text,
                kHudUnconfirmedAutoHideMs));
        } else if (g_hudWindow) {
            SetTimer(g_hudWindow, kHudHideTimer, 200, nullptr);
        }
        asr_runtime_log::Write(
            "event=text_delivery attempt=%llu llm=%d rewrite=%d status=submitted backup=%d pending=%d",
            static_cast<unsigned long long>(attemptId),
            llmApplied ? 1 : 0,
            hasSelectionRewrite ? 1 : 0,
            outcome.copiedToClipboard ? 1 : 0,
            outcome.clipboardCopyPending ? 1 : 0);
        return true;
    }

    VolcDebugLog("DeliverFinalText: failed (reason=%s, copied=%d, pwd=%d, detail=%ls)",
                 InjectionFailureReasonName(outcome.reason),
                 outcome.copiedToClipboard ? 1 : 0,
                 outcome.skippedDueToPassword ? 1 : 0,
                 outcome.detail.c_str());
    asr_runtime_log::Write(
        "event=text_delivery attempt=%llu llm=%d rewrite=%d status=%s reason=%s",
        static_cast<unsigned long long>(attemptId),
        llmApplied ? 1 : 0,
        hasSelectionRewrite ? 1 : 0,
        outcome.copiedToClipboard
            ? "clipboard_fallback"
            : (outcome.clipboardCopyPending ? "clipboard_pending"
               : (outcome.skippedDueToPassword ? "skipped_password" : "failed")),
        InjectionFailureReasonName(outcome.reason));

    const auto& uiText = ui_strings::UiText();
    std::wstring hudMessage;
    UINT hideMs = 2200;
    if (outcome.clipboardCopyPending) {
        hudMessage = uiText.hudClipboardCopyPending;
    } else if (outcome.copiedToClipboard) {
        hideMs = 2500;
        switch (outcome.reason) {
        case InjectionFailureReason::WindowSwitchedAfterStop:
            hudMessage = uiText.hudCopiedWindowSwitched;
            break;
        case InjectionFailureReason::BlockedByUipi:
            hudMessage = uiText.hudCopiedBlockedUipi;
            break;
        case InjectionFailureReason::NoForegroundWindow:
            hudMessage = uiText.hudCopiedNoTarget;
            break;
        case InjectionFailureReason::NonEditableShellSurface:
        case InjectionFailureReason::NoTextFocus:
            hudMessage = uiText.hudCopiedNoTextBox;
            break;
        case InjectionFailureReason::DisabledOrReadOnlyControl:
            hudMessage = uiText.hudCopiedReadOnly;
            break;
        case InjectionFailureReason::UnsupportedScrcpyPasteShortcut:
            hudMessage = uiText.hudCopiedScrcpyShortcutUnsupported;
            break;
        case InjectionFailureReason::RetryTargetUnverified:
            hudMessage = uiText.hudCopiedRetryTargetUnverified;
            break;
        case InjectionFailureReason::ScrcpyLegacyPaste:
            hudMessage = uiText.hudCopiedScrcpyLegacyPaste;
            break;
        case InjectionFailureReason::SelectionRewriteSkipped:
            hudMessage = uiText.hudCopiedRewriteSkipped;
            break;
        default:
            hudMessage = uiText.hudCopiedInputFailed;
            break;
        }
    } else if (outcome.skippedDueToPassword) {
        hudMessage = uiText.hudSkippedPassword;
    } else if (hasSelectionRewrite) {
        hudMessage = outcome.detail.empty()
            ? std::wstring(uiText.hudRewriteSkipped)
            : ui_strings::Format(uiText.hudRewriteSkippedDetail, outcome.detail);
    } else {
        switch (outcome.reason) {
        case InjectionFailureReason::WindowSwitchedAfterStop:
            hudMessage = uiText.hudSkippedWindowSwitched;
            break;
        case InjectionFailureReason::BlockedByUipi:
            hudMessage = uiText.hudSkippedBlockedUipi;
            break;
        case InjectionFailureReason::NoForegroundWindow:
            hudMessage = uiText.hudSkippedNoTarget;
            break;
        case InjectionFailureReason::NonEditableShellSurface:
        case InjectionFailureReason::NoTextFocus:
            hudMessage = uiText.hudSkippedNoTextBox;
            break;
        case InjectionFailureReason::DisabledOrReadOnlyControl:
            hudMessage = uiText.hudSkippedReadOnly;
            break;
        case InjectionFailureReason::UnsupportedScrcpyPasteShortcut:
            hudMessage = uiText.hudScrcpyShortcutUnsupported;
            break;
        case InjectionFailureReason::RetryTargetUnverified:
            hudMessage = uiText.hudRetryTargetUnverified;
            break;
        case InjectionFailureReason::ScrcpyLegacyPaste:
            hudMessage = uiText.hudScrcpyLegacyPaste;
            break;
        default:
            hudMessage = uiText.hudTextInputFailed;
            break;
        }
    }
    if (s_lastDeliveryCanRecover && !outcome.copiedToClipboard && !outcome.clipboardCopyPending) {
        ShowHudAction(MakeCopyTranscriptHudAction(
            ui_strings::Format(uiText.hudStatusClickToCopy, hudMessage),
            text,
            kHudActionCopyAutoHideMs));
    } else {
        ShowHud(hudMessage);
        if (g_hudWindow) {
            SetTimer(g_hudWindow, kHudHideTimer, hideMs, nullptr);
        }
    }
    return false;
}

void SetTaskbarCreatedMessage(UINT msg) {
    g_taskbarCreatedMessage = msg;
}

UINT GetTaskbarCreatedMessage() {
    return g_taskbarCreatedMessage;
}

static bool ShouldPreloadLocalAsr(const Config& config) {
    return config.asrBackend == L"local" || config.fallbackAsrBackend == L"local";
}

static Config LocalPreloadConfig(const Config& config) {
    Config localConfig = config;
    localConfig.asrBackend = L"local";
    return localConfig;
}

void DebugModeOpenConsole() {
    if (s_debugConsoleOpen) return;
    if (!AllocConsole()) return;
    s_debugConsoleOpen = true;
    FILE* dummy = nullptr;
    freopen_s(&dummy, "CONOUT$", "w", stdout);
    freopen_s(&dummy, "CONOUT$", "w", stderr);
    SetConsoleTitleW(L"VoxType Debug Console");
    printf("\n--- Debug mode enabled ---\n\n");
}

void DebugModeCloseConsole() {
    if (!s_debugConsoleOpen) return;
    s_debugConsoleOpen = false;
    FreeConsole();
}

static void DebugPrintHeader(double recMs, size_t pcmBytes) {
    SYSTEMTIME st;
    GetLocalTime(&st);
    printf("\n-- %02d:%02d:%02d  Rec %.1fs(%zuKB) --",
           st.wHour, st.wMinute, st.wSecond,
           recMs / 1000.0, (pcmBytes > 0 ? pcmBytes : static_cast<size_t>(recMs * 32)) / 1024);
    if (GetWasapiUsed()) {
        printf(" WASAPI %ukHz->16kHz (%ls)", GetWasapiNativeRate() / 1000, GetWasapiDeviceName().c_str());
    } else {
        printf(" waveIn 16kHz (default)");
    }
    printf("\n");
}

static void DebugPrintTextLine(const wchar_t* prefix, const std::wstring& text) {
    if (text.empty()) return;
    std::wstring oneLine = text;
    for (auto& c : oneLine) if (c == L'\n' || c == L'\r') c = L' ';
    std::wstring line = std::wstring(L"  ") + prefix + L": \"" + oneLine + L"\"\n";
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD written;
    WriteConsoleW(hOut, line.c_str(), static_cast<DWORD>(line.size()), &written, nullptr);
}

static void DebugPrintInputContext() {
    if (g_config.volcEnableInputContext || g_config.qwenEnableInputContext) {
        InputContextResult ic;
        {
            std::lock_guard<std::mutex> lk(g_inputContextMutex);
            ic = g_inputContextResult;
        }
        printf("  Context: %s %.0fms", input_context::LayerName(ic.successLayer), ic.elapsedMs);
        if (!ic.focusWindowClass.empty())
            printf(" class=%s", ic.focusWindowClass.c_str());
        if (!ic.controlType.empty())
            printf(" uia=%s", ic.controlType.c_str());
        if (ic.inputFieldText.empty()) {
            printf(" [%ls]\n", input_context::TruncateForDisplay(ic.windowTitle).c_str());
        } else {
            printf(" len=%d\n", ic.textLength);
            printf("  ContextText: \"");
            DWORD written = 0;
            WriteConsoleW(GetStdHandle(STD_OUTPUT_HANDLE), ic.inputFieldText.c_str(), (DWORD)ic.inputFieldText.size(), &written, nullptr);
            printf("\"\n");
        }
        if (ic.successLayer < 0 && !ic.failReason.empty())
            printf("  ContextFail: %s\n", ic.failReason.c_str());
    } else if (g_config.volcEnableContext) {
        printf("  Context: HISTORY %zu rounds\n", VolcengineRecognitionHistorySize());
    }
}

static void DebugPrintVadTrimLine(size_t rawBytes, size_t trimmedSamples) {
    if (trimmedSamples == 0) return;
    if (rawBytes == 0) rawBytes = static_cast<size_t>(GetRecordingMs() * 32.0);
    const size_t trimBytes = trimmedSamples * sizeof(int16_t);
    const double trimMs = trimmedSamples / 16.0;
    printf("  VAD trim: %.1fs/%zuKB -> %.1fs/%zuKB (%.0f%%)\n",
           GetRecordingMs() / 1000.0, rawBytes / 1024,
           trimMs / 1000.0, trimBytes / 1024,
           rawBytes > 0 ? 100.0 * trimBytes / rawBytes : 0.0);
}

static std::wstring VadModelNameSnapshot() {
    std::lock_guard<std::mutex> lk(g_vadMetricsMutex);
    return g_vadModelName;
}

static void DebugPrintCloudVadTrim(const Config& config) {
    StreamingVadTrimStats stats = {};
    if (IsStreamingCloudBackend(config) && GetStreamingVadTrimStats(stats)) {
        size_t rawBytes = stats.rawBytes > 0 ? stats.rawBytes : static_cast<size_t>(GetRecordingMs() * 32.0);
        if (GetLastPcmBytes() > 0) rawBytes = GetLastPcmBytes();
        if (stats.outputBytes > 0) {
            double sentMs = stats.outputBytes / 32.0;
            printf("  VAD trim: %.1fs/%zuKB -> %.1fs/%zuKB (%.0f%%)\n",
                   GetRecordingMs() / 1000.0, rawBytes / 1024,
                   sentMs / 1000.0, stats.outputBytes / 1024,
                   rawBytes > 0 ? 100.0 * stats.outputBytes / rawBytes : 0.0);
        } else {
            printf("  VAD trim: %.1fs/%zuKB raw, sent 0KB\n",
                   GetRecordingMs() / 1000.0, rawBytes / 1024);
        }
        return;
    }

    const double vadMs = g_vadMs.load(std::memory_order_relaxed);
    const size_t trimmedSamples = g_vadTrimmedSamples.load(std::memory_order_relaxed);
    if ((config.asrBackend == L"baidu" || config.asrBackend == L"qwen" || config.asrBackend == L"mimo") &&
        vadMs > 0 && trimmedSamples > 0) {
        size_t rawBytes = GetLastPcmBytes() > 0 ? GetLastPcmBytes()
            : static_cast<size_t>(GetRecordingMs() * 32.0);
        DebugPrintVadTrimLine(rawBytes, trimmedSamples);
    }
}

static void DebugPrintBatchVadTrim() {
    const double vadMs = g_vadMs.load(std::memory_order_relaxed);
    const size_t trimmedSamples = g_vadTrimmedSamples.load(std::memory_order_relaxed);
    if (vadMs > 0 && trimmedSamples > 0) {
        size_t rawBytes = GetLastPcmBytes() > 0 ? GetLastPcmBytes()
            : static_cast<size_t>(GetRecordingMs() * 32.0);
        DebugPrintVadTrimLine(rawBytes, trimmedSamples);
    }
}

void ShowTrayMenu(HWND hwnd) {
    POINT pt;
    GetCursorPos(&pt);
    const auto& uiText = ui_strings::UiText();
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING | MF_GRAYED, ID_TRAY_VERSION, APP_VERSION_WSTR);
    AppendMenuW(menu, MF_STRING, ID_TRAY_SETTINGS, uiText.traySettings);
    AppendMenuW(menu, MF_STRING, ID_TRAY_RELOAD, uiText.trayReloadEngine);
    AppendMenuW(menu, MF_STRING | (s_lastCopyableTranscript.empty() ? MF_GRAYED : 0),
                ID_TRAY_COPY_LAST_TRANSCRIPT, uiText.trayCopyLastTranscript);
    if (LastAsrRetryRemainingMs()) {
        AppendMenuW(menu, MF_STRING, ID_TRAY_RETRY_LAST_ASR, uiText.trayRetryLastAsr);
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (g_config.enableDebugMode ? MF_CHECKED : 0),
                ID_TRAY_DEBUG_MODE, uiText.trayDebugMode);
    AppendMenuW(menu, MF_STRING | (g_config.forceUnicodeInput ? MF_CHECKED : 0),
                ID_TRAY_FORCE_UNICODE, uiText.trayForceUnicode);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ID_TRAY_QUIT, uiText.trayQuit);
    SetForegroundWindow(hwnd);
    RECT work;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    if (pt.y > work.bottom) pt.y = work.bottom;
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | TPM_LEFTALIGN, pt.x, pt.y, 0, hwnd, nullptr);
    DestroyMenu(menu);
}

LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (g_taskbarCreatedMessage != 0 && msg == g_taskbarCreatedMessage) {
        AddTrayIcon(hwnd);
        return 0;
    }

    switch (msg) {
    case WM_CREATE:
        SetHotkeyTargetWindow(hwnd);
        // 模型下载完成通知固定投递到主窗口：Settings 窗口会在切换界面语言时被销毁重建。
        SetModelDownloadNotifyWindow(hwnd);
        AddTrayIcon(hwnd);
        InstallKeyboardHook();
        s_wtsRegistered = WTSRegisterSessionNotification(hwnd, NOTIFY_FOR_THIS_SESSION) != FALSE;
        if (!s_wtsRegistered) {
            asr_runtime_log::Write("event=wts_register_failed error=0x%08lx", GetLastError());
            s_wtsRetryCount = 0;
            SetTimer(hwnd, kWtsRetryTimer, 5000, nullptr);
        }
        // 启动时把日志开关同步一次。放在这里而不是 main.cpp：主窗口在
        // LoadConfig() 之后创建，语义等价，同时避免 main.cpp 的行数棘轮被顶上基线。
        // Settings 保存与托盘 Debug 开关各自另有同步点。
        asr_runtime_log::ApplyRuntimeLogConfig(g_config);
        ui_strings::ApplyUiLanguageFromConfig(g_config.uiLanguage);
        return 0;
    case WM_WTSSESSION_CHANGE:
        if (wParam == WTS_SESSION_LOCK || wParam == WTS_SESSION_LOGOFF) {
            s_sessionLocked = true;
            s_lastCopyableTranscript.clear();
            ClearLastAsrRetry();
            learning_intake::EndObservation(hwnd);
            injection_ledger::Invalidate();
            OnSessionLock();
        } else if (wParam == WTS_REMOTE_DISCONNECT || wParam == WTS_CONSOLE_DISCONNECT) {
            s_sessionDisconnected = true;
            s_lastCopyableTranscript.clear();
            ClearLastAsrRetry();
            learning_intake::EndObservation(hwnd);
            injection_ledger::Invalidate();
            OnSessionLock();
        } else if (wParam == WTS_REMOTE_CONNECT || wParam == WTS_CONSOLE_CONNECT) {
            // Reconnection alone does not unlock a locked session.
            s_sessionDisconnected = false;
        } else if (wParam == WTS_SESSION_UNLOCK) {
            s_sessionLocked = false;
        }
        return 0;
    case WM_RENDERFORMAT:
        platform::OnClipboardRenderFormat(static_cast<UINT>(wParam));
        return 0;
    case kClipboardDiagnosticMessage:
        if (wParam == kClipboardRestoreFailed) {
            asr_runtime_log::WriteIf(true, "event=clipboard_restore_retry failures=%llu",
                                    static_cast<unsigned long long>(lParam));
        } else if (wParam == kClipboardPasteStillPending) {
            asr_runtime_log::WriteIf(true, "event=clipboard_paste_pending elapsed_ms=%llu",
                                    static_cast<unsigned long long>(lParam));
        } else if (wParam == kClipboardShortcutRead || wParam == kClipboardShortcutUnread) {
            const bool read = wParam == kClipboardShortcutRead;
            asr_runtime_log::Write("event=text_delivery attempt=%llu status=%s",
                                  static_cast<unsigned long long>(lParam),
                                  read ? "clipboard_read" : "clipboard_unread");
            if (!read && static_cast<uint64_t>(lParam) == s_lastDeliveryAttemptId &&
                !s_sessionLocked && !s_sessionDisconnected && !g_recording && !g_hudIsRefining) {
                const auto& uiText = ui_strings::UiText();
                if (s_lastDeliveryCanRecover && !s_lastCopyableTranscript.empty()) {
                    ShowHudAction(MakeCopyTranscriptHudAction(
                        uiText.hudStatusInputUnconfirmed,
                        s_lastCopyableTranscript,
                        kHudActionCopyAutoHideMs));
                } else {
                    ShowHud(uiText.hudTextInputFailed);
                    if (g_hudWindow) SetTimer(g_hudWindow, kHudHideTimer, 2500, nullptr);
                }
            }
        } else if (wParam == kClipboardFallbackCopied || wParam == kClipboardFallbackCancelled) {
            asr_runtime_log::Write("event=clipboard_fallback status=%s",
                                  wParam == kClipboardFallbackCopied ? "copied" : "clipboard_changed");
            if (!s_sessionLocked && !s_sessionDisconnected && !g_recording && !g_hudIsRefining) {
                const auto& uiText = ui_strings::UiText();
                if (wParam == kClipboardFallbackCopied) {
                    ShowHud(uiText.hudCopiedLastTranscript);
                    if (g_hudWindow) SetTimer(g_hudWindow, kHudHideTimer, 2500, nullptr);
                } else if (!s_lastCopyableTranscript.empty()) {
                    ShowHudAction(MakeCopyTranscriptHudAction(
                        uiText.hudStatusClipboardChanged,
                        s_lastCopyableTranscript,
                        kHudActionCopyAutoHideMs));
                } else {
                    ShowHud(uiText.hudClipboardChangedUseTray);
                    if (g_hudWindow) SetTimer(g_hudWindow, kHudHideTimer, 2500, nullptr);
                }
            }
        }
        return 0;
    case kInjectionReflectionMessage:
        learning_intake::HandleReflection(hwnd, g_config);
        return 0;
    case kLearningEditMessage:
        learning_intake::OnEdit(hwnd, wParam != 0, g_config);
        return 0;
    case kMicrophoneTestMessage:
        if (wParam == 0) {
            CancelMicrophoneTest();
        } else if (!s_sessionLocked && !s_sessionDisconnected) {
            ToggleMicrophoneTest();
        }
        return 0;
    case kTrayMessage:        if (LOWORD(lParam) == WM_RBUTTONUP || LOWORD(lParam) == WM_CONTEXTMENU) {
            ShowTrayMenu(hwnd);
        } else if (LOWORD(lParam) == WM_LBUTTONDBLCLK) {
            ShowSettingsWindow(hwnd);
        }
        return 0;
    case kReloadMessage:
        CancelMicrophoneTest();
        if (!g_config.asrLearningEnabled || g_config.asrLearningReflectDelayMs <= 0) {
            learning_intake::EndObservation(hwnd);
        }
        g_enableDebugMode = g_config.enableDebugMode;
        asr_runtime_log::ApplyRuntimeLogConfig(g_config);
        g_asrEngine.Reload();
        if (!g_recording && !IsCapturePendingOnly()) {
            CloseAudioCapture();
        } else {
            SetCaptureConfigStale(true);
        }
        if (ShouldPreloadLocalAsr(g_config)) {
            const Config cfg = LocalPreloadConfig(g_config);
            std::thread([cfg]() {
                PreloadAsrEngine(cfg);
                PostMessageW(g_mainWindow, kPreloadDoneMessage, 0, 0);
            }).detach();
        }
        return 0;
    case kModelDownloadDoneMessage:
        // 下载完成结果同步转给当前 Settings 窗口（语言切换会重建它，句柄会变）。
        // 必须用 SendToWindow（SendMessage）：转发若排队，就会排在已入队的销毁消息之后，
        // 窗口一销毁连同 payload 一起被丢弃。回收责任在这里兜底。
        if (!SendToWindow(g_settingsWindow, kModelDownloadDoneMessage, wParam, lParam)) {
            delete reinterpret_cast<std::wstring*>(lParam);
        }
        return 0;
    case kPreloadDoneMessage:
        return 0;
    case kHudUpdateMessage: {
        std::unique_ptr<std::wstring> text(reinterpret_cast<std::wstring*>(lParam));
        const uint64_t attemptId = static_cast<uint64_t>(wParam);
        if (attemptId != 0 && !IsActiveAsrAttempt(attemptId, true)) return 0;
        if (text) ShowHud(*text);
        return 0;
    }
    case kHotkeyRecordingMessage:
        if ((s_sessionLocked || s_sessionDisconnected) &&
            (wParam == kHotkeyCaptureBegin || wParam == kHotkeyRecordingStart)) return 0;
        if (wParam == kHotkeyRecordingStart) {
            learning_intake::EndObservation(hwnd);
        }
        if (HandleMicrophoneTestHotkey(wParam)) return 0;
        if (wParam == kHotkeyCaptureBegin) {
            BeginCaptureOnly();
        } else if (wParam == kHotkeyCaptureDiscard) {
            DiscardPendingCapture();
        } else if (wParam == kHotkeyRecordingStart) {
            s_streamingPartialHudState = {};
            StartRecordingSession();
        } else if (wParam == kHotkeyCapsLockRecordingStop) {
            CapturePendingStopAnchor();
            SetStopDelayRestoreCapsLock(true);
            SetStopDelayPending(true);
            SetTimer(g_mainWindow, kRecordingStopDelayTimer, kRecordingStopDelayMs, nullptr);
        } else if (wParam == kHotkeyRecordingStop) {
            CapturePendingStopAnchor();
            SetStopDelayRestoreCapsLock(false);
            SetStopDelayPending(true);
            SetTimer(g_mainWindow, kRecordingStopDelayTimer, kRecordingStopDelayMs, nullptr);
        }
        return 0;
    case kAudioCaptureErrorMessage:
        HandleAudioCaptureFailure(static_cast<uint64_t>(wParam),
                                  static_cast<DWORD>(lParam),
                                  true);
        return 0;
    case kWaveInCaptureErrorMessage:
        HandleAudioCaptureFailure(static_cast<uint64_t>(wParam),
                                  static_cast<DWORD>(lParam),
                                  false);
        return 0;
    case kHudUpdateWithOptionsMessage: {
        std::unique_ptr<HudUpdateWithOptionsMessage> msg(
            reinterpret_cast<HudUpdateWithOptionsMessage*>(lParam));
        if (msg && (msg->attemptId == 0 || IsActiveAsrAttempt(msg->attemptId))) {
            const std::wstring text = msg->streamingPartial
                ? FormatStreamingPartialHudText(s_streamingPartialHudState, msg->statusLine, msg->text)
                : msg->text;
            const int fixedLines = msg->streamingPartial && s_streamingPartialHudState.fixedHeightMode
                ? kStreamingPartialHudMaxLines
                : msg->fixedLines;
            ShowHudConstrained(text,
                               msg->maxWidthDip,
                               msg->maxScreenWidthFraction,
                               msg->maxLines,
                               fixedLines);
        }
        return 0;
    }
    case kDoubaoImeCredentialsMessage: {
        std::unique_ptr<doubao_ime_asr::CredentialsUpdateMessage> update(
            reinterpret_cast<doubao_ime_asr::CredentialsUpdateMessage*>(lParam));
        if (update) {
            if (update->clear) {
                g_config.doubaoImeDeviceId.clear();
                g_config.doubaoImeCdid.clear();
                g_config.doubaoImeToken.clear();
            } else {
                g_config.doubaoImeDeviceId = update->credentials.deviceId;
                g_config.doubaoImeCdid = update->credentials.cdid;
                g_config.doubaoImeToken = update->credentials.token;
            }
            SaveConfig(g_config);
            if (g_settingsWindow && IsWindow(g_settingsWindow)) {
                PostMessageW(g_settingsWindow, kDoubaoImeSettingsRefreshMessage, 0, 0);
            }
        }
        return 0;
    }
    case kAsrAttemptFinalMessage: {
        std::unique_ptr<AsrAttemptFinalMessage> result(
            reinterpret_cast<AsrAttemptFinalMessage*>(lParam));
        if (result) {
            HandleAsrAttemptFinal(*result);
        }
        return 0;
    }
    case kAsrResultMessage: {
        std::unique_ptr<AsrFinalMessage> result(reinterpret_cast<AsrFinalMessage*>(lParam));
        if (result && !ShouldAcceptFinalMessage(
                result->attemptId, result->allowCancelledAttempt)) {
            if (!result->manualRetry && !s_sessionLocked && !s_sessionDisconnected &&
                CacheTranscriptForRecovery(NormalizeAsrText(result->text), result->resultConfig,
                                           result->deliveryProbeAnswer)) {
                asr_runtime_log::Write("event=transcript_recovery_stale attempt=%llu kind=asr",
                                       static_cast<unsigned long long>(result->attemptId));
            }
            return 0;
        }
        KillTimer(g_mainWindow, kStreamingWatchdogTimer);
        const Config resultConfig = result ? result->resultConfig : g_config;
        const std::wstring text = NormalizeAsrText(result ? result->text : L"ASR failed");
        const bool isRewriteFailure = text.rfind(L"Qwen IME rewrite failed:", 0) == 0;
        const bool isError = IsOperationalAsrError(text) || isRewriteFailure;
        const bool hasSelectionRewrite = result &&
            resultConfig.asrBackend == L"qwen_free" &&
            resultConfig.qwenFreeRewriteEnabled &&
            result->selection.HasCapturedSelection() && !isRewriteFailure;
        if (wParam == 0 && !text.empty() && text != L"No speech detected" &&
            !isError && !hasSelectionRewrite &&
            DeferDeliveryTargetProbe(result, kAsrResultMessage, wParam)) {
            return 0;
        }
        if (wParam == 1 && !text.empty() && !isError) {
            g_hudIsRefining = true;
            ShowHud(L"Refining...");
        } else {
            g_hudIsRefining = false;
            const UINT retryRemainingMs = isError ? LastAsrRetryRemainingMs() : 0;
            if (retryRemainingMs) {
                ShowHudAction(MakeRetryAsrHudAction(text));
                SetTimer(hwnd, kAsrRetryExpiryTimer, retryRemainingMs, nullptr);
            } else {
                ShowHud(text);
                if (g_hudWindow) {
                    const bool isNoSpeech = (text == L"No speech detected");
                    const UINT hideMs = isError ? 2200 : (isNoSpeech ? 1500 : 200);
                    SetTimer(g_hudWindow, kHudHideTimer, hideMs, nullptr);
                }
            }
            if (!text.empty() && text != L"No speech detected" && !isError) {
                VolcDebugLog("DeliverFinalText: starting (text=%u chars, selection_rewrite=%d)",
                             (unsigned)text.size(), hasSelectionRewrite ? 1 : 0);
                double pasteMs = 0.0;
                const bool delivered = DeliverFinalTextToTarget(
                    text,
                    resultConfig,
                    result ? result->selection : SelectionContext{},
                    hasSelectionRewrite,
                    /*llmApplied=*/false,
                    result ? result->stopRootWindow : nullptr,
                    result ? result->stopRootProcessId : 0,
                    result ? result->attemptId : 0,
                    result ? result->deliveryProbeAnswer : kDeliveryProbeNotRun,
                    result && result->manualRetry,
                    result ? result->retryStopFocus : nullptr,
                    result ? result->deliveryProbeFocusWindow : nullptr,
                    &pasteMs);
                VolcDebugLog("DeliverFinalText: done (%.0fms, delivered=%d)",
                             pasteMs, delivered ? 1 : 0);

                if (resultConfig.enableDebugMode && delivered) {
                    DebugPrintHeader(GetRecordingMs(), GetLastPcmBytes());

                    DebugPrintInputContext();

                    if (result && result->usedFallback && !result->primaryError.empty()) {
                        DebugPrintTextLine(L"Primary failed", result->primaryError);
                    }

                    const double vadMs = g_vadMs.load(std::memory_order_relaxed);
                    const double asrDecodeMs = g_asrDecodeMs.load(std::memory_order_relaxed);
                    const double punctMs = g_punctMs.load(std::memory_order_relaxed);
                    const double cloudApiMs = g_cloudApiMs.load(std::memory_order_relaxed);
                    const size_t trimmedSamples =
                        g_vadTrimmedSamples.load(std::memory_order_relaxed);
                    const std::wstring vadModelName = VadModelNameSnapshot();

                    if (resultConfig.asrBackend == L"local") {
                        printf("  Pipeline: ");
                        if (vadMs > 0) printf("VAD(%ls) %.0f | ", vadModelName.c_str(), vadMs);
                        printf("ASR %.0f", asrDecodeMs);
                        if (punctMs > 0) printf(" | Punct %.0f", punctMs);
                        printf(" | Paste %.0f = Total %.0fms\n", pasteMs,
                               vadMs + asrDecodeMs + punctMs + pasteMs);
                        if (vadMs > 0 && trimmedSamples > 0) {
                            size_t rawBytes = GetLastPcmBytes() > 0 ? GetLastPcmBytes()
                                : static_cast<size_t>(GetRecordingMs() * 32.0);
                            DebugPrintVadTrimLine(rawBytes, trimmedSamples);
                        }
                    } else {
                        const char* backend = AsrBackendDebugName(resultConfig.asrBackend);
                        printf("  Pipeline: %s %.0f | Paste %.0f = Total %.0fms\n",
                               backend, cloudApiMs, pasteMs, cloudApiMs + pasteMs);
                        if (result && result->usedFallback) {
                            DebugPrintBatchVadTrim();
                        } else {
                            DebugPrintCloudVadTrim(resultConfig);
                        }
                    }

                    DebugPrintTextLine(L"OK", text);
                }
            } else if (isError) {
                const AsrResultClassification classification = ClassifyAsrResult(text);
                VolcDebugLog("DeliverFinalText: skipped operational error (reason=%s)",
                             AsrFailureReasonDebugName(classification.reason));
            }
        }
        return 0;
    }
    case kLlmResultMessage: {
        std::unique_ptr<LlmFinalMessage> result(reinterpret_cast<LlmFinalMessage*>(lParam));
        if (result && !ShouldAcceptFinalMessage(
                result->attemptId, result->allowCancelledAttempt)) {
            const bool isLlmError = result->text == L"LLM failed" ||
                result->text.rfind(L"LLM failed:", 0) == 0;
            const std::wstring& recoveryText =
                isLlmError && !result->rawAsrText.empty() ? result->rawAsrText : result->text;
            if (!result->manualRetry && !s_sessionLocked && !s_sessionDisconnected &&
                CacheTranscriptForRecovery(recoveryText, result->resultConfig,
                                           result->deliveryProbeAnswer)) {
                asr_runtime_log::Write("event=transcript_recovery_stale attempt=%llu kind=llm",
                                       static_cast<unsigned long long>(result->attemptId));
            }
            return 0;
        }
        const Config resultConfig = result ? result->resultConfig : g_config;
        const std::wstring text = result ? result->text : L"LLM failed";
        const bool isLlmError = (text == L"LLM failed" || text.rfind(L"LLM failed:", 0) == 0);
        g_hudIsRefining = false;
        if (!text.empty() && !isLlmError) {
            ShowHud(text);
            const bool hasSelectionRewrite = result &&
                resultConfig.asrBackend == L"qwen_free" &&
                resultConfig.qwenFreeRewriteEnabled &&
                result->selection.HasCapturedSelection();
            if (!hasSelectionRewrite &&
                DeferDeliveryTargetProbe(result, kLlmResultMessage, 0)) {
                return 0;
            }
            double pasteMs = 0.0;
            const bool delivered = DeliverFinalTextToTarget(
                text,
                resultConfig,
                result ? result->selection : SelectionContext{},
                hasSelectionRewrite,
                /*llmApplied=*/true,
                result ? result->stopRootWindow : nullptr,
                result ? result->stopRootProcessId : 0,
                result ? result->attemptId : 0,
                result ? result->deliveryProbeAnswer : kDeliveryProbeNotRun,
                result && result->manualRetry,
                result ? result->retryStopFocus : nullptr,
                result ? result->deliveryProbeFocusWindow : nullptr,
                &pasteMs);

            if (resultConfig.enableDebugMode && delivered) {
                DebugPrintHeader(GetRecordingMs(), GetLastPcmBytes());

                DebugPrintInputContext();

                if (result && result->usedFallback && !result->primaryError.empty()) {
                    DebugPrintTextLine(L"Primary failed", result->primaryError);
                }

                const double vadMs = g_vadMs.load(std::memory_order_relaxed);
                const double asrDecodeMs = g_asrDecodeMs.load(std::memory_order_relaxed);
                const double punctMs = g_punctMs.load(std::memory_order_relaxed);
                const double cloudApiMs = g_cloudApiMs.load(std::memory_order_relaxed);
                const double llmMs = g_llmMs.load(std::memory_order_relaxed);
                const std::wstring vadModelName = VadModelNameSnapshot();

                if (resultConfig.asrBackend == L"local") {
                    printf("  Pipeline: ");
                    if (vadMs > 0) printf("VAD(%ls) %.0f | ", vadModelName.c_str(), vadMs);
                    printf("ASR %.0f", asrDecodeMs);
                    if (punctMs > 0) printf(" | Punct %.0f", punctMs);
                    printf(" | LLM %.0f | Paste %.0f = Total %.0fms\n",
                           llmMs, pasteMs,
                           vadMs + asrDecodeMs + punctMs + llmMs + pasteMs);
                } else {
                    const char* backend = AsrBackendDebugName(resultConfig.asrBackend);
                    printf("  Pipeline: %s %.0f | LLM %.0f | Paste %.0f = Total %.0fms\n",
                           backend, cloudApiMs, llmMs, pasteMs,
                           cloudApiMs + llmMs + pasteMs);
                    if (result && result->usedFallback) {
                        DebugPrintBatchVadTrim();
                    } else {
                        DebugPrintCloudVadTrim(resultConfig);
                    }
                }

                DebugPrintTextLine(L"ASR", result ? result->rawAsrText : GetLastRawAsrText());
                DebugPrintTextLine(L"LLM", text);
            }
        } else {
            const std::wstring fallbackRaw =
                (result && !result->rawAsrText.empty()) ? result->rawAsrText : GetLastRawAsrText();
            const bool cached = CacheTranscriptForRecovery(
                fallbackRaw, resultConfig,
                result ? result->deliveryProbeAnswer : kDeliveryProbeNotRun);
            if (cached && !fallbackRaw.empty()) {
                const auto& uiText = ui_strings::UiText();
                const std::wstring_view reason =
                    text.empty() ? std::wstring_view(uiText.hudTextInputFailed) : std::wstring_view(text);
                ShowHudAction(MakeCopyTranscriptHudAction(
                    ui_strings::Format(uiText.hudStatusClickToCopy, reason),
                    fallbackRaw,
                    kHudActionCopyAutoHideMs));
            } else {
                ShowHud(text);
                if (g_hudWindow) {
                    SetTimer(g_hudWindow, kHudHideTimer, 2200, nullptr);
                }
            }
        }
        return 0;
    }
    case WM_TIMER:
        if (learning_intake::OnTimer(hwnd, wParam, g_config)) return 0;
        if (wParam == kMicrophoneTestTimer) {
            OnMicrophoneTestTimer();
            return 0;
        }
        if (wParam == kAsrRetryExpiryTimer) {
            if (const UINT remainingMs = LastAsrRetryRemainingMs()) {
                SetTimer(hwnd, kAsrRetryExpiryTimer, remainingMs, nullptr);
            } else {
                KillTimer(hwnd, kAsrRetryExpiryTimer);
                if (CurrentHudActionKind() == HudActionKind::RetryAsr) {
                    HideHud();
                }
            }
            return 0;
        }
        if (wParam == kCapsLockLongPressTimer) {
            KillTimer(hwnd, kCapsLockLongPressTimer);
            ActivateCapsLockLongPress();
            return 0;
        }
        if (wParam == kRecordingStopDelayTimer) {
            KillTimer(hwnd, kRecordingStopDelayTimer);
            SetStopDelayPending(false);
            StopRecordingSession();
            if (IsStopDelayRestoreCapsLock()) {
                SetStopDelayRestoreCapsLock(false);
                RestoreCapsLockState(WasCapsLockOn());
            }
            return 0;
        }
        if (wParam == kMicKeepAliveTimer) {
            KillTimer(hwnd, kMicKeepAliveTimer);
            if (!g_recording && !IsCapturePendingOnly()) {
                CloseAudioCapture();
            }
            return 0;
        }
        if (wParam == kRecordingWatchdogTimer) {
            OnRecordingWatchdogTimer();
            return 0;
        }
        if (wParam == kClipboardRestoreTimer) {
            platform::OnClipboardRestoreTimer();
            return 0;
        }
        if (wParam == kWtsRetryTimer) {
            if (WTSRegisterSessionNotification(hwnd, NOTIFY_FOR_THIS_SESSION)) {
                KillTimer(hwnd, kWtsRetryTimer);
                s_wtsRetryCount = 0;
                s_wtsRegistered = true;
                asr_runtime_log::Write("event=wts_register_retry_success");
            } else {
                const DWORD err = GetLastError();
                if (++s_wtsRetryCount % 12 == 0)
                    asr_runtime_log::Write("event=wts_register_retry_failed error=0x%08lx attempts=%d", err, s_wtsRetryCount);
            }
            return 0;
        }
        if (wParam == kStreamingWatchdogTimer) {
            KillTimer(hwnd, kStreamingWatchdogTimer);
            if (g_recording) {
                DWORD watchdogMs = 18000;
                DWORD recordingLimitMs = 0;
                EnterCriticalSection(&g_streamingSessionCs);
                if (g_activeStreamingSession) {
                    watchdogMs = g_activeStreamingSession->CurrentWatchdogMs();
                    recordingLimitMs = g_activeStreamingSession->MaxRecordingMs();
                }
                LeaveCriticalSection(&g_streamingSessionCs);
                if (recordingLimitMs == 0 || recordingLimitMs > kMaxRecordingDurationMs) {
                    recordingLimitMs = static_cast<DWORD>(kMaxRecordingDurationMs);
                }
                if (recordingLimitMs > 0) {
                    const ULONGLONG elapsedMs = GetTickCount64() - GetSessionStartTick();
                    if (elapsedMs >= recordingLimitMs) {
                        const uint64_t attemptId = ActiveAsrAttemptId();
                        const Config attemptConfig = ActiveAsrAttemptConfig();
                        asr_runtime_log::Write(
                            "event=recording_limit_reached attempt=%llu backend=%s model=%s elapsed_ms=%llu limit_ms=%lu",
                            static_cast<unsigned long long>(attemptId),
                            AsrBackendLogName(attemptConfig.asrBackend),
                            WideToUtf8(attemptConfig.qwenModel).c_str(),
                            static_cast<unsigned long long>(elapsedMs),
                            static_cast<unsigned long>(recordingLimitMs));
                        StopRecordingSession();
                        return 0;
                    }
                    const DWORD remainingMs = static_cast<DWORD>(recordingLimitMs - elapsedMs);
                    watchdogMs = (std::min)(watchdogMs, (std::max<DWORD>)(remainingMs, 1));
                }
                SetTimer(hwnd, kStreamingWatchdogTimer, watchdogMs, nullptr);
                return 0;
            }
            auto session = TakeActiveStreamingSession();
            if (session && session->IsRunning()) {
                const uint64_t attemptId = ActiveAsrAttemptId();
                const Config primaryConfig = ActiveAsrAttemptConfig();
                std::wstring providerName = session->ProviderName();
                CancelActiveAsrAttempt(attemptId, false);
                session->Abort();
                // 这条文案同时承担两个角色：给用户看的提示，以及 fallback 判据
                // （ShouldRunFallback 要求 ClassifyAsrResult 判为 OperationalError）。
                // 因此必须由 MakeAsrWatchdogTimeoutText() 构造，前缀固定落在
                // LooksLikeOperationalPrefix() 白名单内；不要再拿 ProviderName()
                // 现拼 "<ProviderName> error: timeout" —— Qwen Audio 3 的
                // ProviderName() 是 "Qwen Audio 3 ASR"，与白名单条目的
                // "Qwen Audio ASR error:" 差一个字符，曾导致超时回退静默失效。
                std::wstring timeoutText = MakeAsrWatchdogTimeoutText(providerName);
                if (providerName == L"Volcano Engine") {
                    // 火山是既有文案例外：.plan/complete/cloud-asr-architecture-refactor.md
                    // 要求 token 名保持 ASR failed: VolcEngine timeout 不变。
                    timeoutText = L"ASR failed: VolcEngine timeout";
                }
                auto* msg = new AsrAttemptFinalMessage;
                msg->attemptId = attemptId;
                msg->primaryConfig = primaryConfig;
                msg->text = std::move(timeoutText);
                msg->source = AsrAttemptFinalSource::Watchdog;
                msg->allowCancelledAttempt = true;
                if (!PostMessageW(hwnd, kAsrAttemptFinalMessage, 0,
                                  reinterpret_cast<LPARAM>(msg))) {
                    delete msg;
                }
            }
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case ID_TRAY_SETTINGS:
            ShowSettingsWindow(hwnd);
            return 0;
        case ID_TRAY_RELOAD:
            PostMessageW(hwnd, kReloadMessage, 0, 0);
            return 0;
        case ID_TRAY_RETRY_LAST_ASR:
            if (s_sessionLocked || s_sessionDisconnected || g_recording || IsCapturePendingOnly()) return 0;
            KillTimer(hwnd, kAsrRetryExpiryTimer);
            if (RetryLastAsr()) {
                ShowHud(ui_strings::UiText().hudAsrRetryRunning);
            } else {
                const auto& text = ui_strings::UiText();
                if (LastAsrRetryRemainingMs()) {
                    ShowHudAction(MakeRetryAsrHudAction(text.hudAsrRetryStartFailed));
                } else {
                    ShowHud(text.hudAsrRetryExpired);
                    if (g_hudWindow) SetTimer(g_hudWindow, kHudHideTimer, 2200, nullptr);
                }
            }
            if (const UINT remainingMs = LastAsrRetryRemainingMs()) {
                SetTimer(hwnd, kAsrRetryExpiryTimer, remainingMs, nullptr);
            }
            return 0;
        case ID_TRAY_COPY_LAST_TRANSCRIPT:
            if (!s_lastCopyableTranscript.empty()) {
                const auto& uiText = ui_strings::UiText();
                const ClipboardCopyStatus copyStatus = CopyTextToClipboardFallback(
                    s_lastCopyableTranscript,
                    g_config.restoreClipboardAfterPaste,
                    /*confirmedSensitiveAtStart=*/false,
                    nullptr,
                    /*checkCurrentFocusPassword=*/false);
                if (copyStatus == ClipboardCopyStatus::Copied) {
                    ShowHud(uiText.hudCopiedToast);
                    if (g_hudWindow) {
                        SetTimer(g_hudWindow, kHudHideTimer, kHudCopiedToastMs, nullptr);
                    }
                } else if (copyStatus == ClipboardCopyStatus::Pending) {
                    ShowHud(uiText.hudClipboardCopyPending);
                    if (g_hudWindow) {
                        SetTimer(g_hudWindow, kHudHideTimer, 2200, nullptr);
                    }
                } else {
                    ShowHudAction(MakeCopyTranscriptHudAction(
                        ui_strings::Format(uiText.hudStatusClickToCopy, uiText.hudClipboardCopyFailed),
                        s_lastCopyableTranscript,
                        kHudActionCopyAutoHideMs));
                }
            }
            return 0;
        case ID_TRAY_QUIT:
            DestroyWindow(hwnd);
            return 0;
        case ID_TRAY_DEBUG_MODE:
            g_config.enableDebugMode = !g_config.enableDebugMode;
            g_enableDebugMode = g_config.enableDebugMode;
            asr_runtime_log::ApplyRuntimeLogConfig(g_config);
            if (g_config.enableDebugMode) DebugModeOpenConsole();
            else DebugModeCloseConsole();
            SaveConfig(g_config);
            return 0;
        case ID_TRAY_FORCE_UNICODE:
            g_config.forceUnicodeInput = !g_config.forceUnicodeInput;
            SaveConfig(g_config);
            return 0;
        default:
            break;
        }
        return 0;
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        if (s_wtsRegistered) WTSUnRegisterSessionNotification(hwnd);
        KillTimer(hwnd, kWtsRetryTimer);
        KillTimer(hwnd, kAsrRetryExpiryTimer);
        ClearLastAsrRetry();
        learning_intake::EndObservation(hwnd);
        CancelMicrophoneTest();
        KillTimer(hwnd, kRecordingWatchdogTimer);
        platform::CleanupClipboardOnExit();
        KillTimer(hwnd, kStreamingWatchdogTimer);
        KillTimer(hwnd, kRecordingStopDelayTimer);
        KillTimer(hwnd, kMicKeepAliveTimer);
        {
            const uint64_t attemptId = ActiveAsrAttemptId();
            CancelActiveAsrAttempt(attemptId, true);
            MarkActiveAttemptFinalHandled(attemptId);
            audio_diagnostics::DiscardAttempt(attemptId, "application_exit");
        }
        AbortAndResetActiveStreamingSession();
        VolcengineForceAbortAndCloseAll();
        CloseAudioCapture();
        UninstallKeyboardHook();
        RemoveTrayIcon(hwnd);
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

bool RegisterWindowClasses() {
    WNDCLASSEXW mainClass = { sizeof(mainClass) };
    mainClass.lpfnWndProc = MainWndProc;
    mainClass.hInstance = g_instance;
    mainClass.lpszClassName = kMainClass;
    mainClass.hIcon = g_appIcon;
    mainClass.hIconSm = g_appIcon;
    mainClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    if (!RegisterClassExW(&mainClass)) return false;

    WNDCLASSEXW settingsClass = { sizeof(settingsClass) };
    settingsClass.lpfnWndProc = SettingsWndProc;
    settingsClass.hInstance = g_instance;
    settingsClass.lpszClassName = kSettingsClass;
    settingsClass.hIcon = g_appIcon;
    settingsClass.hIconSm = g_appIcon;
    settingsClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    settingsClass.hbrBackground = ui_theme::SettingsBgBrush();
    if (!RegisterClassExW(&settingsClass)) return false;

    WNDCLASSEXW hudClass = { sizeof(hudClass) };
    hudClass.lpfnWndProc = HudWndProc;
    hudClass.hInstance = g_instance;
    hudClass.lpszClassName = kHudClass;
    hudClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    hudClass.hbrBackground = reinterpret_cast<HBRUSH>(GetStockObject(NULL_BRUSH));
    if (!RegisterClassExW(&hudClass)) return false;

    WNDCLASSEXW hotkeyClass = { sizeof(hotkeyClass) };
    hotkeyClass.lpfnWndProc = HotkeyEditWndProc;
    hotkeyClass.hInstance = g_instance;
    hotkeyClass.lpszClassName = kHotkeyEditClass;
    hotkeyClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    hotkeyClass.hbrBackground = ui_theme::ControlBgBrush();
    return RegisterClassExW(&hotkeyClass) != 0;
}
