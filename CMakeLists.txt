cmake_minimum_required(VERSION 3.20)

project(VoxType LANGUAGES CXX RC)

enable_testing()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(VOXTYPE_RESOURCE_HEADER "${CMAKE_SOURCE_DIR}/src/app/resource.h")
file(READ "${VOXTYPE_RESOURCE_HEADER}" _voxtype_resource_header)
foreach(_part IN ITEMS MAJOR MINOR PATCH)
    string(REGEX MATCH
        "#define[ \\t]+APP_VERSION_${_part}[ \\t]+([0-9]+)"
        _voxtype_version_match
        "${_voxtype_resource_header}")
    if(NOT DEFINED CMAKE_MATCH_1 OR "${CMAKE_MATCH_1}" STREQUAL "")
        message(FATAL_ERROR "Could not read APP_VERSION_${_part} from ${VOXTYPE_RESOURCE_HEADER}")
    endif()
    set(VOXTYPE_VERSION_${_part} "${CMAKE_MATCH_1}")
endforeach()
set(VOXTYPE_PRODUCT_VERSION
    "${VOXTYPE_VERSION_MAJOR}.${VOXTYPE_VERSION_MINOR}.${VOXTYPE_VERSION_PATCH}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${VOXTYPE_RESOURCE_HEADER}")
file(GENERATE
    OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/voxtype-version.txt"
    CONTENT "${VOXTYPE_PRODUCT_VERSION}\n")

set(SHERPA_DIR "${CMAKE_SOURCE_DIR}/third_party/sherpa-onnx")
set(KNF_DIR "${CMAKE_SOURCE_DIR}/third_party/kaldi_native_fbank")
set(OPUS_DIR "${CMAKE_SOURCE_DIR}/third_party/opus")

add_library(voxtype_browser_transport STATIC
    src/core/browser_websocket.cpp
    src/core/browser_pairing.cpp
)
target_include_directories(voxtype_browser_transport PUBLIC "${CMAKE_SOURCE_DIR}/src/core")
target_compile_definitions(voxtype_browser_transport PRIVATE UNICODE _UNICODE)
if(MSVC)
    target_compile_options(voxtype_browser_transport PRIVATE /O2 /EHsc /utf-8)
endif()
target_link_libraries(voxtype_browser_transport PUBLIC ws2_32 websocket iphlpapi crypt32 bcrypt advapi32 shell32 ole32)

