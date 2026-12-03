#include "wasapi_capture.h"
#include "audio_diagnostics.h"
#include "debug_logger.h"
#include "audio_chunk_sink.h"
#include "audio_capture.h"
#include "vad_detector.h"
#include "config_store.h"
#include "app_state.h"
#include "app_messages.h"
#include "streaming_vad_trimmer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <avrt.h>

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "mmdevapi.lib")
#pragma comment(lib, "avrt.lib")

WasapiCapture::WasapiCapture() {}

WasapiCapture::~WasapiCapture() {
    Stop();
    Release();
}

void WasapiCapture::Release() {
    if (m_event) { CloseHandle(m_event); m_event = nullptr; }
    if (m_mixFormat) { CoTaskMemFree(m_mixFormat); m_mixFormat = nullptr; }
    if (m_captureClient) { m_captureClient->Release(); m_captureClient = nullptr; }
    if (m_audioClient) { m_audioClient->Release(); m_audioClient = nullptr; }
    if (m_device) { m_device->Release(); m_device = nullptr; }
    if (m_enumerator) { m_enumerator->Release(); m_enumerator = nullptr; }
    if (m_comInitialized) { CoUninitialize(); m_comInitialized = false; }
}

bool WasapiCapture::InitCOM() {
    // Endpoint setup runs on the UI thread, which also uses the STA OLE clipboard.
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (hr == RPC_E_CHANGED_MODE) {
        // The thread already owns a different COM apartment. COM APIs remain
        // usable, but this call did not increment the init count and therefore
        // must not be paired with CoUninitialize().
        m_comInitialized = false;
        return true;
    }
    if (FAILED(hr)) return false;
    m_comInitialized = true;
    return true;
}

bool WasapiCapture::InitEnumerator() {
    HRESULT hr = CoCreateInstance(
        __uuidof(MMDeviceEnumerator), NULL, CLSCTX_ALL,
        __uuidof(IMMDeviceEnumerator), (void**)&m_enumerator);
    return SUCCEEDED(hr);
}

bool WasapiCapture::FindDevice(const std::wstring& deviceId) {
    m_usedDefaultDevice = deviceId.empty();
    if (!deviceId.empty()) {
        HRESULT hr = m_enumerator->GetDevice(deviceId.c_str(), &m_device);
        if (SUCCEEDED(hr) && m_device) {
            m_usedDefaultDevice = false;
            return true;
        }
        debug_log::Write("[WASAPI] Device ID not found, using default");
        m_usedDefaultDevice = true;
    }
    HRESULT hr = m_enumerator->GetDefaultAudioEndpoint(eCapture, eConsole, &m_device);
    return SUCCEEDED(hr) && m_device;
}

bool WasapiCapture::InitAudioClient() {
    HRESULT hr = m_device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, NULL, (void**)&m_audioClient);
    if (FAILED(hr)) { debug_log::Write("[WASAPI] Activate failed: 0x%08lx", hr); return false; }

    hr = m_audioClient->GetMixFormat(&m_mixFormat);
    if (FAILED(hr)) { debug_log::Write("[WASAPI] GetMixFormat failed: 0x%08lx", hr); return false; }

    m_nativeSampleRate = m_mixFormat->nSamplesPerSec;
    m_nativeChannels = m_mixFormat->nChannels;
    m_nativeBits = m_mixFormat->wBitsPerSample;
    m_nativeIsFloat = (m_mixFormat->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) ||
                      (m_mixFormat->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
                       reinterpret_cast<WAVEFORMATEXTENSIBLE*>(m_mixFormat)->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT);

    if (!m_resampler.Init(m_nativeSampleRate, kWasapiTargetSampleRate)) {
        debug_log::Write("[WASAPI] Invalid sample rate: %u", m_nativeSampleRate);
        return false;
    }

    REFERENCE_TIME hnsBufferDuration = 500000; // 50ms buffer
    hr = m_audioClient->Initialize(
        AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
        hnsBufferDuration, 0, m_mixFormat, NULL);
    if (FAILED(hr)) { debug_log::Write("[WASAPI] Initialize failed: 0x%08lx", hr); return false; }

    m_event = CreateEventEx(NULL, NULL, 0, EVENT_ALL_ACCESS);
    if (!m_event) { debug_log::Write("[WASAPI] CreateEvent failed"); return false; }

    hr = m_audioClient->SetEventHandle(m_event);
    if (FAILED(hr)) { debug_log::Write("[WASAPI] SetEventHandle failed: 0x%08lx", hr); return false; }

    hr = m_audioClient->GetBufferSize(&m_bufferFrames);
    if (FAILED(hr)) { debug_log::Write("[WASAPI] GetBufferSize failed: 0x%08lx", hr); return false; }

    return true;
}

