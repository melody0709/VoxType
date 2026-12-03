#include "volcengine_streaming_session.h"

#include "asr_diagnostics.h"
#include "asr_history.h"
#include "asr_result.h"
#include "asr_runtime_log.h"
#include "asr_streaming_session_base.h"
#include "cloud_asr_common.h"
#include "engine_local.h"
#include "config_store.h"
#include "asr_metrics.h"
#include "input_context.h"
#include "app_state.h"
#include "pending_pcm_buffer.h"
#include "streaming_vad_trimmer.h"
#include "volcengine_asr.h"
#include "vocabulary_manager.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

// Define g_volcKeepAlive before the anonymous namespace to avoid shadowing
// the volc_asr namespace from volcengine_asr.h.
namespace volc_asr { std::atomic<bool> g_volcKeepAlive{false}; }

static volc_asr::VolcSession s_volcSession;

namespace {

constexpr DWORD kVolcRecordingWatchdogMs = 18000;
constexpr DWORD kVolcOpeningFinalizeWatchdogMs = 8000;
constexpr DWORD kVolcRetryChunkBytes = 6400;
constexpr size_t kVolcMaxReplayBytes = 120u * 32000u;
constexpr size_t kVolcShortNoTextRetrySkipBytes = 3u * 32000u;
constexpr DWORD kKeepaliveMs = 3500;
constexpr DWORD kVolcOpenHardTimeouts[] = {3000, 3000, 5000, 6000};

// The dialog context reads the shared recognition history (asr_history) rather
// than a provider-private queue: the final transcript of every backend is
// recorded once in DispatchAsrFinalText, so this session must not record again.

// Inline hotwords and the dialog context share the `corpus.context` string: the
// documented budget is 100 tokens for bidirectional streaming and 5000 words for
// the non-streaming / second-pass path, with an oversized list truncated FROM
// THE END. There is deliberately no client-side word cap here — tokens are not
// words, so any fixed count would be guesswork; the weight ordering is what
// guarantees the surviving prefix is the user's most important vocabulary.

DWORD VolcOpenHardTimeoutForAttempt(int attemptIndex) {
    if (attemptIndex < 0) attemptIndex = 0;
    const size_t count = sizeof(kVolcOpenHardTimeouts) / sizeof(kVolcOpenHardTimeouts[0]);
    const size_t index = (std::min)(static_cast<size_t>(attemptIndex), count - 1);
    return kVolcOpenHardTimeouts[index];
}

DWORD VolcFinalizeWaitMs(const Config& config, double recordingMs, size_t capturedPcmBytes) {
    return IsFallbackAsrEnabled(config)
        ? ComputeCloudAsrStreamingFinalWaitMs(recordingMs, capturedPcmBytes)
        : ComputeCloudAsrLegacyFinalizeTimeoutMs(recordingMs, capturedPcmBytes);
}

HINTERNET AtomicTakeSessionWebSocket(volc_asr::VolcSession& sess) {
    return static_cast<HINTERNET>(
        InterlockedExchangePointer(
            reinterpret_cast<void* volatile*>(&sess.hWebSocket),
            nullptr));
}

void CloseVolcSessionHandles(volc_asr::VolcSession& sess) {
    HINTERNET ws = AtomicTakeSessionWebSocket(sess);
    if (ws) {
        volc_asr::WebSocketCloseGracefully(ws, &sess);
    }
    if (sess.hConnect) {
        WinHttpCloseHandle(sess.hConnect);
        sess.hConnect = nullptr;
    }
    if (sess.hSession) {
        WinHttpCloseHandle(sess.hSession);
        sess.hSession = nullptr;
    }
    sess.connected = false;
}

// Atomically take ownership of s_volcSession.hWebSocket, setting it to nullptr.
// Only the caller that gets a non-null return value may close the handle.
// This prevents double-close when Abort() and the worker/drain threads race.
static HINTERNET AtomicTakeWebSocket() {
    return AtomicTakeSessionWebSocket(s_volcSession);
}

struct VolcRetryResult {
    std::wstring text;
    bool closedWithoutText = false;
    bool transportError = false;
};

class VolcengineStreamingSessionImpl final
    : public StreamingAsrSessionBase,
      public std::enable_shared_from_this<VolcengineStreamingSessionImpl> {
public:
    VolcengineStreamingSessionImpl(Config config,
                                   HWND targetWindow,
                                   AsrLlmRefineFn refineFn,
                                   std::wstring* lastRawAsrText,
                                   bool isolatedConnection)
        : StreamingAsrSessionBase(std::move(config), targetWindow, refineFn, lastRawAsrText),
          isolatedSession_(isolatedConnection ? std::make_unique<volc_asr::VolcSession>() : nullptr),
          session_(isolatedSession_ ? *isolatedSession_ : s_volcSession) {}

    ~VolcengineStreamingSessionImpl() override {
        Abort();
        if (isolatedSession_) volc_asr::ClosePersistentConnection(session_);
    }

    bool Start(std::wstring& error) override {
        if (running_.load()) {
            error = L"VolcEngine error: session already running";
            return false;
        }

        abort_.store(false);
        streaming_.store(true);
        pendingAudio_.Clear();
        recordingMs_.store(0.0);
        capturedPcmBytes_.store(0);
        openingSession_.store(false);
        openingAttempt_.store(0);
        nextRetryStageIndex_ = 1;
        running_.store(true);
        worker_ = std::thread([self = shared_from_this()]() { self->WorkerLoop(); });
        return true;
    }

    bool EnqueuePcmChunk(const BYTE* data, size_t bytes) override {
        if (!data || bytes == 0 || abort_.load() || !streaming_.load()) return false;
        return pendingAudio_.Append(data, bytes);
    }

    void StopInput(double recordingMs, size_t capturedPcmBytes) override {
        recordingMs_.store(recordingMs);
        capturedPcmBytes_.store(capturedPcmBytes);
        streaming_.store(false);
        const DWORD baseFinalizeMs = VolcFinalizeWaitMs(config_, recordingMs, capturedPcmBytes);
        if (openingSession_.load()) {
            VolcDebugLog("Volc watchdog: OpenSession pending at StopInput; base=%ums guarded=%ums attempt=%d pending=%zu pcm=%zu",
                         baseFinalizeMs,
                         (std::max)(baseFinalizeMs, kVolcOpeningFinalizeWatchdogMs),
                         openingAttempt_.load(),
                         pendingAudio_.Size(),
                         capturedPcmBytes);
        }
    }

    void Abort() override {
        abort_.store(true);
        streaming_.store(false);
        session_.forceAbort = true;
        // Immediately close activeReq to unblock WinHttpSendRequest in OpenSessionImpl.
        // This eliminates the 3-second UI freeze that would otherwise occur while
        // the watchdog timer waits for kHardTimeoutMs before closing hReq.
        // NOTE: cross-thread close of a synchronous WinHTTP handle is a pragmatic,
        // empirically effective cancellation idiom, NOT a documented guarantee
        // for synchronous handles. Long term: async WinHTTP.
        HINTERNET req = session_.activeReq.exchange(nullptr);
        if (req) WinHttpCloseHandle(req);
        // Atomically take and close the WebSocket handle to unblock any
        // pending WinHTTP operations in the worker / drain threads.
        HINTERNET ws = AtomicTakeSessionWebSocket(session_);
        if (ws) WinHttpCloseHandle(ws);
        // The replay session has independent handle slots and must be cancelled too:
        // forceAbort 让三个等待点尽早退出，句柄关闭沿用同一务实语义。
        retrySess_.forceAbort = true;
        HINTERNET retryReq = retrySess_.activeReq.exchange(nullptr);
        if (retryReq) WinHttpCloseHandle(retryReq);
        HINTERNET retryWs = AtomicTakeRetryWebSocket();
        if (retryWs) WinHttpCloseHandle(retryWs);
        if (worker_.joinable()) {
            if (worker_.get_id() != std::this_thread::get_id()) {
                try {
                    std::thread([w = std::move(worker_)]() mutable {
                        if (w.joinable()) w.join();
                    }).detach();
                } catch (...) {
                    if (worker_.joinable()) {
                        worker_.detach();
                    }
                }
            } else {
                worker_.detach();
            }
        }
        running_.store(false);
    }

    bool IsRunning() const override {
        return running_.load();
    }

    DWORD CurrentWatchdogMs() const override {
        if (streaming_.load()) return kVolcRecordingWatchdogMs;
        const DWORD postStopMs = ComputeCloudAsrPostStopWatchdogMs(
            IsFallbackAsrEnabled(config_), recordingMs_.load(),
            capturedPcmBytes_.load(), kCloudAsrPostStopRetryReserveMs);
        if (openingSession_.load()) {
            return (std::max)(postStopMs, kVolcOpeningFinalizeWatchdogMs);
        }
        return postStopMs;
    }

    const wchar_t* ProviderName() const override {
        return L"Volcano Engine";
    }

private:
    bool WaitForReconnectDelay(DWORD delayMs,
                               const volc_asr::VolcSession& sess) const {
        const ULONGLONG started = GetTickCount64();
        while (true) {
            if (abort_.load() || sess.forceAbort.load()) return false;
            const ULONGLONG elapsed = GetTickCount64() - started;
            if (elapsed >= delayMs) break;
            const DWORD remaining = delayMs - static_cast<DWORD>(elapsed);
            Sleep((std::min)(static_cast<DWORD>(50), remaining));
        }
        return !abort_.load() && !sess.forceAbort.load();
    }

    VolcRetryResult RetryRecognitionOnce(const volc_asr::VolcConfig& vcfg,
                                          const std::vector<BYTE>& pcm,
                                          DWORD finalTimeoutMs) {
        VolcRetryResult result;
        if (pcm.empty()) {
            result.closedWithoutText = true;
            return result;
        }

        const unsigned diagnosticIndex = nextRetryStageIndex_++;
        const audio_diagnostics::StageMetadata diagnostic = RetryStage(
            diagnosticIndex,
            config_.asrDiagnosticStageKind == audio_diagnostics::StageKind::Fallback
                ? L"fallback_empty_final_replay" : L"empty_final_replay");
        const ULONGLONG attemptStarted = GetTickCount64();
        bool asyncMode = (vcfg.mode == L"bigmodel_async");
        bool nostreamMode = (vcfg.mode == L"bigmodel_nostream");

        // Keep the replay session as a member so Abort() can reach its cancellation state.
        // 先原子取走并关闭任何遗留句柄，再复位状态。
        {
            HINTERNET staleWs = AtomicTakeRetryWebSocket();
            if (staleWs) WinHttpCloseHandle(staleWs);
            HINTERNET staleReq = retrySess_.activeReq.exchange(nullptr);
            if (staleReq) WinHttpCloseHandle(staleReq);
            if (retrySess_.hConnect) { WinHttpCloseHandle(retrySess_.hConnect); retrySess_.hConnect = nullptr; }
            if (retrySess_.hSession) { WinHttpCloseHandle(retrySess_.hSession); retrySess_.hSession = nullptr; }
        }
        // retrySess_ belongs to this one recording session and starts with
        // forceAbort=false. Never clear it here: Abort() may set it between a
        // separate abort_ check and this assignment, which would re-enable a
        // replay connection while the UI thread is already joining worker_.
        retrySess_.lastError.clear();
        retrySess_.connected = false;
        retrySess_.sequence = 0;
        volc_asr::VolcSession& retrySess = retrySess_;

        if (abort_.load() || retrySess.forceAbort.load()) {
            audio_diagnostics::StageTerminal terminal;
            terminal.terminal = "aborted";
            terminal.reason = "cancelled";
            terminal.elapsedMs = static_cast<double>(GetTickCount64() - attemptStarted);
            audio_diagnostics::CompleteStage(
                config_.asrAttemptId, diagnostic.kind, diagnostic.index, terminal);
            return result;
        }

        DWORD openHardTimeoutMs = VolcOpenHardTimeoutForAttempt(0);
        VolcDebugLog("Volc retry: OpenSession attempt 1 starting (hardTimeout=%ums, replay=%zu)",
                     openHardTimeoutMs, pcm.size());
        bool sessionOpened = volc_asr::OpenSession(retrySess, vcfg, openHardTimeoutMs);
        const int retryDelays[] = {500, 1000};
        for (int i = 0; !sessionOpened && i < 2 && !abort_.load(); i++) {
            openHardTimeoutMs = VolcOpenHardTimeoutForAttempt(i + 1);
            VolcDebugLog("Volc retry: OpenSession attempt %d failed, retrying in %dms (next hardTimeout=%ums)...",
                         i + 1, retryDelays[i], openHardTimeoutMs);
            if (!WaitForReconnectDelay(static_cast<DWORD>(retryDelays[i]), retrySess)) break;
            volc_asr::RebuildConnection(retrySess);
            VolcDebugLog("Volc retry: OpenSession attempt %d starting (hardTimeout=%ums)",
                         i + 2, openHardTimeoutMs);
            sessionOpened = volc_asr::OpenSession(retrySess, vcfg, openHardTimeoutMs);
        }
        if (!sessionOpened) {
            VolcDebugLog("Volc retry: OpenSession failed after 3 attempts");
            CloseVolcSessionHandles(retrySess);
            result.transportError = true;
            audio_diagnostics::StageTerminal terminal;
            terminal.terminal = "connect_error";
            terminal.reason = "network";
            terminal.elapsedMs = static_cast<double>(GetTickCount64() - attemptStarted);
            audio_diagnostics::CompleteStage(
                config_.asrAttemptId, diagnostic.kind, diagnostic.index, terminal);
            return result;
        }
        retrySess.connected = true;

        for (size_t offset = 0; offset < pcm.size() && !abort_.load();) {
            const size_t take = (std::min)(static_cast<size_t>(kVolcRetryChunkBytes), pcm.size() - offset);
            std::vector<BYTE> chunk(pcm.begin() + static_cast<ptrdiff_t>(offset),
                                    pcm.begin() + static_cast<ptrdiff_t>(offset + take));
            volc_asr::SendAudio(retrySess, chunk, false, asyncMode, nostreamMode);
            if (!retrySess.hWebSocket || !retrySess.connected.load() || retrySess.forceAbort.load()) {
                VolcDebugLog("Volc retry: send failed at offset=%zu", offset);
                CloseVolcSessionHandles(retrySess);
                result.transportError = true;
                audio_diagnostics::StageTerminal terminal;
                terminal.terminal = "send_error";
                terminal.reason = "network";
                terminal.elapsedMs = static_cast<double>(GetTickCount64() - attemptStarted);
                audio_diagnostics::CompleteStage(
                    config_.asrAttemptId, diagnostic.kind, diagnostic.index, terminal);
                return result;
            }
            audio_diagnostics::AppendStageInput(
                config_.asrAttemptId, diagnostic,
                pcm.data() + offset, take);
            offset += take;
        }

        std::vector<BYTE> empty;
        volc_asr::SendAudio(retrySess, empty, true, asyncMode, nostreamMode);
        if (!retrySess.hWebSocket || retrySess.forceAbort.load()) {
            VolcDebugLog("Volc retry: final packet failed");
            CloseVolcSessionHandles(retrySess);
            result.transportError = true;
            audio_diagnostics::StageTerminal terminal;
            terminal.terminal = "final_send_error";
            terminal.reason = "network";
            terminal.elapsedMs = static_cast<double>(GetTickCount64() - attemptStarted);
            audio_diagnostics::CompleteStage(
                config_.asrAttemptId, diagnostic.kind, diagnostic.index, terminal);
            return result;
        }

        const ULONGLONG drainStart = GetTickCount64();
        while (retrySess.hWebSocket && !retrySess.forceAbort.load() && !abort_.load()
               && (GetTickCount64() - drainStart < finalTimeoutMs)) {
            volc_asr::VolcResult vr = volc_asr::ReceiveResult(retrySess.hWebSocket, 1000, &retrySess);
            if (!vr.text.empty()) {
                result.text = vr.text;
                VolcDebugLog("Volc retry: got text (%u chars, %llums)",
                             (unsigned)result.text.size(), GetTickCount64() - drainStart);
                break;
            }
            if (!retrySess.connected.load()) break;
        }

        if (result.text.empty()) {
            result.closedWithoutText = !retrySess.connected.load();
            result.transportError = !result.closedWithoutText;
        }

        CloseVolcSessionHandles(retrySess);
        if (!result.text.empty()) {
            VolcDebugLog("Volc retry: succeeded");
        } else if (result.closedWithoutText) {
            VolcDebugLog("Volc retry: closed without text");
        } else {
            VolcDebugLog("Volc retry: failed");
        }
        audio_diagnostics::StageTerminal terminal;
        if (!result.text.empty()) {
            terminal.terminal = "provider_final";
            terminal.textChars = result.text.size();
        } else if (result.closedWithoutText) {
            terminal.terminal = "peer_close_empty";
            terminal.reason = "no_speech";
        } else {
            terminal.terminal = "timeout";
            terminal.reason = "timeout";
        }
        terminal.elapsedMs = static_cast<double>(GetTickCount64() - attemptStarted);
        audio_diagnostics::CompleteStage(
            config_.asrAttemptId, diagnostic.kind, diagnostic.index, terminal);
        return result;
    }

    void WorkerLoop() {
        const ULONGLONG tTotal0 = GetTickCount64();
        auto markStopped = [this]() {
            openingSession_.store(false);
            openingAttempt_.store(0);
            running_.store(false);
        };

        // Build volcengine config
        volc_asr::VolcConfig vcfg;
        vcfg.apiKey = config_.volcApiKey;
        vcfg.resourceId = config_.volcResourceId;
        vcfg.mode = config_.volcMode;
        vcfg.language = config_.volcLanguage;
        vcfg.enableNonstream = config_.volcEnableNonstream;
        vcfg.endWindowSize = config_.volcEndWindowSize;
        vcfg.enableDdc = config_.volcEnableDdc;
        vcfg.enableMusicFc = config_.volcEnableMusicFc;
        vcfg.enablePoiFc = config_.volcEnablePoiFc;
        vcfg.forceToSpeechTime = config_.volcForceToSpeechTime;
        vcfg.extraParams = config_.volcExtraParams;
        vcfg.hotwordsId = config_.volcHotwordsId;
        vcfg.hotwordsName = config_.volcHotwordsName;
        vcfg.correctTableId = config_.volcCorrectTableId;
        vcfg.correctTableName = config_.volcCorrectTableName;
        {
            std::wstring ctxInputText;
            bool hasInputText = false;

            if (config_.volcEnableInputContext) {
                HiResTimer tCtx;
                // Protect the shared input-context snapshot from UI/worker races.
                std::lock_guard<std::mutex> lk(g_inputContextMutex);
                g_inputContextResult = input_context::GetInputFieldContext();
                g_inputContextResult.elapsedMs = tCtx.ElapsedMs();
                ctxInputText = g_inputContextResult.inputFieldText;
                if (g_inputContextResult.isPassword) {
                    // Defence in depth: the reader already clears the text and
                    // aborts the chain on a password control, but this path must
                    // never forward it either. Qwen's layer checks the same flag
                    // through qwen_context::SanitizeText.
                    ctxInputText.clear();
                    asr_runtime_log::Write(
                        "event=volc_input_context_skipped reason=password layer=%d",
                        g_inputContextResult.successLayer);
                }
                hasInputText = !ctxInputText.empty();
            }

            vocabulary_manager::VocabularyList vocab;
            if (config_.volcEnableReuseVocabulary) {
                vocab = vocabulary_manager::GetEffectiveVocabularyEntries(config_.qwenVocabulary,
                                                                 config_.asrLearningEnabled);
            }

            std::vector<std::wstring> history;
            if (!hasInputText && config_.volcEnableContext) {
                // The shared history is chronological; keep only the newest
                // `volcContextHistory` rounds for this request.
                const size_t rounds = static_cast<size_t>(
                    (std::clamp)(config_.volcContextHistory, 1, 20));
                history = asr_history::Snapshot();
                if (history.size() > rounds) {
                    history.erase(history.begin(),
                                  history.end() - static_cast<std::ptrdiff_t>(rounds));
                }
            }

            vcfg.contextJson = vocabulary_manager::BuildVolcengineContextJson(vocab, ctxInputText, history);
            if (!vocab.empty()) {
                // Every send is recorded (any mode). The bidirectional modes only
                // allow 100 tokens and truncate from the end, so the weight
                // ordering in the builder is what protects the important words;
                // `boosting_table_id` remains the better path for those modes.
                const bool bidirectionalStream = config_.volcMode == L"bigmodel" ||
                    (config_.volcMode == L"bigmodel_async" && !config_.volcEnableNonstream);
                // The first word of the (weight-ordered) payload is logged so the
                // ordering can be verified against a real request instead of
                // being taken on faith. "prepared", not "sent": this runs while
                // the body is built, before OpenSession() transmits it, so a
                // failed connect also lands here and it is not proof of delivery.
                // Same "highest weight first, file order on ties" rule as the
                // builder's std::stable_sort, so this is the word the provider
                // sees at the head of the list.
                size_t headIndex = 0;
                for (size_t i = 1; i < vocab.size(); ++i) {
                    if (vocab[i].weight > vocab[headIndex].weight) headIndex = i;
                }
                std::string head = WideToUtf8(vocab[headIndex].word);
                if (head.size() > 48) head.resize(48);
                asr_runtime_log::Write(
                    "event=volc_inline_hotwords_prepared mode=%s entries=%zu bidirectional=%d ordering=weight_desc first_word=%s",
                    WideToUtf8(config_.volcMode).c_str(), vocab.size(),
                    bidirectionalStream ? 1 : 0, head.c_str());
            }
        }

        // Open session with retries
        openingSession_.store(true);
        openingAttempt_.store(1);
        DWORD openHardTimeoutMs = VolcOpenHardTimeoutForAttempt(0);
        VolcDebugLog("Volc thread: OpenSession attempt 1 starting (hardTimeout=%ums, streaming=%d, pending=%zu)",
                     openHardTimeoutMs, streaming_.load() ? 1 : 0, pendingAudio_.Size());
        bool sessionOpened = volc_asr::OpenSession(session_, vcfg, openHardTimeoutMs);
        int openAttempts = 0;
        const int retryDelays[] = {500, 1000, 2000, 3000};
        while (!sessionOpened && !session_.forceAbort.load()) {
            if (!session_.lastError.empty()) break;
            if (!streaming_.load() && openAttempts >= 3) break;
            const int delayMs = retryDelays[(std::min)(openAttempts, 3)];
            const int nextAttempt = openAttempts + 2;
            openHardTimeoutMs = VolcOpenHardTimeoutForAttempt(nextAttempt - 1);
            NotifyStatus(L"Reconnecting... Volcano Engine");
            VolcDebugLog("Volc thread: attempt %d failed, retrying in %dms (nextAttempt=%d hardTimeout=%ums, streaming=%d, pending=%zu)",
                         openAttempts + 1, delayMs, nextAttempt, openHardTimeoutMs,
                         streaming_.load() ? 1 : 0, pendingAudio_.Size());
            if (!WaitForReconnectDelay(static_cast<DWORD>(delayMs), session_)) break;
            volc_asr::RebuildConnection(session_);
            openingAttempt_.store(nextAttempt);
            VolcDebugLog("Volc thread: OpenSession attempt %d starting (hardTimeout=%ums, streaming=%d, pending=%zu)",
                         nextAttempt, openHardTimeoutMs, streaming_.load() ? 1 : 0, pendingAudio_.Size());
            sessionOpened = volc_asr::OpenSession(session_, vcfg, openHardTimeoutMs);
            openAttempts++;
        }
        openingSession_.store(false);
        openingAttempt_.store(0);
        if (!sessionOpened) {
            session_.connected = false;
            std::wstring errMsg = L"VolcEngine connect failed";
            if (!session_.lastError.empty()) {
                errMsg = session_.lastError;
            }
            VolcDebugLog("Volc thread: OpenSession failed after %d attempts (forceAbort=%d, streaming=%d, pending=%zu, error_wlen=%zu)",
                         openAttempts + 1,
                         session_.forceAbort.load() ? 1 : 0,
                         streaming_.load() ? 1 : 0,
                         pendingAudio_.Size(),
                         errMsg.size());
            if (!abort_.load()) {
                audio_diagnostics::StageTerminal terminal =
                    asr_diagnostics::TerminalFromText(errMsg);
                terminal.terminal = "connect_error";
                CompletePrimary(terminal);
                DispatchFinal(errMsg);
            }
            markStopped();
            return;
        }
        if (openAttempts > 0) {
            VolcDebugLog("Volc thread: OpenSession recovered after %d retries", openAttempts);
        }
        VolcDebugLog("Volc thread: OpenSession ready (attempts=%d, stopped=%d, pending=%zu)",
                     openAttempts + 1, streaming_.load() ? 0 : 1, pendingAudio_.Size());
        session_.connected = true;
        if (!isolatedSession_) volc_asr::g_volcKeepAlive = true;

        bool asyncMode = (vcfg.mode == L"bigmodel_async");
        bool nostreamMode = (vcfg.mode == L"bigmodel_nostream");
        std::vector<BYTE> chunk;
        chunk.reserve(kVolcRetryChunkBytes);
        CloudAsrReplayBuffer replayBuffer(kVolcMaxReplayBytes);
        bool replayLimitLogged = false;
        ULONGLONG lastSendTick = GetTickCount64();

        auto appendReplay = [&](const std::vector<BYTE>& c) {
            if (c.empty()) return;
            CloudReplayAppendResult appendResult = replayBuffer.Append(c);
            if (appendResult == CloudReplayAppendResult::LimitExceeded) {
                if (!replayLimitLogged) {
                    VolcDebugLog("Volc replay: disabled, buffer limit exceeded (current=%zu, add=%zu, limit=%zu)",
                                 replayBuffer.Size(), c.size(), replayBuffer.MaxBytes());
                    replayLimitLogged = true;
                }
            }
        };

        auto sendChunk = [&](std::vector<BYTE>& c, bool recordReplay) -> std::wstring {
            if (recordReplay && !c.empty()) {
                appendReplay(c);
            }
            std::wstring partial =
                volc_asr::SendAudio(session_, c, false, asyncMode, nostreamMode);
            if (recordReplay && !c.empty() && session_.hWebSocket &&
                session_.connected.load() && !session_.forceAbort.load()) {
                audio_diagnostics::AppendStageInput(
                    config_.asrAttemptId, PrimaryStage(),
                    c.data(), c.size());
            }
            return partial;
        };

        auto bufferUntilStop = [&]() {
            VolcDebugLog("Volc thread: connection lost while recording, buffering until stop");
            NotifyStatus(L"Buffering... Volcano Engine");
            size_t bufferedBytes = 0;
            while (streaming_.load() && !session_.forceAbort.load()) {
                std::vector<BYTE> buffered;
                pendingAudio_.SwapTo(buffered);
                bufferedBytes += buffered.size();
                appendReplay(buffered);
                Sleep(20);
            }
            VolcDebugLog("Volc thread: buffered %zu bytes after connection loss (replay=%zu, available=%d)",
                         bufferedBytes, replayBuffer.Size(), replayBuffer.Available() ? 1 : 0);
        };

        std::wstring lastPartial;
        std::wstring asyncPartial;
        std::mutex asyncMutex;  // protects asyncPartial across worker/drainThread
        std::atomic<bool> asyncDrainDone{false};
        std::atomic<bool> drainFinalDone{false};
        std::thread drainThread;

        if (asyncMode || nostreamMode) {
            drainThread = std::thread([&]() {
                VolcDebugLog("drainThread: started (async=%d nostream=%d)", asyncMode ? 1 : 0, nostreamMode ? 1 : 0);
                while (!asyncDrainDone && session_.hWebSocket && !session_.forceAbort.load() && session_.connected) {
                    volc_asr::VolcResult vr = volc_asr::ReceiveResult(session_.hWebSocket, 200, &session_);
                    if (!vr.text.empty()) {
                        bool changed = false;
                        {
                            std::lock_guard<std::mutex> lock(asyncMutex);
                            if (vr.text != asyncPartial) {
                                asyncPartial = vr.text;
                                changed = true;
                            }
                        }
                        if (changed && config_.enablePartial) {
                            NotifyPartial(vr.text, false);
                        }
                    }
                }
                VolcDebugLog("drainThread: main loop exited, doing final drain...");
                if (session_.hWebSocket && !session_.forceAbort.load()) {
                    ULONGLONG drainStart = GetTickCount64();
                    while (session_.hWebSocket && !session_.forceAbort.load()
                           && (GetTickCount64() - drainStart < 5000)) {
                        volc_asr::VolcResult vr = volc_asr::ReceiveResult(session_.hWebSocket, 1000, &session_);
                        if (!vr.text.empty()) {
                            {
                                std::lock_guard<std::mutex> lock(asyncMutex);
                                asyncPartial = vr.text;
                            }
                            VolcDebugLog("drainThread: final drain got text (%u chars, %llums)",
                                         (unsigned)vr.text.size(), GetTickCount64() - drainStart);
                            break;
                        }
                        if (!session_.connected) break;
                    }
                }
                while (session_.hWebSocket && !session_.forceAbort.load()
                       && session_.connected.load()) {
                    std::wstring partial = volc_asr::DrainReceiveBuffer(session_.hWebSocket, &session_);
                    if (!partial.empty()) {
                        std::lock_guard<std::mutex> lock(asyncMutex);
                        asyncPartial = partial;
                    } else {
                        break;
                    }
                }
                drainFinalDone = true;
                VolcDebugLog("drainThread: done");
            });
        }

        // Send loop
        while (true) {
            if (session_.forceAbort.load()) break;
            bool hasData = pendingAudio_.DrainTo(chunk, kVolcRetryChunkBytes);
            bool isStreaming = streaming_.load();

            if (hasData && chunk.size() >= kVolcRetryChunkBytes) {
                std::wstring partial = sendChunk(chunk, true);
                chunk.clear();
                lastSendTick = GetTickCount64();
                if (!session_.hWebSocket || !session_.connected.load()) {
                    if (streaming_.load()) bufferUntilStop();
                    break;
                }
                if (!asyncMode && !partial.empty() && partial != lastPartial) {
                    lastPartial = partial;
                    if (config_.enablePartial) {
                        NotifyPartial(partial, false);
                    }
                }
            } else if (!isStreaming) {
                break;
            } else {
                DWORD idleMs = static_cast<DWORD>(GetTickCount64() - lastSendTick);
                if (idleMs >= kKeepaliveMs && session_.connected && session_.hWebSocket) {
                    std::vector<BYTE> keepalive(kVolcRetryChunkBytes, 0);
                    sendChunk(keepalive, false);
                    lastSendTick = GetTickCount64();
                    VolcDebugLog("Volc thread: keepalive sent (%ums idle)", idleMs);
                }
                Sleep(20);
            }
        }

        if (session_.forceAbort.load()) {
            VolcDebugLog("Volc thread: forceAbort detected, skipping drain");
        }

        if (!session_.forceAbort.load() && !chunk.empty()) {
            std::wstring partial = sendChunk(chunk, true);
            if (!asyncMode && !partial.empty()) lastPartial = partial;
        }

        if (!session_.forceAbort.load()) {
            std::vector<BYTE> remaining;
            pendingAudio_.SwapTo(remaining);
            if (!remaining.empty()) {
                VolcDebugLog("Volc thread: flushing %zu remaining bytes from pending buffer", remaining.size());
                std::wstring partial = sendChunk(remaining, true);
                if (!asyncMode && !partial.empty()) lastPartial = partial;
            }
        }

        bool vadTrimActive = false;
        bool vadDetectedSpeech = false;
        EnterCriticalSection(&g_streamingSessionCs);
        if (g_streamingVadTrimmer && g_streamingVadTrimmer->IsActive()) {
            vadTrimActive = true;
            vadDetectedSpeech = g_streamingVadTrimmer->DetectedSpeech();
        }
        LeaveCriticalSection(&g_streamingSessionCs);
        int chunksSent = session_.sequence - 2;
        VolcDebugLog("Volc thread: send loop ended, chunks_sent=%d, vad_voice=%d",
                     chunksSent, vadDetectedSpeech ? 1 : 0);

        // VAD no-speech check
        if (vadTrimActive && !vadDetectedSpeech) {
            VolcDebugLog("Volc thread: no speech detected, forcing drainThread exit...");
            asyncDrainDone = true;
            session_.forceAbort = true;
            {
                HINTERNET ws = AtomicTakeSessionWebSocket(session_);
                if (ws) WinHttpCloseHandle(ws);
            }
            if (drainThread.joinable()) drainThread.join();
            if (!isolatedSession_ && volc_asr::g_volcKeepAlive) {
                session_.lastUsedTick = GetTickCount64();
            } else {
                if (session_.hConnect) {
                    WinHttpCloseHandle(session_.hConnect);
                    session_.hConnect = nullptr;
                }
                if (session_.hSession) {
                    WinHttpCloseHandle(session_.hSession);
                    session_.hSession = nullptr;
                }
            }
            session_.connected = false;
            if (!abort_.load()) {
                audio_diagnostics::StageTerminal terminal;
                terminal.terminal = "local_vad_no_speech";
                terminal.reason = "no_speech";
                CompletePrimary(terminal);
                DispatchFinal(L"No speech detected");
            }
            VolcDebugLog("=== TOTAL session: %llums (no speech) ===", GetTickCount64() - tTotal0);
            markStopped();
            return;
        }

        // Send last packet
        if (!session_.forceAbort.load()) {
            std::vector<BYTE> empty;
            std::wstring lastResult = volc_asr::SendAudio(session_, empty, true, asyncMode, nostreamMode);
            if (!lastResult.empty()) lastPartial = lastResult;
        }

        // Drain final results
        bool originalServerClosed = false;
        if (asyncMode || nostreamMode) {
            asyncDrainDone = true;
            if (!drainFinalDone && !session_.forceAbort.load()) {
                VolcDebugLog("Volc thread: waiting for drainThread final drain...");
                ULONGLONG waitStart = GetTickCount64();
                while (!drainFinalDone
                       && !session_.forceAbort.load()
                       && (GetTickCount64() - waitStart < 5000)) {
                    Sleep(100);
                }
                VolcDebugLog("Volc thread: wait done, drainFinalDone=%d, asyncPartial%s empty (%llums)",
                             drainFinalDone.load() ? 1 : 0,
                             [&]() { std::lock_guard<std::mutex> lock(asyncMutex); return asyncPartial.empty(); }() ? "" : " NOT",
                             GetTickCount64() - waitStart);
            }
            originalServerClosed = !session_.connected;
            session_.forceAbort = !originalServerClosed;
            {
                HINTERNET ws = AtomicTakeSessionWebSocket(session_);
                if (ws) WinHttpCloseHandle(ws);
            }
            if (drainThread.joinable()) drainThread.join();
            if (!isolatedSession_ && volc_asr::g_volcKeepAlive) {
                session_.lastUsedTick = GetTickCount64();
            } else {
                if (session_.hConnect) {
                    WinHttpCloseHandle(session_.hConnect);
                    session_.hConnect = nullptr;
                }
                if (session_.hSession) {
                    WinHttpCloseHandle(session_.hSession);
                    session_.hSession = nullptr;
                }
            }
            session_.connected = false;
        }

        // Get final text
        std::wstring finalText;
        if (asyncMode || nostreamMode) {
            finalText = asyncPartial;
            if (finalText.empty()) finalText = lastPartial;
        } else {
            finalText = volc_asr::CloseSession(session_);
            if (finalText.empty()) finalText = lastPartial;
        }

        audio_diagnostics::StageTerminal primaryTerminal;
        if (!finalText.empty()) {
            primaryTerminal.terminal = "provider_final";
            primaryTerminal.textChars = finalText.size();
        } else if (originalServerClosed) {
            primaryTerminal.terminal = "peer_close_empty";
            primaryTerminal.reason = "no_speech";
        } else if (session_.forceAbort.load()) {
            primaryTerminal.terminal = "transport_error";
            primaryTerminal.reason = "network";
        } else {
            primaryTerminal.terminal = "provider_final_empty";
            primaryTerminal.reason = "no_speech";
        }
        primaryTerminal.elapsedMs = static_cast<double>(GetTickCount64() - tTotal0);
        CompletePrimary(primaryTerminal);

        // Empty final retry
        bool retryAttempted = false;
        bool retryClosedWithoutText = false;
        const bool streamingMode = asyncMode || nostreamMode;
        const bool shortClosedWithoutText = IsShortClosedWithoutText(
            streamingMode,
            finalText.empty(),
            originalServerClosed,
            replayBuffer.Size(),
            kVolcShortNoTextRetrySkipBytes);
        if (!abort_.load() && ShouldRetryEmptyCloudFinal(streamingMode,
                                        finalText.empty(),
                                        replayBuffer.Available(),
                                        replayBuffer.Empty(),
                                        shortClosedWithoutText)) {
            retryAttempted = true;
            VolcDebugLog("Volc retry: final text empty, replay available (bytes=%zu, forceAbort=%d)",
                         replayBuffer.Size(), session_.forceAbort.load() ? 1 : 0);
            NotifyStatus(L"Retrying... Volcano Engine");
            DWORD retryTimeout = VolcFinalizeWaitMs(config_, recordingMs_.load(), replayBuffer.Size());
            VolcRetryResult retryResult = RetryRecognitionOnce(vcfg, replayBuffer.Data(), retryTimeout);
            if (!retryResult.text.empty()) {
                finalText = retryResult.text;
            } else if (retryResult.closedWithoutText) {
                retryClosedWithoutText = true;
                finalText = L"No speech detected";
            }
        } else if ((asyncMode || nostreamMode) && finalText.empty()) {
            if (shortClosedWithoutText) {
                VolcDebugLog("Volc retry: skipped (server closed without text, short audio %.0fms)",
                             replayBuffer.Size() / kPcm16k16MonoBytesPerMs);
            } else {
                VolcDebugLog("Volc retry: skipped (replayAvailable=%d, replayBytes=%zu)",
                             replayBuffer.Available() ? 1 : 0, replayBuffer.Size());
            }
        }

        if (finalText.empty()) finalText = retryAttempted ? L"ASR failed: VolcEngine timeout" : L"No speech detected";
        if (session_.forceAbort.load() && finalText == L"No speech detected" && !retryClosedWithoutText) {
            finalText = L"ASR failed: VolcEngine timeout";
        }

        VolcDebugLog("=== TOTAL session: %llums ===", GetTickCount64() - tTotal0);
        if (!isolatedSession_) {
            g_cloudApiMs = static_cast<double>(GetTickCount64() - tTotal0) - recordingMs_.load();
        }
        if (!abort_.load()) {
            DispatchFinal(finalText);
        }
        markStopped();
    }

    // A background retry can finish after a new live session has started.
    std::unique_ptr<volc_asr::VolcSession> isolatedSession_;
    volc_asr::VolcSession& session_;
    PendingPcmBuffer pendingAudio_;
    std::atomic<bool> streaming_{false};
    std::atomic<bool> abort_{false};
    std::atomic<bool> running_{false};
    std::atomic<bool> openingSession_{false};
    std::atomic<int> openingAttempt_{0};
    std::thread worker_;
    std::atomic<double> recordingMs_{0.0};
    std::atomic<size_t> capturedPcmBytes_{0};
    unsigned nextRetryStageIndex_ = 1;

    // Stable replay-session storage lets Abort() access forceAbort and handles
    // forceAbort 与句柄；跨线程关闭沿用与 session_ 相同的务实取消语义。
    volc_asr::VolcSession retrySess_;

    // 原子"取走并关闭"重放 WebSocket 句柄，防止 Abort() 与 worker 双重关闭。
    HINTERNET AtomicTakeRetryWebSocket() {
        return AtomicTakeSessionWebSocket(retrySess_);
    }

};

class VolcengineStreamingSession final : public IStreamingAsrSession {
public:
    VolcengineStreamingSession(Config config,
                               HWND targetWindow,
                               AsrLlmRefineFn refineFn,
                               std::wstring* lastRawAsrText,
                               bool isolatedConnection)
        : impl_(std::make_shared<VolcengineStreamingSessionImpl>(
              std::move(config), targetWindow, refineFn, lastRawAsrText, isolatedConnection)) {}