add_executable(VoxType WIN32
    src/app/main.cpp
    src/app/main_window.cpp
    src/app/recording_session_controller.cpp
    src/app/asr_attempt_manager.cpp
    src/app/asr_probe_service_impl.cpp
    src/ui/hud_action.cpp
    src/ui/hud_pagination.cpp
    src/app/resources.rc
    src/core/path_service.cpp
    src/core/debug_logger.cpp
    src/core/config_store.cpp
    src/core/config_registry.cpp
    src/core/asr_history.cpp
    src/core/vocabulary_manager.cpp
    src/core/injection_ledger.cpp
    src/core/correction_extractor.cpp
    src/core/learning_store.cpp
    src/app/learning_intake.cpp
    src/core/asr_probe_service.cpp
    src/core/app_state.cpp
    src/audio/audio_capture.cpp
    src/audio/audio_chunk_sink.cpp
    src/audio/audio_diagnostics.cpp
    src/audio/batch_vad_trimmer.cpp
    src/audio/streaming_vad_trimmer.cpp
    src/audio/vad_trim_core.cpp
    src/audio/audio_resampler.cpp
    src/audio/wasapi_capture.cpp
    src/asr/engine_local.cpp
    src/asr/asr_session.cpp
    src/asr/asr_diagnostics.cpp
    src/asr/asr_result.cpp
    src/asr/asr_context.cpp
    src/asr/asr_dispatcher.cpp
    src/asr/text_post_process.cpp
    src/asr/asr_runtime_log.cpp
    src/asr/cloud_asr_common.cpp
    src/asr/cloud_http_common.cpp
    src/asr/doubao_ime_asr.cpp
    src/asr/doubao_ime_context.cpp
    src/asr/doubao_ime_streaming_session.cpp
    src/asr/mai_transcribe.cpp
    src/asr/mimo_asr.cpp
    src/asr/qwen_asr.cpp
    src/asr/qwen_audio_http.cpp
    src/asr/qwen_audio_streaming.cpp
    src/asr/qwen_audio_streaming_session.cpp
    src/asr/qwen_streaming_session.cpp
    src/asr/winhttp_websocket_transport.cpp
    src/asr/qwen_free_streaming_session.cpp
    src/asr/qwen_free_proto_utdid.cpp
    src/asr/qwen_free_proto_asr.cpp
    src/asr/qwen_free_proto_llm.cpp
    src/asr/qwen_free_proto_unet.cpp
    src/asr/volcengine_net_diag.cpp
    src/asr/volcengine_streaming_session.cpp
    src/asr/asr_metrics.cpp
    src/core/startup_registration.cpp
    src/core/browser_bridge_registration.cpp
    src/ui/hud.cpp
    src/ui/hotkey.cpp
    src/ui/form_builder.cpp
    src/ui/settings.cpp
    src/ui/settings_controls.cpp
    src/ui/ui_strings.cpp
    src/ui/dialog_positioning.cpp
    src/ui/settings_dialogs.cpp
    src/ui/ui_theme.cpp
    src/ui/tabs/tab_general.cpp
    src/ui/tabs/tab_speech_engine.cpp
    src/ui/tabs/tab_advanced.cpp
    src/ui/tabs/tab_llm.cpp
    src/ui/tabs/tab_vocabulary.cpp
    src/ui/providers/provider_baidu.cpp
    src/ui/providers/provider_volcengine.cpp
    src/ui/providers/provider_local.cpp
    src/ui/providers/provider_qwen.cpp
    src/ui/providers/qwen_settings_helper.cpp
    src/ui/providers/provider_mimo.cpp
    src/ui/providers/provider_doubao.cpp
    src/ui/providers/provider_qwen_free.cpp
    src/ui/providers/provider_mai.cpp
    src/platform/text_injector.cpp
)

target_compile_definitions(VoxType PRIVATE UNICODE _UNICODE)
target_include_directories(VoxType PRIVATE
    "${CMAKE_SOURCE_DIR}/src/app"
    "${CMAKE_SOURCE_DIR}/src/asr"
    "${CMAKE_SOURCE_DIR}/src/audio"
    "${CMAKE_SOURCE_DIR}/src/ui"
    "${CMAKE_SOURCE_DIR}/src/ui/tabs"
    "${CMAKE_SOURCE_DIR}/src/ui/providers"
    "${CMAKE_SOURCE_DIR}/src/core"
    "${CMAKE_SOURCE_DIR}/src/platform"
    "${SHERPA_DIR}/include"
    "${CMAKE_SOURCE_DIR}/third_party/onnxruntime/include"
    "${KNF_DIR}/include"
    "${OPUS_DIR}/include"
)
target_link_directories(VoxType PRIVATE
    "${SHERPA_DIR}/lib"
    "${CMAKE_SOURCE_DIR}/third_party/onnxruntime"
    "${KNF_DIR}/lib"
    "${OPUS_DIR}/lib"
)
target_link_libraries(VoxType PRIVATE
    voxtype_browser_transport
    sherpa-onnx-cxx-api
    onnxruntime
    kaldi-native-fbank-core
    user32
    gdi32
    shell32
    ole32
    oleaut32
    oleacc
    uiautomationcore
    comctl32
    d2d1
    dwrite
    shlwapi
    winmm
    winhttp
    ws2_32
    crypt32
    bcrypt
    rpcrt4
    mmdevapi
    imm32
    delayimp
    advapi32
    opus
    avrt
    wtsapi32
)