bool WasapiCapture::InitCaptureClient() {
    HRESULT hr = m_audioClient->GetService(__uuidof(IAudioCaptureClient), (void**)&m_captureClient);
    return SUCCEEDED(hr);
}

float WasapiCapture::CalculateAudioLevelFloat(const float* data, UINT32 frames, UINT32 channels) {
    if (!data || frames == 0) return 0.0f;
    double sum = 0.0;
    const UINT32 totalSamples = frames * channels;
    for (UINT32 i = 0; i < totalSamples; ++i) {
        double v = static_cast<double>(data[i]);
        sum += v * v;
    }
    const double rms = std::sqrt(sum / static_cast<double>(totalSamples));
    const double db = 20.0 * std::log10(std::max(rms, 1e-6));
    const double normalized = (db + 50.0) / 40.0;
    return static_cast<float>(std::clamp(normalized, 0.0, 1.0));
}

bool WasapiCapture::Init(const std::wstring& deviceId) {
    Release();
    m_deviceName.clear();
    m_deviceId.clear();
    if (!InitCOM()) { debug_log::Write("[WASAPI] InitCOM failed"); return false; }
    if (!InitEnumerator()) { debug_log::Write("[WASAPI] InitEnumerator failed"); return false; }
    if (!FindDevice(deviceId)) { debug_log::Write("[WASAPI] FindDevice failed"); return false; }

    IPropertyStore* props = nullptr;
    if (SUCCEEDED(m_device->OpenPropertyStore(STGM_READ, &props))) {
        PROPVARIANT varName;
        PropVariantInit(&varName);
        if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &varName)) && varName.vt == VT_LPWSTR) {
            m_deviceName = varName.pwszVal;
            PropVariantClear(&varName);
        }
        props->Release();
    }
    LPWSTR resolvedId = nullptr;
    if (SUCCEEDED(m_device->GetId(&resolvedId)) && resolvedId) {
        m_deviceId = resolvedId;
        CoTaskMemFree(resolvedId);
    }

    if (!InitAudioClient()) return false;
    if (!InitCaptureClient()) return false;

    return true;
}

bool WasapiCapture::Start(std::wstring& error) {
    if (!m_audioClient) {
        error = L"WASAPI not initialized";
        return false;
    }

    m_resampler.Reset();
    m_resamplerResetPending.store(false, std::memory_order_release);
    m_running.store(true);

    HRESULT hr = m_audioClient->Start();
    if (FAILED(hr)) {
        debug_log::Write("[WASAPI] AudioClient->Start failed: 0x%08lx", hr);
        error = L"WASAPI audio start failed";
        m_running.store(false);
        return false;
    }

    m_captureThread = std::thread(&WasapiCapture::CaptureThread, this);
    return true;
}

void WasapiCapture::Stop() {
    m_running.store(false);
    // Invalidate the per-capture identity before joining the worker.  Any
    // late failure notification from this capture must not be attributed to
    // the next Start() call on the same object.
    m_captureGeneration.store(0, std::memory_order_release);
    if (m_event) SetEvent(m_event);
    if (m_captureThread.joinable()) m_captureThread.join();
    if (m_audioClient) m_audioClient->Stop();
}

