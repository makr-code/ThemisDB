# Whisper test-only stub backend gate (#7558).
#
# THEMIS_WHISPER_STUB_MODE compiles the WhisperStubTranscriber default-constructor path in
# whisper_plugin.cpp. It is a TEST-ONLY facility and is prohibited in release builds:
#   * explicit -DTHEMIS_WHISPER_STUB_MODE=ON with a release CMAKE_BUILD_TYPE -> FATAL_ERROR
#   * per-target definition is generator-conditioned to non-release configurations only
#   * whisper_plugin.cpp additionally #errors if both stub mode and THEMIS_RELEASE_BUILD are set.
option(THEMIS_WHISPER_STUB_MODE "TEST ONLY: allow Whisper stub backend (forbidden in release builds)" OFF)

if(THEMIS_WHISPER_STUB_MODE AND CMAKE_BUILD_TYPE MATCHES "^(Release|RelWithDebInfo|MinSizeRel)$")
    message(FATAL_ERROR "THEMIS_WHISPER_STUB_MODE=ON is prohibited in release builds "
                        "(CMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}); see #7558")
endif()

# Apply the stub-mode definition to a test/benchmark target that compiles whisper_plugin.cpp.
# Enabled by default for non-release configs of test targets; release configs get
# THEMIS_RELEASE_BUILD instead so stub mode cannot compile in.
function(themis_whisper_test_stub_mode target)
    target_compile_definitions(${target} PRIVATE
        "$<$<NOT:$<CONFIG:Release,RelWithDebInfo,MinSizeRel>>:THEMIS_WHISPER_STUB_MODE=1>"
        "$<$<CONFIG:Release,RelWithDebInfo,MinSizeRel>:THEMIS_RELEASE_BUILD=1>")
endfunction()