if(MSVC)
    target_compile_options(VoxType PRIVATE /O2 /EHsc /utf-8)
    target_link_options(VoxType PRIVATE
        /MANIFEST:NO
        /DELAYLOAD:sherpa-onnx-cxx-api.dll
        /DELAYLOAD:onnxruntime.dll
        /DELAYLOAD:kaldi-native-fbank-core.dll
    )
endif()

include("${CMAKE_SOURCE_DIR}/cmake/VoxTypeRuntime.cmake")
voxtype_install_runtime(VoxType)

# Offline protocol regression target.  It deliberately links only the pure
# JSON/HMAC pieces, writes outside the runtime payload, and is built only when
# explicitly requested by build.bat --test. The generic HMAC implementation
# is not linked into the production VoxType executable.
add_executable(qwen_free_protocol_test
    tests/qwen_free_protocol_test.cpp
    src/asr/qwen_free_proto_sign.cpp
)
target_include_directories(qwen_free_protocol_test PRIVATE
    "${CMAKE_SOURCE_DIR}/src/asr"
    "${CMAKE_SOURCE_DIR}/src/core"
)
if(MSVC)
    target_compile_options(qwen_free_protocol_test PRIVATE /O2 /EHsc /utf-8)
endif()
set_target_properties(qwen_free_protocol_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/../../artifacts/tests"
)
add_test(NAME qwen_free_protocol_test COMMAND qwen_free_protocol_test)

add_executable(qwen_audio_json_test
    tests/qwen_audio_json_test.cpp
    src/asr/qwen_asr.cpp
    src/asr/qwen_audio_http.cpp
    src/asr/qwen_audio_streaming.cpp
    src/asr/asr_context.cpp
    src/asr/winhttp_websocket_transport.cpp
    src/asr/cloud_asr_common.cpp
    src/asr/cloud_http_common.cpp
)
target_compile_definitions(qwen_audio_json_test PRIVATE VOXTYPE_QWEN_AUDIO_PROTOCOL_TEST=1)
target_include_directories(qwen_audio_json_test PRIVATE
    "${CMAKE_SOURCE_DIR}/src/asr"
    "${CMAKE_SOURCE_DIR}/src/core"
)
if(MSVC)
    target_compile_options(qwen_audio_json_test PRIVATE /O2 /EHsc /utf-8)
endif()
target_link_libraries(qwen_audio_json_test PRIVATE voxtype_browser_transport winhttp crypt32 bcrypt ole32 ws2_32)
set_target_properties(qwen_audio_json_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/../../artifacts/tests"
)
add_test(NAME qwen_audio_json_test COMMAND qwen_audio_json_test)

add_executable(llm_refine_test
    tests/llm_refine_test.cpp
)
target_include_directories(llm_refine_test PRIVATE
    "${CMAKE_SOURCE_DIR}/src/core"
)
if(MSVC)
    target_compile_options(llm_refine_test PRIVATE /O2 /EHsc /utf-8)
endif()
target_link_libraries(llm_refine_test PRIVATE winhttp crypt32)
set_target_properties(llm_refine_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/../../artifacts/tests"
)
add_test(NAME llm_refine_test COMMAND llm_refine_test)

# UI bilingual string table completeness: every entry non-empty, en/zh placeholder
# parity, and language parsing fallbacks.
add_executable(ui_strings_test
    tests/ui_strings_test.cpp
    src/ui/ui_strings.cpp
)
target_compile_definitions(ui_strings_test PRIVATE UNICODE _UNICODE)
target_include_directories(ui_strings_test PRIVATE
    "${CMAKE_SOURCE_DIR}/src/ui"
)
if(MSVC)
    target_compile_options(ui_strings_test PRIVATE /O2 /EHsc /utf-8)
endif()
set_target_properties(ui_strings_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/../../artifacts/tests"
)
add_test(NAME ui_strings_test COMMAND ui_strings_test)