    ~VolcengineStreamingSession() override {
        if (impl_) {
            impl_->Abort();
        }
    }

    bool Start(std::wstring& error) override { return impl_->Start(error); }
    bool EnqueuePcmChunk(const BYTE* data, size_t bytes) override { return impl_->EnqueuePcmChunk(data, bytes); }
    void StopInput(double recordingMs, size_t capturedPcmBytes) override { impl_->StopInput(recordingMs, capturedPcmBytes); }
    void Abort() override { if (impl_) impl_->Abort(); }
    bool IsRunning() const override { return impl_ ? impl_->IsRunning() : false; }
    DWORD CurrentWatchdogMs() const override { return impl_ ? impl_->CurrentWatchdogMs() : 18000; }
    DWORD MaxRecordingMs() const override { return impl_ ? impl_->MaxRecordingMs() : 0; }
    const wchar_t* ProviderName() const override { return impl_ ? impl_->ProviderName() : L"Volcano Engine"; }
    void SetPartialCallback(AsrPartialCallback cb, void* userData) override { if (impl_) impl_->SetPartialCallback(cb, userData); }
    void SetFinalCallback(AsrFinalCallback cb, void* userData) override { if (impl_) impl_->SetFinalCallback(cb, userData); }

private:
    std::shared_ptr<VolcengineStreamingSessionImpl> impl_;
};

} // namespace

