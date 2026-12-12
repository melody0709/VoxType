<p align="center">
  <img src="./src/app/app.ico" width="64" alt="VoxType icon" />
</p>

<h1 align="center">VoxType</h1>

<p align="center">
  <strong>Voice typing for Windows. Press, speak, paste.</strong><br/>
  Windows voice typing tool — hold to speak, release to paste, local & cloud ASR
</p>

<p align="center">
  <img src="https://img.shields.io/badge/Platform-Windows%2011-blue?logo=windows" alt="Platform" />
  <img src="https://img.shields.io/github/license/melody0709/VoxType" alt="License" />
  <img src="https://img.shields.io/github/v/release/melody0709/VoxType" alt="Release" />
  <img src="https://img.shields.io/badge/CPU-only-green" alt="CPU Only" />
</p>

<p align="center">
  Current version: <code>v0.13.5</code> &nbsp;|&nbsp; 🇨🇳 <a href="doc/README_zh.md">中文版</a>
</p>

https://github.com/user-attachments/assets/36243dc2-cfc8-41fb-b0cf-6e558f02cd5e

---

## Highlights

- **Press and Speak** — Default CapsLock long-press to record, release to auto-paste to current window; short press toggles Caps Lock normally
- **Local-first** — C++ directly calls sherpa-onnx without Python; optional cloud ASR / LLM providers can be enabled explicitly
- **Real-time HUD** — Bottom floating capsule window during recording, 5 volume bars responding to sound
- **Dual VAD Options** — Silero VAD (lightweight) / FireRed VAD (high precision F1 97.57), intelligently skips silence
- **LLM Correction (Optional)** — Supports DeepSeek / OpenRouter / SiliconFlow and other providers, one-click configuration
- **Cloud ASR (Optional)** — Supports Volcano Engine (Doubao), Baidu Cloud, Qwen ASR (flagship Audio 3.1 `qwen-audio-3.1-asr-flash-streaming`, `qwen-audio-3.1-asr-flash-message` & `qwen-audio-3.1-asr-flash`, Audio 3.0 streaming/HTTP, and legacy `qwen3-asr-flash-realtime`), Xiaomi MiMo ASR (`mimo-v2.5-asr`), experimental Doubao IME ASR, and reverse-engineered Qianwen IME (`qwen_free`, requires local Qianwen IME install) as alternative backends, with optional fallback ASR

## Quick Start

### 1. Download Models

```powershell
.\download_models.ps1
```

Interactive menu for model selection, auto-downloads and extracts to `models/` directory (~3GB disk space).

> Silero VAD and FireRed VAD are built-in, no download needed.

### 2. Build

```powershell
.\build.bat
```

Requires Visual Studio 2022 (C++ desktop development workload) and PowerShell 7 (`pwsh` on PATH).

To run the offline protocol/request regression tests (Qwen and shared cloud-ASR
JSON/protocol handling, LLM request/response policy, diagnostic
WAV/metrics/privacy/retention, audio resampling, and clipboard rollback in a
private window station; no network or microphone required):

```powershell
.\build.bat --test
```

### 3. Run

```powershell
.\build\run\x64-release\VoxType.exe
```

Right-click the tray icon to open Settings, hold the hotkey to start recording, release to recognize and paste.

### 4. Package for distribution

```powershell
.\build.bat --package
```

This creates verified assets under `build\packages`: a Portable `.7z` and an
x64 per-machine MSI. Both originate from the same canonical runtime payload;
the packager re-extracts and hashes each result before publishing it.

- The MSI defaults to `Program Files\VoxType`. Choose **Advanced...** during
  setup to select another directory. That selection is retained by later MSI
  upgrades.
- Installed builds store `config.json`, downloaded ASR/punctuation models, and
  logs in `%LOCALAPPDATA%\VoxType`, so upgrades do not write into Program
  Files or remove user data.
- Portable builds include `portable.flag` and keep those files beside the
  extracted executable instead.
- Packages without a configured release certificate are deliberately named
  `-unsigned`; `--require-signing` refuses to publish without the signing
  environment variables documented in `packaging/windows/UPGRADE_CONTRACT.md`.

---

<details open>
<summary><strong>Settings Guide</strong></summary>