# Cross-window forwarding of a heap payload must be synchronous: a queued forward lands
# behind an already-queued destroy message and is silently dropped with its payload.
add_executable(message_forward_test
    tests/message_forward_test.cpp
)
target_compile_definitions(message_forward_test PRIVATE UNICODE _UNICODE)
target_include_directories(message_forward_test PRIVATE
    "${CMAKE_SOURCE_DIR}/src/core"
)
if(MSVC)
    target_compile_options(message_forward_test PRIVATE /O2 /EHsc /utf-8)
endif()
set_target_properties(message_forward_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/../../artifacts/tests"
)
add_test(NAME message_forward_test COMMAND message_forward_test)

add_executable(audio_diagnostics_test
    tests/audio_diagnostics_test.cpp
    src/audio/audio_diagnostics.cpp
)
target_compile_definitions(audio_diagnostics_test PRIVATE UNICODE _UNICODE)
target_include_directories(audio_diagnostics_test PRIVATE
    "${CMAKE_SOURCE_DIR}/src/audio"
    "${CMAKE_SOURCE_DIR}/src/app"
)
if(MSVC)
    target_compile_options(audio_diagnostics_test PRIVATE /O2 /EHsc /utf-8)
endif()
target_link_libraries(audio_diagnostics_test PRIVATE bcrypt shell32)
set_target_properties(audio_diagnostics_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/../../artifacts/tests"
)
add_test(NAME audio_diagnostics_test COMMAND audio_diagnostics_test)

# Offline protocol regression tests for shared JSON, Baidu and Volcengine helpers.
add_executable(asr_json_protocol_test
    tests/asr_json_protocol_test.cpp
    src/audio/audio_diagnostics.cpp
    src/asr/asr_result.cpp
    src/asr/asr_context.cpp
    src/asr/cloud_http_common.cpp
    src/asr/mai_transcribe.cpp
    src/core/asr_history.cpp
    src/core/config_registry.cpp
    src/core/path_service.cpp
    src/core/vocabulary_manager.cpp
    src/core/learning_store.cpp
    src/asr/doubao_ime_context.cpp
)
target_compile_definitions(asr_json_protocol_test PRIVATE
    UNICODE _UNICODE VOXTYPE_MAI_PROTOCOL_TEST=1)
target_include_directories(asr_json_protocol_test PRIVATE
    "${CMAKE_SOURCE_DIR}/src/app"
    "${CMAKE_SOURCE_DIR}/src/core"
    "${CMAKE_SOURCE_DIR}/src/asr"
    "${CMAKE_SOURCE_DIR}/src/audio"
)
if(MSVC)
    target_compile_options(asr_json_protocol_test PRIVATE /O2 /EHsc /utf-8)
endif()
target_link_libraries(asr_json_protocol_test PRIVATE
    voxtype_browser_transport winhttp crypt32 rpcrt4 bcrypt shell32)
set_target_properties(asr_json_protocol_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/../../artifacts/tests"
)
add_test(NAME asr_json_protocol_test COMMAND asr_json_protocol_test)

# Offline regression for the ASR final-text classification contract that gates the
# serial fallback. It links the production classifier (asr_result.cpp) so the
# watchdog timeout text and the allow-list cannot drift apart again.
add_executable(asr_result_classification_test
    tests/asr_result_classification_test.cpp
    src/asr/asr_result.cpp
    src/core/path_service.cpp
)
target_compile_definitions(asr_result_classification_test PRIVATE UNICODE _UNICODE)
target_include_directories(asr_result_classification_test PRIVATE
    "${CMAKE_SOURCE_DIR}/src/asr"
    "${CMAKE_SOURCE_DIR}/src/core"
)
if(MSVC)
    target_compile_options(asr_result_classification_test PRIVATE /O2 /EHsc /utf-8)