std::unique_ptr<IStreamingAsrSession> CreateVolcengineStreamingSession(
    const Config& config,
    HWND targetWindow,
    AsrLlmRefineFn refineFn,
    std::wstring* lastRawAsrText,
    bool isolatedConnection) {
    return std::make_unique<VolcengineStreamingSession>(
        config, targetWindow, refineFn, lastRawAsrText, isolatedConnection);
}

size_t VolcengineRecognitionHistorySize() {
    return asr_history::Size();
}

void VolcengineResetForNewSession() {
    s_volcSession.forceAbort = false;
    s_volcSession.lastError.clear();
}

void VolcenginePrewarmConnection() {
    volc_asr::PrewarmConnection(s_volcSession);
}

void VolcengineClosePersistentConnection() {
    volc_asr::ClosePersistentConnection(s_volcSession);
}

void VolcengineForceAbortAndCloseAll() {
    s_volcSession.forceAbort = true;
    // Close activeReq to unblock any pending OpenSessionImpl
    HINTERNET req = s_volcSession.activeReq.exchange(nullptr);
    if (req) WinHttpCloseHandle(req);
    // Close WebSocket
    HINTERNET ws = AtomicTakeWebSocket();
    if (ws) WinHttpCloseHandle(ws);
    // Close hConnect + hSession
    if (s_volcSession.hConnect) {
        WinHttpCloseHandle(s_volcSession.hConnect);
        s_volcSession.hConnect = nullptr;
    }
    if (s_volcSession.hSession) {
        WinHttpCloseHandle(s_volcSession.hSession);
        s_volcSession.hSession = nullptr;
    }
}