**General & Input tab**
- `Browser integration` — Use `Pair / Refresh` to prepare pairing, load companion extension 2.0, then click its icon and choose `Pair with VoxType` once per browser profile. Normal connections use authenticated local WebSocket and keep only one VoxType process; the temporary pairing host exits. Chrome and Edge connection/paired/offline states are independent. `Unpair all` revokes credentials. See the [setup and rollback guide](extensions/browser-bridge/README.md). Chrome has live coverage; Edge and multi-profile validation remain pending.
- `Hold hotkey` — Click the input box then press the hotkey to record
  - `Esc` cancels this recording, `Backspace/Delete` clears the hotkey
  - Default CapsLock: Short press toggles Caps Lock, long press (200ms by default) triggers voice input
  - `Long-press ms` — CapsLock long-press threshold in milliseconds, right next to the hotkey field (default `200`, clamped to `50`–`2000`). Shorter presses still toggle Caps Lock.
  - The recording hotkey stays active while Settings is open (press it to try it out); it is suspended only while this input box holds focus
- `Partial result` — Live typewriter preview while speaking; applies to every streaming backend (Local, Qwen, Volcano Engine, Doubao IME, Qwen IME Free)
- `Fast paste + clipboard history` — Checked by default. When checked, clipboard-based dictation can appear in Win+V. Uncheck it to exclude VoxType's paste text from Windows clipboard history and restore the previous clipboard where the target supports protected paste.
  - **scrcpy:** With the box unchecked, regular sessions paste with Ctrl+V. VoxType excludes its temporary clipboard write from Win+V and restores the original clipboard after the paste. A later clipboard update from scrcpy itself can still enter Win+V. Start scrcpy with `--no-clipboard-autosync --shortcut-mod=lalt` for one-way paste via Left Alt+V. VoxType offers recovery for Chinese and other non-ASCII text if `--legacy-paste` is enabled. [scrcpy clipboard controls](https://github.com/Genymobile/scrcpy/blob/v3.3.4/doc/control.md#copy-paste)
- `Start VoxType when I sign in to Windows` registers the current user's
  Windows Run entry. It is off by default and can be safely enabled for either
  the MSI or Portable build; saving after moving a Portable folder corrects its
  stored executable path.

**Speech Engine tab**
- `ASR Backend` — Select between `Local (sherpa-onnx)`, `Volcano Engine`, `Baidu Cloud`, `Qwen ASR`, `MiMo ASR`, `Doubao IME (Free)`, and `Qwen IME (Free)`
- `Fallback` — Optional backup ASR backend: `Local`, `Baidu Cloud`, `Qwen ASR`, `MiMo ASR`, `Doubao IME (Free)`, or `Qwen IME (Free)`. If the primary backend ends in an operational failure such as timeout, network error, auth/config error, or model load error, VoxType retries the same raw PCM with the fallback backend before showing the final result. `Too short` and `No speech detected` do not trigger fallback.
- The configuration of the selected backend appears **in place** directly below these two selectors, and each provider panel keeps its own `[Test Connection]` button; credentials are never split into a separate tab.
- **Local (sherpa-onnx)** configuration:
  - `ASR model` — Speech recognition model:
    - `FireRedASR2 CTC` — Fast, suitable for daily input
    - `FireRedASR2 AED` — Better quality, more accurate for long sentences
    - `SenseVoiceSmall` — Lightweight model, suitable for low-resource machines
  - `Model folder` — Model file storage directory
  - `Threads` — Inference thread count, `auto` uses CPU core count (max 8)
  - `Punctuation` — Local offline punctuation model:
    - `Auto punctuate` — Local CT-Transformer auto-punctuation (no network required), stored as `auto`
    - `ITN only` — Inverse text normalization only, stored as `itn`
    - `Disabled` — Raw ASR text, no punctuation model loaded, stored as `none`
    - Legacy `punct` / `llm` values are shown verbatim and saved back unchanged instead of being silently rewritten.

**LLM tab**
- `Enable LLM Refinement` — Master toggle for LLM refinement and error correction. When disabled, configuration fields below are grayed out
- `Provider` — Provider dropdown with DeepSeek (`deepseek-v4-flash`), OpenRouter (`qwen/qwen3.5-9b`), and SiliconFlow (`Qwen/Qwen3.6-35B-A3B`) presets; selecting one auto-fills the fields below
- `API Base URL` — Provider API address (auto-filled by presets)
- `API Key` — API key, stored encrypted with DPAPI in local config
- `Model` — Model name (e.g., `deepseek-v4-flash`)
- `Extra Params` — Additional JSON object fields merged into the request body; outer braces are optional. Values are saved independently for each provider, and malformed merged JSON is rejected before network I/O
- A malformed legacy provider store is preserved byte-for-byte during Save instead
  of being reset and silently deleting unrelated provider entries.
- `[+]` / `[−]` — Add/delete custom providers (presets cannot be deleted)
- `Prompt` — Preset dropdown (`Basic Fix`, `Deep Fix`, `Polish`, `Custom`) + `[Manage...]` button. Clicking `[Manage...]` opens the modal System Prompt Management dialog with a spacious multiline editor, preset descriptions, and reset button
- `Test Connection` — Sends the same provider parameters as real correction and reports the result in the Status area below
- `Log refine before/after` & `Open Log Folder` — Records raw ASR and refined text to `llm_refine_YYYYMMDD.log` for debugging; the button opens the log directory directly in Explorer

**Vocabulary tab**
- Universal custom vocabulary shared across Qwen and Volcano Engine
- Weights: `1–5` (default `4`) for ordinary terms, `50` for a super hotword (at most 50 of them, 2000 entries overall). Entries are always sent highest-weight first, so the most important words survive the provider caps instead of whichever words happen to sit at the top of the file
- `Edit in External Editor` — Opens `vocabulary.json` in default text editor
- `Reload from File` — Reloads vocabulary from file
- `Format JSON` — Formats and indents the JSON text
- `Open Folder` — Opens the directory containing `vocabulary.json` in Windows Explorer

**Speech Engine tab — cloud backends**
- Each cloud backend is configured in place on the Speech Engine tab as soon as it is selected as `ASR Backend`; `Test Connection` sits in the same panel as the credentials it tests.
- **Baidu Cloud**: `API Key` / `Secret Key` (DPAPI encrypted) + `Language Model` (Mandarin/English/Cantonese/Sichuanese) + `Test Connection`
- **Volcano Engine (Doubao)**: `API Key` (DPAPI encrypted) + `ASR Mode` + `Model Version` + `Language` + `[Advanced...]` + `Test Connection`
  - ASR Mode: `bigmodel_nostream` (recommended, highest accuracy) / `bigmodel_async` (best latency) / `bigmodel` (real-time partial)
  - Model Version: `Seed-ASR 2.0 (duration)` / `Seed-ASR 2.0 (concurrent)` / `BigASR 1.0 (duration)` / `BigASR 1.0 (concurrent)`
  - `[Advanced...]` (810×800) groups the low-frequency tuning: Hotwords ID/Name and Correct-table ID/Name from the self-learning platform, `Enable history context` + history turns, `end_window_size`, `force_to_speech_time`, the `enable_ddc` / `enable_nonstream` / `enable_poi_fc` / `enable_music_fc` protocol switches, and the free-form Extra Params JSON editor.
  - `Use focused input field text as context` — Reads the focused field through Windows accessibility in desktop apps or the companion extension in supported browsers. The field takes priority over history.
  - `Reuse common vocabulary (vocabulary.json)` — Sends the shared Vocabulary tab word list with the request
- **Qwen ASR (DashScope)**: `API Key` (DPAPI encrypted) + model profile dropdown + profile-specific Endpoint + `Language` + `Chunk ms` + Audio 3 vocabulary/punctuation/VAD options + `Test Connection`
  - `Use focused input field text as ASR context` — Reads up to the last 400 characters through the same desktop reader or browser companion as Volcano Engine. On by default.
  - `History ctx` → `Use recent recognition results` + `Rounds` (1–5, default 3) — Adds recent final transcripts to `input.context`; when neither the field nor the history has text, the vocabulary is sent as a domain word list. On by default; turn it off to stop forwarding earlier transcripts. A recording that began in a password control never enters that history: the sensitive-focus probe is fail-closed, so an unverifiable focus is logged (`focus_unknown`) and skipped rather than uploaded later
  - New installs default to `qwen-audio-3.1-asr-flash-message`; existing configurations preserve their selected model.
  - Audio 3 defaults use the configured Beijing Workspace domain; no region selector is exposed.
  - The Audio 3 duplex profiles (`qwen-audio-3.1-asr-flash-streaming`, `qwen-audio-3.1-asr-flash-message`) show live partial text while recording; `qwen-audio-3.1-asr-flash` / `qwen-audio-3.0-asr-flash` are intentionally final-only because they submit the complete WAV after release.
  - Generation-gated parameters live in [Advanced...]: `VAD model` (near/far-field) and `Keep dialect` for the 3.1 profiles, `Filler-word removal / polish` only for `qwen-audio-3.1-asr-flash-message`. `Keep dialect`, `Filler-word removal / polish`, `Heartbeat`, and `Refresh context once before finish` all default to on. Controls disable themselves for models that reject the field.
  - Turn detection is fixed to Manual for push-to-talk usage; Server VAD settings are intentionally hidden
- **MiMo ASR (Xiaomi)**: `API Key` (DPAPI encrypted) + `Base URL` + `Model` + `Language` + `Test Connection`
  - Default Base URL: `https://token-plan-ams.xiaomimimo.com/v1`
  - Default model: `mimo-v2.5-asr`; audio is uploaded as WAV via `/chat/completions`
- **Microsoft MAI Transcribe 2**: choose `OpenRouter` or `Azure Speech API`, keep both credentials independently DPAPI-encrypted, select `Auto` / Chinese / English / Cantonese, and test the currently selected API. OpenRouter uses `microsoft/mai-transcribe-2`; Azure Fast Transcription uses `MAI-Transcribe-2`. Both upload the complete WAV after release and return final text only; partial transcription is not supported.
- **Doubao IME (Free)**: no API key field. The experimental provider registers a Doubao IME-style device, stores device credentials with DPAPI-encrypted token, encodes PCM to Opus, and uses the unofficial `frontier-audio-ime-ws.doubao.com` WebSocket protocol. Availability and terms are not guaranteed.
  - Doubao IME bypasses local VAD and relies on the IME service's own segmentation. Partial HUD updates and final text are accumulated across cloud-side segments during one hotkey hold, so long recordings are pasted as one combined result after release. When selected as Fallback, Doubao IME replays the same raw PCM through a recorded request and writes refreshed credentials back to the saved config.
  - Streaming partial HUD for Qwen, Qwen IME Free, Volcano Engine, and Doubao IME is display-only clear-page: it shows live text within three body lines, then clears previous HUD text and restarts from the current last sentence; the new page keeps accumulating until it exceeds three body lines again, while the final paste text stays complete.
  - Diagnostic probe: run `.\tools\doubao_ime_probe.bat` to compile a small console probe that reuses saved Doubao IME credentials when available, performs a live protocol check, and when the bundled sample wav exists, performs a real speech recognition check. Add `--streaming` to send WAV frames with a live drain thread and validate partial/final streaming behavior; add `--fresh` to force temporary re-registration.
- **Qwen IME (Free)**: no API key field. Replays the reverse-engineered Qianwen IME protocol while VoxType captures WASAPI audio locally. Authentication uses the native signer from an explicitly verified `unet.dll`; unknown DLL fingerprints are rejected instead of calling version-dependent RVAs or sending a known-invalid HMAC fallback. UTDID is acquired from the local Qianwen IME cache/registry, and a configured debug override is stored with Windows DPAPI. Optional bundled LLM post-processing (`VoiceInputWrite`) replays the Qianwen IME HTTP endpoint. The current runtime still requires compatible Qianwen IME components; if initialization fails, the normal fallback ASR policy applies. Availability and terms are not guaranteed.
  - When selected as Fallback, Qwen IME Free is replayed through its native streaming session with the same recorded PCM; it is not treated as a local batch backend.
  - `Shell install path override` — optional manual override of the Qianwen IME install directory (auto-detected from `C:\Program Files\QianwenIME` by default).
  - A UTDID override remains a config-only diagnostic escape hatch; it is not exposed as a normal Settings field and is DPAPI-encrypted when persisted.
  - `Test Connection` checks UTDID acquisition and the ASR WebSocket handshake; when bundled post-processing is enabled, it also sends a small LLM probe and reports LLM failure separately.
  - `Polish (auto)` is the single switch for the bundled `VoiceInputWrite` post-processing path. `Punctuation included` and `Correction included` are read-only indicators because the original endpoint returns them in the same response, not as independent HTTP requests. The experimental `Rewrite selection` code path is retained for protocol research, but is currently disabled in Settings and forcibly turned off during config load/save. Its request-field mapping remains compatibility-derived and requires matching original-client request/response evidence before it can be enabled as a supported feature.
  - `Debug log` enables local Qwen protocol diagnostics; it does not change the recognition result.
- Cloud ASR backends handle recognition remotely; when VAD is enabled, Qwen and Volcano Engine use local streaming VAD trim, batch cloud backends use batch VAD trim before upload, and Qwen IME Free/Doubao IME upload full raw PCM/Opus without local VAD because their services perform segmentation. Local punctuation models are still bypassed for cloud backends
- **Voice text cleanup for every backend (off by default).** `Punctuation` selects `Keep all punctuation` (default), `Replace with spaces` (punctuation becomes spaces) or `No end punctuation` (drop one trailing punctuation per line), and `Space between Chinese & English` inserts spaces on script boundaries. Both follow the rules reverse-engineered from the official Doubao IME: exact punctuation sets, a trailing-punctuation keep set, a numeric bypass so `50%` and `3.14` survive, and the AutoSpace predicates. With the shipped defaults the final text is passed through byte-for-byte, which `tests/text_post_process_test.cpp` pins.
- **Learning from your own edits (off by default).** After dictation, edit the text in the same supported native control within 60 seconds. VoxType takes a local snapshot after keyboard edits. Confirming the same correction in two separate dictations activates a low-weight hotword. You can view and delete individual pairs in Vocabulary or clear them all in General & Input. The switch also permits supported ASR providers to receive confirmed words as hotwords. Learning requires a verified safe focus and currently covers native controls that support read-back. `asr_learning_reflect_delay_ms` sets the idle wait after an edit (default 2,500 ms, zero disables observation).
- **Retry the last recording.** After an eligible network failure or timeout, use the tray command within 30 seconds. VoxType temporarily keeps one audio buffer in memory for verified non-sensitive dictation. Automatic insertion requires the same verified native Edit or RichEdit control. Browser and custom editors use clipboard fallback when enabled, or tray `Copy Last Transcript`.
- **Test Mic / Hotkey.** In General & Input, start the test and hold your normal recording shortcut. The HUD reports whether the microphone picked up sound. The test processes audio levels locally.
- **Doubao session context (`doubao_context_enabled`, default off)** uploads recent chat turns and hotwords together with the session start, in the `extra["context"]` field the official SDK uses. The service accepts it, but A/B runs showed no transcript change, so it stays off; leave it off if you do not want document text sent to the service.

**Audio & Advanced tab**
- `Enable VAD` — Enable voice activity detection, checks for speech before recording, skips ASR when no voice detected to save time. VAD parameters (`Threshold`, `Min silence`, `Min speech`, `Pad start`, `Smooth win`) live here as well, so the Recognition tab stays free of acoustic tuning.
- `VAD model` — Voice activity detection model (requires Enable VAD):
  - `Silero VAD` — Lightweight and fast, accuracy F1 95.95
  - `FireRed VAD` — High precision (F1 97.57, false alarm rate 2.69%), model only 2.2MB. `Pad start` and `Smooth win` only apply to this model.
- `Recording diagnostics` is a shared capture service for every Local and cloud
  ASR backend, including provider retry and configured fallback stages:
  - `Off` (default) never saves diagnostic audio.
  - `Failures only` saves substantive no-speech, capture, transport, timeout,
    and contradictory-stage failures.
  - If every capture backend fails before the first PCM sample, VoxType saves a
    JSON-only manifest with the attempted backends, terminal phase/error code,
    and available device/format metadata; it does not create a fake empty WAV.
  - `All recordings` explicitly saves every utterance and shows a privacy warning.
  - `Open recordings folder` creates and opens the managed directory immediately;
    `Delete saved recordings...` asks for confirmation and preserves unknown files.
  - Installed builds use `%LOCALAPPDATA%\VoxType\diagnostics\audio`; Portable
    builds use `<portable-root>\diagnostics\audio`. Files stay on this PC and
    are limited to 20 groups, 100 MiB, and 7 days.

**Diagnostic audio replay**
- `capture.wav` and deduplicated `inputNN.wav` artifacts are canonical 16 kHz,
  mono, PCM16 files. Their JSON manifest contains device/capture metrics,
  hashes, VAD metadata, stage kinds, retry/fallback reasons, and provider
  terminals, but not transcript, input context, API keys, tokens, or raw provider JSON.
- Replay locally without uploading audio:
  `.\tools\asr_audio_replay.bat --wav "<file.wav>" --backend local`
- Compare selected configured backends by repeating `--backend`, or use
  `--all-configured`. Selecting a cloud backend explicitly uploads that WAV.
  Streaming backends use real-time 20 ms cadence unless `--fast` is supplied.
  Transcript output is console-only and opt-in through `--show-text`.
- The BAT wrapper resolves DLLs, bundled VAD assets, and Portable configuration
  from the canonical runtime payload; direct tool runs may use
  `--runtime-dir <path>` explicitly. Quoted WAV/runtime paths containing `!` are
  preserved by the wrapper.

</details>

<details>
<summary><strong>Supported Models</strong></summary>

| Model | Type | Features |
|---|---|---|
| FireRedASR2 CTC int8 | ASR | Fast, suitable for daily input |
| FireRedASR2 AED int8 | ASR | Better quality, more accurate for long sentences |
| SenseVoiceSmall int8 | ASR | Lightweight, suitable for low-resource machines |
| CT-Transformer Punctuation int8 | Post-processing | Chinese/English punctuation auto-completion |

Model download links can be found in the `download_models.ps1` script, or manually from [sherpa-onnx releases](https://github.com/k2-fsa/sherpa-onnx/releases).

</details>

<details>
<summary><strong>LLM Correction</strong></summary>

Optional cloud LLM text correction added since v0.2.0. Disabled by default, requires manual enable:

1. Settings → LLM tab → Select provider, enter API Key
2. Settings → Recognition → Punctuation set to `Auto punctuate + LLM`

Features:
- Preset providers use current text-model identifiers and auto-inject provider-specific thinking-disabled parameters
- Extra Params is persisted per provider and is included in connection tests
- API Base URLs and full Chat Completions URLs are normalized safely
- OpenAI-compatible responses are path-validated and decoded with JSON/Unicode escape handling
- API Key encrypted with DPAPI storage
- Retired preset values are migrated conservatively only on the matching official endpoint

</details>

<details>
<summary><strong>Project Structure</strong></summary>

```
src/
  app/              — Entry point, globals, Win32 resources
  asr/              — ASR clients, batch/streaming sessions, ASR result dispatch helpers
  audio/            — Local ASR engine, audio capture, WASAPI, FireRed VAD, streaming VAD trim
  ui/               — HUD, hotkey handling, Settings window
  core/             — Shared utilities, LLM correction, input context reading
dll/                — Runtime DLLs (sherpa-onnx, onnxruntime, etc.)
third_party/        — Headers and import libraries
models/             — Model files (not committed to git)
tools/              — Developer-only protocol probes and generic ASR WAV replay
build.bat           — Visual Studio 2022 build script
download_models.ps1 — Model download script
ARCHITECTURE.md     — Detailed architecture description
AGENTS.md           — Development collaborator notes
CHANGELOG.md        — Version change log
```

</details>

<details>
<summary><strong>Known Limitations</strong></summary>

- Local, Baidu, MiMo, and MAI results are finalized after recording; Qwen, Volcano Engine, and Doubao IME can show partial HUD during recording, with final text pasted after release
- When VoxType detects a blocked or failed insertion, the clipboard fallback can preserve eligible text if enabled. With clipboard history off, look for it on the current clipboard or use tray `Copy Last Transcript`. A scrcpy clipboard read confirms that scrcpy received the text. Check the Android field to confirm insertion.
- Model files are large (~3GB), first load takes a few seconds

</details>

<details>
<summary><strong>Changelog</strong></summary>

See [CHANGELOG.md](CHANGELOG.md)

**Recent Updates:**

- **v0.13.5** — Made the CapsLock long-press threshold a setting (default 200 ms) and fixed presses that had already reached the threshold being misread as short taps when key-up beat the verdict timer

- **v0.13.3** — Added protected paste for scrcpy, restored Codex desktop input-field reads, added short-lived recording retry and a local microphone test, and made correction learning follow keyboard edits
- **v0.13.1** — Added pre-injection target readiness and stop-anchor window-switch guards (`copy_to_clipboard_on_failure`, `clipboard_fallback_on_window_switch`), automatic clipboard fallback for non-sensitive transcripts when focus is lost/uneditable, tray menu `Copy Last Transcript`, and fixed the LLM HUD notice timer overwrite
- **v0.11.9** — Stopped asking browsers for accessibility (which permanently slowed them down until a browser restart) and replaced the browser focused-field read with an optional Chrome/Edge companion extension over native messaging; the browser path now fails closed instead of falling back to UI Automation
- **v0.11.8** — Added opt-in voice text cleanup (punctuation modes and CJK/Latin spacing, off by default), local learning from your own edits, and an off-by-default Doubao session-context upload; hardened the shared text, vocabulary and prompt paths so every other backend stays byte-identical by default
- **v0.11.7** — Fixed the hotkey watchdog stop/restart loop, hardened lock cancellation and clipboard rollback, added FIR/sinc resampling with silence and utterance boundaries, and expanded offline regression checks
- **v0.9.27** — Added Microsoft MAI Transcribe 2 batch ASR through OpenRouter or Azure Speech API, DPAPI-isolated credentials, final-only Settings guidance, retry/fallback/diagnostics/replay integration, and offline request/response regression coverage
- **v0.9.26** — Hardened shared cloud-ASR JSON parsing, Baidu token/retry/timeout handling, Volcengine initialization and cancellation, streaming session activation, Settings test result isolation, and cross-thread audio/diagnostic state; added offline ASR protocol coverage
- **v0.9.25** — Added shared failure/audio diagnostics for every ASR stage, bounded local WAV/JSON retention, Settings folder/delete controls, generic cross-backend WAV replay, and regression coverage; also refreshed and hardened the LLM provider/request pipeline
- **v0.9.9** — Restored the shared active-recording HUD animation for Local and other batch ASR backends, so their input-level bar lights up and moves again without changing the v0.9.3 capture-first cloud startup order
- **v0.9.8** — Canonical CMake/Ninja release pipeline with verified Portable and MSI packages, MSI upgrade/folder-selection support, portable data isolation, and Start with Windows setting
- **v0.9.7** — Privacy-safe, bounded ASR diagnostics with structured primary/fallback lifecycle events; streaming primary failures reported before release are now deferred until the full PCM is available, so configured fallback is no longer bypassed
- **v0.9.6** — Doubao IME can now be selected as a fallback ASR target through a recorded-PCM helper, including credential refresh/writeback, cloud timing, Settings support, and raw-PCM replay without local VAD trim
- **v0.9.5** — Recognition-tab fallback ASR backend, serial primary-to-fallback orchestration for batch and streaming failures, shorter fallback-enabled streaming final wait, result metadata for debug/LLM, and local-model preload when Local is configured as fallback
- **v0.9.4** — Experimental Doubao IME (`doubao_ime`) streaming cloud ASR backend, vendored static Opus 1.6.1, credential bootstrap/reset UI, protocol/WAV/streaming diagnostic probe, Doubao long-recording aggregation fixes, and shared clear-page streaming partial HUD for Qwen/Volcengine/Doubao IME
- **v0.9.3** — Volcengine rapid recording head-audio loss fix, streaming VAD double-processing fix, connection reuse/timeout tuning, active request fast cancel, and Qwen/Volcengine startup/stop cleanup
- **v0.9.2** — HUD DPI-aware rendering, Volcengine/Qwen WebSocket double-close and data-race fixes, Qwen activeClient UAF fix, retry abort checks
- **v0.9.1** — Cloud ASR architecture stabilization, Xiaomi MiMo ASR (`mimo-v2.5-asr`) backend, Qwen/Volcengine streaming sessions, shared streaming/batch VAD trim core, Baidu same-PCM retry and token refresh retry, source tree reorganization
- **v0.9.0** — Qwen ASR (`qwen3-asr-flash-realtime`) backend, true streaming send with partial HUD, Manual turn detection by default, Qwen watchdog/replay retry, shared ASR session/dispatcher/result architecture
- **v0.8.7** — Volcengine retry recognition: connection-loss audio buffering + full-PCM retry, adaptive finalize timeout, unified ASR error classification, no-text close handling
- **v0.8.6** — Volcengine connection reuse optimization (fast consecutive recording latency reduced from ~1.8s to ~0.4s), 3s expiry detection + hSession connection pool cleanup, time-gated internal retry, progressive external retry
- **v0.8.5** — Input field context (UIA/MSAA/WM_GETTEXT, read input text as ASR context), context logic refactor (input field priority, history fallback, remove window title), remove accelerate score, settings UI reorganize
- **v0.8.4** — Fix Volcengine no-speech drainThread.join() blocking 17+ seconds (close WebSocket before join), watchdog thread handle leak crash, SendMessage(WM_PASTE) UI thread blocking
- **v0.8.2** — Fix Volcengine nostream/async result loss, long recording truncation, WinHttpCloseHandle deadlock, logic deadlock, short audio false timeout, HUD timer race
- **v0.8.0.1** — Fix Volcengine nostream no-speech hang (WinHttpWebSocketReceive 1ms timeout not working)
- **v0.8.0** — Streaming VAD (real-time speech detection during recording, skip silence), Volcengine nostream/async long recording hang fix, HUD speech detection visual feedback, watchdog auto-renew during recording, code quality fixes
- **v0.7.5** — Volcengine WebSocket hang fix (forceAbort), connection prewarm, connection expiry rebuild, WinHTTP proxy/no-proxy fix, timeout tuning, reduced logging verbosity
- **v0.7.4** — WeChat Chinese IME paste fix (WM_CHAR bypass IME), IMM32 input method state switching, Unicode SendInput fallback, Force Unicode Input menu
- **v0.7.3** — WASAPI Shared Mode capture (48kHz→16kHz resample + waveIn fallback), Debug Mode console with per-stage timing, Baidu ASR response parsing fixes

- **v0.7.2** — Thread safety fixes (volcengine thread join, Baidu token mutex, VolcDebugLog mutex), SSL cert verification restored, `g_volcAudioCs` leak fix, utility functions deduplicated to `utils.h`, model downloader async, `AsrEngine::lock` encapsulation
- **v0.7.1** — `bigmodel_nostream` speed optimization (skip intermediate receives), WinHTTP connection reuse, `ExtractJsonStr` escape fix, thread safety fix
- **v0.7.0** — Volcengine ASR full API parameter support, hotwords/correction tables, dialog context, `corpus` merge fix, `context` format fix
- **v0.6.2** — Settings UI style unification: `UiStyle` namespace, consistent row spacing across all tabs
- **v0.6.1** — ASR model preload on startup, DELAYLOAD for DLLs, idle memory reduced to ~12 MB
- **v0.6.0** — Source code refactored from single-file to multi-module architecture
- **v0.5.0** — Cloud ASR UI overhaul, async mode fix, Shortcut merged into Recognition
- **v0.4.0** — Volcengine (豆包) streaming ASR integration via WebSocket
- **v0.3.0** — Baidu Cloud ASR integration
- **v0.2.1** — Multi-provider preset system, LLM Prompt independent Tab, Extra Params
- **v0.2.0** — FireRedVAD integration, cloud LLM correction module
- **v0.1.4** — C++ direct sherpa-onnx calls, removed Python dependency

</details>

---

## Acknowledgments

- [sherpa-onnx](https://github.com/k2-fsa/sherpa-onnx) — ASR / VAD / Punctuation inference engine
- [FireRedASR](https://github.com/FireRedTeam/FireRedASR) — High precision Chinese ASR model
- [FireRed VAD](https://github.com/FireRedTeam/FireRedAudio) — High precision VAD model
- [Silero VAD](https://github.com/snakers4/silero-vad) — Lightweight VAD model
- [onnxruntime](https://github.com/microsoft/onnxruntime) — ONNX inference engine
- [Baidu Intelligent Cloud](https://ai.baidu.com/tech/speech/asr) — Baidu Cloud ASR API
- [Volcengine Speech](https://www.volcengine.com/docs/6561/1354869) — Volcengine (豆包) streaming ASR API
- [Alibaba Cloud Model Studio Qwen ASR](https://help.aliyun.com/zh/model-studio/qwen-asr-realtime-interaction-process) — Qwen ASR realtime API
- [Xiaomi MiMo](https://platform.xiaomimimo.com/docs/zh-CN/usage-guide/Speech-Recognition) — MiMo ASR API
- [push-2-talk](https://github.com/yyyzl/push-2-talk) — MIT-licensed Doubao IME protocol research reference
- [Opus](https://opus-codec.org/) — Audio codec used by the Doubao IME experimental provider