endif()
target_link_libraries(asr_result_classification_test PRIVATE shell32 ole32)
set_target_properties(asr_result_classification_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/../../artifacts/tests"
)
add_test(NAME asr_result_classification_test COMMAND asr_result_classification_test)

# Offline regression for the shared post-stop watchdog budget arithmetic that every
# streaming backend now goes through.
add_executable(cloud_asr_timeout_test
    tests/cloud_asr_timeout_test.cpp
    src/asr/cloud_asr_common.cpp
)
target_compile_definitions(cloud_asr_timeout_test PRIVATE UNICODE _UNICODE)
target_include_directories(cloud_asr_timeout_test PRIVATE
    "${CMAKE_SOURCE_DIR}/src/asr"
)
if(MSVC)
    target_compile_options(cloud_asr_timeout_test PRIVATE /O2 /EHsc /utf-8)
endif()
set_target_properties(cloud_asr_timeout_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/../../artifacts/tests"
)
add_test(NAME cloud_asr_timeout_test COMMAND cloud_asr_timeout_test)

add_executable(hud_pagination_test
    tests/hud_pagination_test.cpp
    src/ui/hud_pagination.cpp
)
target_include_directories(hud_pagination_test PRIVATE
    "${CMAKE_SOURCE_DIR}/src/ui"
    "${CMAKE_SOURCE_DIR}/src/core"
)
if(MSVC)
    target_compile_options(hud_pagination_test PRIVATE /O2 /EHsc /utf-8)
endif()
set_target_properties(hud_pagination_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/../../artifacts/tests"
)
add_test(NAME hud_pagination_test COMMAND hud_pagination_test)

add_executable(hud_action_test
    tests/hud_action_test.cpp
    src/ui/hud_action.cpp
    src/ui/hud.cpp
    src/ui/ui_theme.cpp
    src/core/app_state.cpp
)
target_compile_definitions(hud_action_test PRIVATE UNICODE _UNICODE)
target_include_directories(hud_action_test PRIVATE
    "${CMAKE_SOURCE_DIR}/src/ui"
    "${CMAKE_SOURCE_DIR}/src/core"
)
target_link_libraries(hud_action_test PRIVATE d2d1 dwrite shcore)
if(MSVC)
    target_compile_options(hud_action_test PRIVATE /O2 /EHsc /utf-8)
endif()
set_target_properties(hud_action_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/../../artifacts/tests"
)
add_test(NAME hud_action_test COMMAND hud_action_test)

add_executable(hotkey_test
    tests/hotkey_test.cpp
    src/core/path_service.cpp
    src/ui/ui_theme.cpp
    src/ui/ui_strings.cpp
)
target_compile_definitions(hotkey_test PRIVATE UNICODE _UNICODE)
target_include_directories(hotkey_test PRIVATE
    "${CMAKE_SOURCE_DIR}/src/ui"
    "${CMAKE_SOURCE_DIR}/src/core"
)
target_link_libraries(hotkey_test PRIVATE imm32)
if(MSVC)
    target_compile_options(hotkey_test PRIVATE /O2 /EHsc /utf-8)
endif()
set_target_properties(hotkey_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/../../artifacts/tests"
)
add_test(NAME hotkey_test COMMAND hotkey_test)

add_executable(dialog_positioning_test
    tests/dialog_positioning_test.cpp
    src/ui/dialog_positioning.cpp
)
target_include_directories(dialog_positioning_test PRIVATE
    "${CMAKE_SOURCE_DIR}/src/ui"
)
if(MSVC)
    target_compile_options(dialog_positioning_test PRIVATE /O2 /EHsc /utf-8)
endif()
set_target_properties(dialog_positioning_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/../../artifacts/tests"
)
add_test(NAME dialog_positioning_test COMMAND dialog_positioning_test)