void WasapiCapture::ReportRuntimeFailure(DWORD code) {
    // Capture the identity before changing m_running.  Stop() may clear the
    // per-object generation while joining the worker; a failure that won the
    // terminal transition must still be posted with the generation it saw.
    const uint64_t generation = m_captureGeneration.load(std::memory_order_acquire);
    if (generation == 0) return;

    // Stop the worker before notifying the UI.  This makes the failure
    // terminal for the current capture and prevents repeated messages while
    // the main thread is stopping/releasing the WASAPI handles.
    if (!m_running.exchange(false, std::memory_order_acq_rel)) return;

    // Wake a thread that is waiting on the event immediately.  Stop() also
    // signals this event, but ReportRuntimeFailure can be the first terminal
    // transition and should not leave the worker asleep for its 200 ms poll.
    if (m_event) SetEvent(m_event);

    g_audioCaptureFailureCode.store(code, std::memory_order_relaxed);
    g_audioCaptureFailureWasapi.store(true, std::memory_order_relaxed);
    g_audioCaptureFailurePending.store(true, std::memory_order_release);

    const HWND target = g_mainWindow;
    if (!target) return;

    PostMessageW(target,
                 kAudioCaptureErrorMessage,
                 static_cast<WPARAM>(generation),
                 static_cast<LPARAM>(code));
}

