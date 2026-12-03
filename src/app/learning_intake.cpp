#include "learning_intake.h"

#include "asr_runtime_log.h"
#include "correction_extractor.h"
#include "injection_ledger.h"
#include "learning_store.h"
#include "hotkey.h"
#include "selection_context.h"

#include <algorithm>
#include <atomic>
#include <imm.h>
#include <mutex>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <utility>

namespace learning_intake {

namespace {

// Upper bound on how much of the observed document is compared. The extractor
// windows around the located injection itself, so this only guards the read-back
// against a runaway document size.
constexpr size_t kMaxObservedChars = 20000;
constexpr UINT kObservationMs = 60000;
constexpr UINT kSnapshotDebounceMs = 120;

struct InjectionReflection {
    uint64_t sequence = 0;
    uint64_t revision = 0;
    bool readSucceeded = false;
    std::string reason;
    std::wstring observedText;
};

struct Observation {
    uint64_t sequence = 0;
    uint64_t revision = 0;
    ULONGLONG expiresAt = 0;
    ULONGLONG lastEditAt = 0;
    UINT idleMs = 0;
    bool commitWhenReady = false;
    bool lastReadAfterEnter = false;
    std::optional<InjectionReflection> snapshot;
};

Observation s_observation;
std::atomic<bool> s_reading{false};
std::atomic<uint64_t> s_observedSequence{0};
std::mutex s_reflectionMutex;
std::optional<InjectionReflection> s_pendingReflection;

void LogSkip(uint64_t sequence, const char* reason) {
    asr_runtime_log::Write("event=injection_reflection_skipped reason=%s seq=%llu",
                           reason, static_cast<unsigned long long>(sequence));
}

bool MatchesFocus(const injection_ledger::Record& record) {
    const HWND foreground = GetForegroundWindow();
    if (!foreground || selection_context::TopLevelWindow(foreground) != record.targetWindow ||
        !record.focusWindow || !record.focusProcessId) return false;
    GUITHREADINFO guiInfo{sizeof(guiInfo)};
    DWORD focusProcess = 0;
    return GetGUIThreadInfo(GetWindowThreadProcessId(foreground, nullptr), &guiInfo) &&
        guiInfo.hwndFocus == record.focusWindow &&
        GetWindowThreadProcessId(record.focusWindow, &focusProcess) &&
        focusProcess == record.focusProcessId;
}

bool CanObserve(const Config& config, injection_ledger::Record& record) {
    return config.asrLearningEnabled && s_observation.sequence != 0 &&
        GetTickCount64() < s_observation.expiresAt &&
        injection_ledger::Snapshot(record) && record.sequence == s_observation.sequence &&
        !record.sensitive && MatchesFocus(record);
}

bool CompositionActive(HWND focus) {
    const HIMC context = ImmGetContext(focus);
    if (!context) return false;
    const bool composing = ImmGetCompositionStringW(context, GCS_COMPSTR, nullptr, 0) > 0;
    ImmReleaseContext(focus, context);
    return composing;
}

bool StartRead(HWND window, const injection_ledger::Record& record, uint64_t revision) {
    bool expected = false;
    if (!s_reading.compare_exchange_strong(expected, true)) return false;
    try {
        // A slow accessibility provider occupies this single slot until it returns.
        std::jthread([window, record, revision] {
            if (s_observedSequence.load() == record.sequence) {
                InjectionReflection reflection;
                reflection.sequence = record.sequence;
                reflection.revision = revision;
                if (!MatchesFocus(record)) {
                    reflection.reason = "focus_changed";
                } else if (CompositionActive(record.focusWindow)) {
                    reflection.reason = "ime_composing";
                } else {
                    reflection.readSucceeded = selection_context::TryReadFocusedDocumentText(
                        record.focusWindow, reflection.observedText, reflection.reason,
                        kMaxObservedChars);
                }
                std::lock_guard lock(s_reflectionMutex);
                if (s_observedSequence.load() == record.sequence) {
                    s_pendingReflection = std::move(reflection);
                    if (!PostMessageW(window, kInjectionReflectionMessage, 0, 0)) {
                        s_pendingReflection.reset();
                    }
                }
            }
            s_reading.store(false);
        }).detach();
    } catch (const std::system_error&) {
        s_reading.store(false);
        LogSkip(record.sequence, "worker_start_failed");
    }
    return true;
}

bool StoreCorrection(const InjectionReflection& reflection,
                     const injection_ledger::Record& record, const Config& config) {
    // The document usually holds more than what we typed, so the extractor first
    // locates the injection inside it and only then compares the surrounding
    // window; everything shared with the document cancels out as common context.
    size_t position = 0;
    correction_extractor::CorrectionPair pair;
    if (!correction_extractor::ExtractFromDocument(record.injectedText, reflection.observedText,
                                                   pair, correction_extractor::Limits{},
                                                   &position)) {
        asr_runtime_log::Write(
            "event=injection_reflection_skipped reason=no_local_replacement seq=%llu injected_chars=%zu observed_chars=%zu",
            static_cast<unsigned long long>(reflection.sequence), record.injectedText.size(),
            (std::min)(reflection.observedText.size(), kMaxObservedChars));
        return false;
    }
    if (position > kMaxObservedChars) {
        asr_runtime_log::Write("event=injection_reflection_skipped reason=observed_too_large seq=%llu",
                               static_cast<unsigned long long>(reflection.sequence));
        return false;
    }

    learning_store::LoadingPolicy policy;
    if (config.asrLearningMaxPairs > 0) {
        policy.maxPairs = static_cast<size_t>(config.asrLearningMaxPairs);
    }
    const long long nowMs = static_cast<long long>(GetTickCount64());
    if (!learning_store::Add(pair.original, pair.corrected, nowMs, policy)) {
        asr_runtime_log::Write("event=injection_reflection_skipped reason=store_write_failed seq=%llu",
                               static_cast<unsigned long long>(reflection.sequence));
        return false;
    }
    asr_runtime_log::Write(
        "event=learning_pair_stored seq=%llu original_chars=%zu corrected_chars=%zu pairs=%zu",
        static_cast<unsigned long long>(reflection.sequence), pair.original.size(),
        pair.corrected.size(), learning_store::Count(policy));
    return true;
}

void CommitSnapshot(HWND window, const Config& config) {
    injection_ledger::Record record;
    if (!CanObserve(config, record)) {
        EndObservation(window);
        return;
    }
    const auto& snapshot = s_observation.snapshot;
    if (snapshot && snapshot->revision == s_observation.revision &&
        StoreCorrection(*snapshot, record, config)) {
        EndObservation(window);
    }
}

} // namespace

void BeginObservation(HWND window, uint64_t sequence, const Config& config) {
    EndObservation(window);
    if (!sequence || !config.asrLearningEnabled || config.asrLearningReflectDelayMs <= 0) return;
    injection_ledger::Record record;
    if (!injection_ledger::Snapshot(record) || record.sequence != sequence) return;
    const bool browser = selection_context::IsBrowserTarget(record.targetWindow);
    if (record.sensitive || browser || !MatchesFocus(record)) {
        LogSkip(sequence, record.sensitive ? "sensitive" :
            (browser ? "browser_document_unavailable" : "focus_unavailable"));
        return;
    }
    s_observation.sequence = sequence;
    s_observedSequence.store(sequence);
    s_observation.expiresAt = GetTickCount64() + kObservationMs;
    s_observation.idleMs = static_cast<UINT>(std::clamp(config.asrLearningReflectDelayMs, 150, 5000));
    SetLearningEditNotifications(true);
    SetTimer(window, kLearningExpiryTimer, kObservationMs, nullptr);
}

void EndObservation(HWND window) {
    if (!s_observation.sequence) return;
    SetLearningEditNotifications(false);
    KillTimer(window, kLearningSnapshotTimer);
    KillTimer(window, kLearningCommitTimer);
    KillTimer(window, kLearningExpiryTimer);
    {
        std::lock_guard lock(s_reflectionMutex);
        s_observedSequence.store(0);
        s_pendingReflection.reset();
    }
    s_observation = {};
}

void OnEdit(HWND window, bool submitting, const Config& config) {
    injection_ledger::Record record;
    if (!CanObserve(config, record)) {
        EndObservation(window);
        return;
    }
    if (s_observation.lastReadAfterEnter) {
        EndObservation(window);
        return;
    }
    const bool composing = submitting && CompositionActive(record.focusWindow);
    if (submitting && !composing && (s_observation.snapshot || s_observation.revision == 0)) {
        CommitSnapshot(window, config);
        EndObservation(window);
        return;
    }
    ++s_observation.revision;
    s_observation.lastEditAt = GetTickCount64();
    // Enter may have committed an IME candidate or left the edited document visible.
    // If the field was sent and cleared, that final read yields no correction.
    s_observation.lastReadAfterEnter = submitting && !composing;
    s_observation.commitWhenReady = s_observation.lastReadAfterEnter;
    s_observation.snapshot.reset();
    SetTimer(window, kLearningSnapshotTimer, kSnapshotDebounceMs, nullptr);
    if (s_observation.lastReadAfterEnter) {
        KillTimer(window, kLearningCommitTimer);
    } else {
        SetTimer(window, kLearningCommitTimer, s_observation.idleMs, nullptr);
    }
}

bool OnTimer(HWND window, UINT_PTR timer, const Config& config) {
    if (timer != kLearningSnapshotTimer && timer != kLearningCommitTimer &&
        timer != kLearningExpiryTimer) return false;
    KillTimer(window, timer);
    if (!s_observation.sequence) return true;
    injection_ledger::Record record;
    if (timer == kLearningExpiryTimer || !CanObserve(config, record)) {
        EndObservation(window);
        return true;
    }
    const auto delayMs = timer == kLearningCommitTimer ? s_observation.idleMs : kSnapshotDebounceMs;
    const auto dueAt = s_observation.lastEditAt + delayMs;
    const auto now = GetTickCount64();
    if (now < dueAt) {
        SetTimer(window, timer, static_cast<UINT>(dueAt - now), nullptr);
    } else if (timer == kLearningCommitTimer) {
        s_observation.commitWhenReady = true;
        CommitSnapshot(window, config);
    } else if (!StartRead(window, record, s_observation.revision)) {
        SetTimer(window, kLearningSnapshotTimer, kSnapshotDebounceMs, nullptr);
    }
    return true;
}

void HandleReflection(HWND window, const Config& config) {
    std::optional<InjectionReflection> reflection;
    {
        std::lock_guard lock(s_reflectionMutex);
        reflection.swap(s_pendingReflection);
    }
    if (!reflection || reflection->sequence != s_observation.sequence ||
        reflection->revision != s_observation.revision) return;
    injection_ledger::Record record;
    if (!CanObserve(config, record)) {
        EndObservation(window);
        return;
    }
    if (!reflection->readSucceeded) {
        LogSkip(reflection->sequence, reflection->reason.empty() ? "read_failed" : reflection->reason.c_str());
        if (s_observation.lastReadAfterEnter) EndObservation(window);
        return;
    }
    asr_runtime_log::Write("event=injection_reflection_read seq=%llu chars=%zu",
                           static_cast<unsigned long long>(reflection->sequence),
                           reflection->observedText.size());
    s_observation.snapshot = std::move(reflection);
    if (s_observation.commitWhenReady) CommitSnapshot(window, config);
    if (s_observation.lastReadAfterEnter) EndObservation(window);
}

} // namespace learning_intake