add_executable(audio_resampler_test
    tests/audio_resampler_test.cpp
    src/audio/audio_resampler.cpp
)
target_include_directories(audio_resampler_test PRIVATE
    "${CMAKE_SOURCE_DIR}/src/audio"
)
if(MSVC)
    target_compile_options(audio_resampler_test PRIVATE /O2 /EHsc /utf-8)
endif()
set_target_properties(audio_resampler_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/../../artifacts/tests"
)
add_test(NAME audio_resampler_test COMMAND audio_resampler_test)

add_executable(clipboard_test
    tests/clipboard_test.cpp
    # The test compiles text_injector.cpp in-process, which now records into the
    # injection ledger, so the ledger implementation must be linked here too.
    src/core/injection_ledger.cpp
)
target_include_directories(clipboard_test PRIVATE
    "${CMAKE_SOURCE_DIR}/src/core" "${CMAKE_SOURCE_DIR}/src/platform"
)
if(MSVC)
    target_compile_options(clipboard_test PRIVATE /O2 /EHsc /utf-8)
endif()
target_link_libraries(clipboard_test PRIVATE voxtype_browser_transport user32 ole32 oleaut32 imm32 shell32)
set_target_properties(clipboard_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/../../artifacts/tests"
)
add_test(NAME clipboard_test COMMAND clipboard_test)

add_executable(text_post_process_test
    tests/text_post_process_test.cpp
    src/asr/text_post_process.cpp
)
target_include_directories(text_post_process_test PRIVATE
    "${CMAKE_SOURCE_DIR}/src/asr"
    "${CMAKE_SOURCE_DIR}/src/core"
)
if(MSVC)
    target_compile_options(text_post_process_test PRIVATE /O2 /EHsc /utf-8)
endif()
set_target_properties(text_post_process_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/../../artifacts/tests"
)
add_test(NAME text_post_process_test COMMAND text_post_process_test)

# Offline regression for the browser accessibility isolation contract: browser
# classification (including the Electron/WebView2 boundary), the fail-closed
# focus tri-state, companion bridge frame/field validation, and the native
# messaging host registration module — per-browser classification, the state
# file codec in both the C++ and the PowerShell-written shape, the manifest
# check, and the write path (refuse-to-overwrite and the recorded prior values)
# against a redirected HKCU subtree. tests/browser_bridge_registration_test.ps1
# covers the PowerShell script separately; it does not link this module.
add_executable(browser_bridge_test
    tests/browser_bridge_test.cpp
    tests/browser_websocket_contract.cpp
    src/core/browser_bridge_registration.cpp
    src/core/path_service.cpp
)
target_compile_definitions(browser_bridge_test PRIVATE UNICODE _UNICODE)
target_include_directories(browser_bridge_test PRIVATE
    "${CMAKE_SOURCE_DIR}/src/core"
)
if(MSVC)
    target_compile_options(browser_bridge_test PRIVATE /O2 /EHsc /utf-8)
endif()
target_link_libraries(browser_bridge_test PRIVATE voxtype_browser_transport user32 advapi32 shell32 ole32)
set_target_properties(browser_bridge_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/../../artifacts/tests"
)
add_test(NAME browser_bridge_test COMMAND browser_bridge_test)

add_executable(correction_learning_test
    tests/correction_learning_test.cpp
    src/core/correction_extractor.cpp
    src/core/learning_store.cpp
    src/core/injection_ledger.cpp
    src/core/path_service.cpp
    src/core/vocabulary_manager.cpp
)
target_include_directories(correction_learning_test PRIVATE
    "${CMAKE_SOURCE_DIR}/src/core"
)
if(MSVC)
    target_compile_options(correction_learning_test PRIVATE /O2 /EHsc /utf-8)
endif()
set_target_properties(correction_learning_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/../../artifacts/tests"
)
add_test(NAME correction_learning_test COMMAND correction_learning_test)

