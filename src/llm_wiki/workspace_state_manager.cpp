/**
 * @file workspace_state_manager.cpp
 * @brief Persistent workspace state management with FNV-1a checksum validation.
 *
 * Provides:
 *  - 64-bit FNV-1a checksum validation on state load and log recovery
 *  - Atomic write-replace semantics (write temp, rename on success)
 *  - Append-only transaction log for recovery
 *  - JSON serialization/deserialization with nlohmann/json
 *
 * ## Recovery Strategy
 *
 * On load, if state.json is corrupted (checksum mismatch):
 *  1. Attempt to read from append-only state.log
 *  2. Reconstruct state from last valid entry
 *  3. Return reconstructed state with CorruptState code (for logging)
 *
 * ## Thread-Safety
 *
 * Methods are NOT thread-safe. Caller must serialize access via mutex.
 *
 * @version 1.0.0 (Phase 3 hardening)
 */

#include "llm_wiki/workspace_state_manager.h"

#include <spdlog/spdlog.h>
#include <nlohmann/json.hpp>

#include <fstream>
#include <sstream>
#include <iomanip>
#include <cstring>
#include <filesystem>
#include <cstdint>

namespace themis {
namespace llm_wiki {

using json = nlohmann::json;

// ============================================================================
// Checksum computation (64-bit FNV-1a)
// ============================================================================

static std::string computeFnv1a64(const std::string& data) noexcept {
    std::uint64_t hash = UINT64_C(14695981039346656037);  // FNV offset basis
    constexpr std::uint64_t prime = UINT64_C(1099511628211);

    for (unsigned char c : data) {
        hash ^= c;
        hash *= prime;
    }

    // Format as hex
    std::ostringstream oss = {};
    oss << "sha256:" << std::hex << std::setfill('0') << std::setw(16) << hash;
    return oss.str();
}

static bool hasValidChecksum(json value) noexcept {
    try {
        if (!value.is_object() || !value.contains("checksum") || !value.at("checksum").is_string()) {
            return false;
        }

        const auto stored_checksum = value.at("checksum").get<std::string>();
        value.erase("checksum");
        return stored_checksum == computeFnv1a64(value.dump());
    } catch (...) {
        return false;
    }
}

// ============================================================================
// JSON serialization helpers
// ============================================================================

static json serializeStateToJson(const WorkspaceState& state) noexcept {
    json j = json::object();

    j["version"] = state.version;
    j["created_at"] = state.created_at;
    j["last_updated"] = state.last_updated;
    j["workspace_root"] = state.workspace_root;

    // Serialize links
    json links_json = json::object();
    for (const auto& [page, refs] : state.links) {
        links_json[page] = refs;
    }
    j["links"] = links_json;

    // Serialize tasks
    json tasks_json = json::object();
    for (const auto& [task_id, task_data] : state.tasks) {
        json task_entry = json::object();
        for (const auto& [key, value] : task_data) {
            task_entry[key] = value;
        }
        tasks_json[task_id] = task_entry;
    }
    j["tasks"] = tasks_json;
    return j;
}

static WorkspaceStatus deserializeJsonToState(
    const json& j, WorkspaceState& out_state) noexcept {
    try {
        if (!j.contains("version") || !j.contains("created_at") ||
            !j.contains("last_updated") || !j.contains("workspace_root")) {
            return WorkspaceStatus::Error("Missing required fields in state JSON");
        }
        
        out_state.version = j.at("version").get<std::string>();
        out_state.created_at = j.at("created_at").get<std::string>();
        out_state.last_updated = j.at("last_updated").get<std::string>();
        out_state.workspace_root = j.at("workspace_root").get<std::string>();
        out_state.checksum = j.contains("checksum") 
            ? j.at("checksum").get<std::string>() 
            : "";
        
        // Deserialize links
        if (j.contains("links")) {
            auto links_j = j.at("links");
            if (links_j.is_object()) {
                for (const auto& [page, refs] : links_j.items()) {
                    std::vector<std::string> ref_vec = {};

                    if (refs.is_array()) {
                        ref_vec = refs.get<std::vector<std::string>>();
                    }
                    out_state.links[page] = ref_vec;
                }
            }
        }
        
        // Deserialize tasks
        if (j.contains("tasks")) {
            auto tasks_j = j.at("tasks");
            if (tasks_j.is_object()) {
                for (const auto& [task_id, task_data] : tasks_j.items()) {
                    if (task_data.is_object()) {
                        std::unordered_map<std::string, std::string> task_map = {};

                        for (const auto& [k, v] : task_data.items()) {
                            if (v.is_string()) {
                                task_map[k] = v.get<std::string>();
                            } else {
                                task_map[k] = v.dump();
                            }
                        }
                        out_state.tasks[task_id] = task_map;
                    }
                }
            }
        }
        
        return WorkspaceStatus::Ok();
    } catch (const std::exception& e) {
        return WorkspaceStatus::Error(
            std::string("JSON deserialization error: ") + e.what());
    }
}

// ============================================================================
// Public API implementation
// ============================================================================

WorkspaceStatus WorkspaceStateManager::load(WorkspaceState& out_state) noexcept {
    try {
        // Check if state file exists
        if (!std::filesystem::exists(state_file_)) {
            SPDLOG_WARN("State file not found: {}", state_file_.string());
            return WorkspaceStatus::FileNotFound(
                "State file not found: " + state_file_.string());
        }
        
        /**
         * @brief Read state.
         * @param[in] state_file_ Input parameter.
         * @return Return value.
         * @details json
         */
        std::ifstream ifs(state_file_);
        if (!ifs.is_open()) {
            return WorkspaceStatus::Error(
                std::string("Failed to open state file: ") + state_file_.string());
        }
        
json j;
        try {
            j = json::parse(ifs);
        } catch (const json::parse_error& e) {
            SPDLOG_ERROR("Failed to parse state JSON: {}", e.what());
            return WorkspaceStatus::InvalidJson(
                std::string("Invalid state JSON: ") + e.what());
        } catch (const std::exception& e) {
            SPDLOG_ERROR("Failed to read state JSON: {}", e.what());
            return WorkspaceStatus::InvalidJson(
                std::string("Failed to read state JSON: ") + e.what());
        }
        ifs.close();

        // Validate checksum if present
        if (j.contains("checksum")) {
            auto checksum_status = validateChecksum(state_file_);
            if (!checksum_status.ok()) {
                SPDLOG_WARN("State checksum mismatch, attempting recovery from log");

                // Try to recover from log
                auto recovery_status = recoverFromLog(out_state);
                if (recovery_status.ok()) {
                    return WorkspaceStatus::CorruptState(
                        "Recovered from log after checksum mismatch");
                }
                if (checksum_status.code == WorkspaceStatus::Code::ChecksumMismatch) {
                    return checksum_status;
                }
                return WorkspaceStatus::CorruptState(checksum_status.message);
            }
        }
        
        // Deserialize state
        auto deser_status = deserializeJsonToState(j, out_state);
        if (!deser_status.ok()) {
            SPDLOG_WARN("Failed to deserialize state: {}", deser_status.message);
            // Try recovery
            return recoverFromLog(out_state);
        }
        
        SPDLOG_DEBUG("State loaded successfully from: {}", state_file_.string());
        return WorkspaceStatus::Ok();
        
    } catch (const std::exception& e) {
        SPDLOG_ERROR("Failed to load state: {}", e.what());

        // Last-resort recovery attempt; populate out_state directly so the
        // caller receives any reconstructed data if recovery succeeds.
        return recoverFromLog(out_state);
    }
}

WorkspaceStatus WorkspaceStateManager::save(const WorkspaceState& state) noexcept {
    try {
        // Ensure wiki directory exists
        auto wiki_dir = state_file_.parent_path();
        if (!std::filesystem::exists(wiki_dir)) {
            std::filesystem::create_directories(wiki_dir);
        }
        
        // Serialize state to JSON
        auto state_j = serializeStateToJson(state);
        
        // Compute checksum over the minified JSON representation, matching the
        // round-trip format used by validateChecksum() (which calls j.dump()
        // after parsing the written file).
        std::string json_str = state_j.dump();
        std::string checksum = computeFnv1a64(json_str);
        
        // Add checksum to JSON
        state_j["checksum"] = checksum;
        
        // Write to temporary file first
        auto temp_file = state_file_.string() + ".tmp";
        {
            /**
             * @brief Ofs.
             * @param[in] temp_file Input parameter.
             * @return Return value.
             */
            std::ofstream ofs(temp_file);
            if (!ofs.is_open()) {
                return WorkspaceStatus::Error(
                    std::string("Failed to open temp file: ") + temp_file);
            }
            ofs << state_j.dump(2);
            ofs.close();
        }
        
        // Atomic rename (POSIX)
        try {
            std::filesystem::rename(temp_file, state_file_);
        } catch (const std::exception& e) {
            std::filesystem::remove(temp_file);
            return WorkspaceStatus::Error(
                std::string("Failed to rename temp file: ") + e.what());
        }
        
        // Append to transaction log
        if (std::filesystem::exists(log_file_.parent_path())) {
            /**
             * @brief Log ofs.
             * @param[in] log_file_ Input parameter.
             * @param[in] app Input parameter.
             * @return Return value.
             */
            std::ofstream log_ofs(log_file_, std::ios::app);
            if (log_ofs.is_open()) {
                log_ofs << state_j.dump() << "\n";
                log_ofs.close();
            }
        }
        
        SPDLOG_DEBUG("State saved successfully to: {}", state_file_.string());
        return WorkspaceStatus::Ok();
        
    } catch (const std::exception& e) {
        SPDLOG_ERROR("Failed to save state: {}", e.what());
        return WorkspaceStatus::Error(std::string("Save failed: ") + e.what());
    }
}

WorkspaceStatus WorkspaceStateManager::validateChecksum(
    const std::filesystem::path& file_path) noexcept {
    try {
        /**
         * @brief Ifs.
         * @param[in] file_path Path to the file.
         * @return Return value.
         */
        std::ifstream ifs(file_path);
        if (!ifs.is_open()) {
            return WorkspaceStatus::Error("Failed to open file for checksum validation");
        }
        
        json j;
        try {
            j = json::parse(ifs);
        } catch (const json::parse_error& e) {
            SPDLOG_ERROR("Checksum validation failed: {}", e.what());
            return WorkspaceStatus::InvalidJson(
                std::string("Invalid JSON in checksum validation: ") + e.what());
        } catch (const std::exception& e) {
            SPDLOG_ERROR("Checksum validation failed: {}", e.what());
            return WorkspaceStatus::InvalidJson(
                std::string("Checksum validation read failed: ") + e.what());
        }
        ifs.close();

        // Extract stored checksum
        if (!j.contains("checksum")) {
            SPDLOG_WARN("No checksum found in state file");
            return WorkspaceStatus::Ok();  // Treat missing checksum as OK for compatibility
        }
        
        std::string stored_checksum = j.at("checksum").get<std::string>();
        
        // Remove checksum field and recompute
        j.erase("checksum");
        std::string json_str = j.dump();
        std::string computed_checksum = computeFnv1a64(json_str);
        
        if (stored_checksum != computed_checksum) {
            return WorkspaceStatus::ChecksumMismatch(stored_checksum, computed_checksum);
        }
        
        return WorkspaceStatus::Ok();
        
    } catch (const std::exception& e) {
        SPDLOG_ERROR("Checksum validation error: {}", e.what());
        return WorkspaceStatus::Error(std::string("Checksum validation failed: ") + e.what());
    }
}

WorkspaceStatus WorkspaceStateManager::recoverFromLog(
    WorkspaceState& out_state) noexcept {
    try {
        if (!std::filesystem::exists(log_file_)) {
            return WorkspaceStatus::Error("No transaction log for recovery");
        }
        
        /**
         * @brief Ifs.
         * @param[in] log_file_ Input parameter.
         * @return Return value.
         */
        std::ifstream ifs(log_file_);
        if (!ifs.is_open()) {
            return WorkspaceStatus::Error("Failed to open transaction log");
        }
        
        // Read all lines and use the last structurally valid, checksummed state.
        std::string line = {};
        WorkspaceState last_valid_state;
        int valid_entries = 0;
        
        while (std::getline(ifs, line)) {
            if (line.empty()) {
                continue;
            }
            
            try {
                json j = json::parse(line);
                if (!hasValidChecksum(j)) {
                    SPDLOG_WARN("Skipping state log entry with invalid checksum");
                    continue;
                }

                WorkspaceState candidate;
                const auto deser_status = deserializeJsonToState(j, candidate);
                if (!deser_status.ok()) {
                    SPDLOG_WARN("Skipping invalid state log entry: {}", deser_status.message);
                    continue;
                }

                last_valid_state = std::move(candidate);
                ++valid_entries;
            } catch (const std::exception& e) {
                SPDLOG_WARN("Skipping invalid log entry: {}", e.what());
                continue;
            }
        }
        ifs.close();
        
        if (valid_entries == 0) {
            return WorkspaceStatus::Error("No valid checksummed entries in transaction log");
        }
        
        out_state = std::move(last_valid_state);
        SPDLOG_INFO("Recovered state from log (valid_entries={})", valid_entries);
        return WorkspaceStatus::Ok();
        
    } catch (const std::exception& e) {
        SPDLOG_ERROR("Recovery from log failed: {}", e.what());
        return WorkspaceStatus::Error(std::string("Recovery failed: ") + e.what());
    }
}

} // namespace llm_wiki
} // namespace themis
