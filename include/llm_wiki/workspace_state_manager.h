// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

/**
 * @file workspace_state_manager.h
 * @brief Persistent workspace state management with corruption detection.
 *
 * Provides:
 *  - JSON-based state persistence (state.json)
 *  - Atomic write-replace semantics (write to temp, rename on success)
 *  - 64-bit FNV-1a checksum validation on load (non-cryptographic)
 *  - Recovery from the latest checksum-valid entry in state.log
 *
 * ## State Schema
 *
 * @code
 * {
 *   "version": "1.0.0",
 *   "created_at": "2026-08-01T12:00:00Z",
 *   "last_updated": "2026-08-01T12:00:00Z",
 *   "checksum": "sha256:<16-hex-digit FNV-1a value>",
 *   "workspace_root": "/path/to/workspace",
 *   "links": {
 *     "page_a": ["page_b", "page_c"],
 *     "page_b": ["page_a"]
 *   },
 *   "tasks": {
 *     "task_id": {
 *       "type": "contradiction_review",
 *       "pages": ["page_a", "page_b"],
 *       "status": "open",
 *       "created_at": "2026-08-01T11:50:00Z"
 *     }
 *   }
 * }
 * @endcode
 *
 * @version 1.0.0 (Phase 3 hardening)
 *
 * @note The current `sha256:` checksum prefix is historical and does not
 *       indicate SHA-256 or cryptographic integrity.
 */

#pragma once

#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace themis {
namespace llm_wiki {

// ============================================================================
// Status type for workspace operations
// ============================================================================

/**
 * @brief Result type for workspace state operations.
 */
struct WorkspaceStatus {
    enum class Code {
        Ok,                     ///< Operation succeeded
        Error,                  ///< Generic failure
        CorruptState,          ///< State file was corrupted and log recovery succeeded
        InvalidJson,           ///< JSON parse error
        FileNotFound,          ///< State file doesn't exist
        WriteFailure,          ///< Failed to write state
        ChecksumMismatch,      ///< FNV-1a checksum validation failed
    };

    Code        code = Code::Ok;
    std::string message;

    [[nodiscard]] bool ok() const noexcept { return code == Code::Ok; }

    [[nodiscard]] static WorkspaceStatus Ok() {
        return {Code::Ok, {}};
    }

    [[nodiscard]] static WorkspaceStatus FileNotFound(std::string msg) {
        return {Code::FileNotFound, std::move(msg)};
    }
    
    [[nodiscard]] static WorkspaceStatus Error(std::string msg) {
        return {Code::Error, std::move(msg)};
    }

    [[nodiscard]] static WorkspaceStatus InvalidJson(std::string msg) {
        return {Code::InvalidJson, std::move(msg)};
    }
    
    [[nodiscard]] static WorkspaceStatus CorruptState(std::string msg) {
        return {Code::CorruptState, std::move(msg)};
    }
    
    [[nodiscard]] static WorkspaceStatus ChecksumMismatch(std::string expected,
                                                          std::string actual) {
        return {Code::ChecksumMismatch,
                "Checksum mismatch: expected=" + expected + ", actual=" + actual};
    }
};

// ============================================================================
// Workspace state structure
// ============================================================================

/**
 * @brief In-memory representation of persistent workspace state.
 */
struct WorkspaceState {
    /// Schema version (for compatibility management)
    std::string version = "1.0.0";
    
    /// Timestamp when workspace was created
    std::string created_at;
    
    /// Last update timestamp
    std::string last_updated;
    
    /// FNV-1a checksum of the JSON; the persisted `sha256:` prefix is historical.
    std::string checksum;
    
    /// Root directory of the workspace
    std::string workspace_root;
    
    /// Link graph: page -> [referenced pages]
    std::unordered_map<std::string, std::vector<std::string>> links;
    
    /// Tasks: task_id -> task details
    std::unordered_map<std::string, std::unordered_map<std::string, std::string>> tasks;
};

// ============================================================================
// Workspace state manager
// ============================================================================

/**
 * @brief Manages persistent workspace state with durability and corruption recovery.
 *
 * Responsibilities:
 *  - Load state.json with checksum validation
 *  - Save state atomically (write temp file, rename on success)
 *  - Detect and recover from corruption
 *  - Maintain append-only transaction log for recovery
 *
 * Thread-safety: Methods are NOT thread-safe by default. Caller must
 * serialize access via external mutex if needed.
 */
class WorkspaceStateManager {
public:
    explicit WorkspaceStateManager(const std::filesystem::path& workspace_root)
        : workspace_root_(workspace_root),
          state_file_(workspace_root / "wiki" / "state.json"),
          log_file_(workspace_root / "wiki" / "state.log") {}

    ~WorkspaceStateManager() = default;

    // Non-copyable
    WorkspaceStateManager(const WorkspaceStateManager&) = delete;
    WorkspaceStateManager& operator=(const WorkspaceStateManager&) = delete;

    /**
     * @brief Load workspace state from disk.
     *
     * 1. Read state.json
     * 2. Validate the FNV-1a checksum embedded in the file
     * 3. On checksum or state-deserialization failure, attempt recovery from
     *    the latest structurally valid state.log entry whose checksum also
     *    validates
     * 4. Return `InvalidJson` directly for a JSON parse failure; otherwise
     *    return an error if loading and recovery fail
     *
     * @param[out] out_state Receives the loaded or recovered state. Its
     *                       contents may be partial if deserialization and
     *                       log recovery both fail.
     * @return `Ok` when the primary file loads or recovery follows a state
     *         deserialization failure; `CorruptState` when recovery follows
     *         a checksum failure; otherwise a specific failure status.
     */
    [[nodiscard]] WorkspaceStatus load(WorkspaceState& out_state) noexcept;

    /**
     * @brief Save workspace state to disk atomically.
     *
     * 1. Serialize state to JSON
     * 2. Compute the FNV-1a checksum
     * 3. Write to temporary file
     * 4. Rename temp file to state.json (atomic on POSIX)
     * 5. Append to state.log for durability
     *
     * @param state  State to persist.
     * @return       OK on success, error code otherwise.
     */
    [[nodiscard]] WorkspaceStatus save(const WorkspaceState& state) noexcept;

    /**
     * @brief Validate the checksum of a state file.
     *
     * Reads the persisted checksum from JSON and compares it with the 64-bit
     * FNV-1a value of the file contents (excluding the checksum field itself).
     * This detects accidental changes but is not cryptographic integrity
     * protection.
     *
     * @param file_path  Path to state.json.
     * @return           `Ok` if the checksum matches or is absent;
     *                   `ChecksumMismatch` when it differs; another failure
     *                   status if the file cannot be read or parsed.
     */
    [[nodiscard]] static WorkspaceStatus validateChecksum(
        const std::filesystem::path& file_path) noexcept;

    /**
     * @brief Attempt recovery from the append-only transaction log.
     *
     * If state.json is corrupted, reconstruct state from the latest
     * structurally valid, checksum-valid JSON object in state.log. Entries
     * without a valid checksum or required state fields are skipped; recovery
     * fails if no valid entry remains.
     *
     * @param[out] out_state Receives the latest valid recovered state and is
     *                       unchanged if no valid log entry is found.
     * @return `Ok` if recovery succeeds; an error status if the log is absent,
     *         unreadable, or contains no structurally valid checksum-valid
     *         entry.
     */
    [[nodiscard]] WorkspaceStatus recoverFromLog(WorkspaceState& out_state) noexcept;

private:
    std::filesystem::path workspace_root_;
    std::filesystem::path state_file_;
    std::filesystem::path log_file_;
};

} // namespace llm_wiki
} // namespace themis