void WasapiCapture::CaptureThread() {
    HRESULT hrCom = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    const bool needUninit = SUCCEEDED(hrCom) && hrCom != RPC_E_CHANGED_MODE;

    DWORD taskIndex = 0;
    HANDLE hAvrt = AvSetMmThreadCharacteristicsW(L"Audio", &taskIndex);
    if (hAvrt) {
        AvSetMmThreadPriority(hAvrt, AVRT_PRIORITY_HIGH);
    } else {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    }

    std::vector<float> monoFloat;
    std::vector<float> mono;
    std::vector<int16_t> resampledPcm;

    while (m_running.load(std::memory_order_relaxed)) {
        DWORD waitResult = WaitForSingleObject(m_event, 200);
        if (!m_running.load(std::memory_order_relaxed)) break;
        if (waitResult == WAIT_FAILED) {
            ReportRuntimeFailure(GetLastError());
            break;
        }
        if (waitResult != WAIT_OBJECT_0) continue;

        UINT32 packetLength = 0;
        HRESULT hr = m_captureClient->GetNextPacketSize(&packetLength);

        if (FAILED(hr)) {
            ReportRuntimeFailure(static_cast<DWORD>(hr));
            break;
        }

        while (SUCCEEDED(hr) && packetLength > 0 && m_running.load(std::memory_order_relaxed)) {
            BYTE* captureData = nullptr;
            UINT32 numFrames = 0;
            DWORD flags = 0;

            hr = m_captureClient->GetBuffer(&captureData, &numFrames, &flags, nullptr, nullptr);
            if (FAILED(hr)) {
                ReportRuntimeFailure(static_cast<DWORD>(hr));
                break;
            }

            // Keep-alive: the device stays hot after a session but its PCM is
            // discarded.  Skip all processing; still release/drain every packet
            // so the driver queue cannot fill up.
            if (g_captureSuppressed.load(std::memory_order_acquire)) {
                RequestResamplerReset();
                hr = m_captureClient->ReleaseBuffer(numFrames);
                if (FAILED(hr)) {
                    ReportRuntimeFailure(static_cast<DWORD>(hr));
                    break;
                }
                hr = m_captureClient->GetNextPacketSize(&packetLength);
                if (FAILED(hr)) {
                    ReportRuntimeFailure(static_cast<DWORD>(hr));
                    break;
                }
                continue;
            }

            const bool previewOnly = IsMicrophonePreviewOnly();
            if (!previewOnly && (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY)) {
                audio_diagnostics::RecordCaptureDiscontinuity();
            }
            if (!previewOnly && numFrames > 0 && (flags & AUDCLNT_BUFFERFLAGS_SILENT)) {
                if (m_nativeIsFloat) {
                    audio_diagnostics::RecordWasapiFloatPacket(
                        nullptr, numFrames, m_nativeChannels, nullptr, true);
                } else {
                    audio_diagnostics::RecordWasapiPcm16Packet(
                        nullptr, numFrames, m_nativeChannels, nullptr, true);
                }
            }

            if (numFrames > 0) {
                if (m_resamplerResetPending.exchange(false, std::memory_order_acq_rel)) {
                    m_resampler.Reset();
                }
                if (flags & AUDCLNT_BUFFERFLAGS_SILENT) {
                    mono.assign(numFrames, 0.0f);
                } else {
                    const float* srcFloat = nullptr;

                    if (m_nativeIsFloat) {
                        srcFloat = reinterpret_cast<const float*>(captureData);
                    } else if (m_nativeBits == 16) {
                        const int16_t* srcI16 = reinterpret_cast<const int16_t*>(captureData);
                        monoFloat.resize(numFrames);
                        if (m_nativeChannels == 1) {
                            for (UINT32 i = 0; i < numFrames; ++i)
                                monoFloat[i] = static_cast<float>(srcI16[i]) / 32768.0f;
                        } else {
                            for (UINT32 i = 0; i < numFrames; ++i) {
                                double sum = 0.0;
                                for (UINT32 ch = 0; ch < m_nativeChannels; ++ch)
                                    sum += srcI16[i * m_nativeChannels + ch];
                                monoFloat[i] = static_cast<float>(sum / (m_nativeChannels * 32768.0));
                            }
                        }
                        srcFloat = monoFloat.data();
                    } else {
                        hr = m_captureClient->ReleaseBuffer(numFrames);
                        if (FAILED(hr)) {
                            ReportRuntimeFailure(static_cast<DWORD>(hr));
                            break;
                        }
                        hr = m_captureClient->GetNextPacketSize(&packetLength);
                        if (FAILED(hr)) {
                            ReportRuntimeFailure(static_cast<DWORD>(hr));
                            break;
                        }
                        continue;
                    }

                    if (m_nativeIsFloat) {
                        mono.resize(numFrames);
                        if (m_nativeChannels == 1) {
                            for (UINT32 i = 0; i < numFrames; ++i)
                                mono[i] = srcFloat[i];
                        } else {
                            for (UINT32 i = 0; i < numFrames; ++i) {
                                double sum = 0.0;
                                for (UINT32 ch = 0; ch < m_nativeChannels; ++ch)
                                    sum += srcFloat[i * m_nativeChannels + ch];
                                mono[i] = static_cast<float>(sum / m_nativeChannels);
                            }
                        }
                    } else {
                        mono.assign(srcFloat, srcFloat + numFrames);
                    }

                    if (!previewOnly && m_nativeIsFloat) {
                        audio_diagnostics::RecordWasapiFloatPacket(
                            reinterpret_cast<const float*>(captureData), numFrames,
                            m_nativeChannels, mono.data(), false);
                    } else if (!previewOnly) {
                        audio_diagnostics::RecordWasapiPcm16Packet(
                            reinterpret_cast<const int16_t*>(captureData), numFrames,
                            m_nativeChannels, mono.data(), false);
                    }
                }

                g_audioLevel.store(CalculateAudioLevelFloat(mono.data(), numFrames, 1));

                resampledPcm.clear();
                if (!previewOnly) {
                    m_resampler.Process(std::span<const float>(mono.data(), numFrames), resampledPcm);
                }
                const UINT32 written = static_cast<UINT32>(resampledPcm.size());
                const int16_t* out = resampledPcm.data();

                if (written > 0) {
                    const BYTE* begin = reinterpret_cast<const BYTE*>(out);
                    audio_diagnostics::RecordOutputPcm16(
                        begin, written * sizeof(int16_t));
                    // Re-check under the lock: StopAudioCapture flips the
                    // suppression flag and hands out g_audioData atomically
                    // under this same lock; a packet that passed the early
                    // check just before the pause must not land in the
                    // cleared buffer.
                    EnterCriticalSection(&g_audioLock);
                    const bool suppressed = g_captureSuppressed.load(std::memory_order_acquire);
                    bool streamingSessionActive = false;
                    bool streamingTrimmerActive = false;
                    bool streamingVadReady = false;
                    if (!suppressed) {
                        g_audioData.insert(g_audioData.end(), begin, begin + written * sizeof(int16_t));
                        const size_t bytesWritten = written * sizeof(int16_t);

                        // Keep insert+enqueue atomic with respect to
                        // ActivateStreamingSession's replay+install section. Both
                        // paths use the same audio-lock -> session-lock order.
                        EnterCriticalSection(&g_streamingSessionCs);
                        IAudioChunkSink* sink = GetActiveAudioChunkSink();
                        if (sink && sink->IsRunning()) {
                            const bool useStreamingVadTrim = g_streamingVadTrimmer && g_streamingVadTrimmer->IsActive();
                            if (useStreamingVadTrim) {
                                std::vector<std::vector<BYTE>> streamingOutputs;
                                g_streamingVadTrimmer->ProcessPcm16(begin, bytesWritten, streamingOutputs);
                                for (const auto& chunk : streamingOutputs) {
                                    if (!chunk.empty()) {
                                        sink->EnqueuePcmChunk(chunk.data(), chunk.size());
                                    }
                                }
                            } else {
                                sink->EnqueuePcmChunk(begin, bytesWritten);
                            }
                        }
                        // Snapshot the related streaming state under one lock; use only
                        // the local values after leaving the critical section.
                        streamingSessionActive = (sink != nullptr);
                        streamingTrimmerActive =
                            streamingSessionActive && g_streamingVadTrimmer && g_streamingVadTrimmer->IsActive();
                        streamingVadReady = g_streamingVadReady;
                        LeaveCriticalSection(&g_streamingSessionCs);
                    }
                    LeaveCriticalSection(&g_audioLock);

                    if (!suppressed && streamingVadReady && !(streamingSessionActive && streamingTrimmerActive)) {
                        std::vector<float> floatBuf(written);
                        for (UINT32 i = 0; i < written; ++i)
                            floatBuf[i] = static_cast<float>(out[i]) / 32768.0f;

                        IVadDetector* vad = GetActiveVadDetector();
                        bool hasVoice = vad ? vad->DetectSpeech(floatBuf, g_config.vadModel) : false;
                        if (hasVoice) g_vadDetectedVoice.store(true);
                    }
                }
            }

            hr = m_captureClient->ReleaseBuffer(numFrames);
            if (FAILED(hr)) {
                ReportRuntimeFailure(static_cast<DWORD>(hr));
                break;
            }
            hr = m_captureClient->GetNextPacketSize(&packetLength);
            if (FAILED(hr)) {
                ReportRuntimeFailure(static_cast<DWORD>(hr));
                break;
            }
        }
    }
    if (hAvrt) {
        AvRevertMmThreadCharacteristics(hAvrt);
        hAvrt = nullptr;
    }
    if (needUninit) CoUninitialize();
}