# Developer-only diagnostic replay utility. It reuses the production ASR
# sessions but remains outside the canonical runtime payload and normal build.
add_executable(asr_audio_replay EXCLUDE_FROM_ALL
    tools/asr_audio_replay.cpp
    src/core/path_service.cpp
    src/core/debug_logger.cpp
    src/core/config_store.cpp
    src/core/config_registry.cpp
    src/core/app_state.cpp
    src/core/asr_history.cpp
    src/core/vocabulary_manager.cpp
    src/core/learning_store.cpp
    src/audio/audio_capture.cpp
    src/audio/audio_chunk_sink.cpp
    src/audio/audio_diagnostics.cpp
    src/audio/batch_vad_trimmer.cpp
    src/audio/streaming_vad_trimmer.cpp
    src/audio/vad_trim_core.cpp
    src/audio/audio_resampler.cpp
    src/audio/wasapi_capture.cpp
    src/asr/engine_local.cpp
    src/asr/asr_session.cpp
    src/asr/asr_diagnostics.cpp
    src/asr/asr_result.cpp
    src/asr/asr_context.cpp
    src/asr/asr_dispatcher.cpp
    src/asr/text_post_process.cpp
    src/asr/asr_runtime_log.cpp
    src/asr/cloud_asr_common.cpp
    src/asr/cloud_http_common.cpp
    src/asr/doubao_ime_asr.cpp
    src/asr/doubao_ime_context.cpp
    src/asr/doubao_ime_streaming_session.cpp
    src/asr/mai_transcribe.cpp
    src/asr/mimo_asr.cpp
    src/asr/qwen_asr.cpp
    src/asr/qwen_audio_http.cpp
    src/asr/qwen_audio_streaming.cpp
    src/asr/qwen_audio_streaming_session.cpp
    src/asr/qwen_streaming_session.cpp
    src/asr/winhttp_websocket_transport.cpp
    src/asr/qwen_free_streaming_session.cpp
    src/asr/qwen_free_proto_utdid.cpp
    src/asr/qwen_free_proto_asr.cpp
    src/asr/qwen_free_proto_llm.cpp
    src/asr/qwen_free_proto_unet.cpp
    src/asr/volcengine_net_diag.cpp
    src/asr/volcengine_streaming_session.cpp
    src/asr/asr_metrics.cpp
)
target_compile_definitions(asr_audio_replay PRIVATE UNICODE _UNICODE)
target_include_directories(asr_audio_replay PRIVATE
    "${CMAKE_SOURCE_DIR}/src/app"
    "${CMAKE_SOURCE_DIR}/src/asr"
    "${CMAKE_SOURCE_DIR}/src/audio"
    "${CMAKE_SOURCE_DIR}/src/ui"
    "${CMAKE_SOURCE_DIR}/src/core"
    "${SHERPA_DIR}/include"
    "${CMAKE_SOURCE_DIR}/third_party/onnxruntime/include"
    "${KNF_DIR}/include"
    "${OPUS_DIR}/include"
)
target_link_directories(asr_audio_replay PRIVATE
    "${SHERPA_DIR}/lib"
    "${CMAKE_SOURCE_DIR}/third_party/onnxruntime"
    "${KNF_DIR}/lib"
    "${OPUS_DIR}/lib"
)
target_link_libraries(asr_audio_replay PRIVATE
    voxtype_browser_transport
    sherpa-onnx-cxx-api
    onnxruntime
    kaldi-native-fbank-core
    user32
    shell32
    ole32
    winmm
    winhttp
    ws2_32
    crypt32
    bcrypt
    mmdevapi
    delayimp
    advapi32
    opus
    avrt
)
if(MSVC)
    target_compile_options(asr_audio_replay PRIVATE /O2 /EHsc /utf-8)
    target_link_options(asr_audio_replay PRIVATE
        /DELAYLOAD:sherpa-onnx-cxx-api.dll
        /DELAYLOAD:onnxruntime.dll
        /DELAYLOAD:kaldi-native-fbank-core.dll
    )
endif()
set_target_properties(asr_audio_replay PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/../../artifacts/tools"
)
