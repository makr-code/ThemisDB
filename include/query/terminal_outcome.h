/**
 * @file terminal_outcome.h
 * @brief Stable terminal classification for query execution results.
 */

#pragma once

#include <string_view>

#include "utils/expected.h"

namespace themis::query {

enum class TerminalOutcome {
    ExhaustedComplete,
    NotFound,
    Partial,
    RowLimit,
    TruncatedByCap,
    StorageFailure,
    ProviderUnavailable,
    Cancelled,
    DeadlineExceeded,
    InvalidResult,
    ExecutionFailure,
};

[[nodiscard]] inline constexpr std::string_view terminalOutcomeName(
    TerminalOutcome outcome) noexcept {
    switch (outcome) {
        case TerminalOutcome::ExhaustedComplete: return "exhausted_complete";
        case TerminalOutcome::NotFound: return "not_found";
        case TerminalOutcome::Partial: return "partial";
        case TerminalOutcome::RowLimit: return "row_limit";
        case TerminalOutcome::TruncatedByCap: return "truncated_by_cap";
        case TerminalOutcome::StorageFailure: return "storage_failure";
        case TerminalOutcome::ProviderUnavailable: return "provider_unavailable";
        case TerminalOutcome::Cancelled: return "cancelled";
        case TerminalOutcome::DeadlineExceeded: return "deadline_exceeded";
        case TerminalOutcome::InvalidResult: return "invalid_result";
        case TerminalOutcome::ExecutionFailure: return "execution_failure";
    }
    return "execution_failure";
}

[[nodiscard]] inline TerminalOutcome terminalOutcomeFromError(
    const Error& error) noexcept {
    using errors::ErrorCode;
    switch (error.code()) {
        case ErrorCode::ERR_QUERY_CANCELLED:
        case ErrorCode::ERR_STORAGE_CANCELLED:
            return TerminalOutcome::Cancelled;
        case ErrorCode::ERR_QUERY_TIMEOUT:
        case ErrorCode::ERR_STORAGE_TIMEOUT:
            return TerminalOutcome::DeadlineExceeded;
        case ErrorCode::ERR_QUERY_RESOURCE_EXHAUSTED:
        case ErrorCode::ERR_QUERY_MEMORY_LIMIT_EXCEEDED:
        case ErrorCode::ERR_API_RESOURCE_EXHAUSTED:
            return TerminalOutcome::TruncatedByCap;
        case ErrorCode::ERR_STORAGE_NOT_OPEN:
        case ErrorCode::ERR_STORAGE_CLOSING:
        case ErrorCode::ERR_INDEX_NOT_INITIALIZED:
            return TerminalOutcome::ProviderUnavailable;
        case ErrorCode::ERR_STORAGE_CORRUPTION:
            return TerminalOutcome::InvalidResult;
        case ErrorCode::ERR_STORAGE_FILE_NOT_FOUND:
        case ErrorCode::ERR_STORAGE_PERMISSION_DENIED:
        case ErrorCode::ERR_STORAGE_DISK_FULL:
        case ErrorCode::ERR_STORAGE_TRANSACTION_FAILED:
        case ErrorCode::ERR_STORAGE_CACHE_ERROR:
        case ErrorCode::ERR_STORAGE_LOG_FULL:
        case ErrorCode::ERR_STORAGE_REDUNDANCY_FAILED:
        case ErrorCode::ERR_STORAGE_IO_ERROR:
        case ErrorCode::ERR_STORAGE_INVALID_STATE:
        case ErrorCode::ERR_STORAGE_BACKEND_ERROR:
            return TerminalOutcome::StorageFailure;
        default:
            return TerminalOutcome::ExecutionFailure;
    }
}

} // namespace themis::query