std::vector<WasapiDeviceInfo> WasapiCapture::EnumerateDevices() {
    std::vector<WasapiDeviceInfo> devices;

    HRESULT hrInit = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    bool needUninit = SUCCEEDED(hrInit) && hrInit != RPC_E_CHANGED_MODE;
    bool needUninitFinal = needUninit;

    IMMDeviceEnumerator* enumerator = nullptr;
    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), NULL, CLSCTX_ALL,
                          __uuidof(IMMDeviceEnumerator), (void**)&enumerator);
    if (FAILED(hr)) {
        if (needUninit) CoUninitialize();
        return devices;
    }

    IMMDevice* defaultDevice = nullptr;
    std::wstring defaultId;
    if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eCapture, eConsole, &defaultDevice))) {
        LPWSTR id = nullptr;
        if (SUCCEEDED(defaultDevice->GetId(&id))) {
            defaultId = id;
            CoTaskMemFree(id);
        }
        defaultDevice->Release();
    }

    IMMDeviceCollection* collection = nullptr;
    hr = enumerator->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &collection);
    if (SUCCEEDED(hr)) {
        UINT count = 0;
        collection->GetCount(&count);
        for (UINT i = 0; i < count; ++i) {
            IMMDevice* device = nullptr;
            if (FAILED(collection->Item(i, &device))) continue;

            WasapiDeviceInfo info;
            LPWSTR id = nullptr;
            if (SUCCEEDED(device->GetId(&id))) {
                info.id = id;
                CoTaskMemFree(id);
            }

            IPropertyStore* props = nullptr;
            if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, &props))) {
                PROPVARIANT varName;
                PropVariantInit(&varName);
                if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &varName)) && varName.vt == VT_LPWSTR) {
                    info.name = varName.pwszVal;
                    PropVariantClear(&varName);
                }
                props->Release();
            }

            info.isDefault = (info.id == defaultId);
            devices.push_back(std::move(info));
            device->Release();
        }
        collection->Release();
    }

    enumerator->Release();
    if (needUninitFinal) CoUninitialize();
    return devices;
}
