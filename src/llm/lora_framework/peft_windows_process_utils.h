// Copyright 2025 ThemisDB
// Licensed under MIT License
// Internal Win32 lifecycle helpers shared with focused tests.
#pragma once

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <string>

namespace themis::llm::lora::peft_windows_detail {

inline std::string pipeFailure(const char* operation, DWORD error) {
    if (error == ERROR_BROKEN_PIPE || error == ERROR_HANDLE_EOF) return {};
    return std::string(operation) + " failed (Win32 error " + std::to_string(error) + ")";
}

inline std::string waitForExit(HANDLE process, DWORD timeout_ms, const char* operation) {
    const DWORD result = ::WaitForSingleObject(process, timeout_ms);
    if (result == WAIT_OBJECT_0) return {};
    if (result == WAIT_TIMEOUT) return std::string(operation) + " timed out";
    if (result == WAIT_FAILED) {
        return std::string(operation) + " failed (Win32 error " +
               std::to_string(::GetLastError()) + ")";
    }
    return std::string(operation) + " returned unexpected wait status " + std::to_string(result);
}

}  // namespace themis::llm::lora::peft_windows_detail
#endif
