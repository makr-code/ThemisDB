/**
 * @file crash_recovery_manager.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.45
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "transaction/crash_recovery_manager.h"
#include "storage/rocksdb_wrapper.h"
#include "utils/logger.h"

#include <nlohmann/json.hpp>

#include <fstream>
#include <sstream>
#include <algorithm>
#include <stdexcept>
#include <cstring>
#include <array>
#include <filesystem>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace themis {
namespace transaction {

using json = nlohmann::json;

// ─────────────────────────────────────────────────────────────────────────────
// Helpers
// ─────────────────────────────────────────────────────────────────────────────

/*static*/ int64_t CrashRecoveryManager::nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

// Padded RFC 4648 base64, matching the current serializer's four-byte groups.
static constexpr const char* B64_CHARS =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static constexpr bool isValidIsolationLevelValue(int64_t value) noexcept {
    return value == static_cast<int64_t>(IsolationLevel::READ_UNCOMMITTED) ||
           value == static_cast<int64_t>(IsolationLevel::READ_COMMITTED) ||
           value == static_cast<int64_t>(IsolationLevel::REPEATABLE_READ) ||
           value == static_cast<int64_t>(IsolationLevel::SERIALIZABLE);
}

/*static*/ std::string CrashRecoveryManager::base64Encode(const std::string& s) {
    std::string out = {};
    out.reserve(((s.size() + 2) / 3) * 4);
    size_t i = 0;
    const auto* p = reinterpret_cast<const unsigned char*>(s.data());
    for (; i + 2 < s.size(); i += 3) {
        out += B64_CHARS[(p[i]   >> 2)];
        out += B64_CHARS[((p[i]   & 0x03) << 4) | (p[i+1] >> 4)];
        out += B64_CHARS[((p[i+1] & 0x0F) << 2) | (p[i+2] >> 6)];
        out += B64_CHARS[  p[i+2] & 0x3F];
    }
    if (s.size() > i) {
        out += B64_CHARS[(p[i] >> 2)];
        if (i + 1 < s.size()) {
            out += B64_CHARS[((p[i] & 0x03) << 4) | (p[i+1] >> 4)];
            out += B64_CHARS[ (p[i+1] & 0x0F) << 2];
        } else {
            out += B64_CHARS[(p[i] & 0x03) << 4];
            out += '=';
        }
        out += '=';
    }
    return out;
}

/*static*/ std::optional<std::string>
CrashRecoveryManager::base64Decode(const std::string& s) {
    if (s.size() % 4 != 0) {
        return std::nullopt;
    }

    std::array<unsigned char, 256> lut;
    lut.fill(0xFF);
    for (int i = 0; i < 64; ++i)
        lut[static_cast<unsigned char>(B64_CHARS[i])] = static_cast<unsigned char>(i);
    lut[static_cast<unsigned char>('=')] = 0;

    std::string out = {};
    out.reserve((s.size() / 4) * 3);
    for (size_t i = 0; i + 3 < s.size(); i += 4) {
        const bool is_last = i + 4 == s.size();
        unsigned char a = lut[static_cast<unsigned char>(s[i])];
        unsigned char b = lut[static_cast<unsigned char>(s[i+1])];
        unsigned char c = lut[static_cast<unsigned char>(s[i+2])];
        unsigned char d = lut[static_cast<unsigned char>(s[i+3])];
        if (a == 0xFF || b == 0xFF ||
            (s[i + 2] != '=' && c == 0xFF) ||
            (s[i + 3] != '=' && d == 0xFF) ||
            (!is_last && (s[i + 2] == '=' || s[i + 3] == '=')) ||
            (s[i + 2] == '=' && s[i + 3] != '=')) {
            return std::nullopt;
        }
        out += static_cast<char>((a << 2) | (b >> 4));
        if (s[i+2] != '=') {
          out += static_cast<char>((b << 4) | (c >> 2));
        }
        if (s[i+3] != '=') {
          out += static_cast<char>((c << 6) | d);
        }
    }
    if (base64Encode(out) != s) {
        return std::nullopt;
    }
    return out;
}

// ─────────────────────────────────────────────────────────────────────────────
// Serialization
// ─────────────────────────────────────────────────────────────────────────────

/*static*/ std::string CrashRecoveryManager::serialize(const LogEntry& e) {
    json j;
    j["t"]   = e.timestamp_ms;
    j["txn"] = e.txn_id;
    j["type"] = static_cast<int>(e.type);

    if (e.type == EntryType::BEGIN) {
        j["iso"] = static_cast<int>(e.isolation);
    } else if (e.type == EntryType::OPERATION) {
        j["op"]  = e.operation.op;
        j["key"] = base64Encode(e.operation.key);
        j["had_old"] = e.operation.had_old;
        if (e.operation.had_old)
            j["old"] = base64Encode(e.operation.old_value);
        if (!e.operation.new_value.empty())
            j["new"] = base64Encode(e.operation.new_value);
    }
    return j.dump();
}

/*static*/ std::optional<CrashRecoveryManager::LogEntry>
CrashRecoveryManager::deserialize(const std::string& line) {
    try {
        const auto j = json::parse(line);
        if (!j.is_object() ||
            !j.contains("t") || !j.at("t").is_number_integer() ||
            !j.contains("txn") || !j.at("txn").is_number_unsigned() ||
            !j.contains("type") || !j.at("type").is_number_integer()) {
            return std::nullopt;
        }

        const auto encoded_type = j.at("type").get<int64_t>();
        if (encoded_type < static_cast<int64_t>(EntryType::BEGIN) ||
            encoded_type > static_cast<int64_t>(EntryType::CHECKPOINT)) {
            return std::nullopt;
        }

        LogEntry e;
        e.timestamp_ms = j.at("t").get<int64_t>();
        e.txn_id       = j.at("txn").get<uint64_t>();
        e.type         = static_cast<EntryType>(encoded_type);

        if (e.type == EntryType::BEGIN) {
            if (!j.contains("iso") || !j.at("iso").is_number_integer()) {
                return std::nullopt;
            }
            const auto isolation = j.at("iso").get<int64_t>();
            if (!isValidIsolationLevelValue(isolation)) {
                return std::nullopt;
            }
            e.isolation = static_cast<IsolationLevel>(isolation);
        } else if (e.type == EntryType::OPERATION) {
            if (!j.contains("op") || !j.at("op").is_string() ||
                !j.contains("key") || !j.at("key").is_string() ||
                !j.contains("had_old") || !j.at("had_old").is_boolean()) {
                return std::nullopt;
            }
            e.operation.op = j.at("op").get<std::string>();
            if (e.operation.op != "put" && e.operation.op != "del") {
                return std::nullopt;
            }
            const auto key = base64Decode(j.at("key").get<std::string>());
            if (!key) {
                return std::nullopt;
            }
            e.operation.key = *key;
            e.operation.had_old = j.at("had_old").get<bool>();
            if (e.operation.had_old) {
                if (!j.contains("old") || !j.at("old").is_string()) {
                    return std::nullopt;
                }
                const auto old_value =
                    base64Decode(j.at("old").get<std::string>());
                if (!old_value) {
                    return std::nullopt;
                }
                e.operation.old_value = *old_value;
            } else if (j.contains("old")) {
                return std::nullopt;
            }
            if (j.contains("new")) {
                if (!j.at("new").is_string()) {
                    return std::nullopt;
                }
                const auto new_value =
                    base64Decode(j.at("new").get<std::string>());
                if (!new_value) {
                    return std::nullopt;
                }
                e.operation.new_value = *new_value;
            }
        }
        return e;
    } catch (const json::exception& e) {
        THEMIS_DEBUG("JSON parse error in deserialize: {}", e.what());
        return std::nullopt;
    } catch (const std::exception& e) {
        THEMIS_WARN("Unexpected exception in deserialize: {}", e.what());
        return std::nullopt;
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Constructor / Destructor
// ─────────────────────────────────────────────────────────────────────────────

CrashRecoveryManager::CrashRecoveryManager(const std::string& wal_path,
                                             bool sync_on_write)
    : wal_path_(wal_path), sync_on_write_(sync_on_write) {}

CrashRecoveryManager::~CrashRecoveryManager() = default;

// ─────────────────────────────────────────────────────────────────────────────
// WAL write methods
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Append Line.
 * @param[in] json_line Input parameter.
 * @details Calls: f(), is_open(), THEMIS_WARN(), flush().
 */
CrashRecoveryManager::PublicationResult
CrashRecoveryManager::appendLine(const std::string& json_line) {
    // mutex_ must be held by caller
    std::ofstream f(wal_path_, std::ios::app | std::ios::binary);
    if (!f.is_open()) {
        THEMIS_WARN("CrashRecoveryManager: cannot open WAL file '{}'", wal_path_);
        return PublicationResult::RetryableFailure;
    }
    f << json_line << '\n';
    if (!f.good()) {
        THEMIS_WARN("CrashRecoveryManager: WAL write failed for '{}'", wal_path_);
        f.close();
        return PublicationResult::UncertainFailure;
    }
    f.flush();
    if (!f.good()) {
        THEMIS_WARN("CrashRecoveryManager: WAL flush failed for '{}'", wal_path_);
        f.close();
        return PublicationResult::UncertainFailure;
    }
    f.close();
    if (f.fail()) {
        THEMIS_WARN("CrashRecoveryManager: WAL close failed for '{}'", wal_path_);
        return PublicationResult::UncertainFailure;
    }

#ifdef _WIN32
    if (sync_on_write_) {
        HANDLE handle = CreateFileA(wal_path_.c_str(), GENERIC_READ | GENERIC_WRITE,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE) {
            THEMIS_WARN("CrashRecoveryManager: cannot open WAL for sync '{}'", wal_path_);
            return PublicationResult::UncertainFailure;
        }
        const BOOL synced = FlushFileBuffers(handle);
        const BOOL closed = CloseHandle(handle);
        if (!synced || !closed) {
            THEMIS_WARN("CrashRecoveryManager: WAL sync or close failed for '{}'", wal_path_);
            return PublicationResult::UncertainFailure;
        }
    }
#else
    if (sync_on_write_) {
        const int fd = ::open(wal_path_.c_str(), O_RDWR);
        if (fd < 0) {
            THEMIS_WARN("CrashRecoveryManager: cannot open WAL for fsync '{}'", wal_path_);
            return PublicationResult::UncertainFailure;
        }
        const int synced = ::fsync(fd);
        const int close_result = ::close(fd);
        if (synced != 0 || close_result != 0) {
            THEMIS_WARN("CrashRecoveryManager: WAL sync or close failed for '{}'", wal_path_);
            return PublicationResult::UncertainFailure;
        }
    }
#endif
    return PublicationResult::Published;
}

/**
 * @brief Log Begin.
 * @param[in] txn_id Identifier of the txn.
 * @param[in] isolation Input parameter.
 * @details Calls: lk(), emplace(), erase(), nowMs(), appendLine(), serialize(), fetch_add().
 */
bool CrashRecoveryManager::logBegin(uint64_t txn_id, IsolationLevel isolation) {
    if (!isValidIsolationLevelValue(static_cast<int64_t>(isolation))) {
        THEMIS_ERROR("CrashRecoveryManager: invalid isolation level for txn {}",
                     txn_id);
        return false;
    }

    std::lock_guard<std::mutex> lk(mutex_);
    if (pending_ops_.count(txn_id) != 0) {
        THEMIS_ERROR("CrashRecoveryManager: duplicate BEGIN for active txn {}", txn_id);
        return false;
    }

    LogEntry e;
    e.timestamp_ms = nowMs();
    e.txn_id       = txn_id;
    e.type         = EntryType::BEGIN;
    e.isolation    = isolation;
    if (appendLine(serialize(e)) != PublicationResult::Published) {
        return false;
    }

    pending_ops_.insert_or_assign(txn_id, std::vector<OperationEntry>{});
    committed_ids_.erase(txn_id);
    aborted_ids_.erase(txn_id);
    metric_begins_.fetch_add(1, std::memory_order_relaxed);
    return true;
}

/**
 * @brief Log Operation.
 * @param[in] txn_id Identifier of the txn.
 * @param[in] op Input parameter.
 * @param[in] key Input parameter.
 * @param[in] old_value Input parameter.
 * @param[in] new_value Input parameter.
 */
bool CrashRecoveryManager::logOperation(
    uint64_t txn_id,
    const std::string& op,
    const std::string& key,
    const std::optional<std::string>& old_value,
    const std::optional<std::string>& new_value)
{
    if (op != "put" && op != "del") {
        THEMIS_ERROR("CrashRecoveryManager: unsupported operation '{}' for txn {}",
                     op, txn_id);
        return false;
    }

    /**
     * @brief Lk.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lk(mutex_);
    if (pending_ops_.count(txn_id) == 0) {
        THEMIS_ERROR("CrashRecoveryManager: operation for unknown or terminal txn {}",
                     txn_id);
        return false;
    }

    OperationEntry oe;
    oe.op        = op;
    oe.key       = key;
    oe.had_old   = old_value.has_value();
    oe.old_value = old_value.value_or("");
    oe.new_value = new_value.value_or("");

    auto it = pending_ops_.find(txn_id);

    LogEntry e;
    e.timestamp_ms = nowMs();
    e.txn_id       = txn_id;
    e.type         = EntryType::OPERATION;
    e.operation    = oe;
    if (appendLine(serialize(e)) != PublicationResult::Published) {
        return false;
    }

    if (it != pending_ops_.end()) {
        it->second.push_back(oe);
    }
    metric_ops_.fetch_add(1, std::memory_order_relaxed);
    return true;
}

bool CrashRecoveryManager::logCommit([[maybe_unused]] uint64_t txn_id) {
    return logCommitResult(txn_id) == PublicationResult::Published;
}

CrashRecoveryManager::PublicationResult
CrashRecoveryManager::logCommitResult([[maybe_unused]] uint64_t txn_id) {
    /**
     * @brief Lk.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lk(mutex_);
    if (aborted_ids_.count(txn_id) != 0) {
        THEMIS_ERROR("CrashRecoveryManager: conflicting COMMIT for aborted txn {}", txn_id);
        return PublicationResult::UncertainFailure;
    }
    if (committed_ids_.count(txn_id) != 0) {
        THEMIS_WARN("CrashRecoveryManager: duplicate COMMIT for txn {}", txn_id);
        return PublicationResult::Published;
    }
    if (pending_ops_.count(txn_id) == 0) {
        THEMIS_ERROR("CrashRecoveryManager: COMMIT for unknown or terminal txn {}", txn_id);
        return PublicationResult::UncertainFailure;
    }

    LogEntry e;
    e.timestamp_ms = nowMs();
    e.txn_id       = txn_id;
    e.type         = EntryType::COMMIT;
    const auto publication = appendLine(serialize(e));
    if (publication != PublicationResult::Published) {
        return publication;
    }

    pending_ops_.erase(txn_id);
    committed_ids_.insert(txn_id);
    metric_commits_.fetch_add(1, std::memory_order_relaxed);
    return PublicationResult::Published;
}

bool CrashRecoveryManager::logAbort([[maybe_unused]] uint64_t txn_id) {
    return logAbortResult(txn_id) == PublicationResult::Published;
}

CrashRecoveryManager::PublicationResult
CrashRecoveryManager::logAbortResult([[maybe_unused]] uint64_t txn_id) {
    /**
     * @brief Lk.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lk(mutex_);
    if (committed_ids_.count(txn_id) != 0) {
        THEMIS_ERROR("CrashRecoveryManager: conflicting ABORT for committed txn {}", txn_id);
        return PublicationResult::UncertainFailure;
    }
    if (aborted_ids_.count(txn_id) != 0) {
        THEMIS_WARN("CrashRecoveryManager: duplicate ABORT for txn {}", txn_id);
        return PublicationResult::Published;
    }
    if (pending_ops_.count(txn_id) == 0) {
        THEMIS_ERROR("CrashRecoveryManager: ABORT for unknown or terminal txn {}", txn_id);
        return PublicationResult::UncertainFailure;
    }

    LogEntry e;
    e.timestamp_ms = nowMs();
    e.txn_id       = txn_id;
    e.type         = EntryType::ABORT;
    const auto publication = appendLine(serialize(e));
    if (publication != PublicationResult::Published) {
        return publication;
    }

    pending_ops_.erase(txn_id);
    aborted_ids_.insert(txn_id);
    metric_aborts_.fetch_add(1, std::memory_order_relaxed);
    return PublicationResult::Published;
}

// ─────────────────────────────────────────────────────────────────────────────
// Recovery
// ─────────────────────────────────────────────────────────────────────────────

CrashRecoveryManager::WalScanResult
CrashRecoveryManager::scanWal() const {
    WalScanResult result;
    std::error_code status_error;
    const bool exists = std::filesystem::exists(wal_path_, status_error);
    if (status_error) {
        result.diagnostic = "Cannot inspect helper WAL '" + wal_path_ +
                            "' (" + status_error.message() + ")";
        return result;
    }
    if (!exists) {
        result.readable_and_valid = true;
        result.absent = true;
        return result;
    }

    const auto link_status =
        std::filesystem::symlink_status(wal_path_, status_error);
    if (status_error) {
        result.diagnostic = "Cannot inspect helper WAL '" + wal_path_ +
                            "' (" + status_error.message() + ")";
        return result;
    }
    if (link_status.type() == std::filesystem::file_type::not_found) {
        result.readable_and_valid = true;
        result.absent = true;
        return result;
    }
    const auto file_status = std::filesystem::status(wal_path_, status_error);
    if (!std::filesystem::is_regular_file(file_status) ||
        status_error) {
        result.diagnostic =
            "Existing helper WAL is not a readable regular file: " + wal_path_;
        if (status_error) {
            result.diagnostic += " (" + status_error.message() + ")";
        }
        return result;
    }

    std::ifstream f(wal_path_, std::ios::binary);
    if (!f.is_open()) {
        result.diagnostic = "Existing WAL cannot be opened for validation: " +
                            wal_path_;
        return result;
    }

    std::string line;
    size_t line_number = 0;
    while (std::getline(f, line)) {
        ++line_number;
        if (f.eof()) {
            result.diagnostic =
                "WAL record " + std::to_string(line_number) +
                " is not newline-terminated (truncated final record): " +
                wal_path_;
            return result;
        }
        auto entry = deserialize(line);
        if (!entry) {
            result.diagnostic =
                "Malformed WAL record " + std::to_string(line_number) +
                " in " + wal_path_;
            return result;
        }
        result.lines.push_back(line);
        result.entries.push_back(*entry);
        switch (entry->type) {
            case EntryType::BEGIN:
                result.in_flight.insert(entry->txn_id);
                break;
            case EntryType::COMMIT:
                [[fallthrough]];
            case EntryType::ABORT:
                result.in_flight.erase(entry->txn_id);
                break;
            case EntryType::CHECKPOINT:
                result.in_flight.clear();
                break;
            default:
                break;
        }
    }
    if (!f.eof() || f.bad()) {
        result.diagnostic = "WAL read failed during validation: " + wal_path_;
        return result;
    }
    result.readable_and_valid = true;
    return result;
}

bool CrashRecoveryManager::needsRecovery() const {
    /**
     * @brief Lk.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lk(mutex_);
    const auto scan = scanWal();
    if (!scan.readable_and_valid) {
        last_in_flight_ids_.clear();
        THEMIS_ERROR("CrashRecoveryManager: {}", scan.diagnostic);
        return true;
    }
    last_in_flight_ids_.assign(
        scan.in_flight.begin(), scan.in_flight.end());
    return !scan.in_flight.empty();
}

CrashRecoveryManager::RecoveryResult
CrashRecoveryManager::recover(RocksDBWrapper& db) {
    /**
     * @brief Lk.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lk(mutex_);

    RecoveryResult result;

    const auto scan = scanWal();
    if (!scan.readable_and_valid) {
        last_in_flight_ids_.clear();
        result.message = scan.diagnostic;
        THEMIS_ERROR("CrashRecoveryManager: {}", result.message);
        return result;
    }

    const auto& in_flight = scan.in_flight;
    result.in_flight_found = in_flight.size();
    last_in_flight_ids_.assign(in_flight.begin(), in_flight.end());

    if (in_flight.empty()) {
        result.success = true;
        result.message = "No in-flight transactions found; WAL is clean.";
        THEMIS_INFO("CrashRecoveryManager: WAL is clean, no recovery needed.");
        return result;
    }

    THEMIS_WARN("CrashRecoveryManager: {} in-flight transaction(s) found; beginning crash recovery.",
                in_flight.size());

    // Collect operations from the already validated snapshot. Recovery never
    // reopens the WAL between validation and the first RocksDB mutation.
    std::vector<std::pair<uint64_t, OperationEntry>> ordered_ops;
    std::unordered_map<uint64_t, bool> transaction_recovered;
    for (auto txn_id : in_flight) {
        transaction_recovered[txn_id] = true;
    }
    std::unordered_map<uint64_t, size_t> latest_begin_index;
    for (size_t index = 0; index < scan.entries.size(); ++index) {
        const auto& entry = scan.entries[index];
        if (entry.type == EntryType::BEGIN &&
            in_flight.count(entry.txn_id) != 0) {
            latest_begin_index[entry.txn_id] = index;
        }
    }
    for (size_t index = 0; index < scan.entries.size(); ++index) {
        const auto& entry = scan.entries[index];
        switch (entry.type) {
            case EntryType::CHECKPOINT:
                break;
            case EntryType::COMMIT:
                [[fallthrough]];
            case EntryType::ABORT:
                break;
            case EntryType::BEGIN:
                break;
            case EntryType::OPERATION:
                if (in_flight.count(entry.txn_id) != 0) {
                    const auto begin = latest_begin_index.find(entry.txn_id);
                    if (begin != latest_begin_index.end() && index > begin->second) {
                        ordered_ops.emplace_back(entry.txn_id, entry.operation);
                    }
                }
                break;
        }
    }

    // 3. Undo the latest incarnation in global reverse operation order.
    result.success = true;
    for (auto rit = ordered_ops.rbegin(); rit != ordered_ops.rend(); ++rit) {
        const auto txn_id = rit->first;
        const auto& op = rit->second;
        bool ok = false;
        if (op.had_old) {
            std::vector<uint8_t> bytes(op.old_value.begin(), op.old_value.end());
            ok = db.put(op.key, bytes);
            THEMIS_DEBUG("CrashRecoveryManager: undo txn={} key='{}' → restored old value",
                         txn_id, op.key);
        } else {
            ok = db.del(op.key);
            THEMIS_DEBUG("CrashRecoveryManager: undo txn={} key='{}' → deleted (was new)",
                         txn_id, op.key);
        }
        if (ok) {
            ++result.operations_undone;
        } else {
            transaction_recovered[txn_id] = false;
            result.success = false;
            THEMIS_ERROR("CrashRecoveryManager: undo op for txn={} key='{}' failed",
                         txn_id, op.key);
        }
    }

    for (auto txn_id : in_flight) {
        if (!transaction_recovered[txn_id]) {
            result.message = "Crash recovery undo failed for transaction " +
                             std::to_string(txn_id);
            THEMIS_ERROR("CrashRecoveryManager: {}", result.message);
            continue;
        }
        result.rolled_back_ids.push_back(txn_id);
        ++result.rolled_back;

        // Log an ABORT entry for the recovered transaction so future scans
        // won't re-attempt to recover it.
        LogEntry abort_entry;
        abort_entry.timestamp_ms = nowMs();
        abort_entry.txn_id       = txn_id;
        abort_entry.type         = EntryType::ABORT;
        if (appendLine(serialize(abort_entry)) != PublicationResult::Published) {
            result.success = false;
            result.message = "Crash recovery ABORT publication failed for transaction " +
                             std::to_string(txn_id);
            THEMIS_ERROR("CrashRecoveryManager: {}", result.message);
        }
    }

    if (!result.success) {
        return result;
    }

    // 4. Append CHECKPOINT so next startup can skip these entries
    LogEntry ckpt;
    ckpt.timestamp_ms = nowMs();
    ckpt.txn_id       = 0;
    ckpt.type         = EntryType::CHECKPOINT;
    if (appendLine(serialize(ckpt)) != PublicationResult::Published) {
        result.success = false;
        result.message = "Crash recovery CHECKPOINT publication failed";
        THEMIS_ERROR("CrashRecoveryManager: {}", result.message);
        return result;
    }

    if (!result.success) {
        return result;
    }

    result.success = true;
    result.message = "Recovery complete: " + std::to_string(result.rolled_back) +
                     " transaction(s) rolled back, " +
                     std::to_string(result.operations_undone) + " operation(s) undone.";

    THEMIS_INFO("CrashRecoveryManager: {}", result.message);
    return result;
}

std::vector<uint64_t>
CrashRecoveryManager::getInFlightTransactionIds() const {
    /**
     * @brief Lk.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lk(mutex_);
    return last_in_flight_ids_;
}

// ─────────────────────────────────────────────────────────────────────────────
// Maintenance
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Prune Log.
 * @return Return value.
 * @details Validates the complete WAL before writing a sibling temporary file,
 *          then replaces the original only after output and close succeed.
 */
size_t CrashRecoveryManager::pruneLog() {
    std::lock_guard<std::mutex> lk(mutex_);

    const auto scan = scanWal();
    if (!scan.readable_and_valid) {
        THEMIS_ERROR("CrashRecoveryManager: prune blocked: {}", scan.diagnostic);
        return 0;
    }
    if (scan.absent) {
        return 0;
    }

    std::vector<std::string> keep_lines;
    size_t removed = 0;
    std::unordered_map<uint64_t, size_t> latest_begin_index;
    for (size_t index = 0; index < scan.entries.size(); ++index) {
        const auto& entry = scan.entries[index];
        if (entry.type == EntryType::BEGIN &&
            scan.in_flight.count(entry.txn_id) != 0) {
            latest_begin_index[entry.txn_id] = index;
        }
    }
    for (size_t index = 0; index < scan.entries.size(); ++index) {
        const auto& entry = scan.entries[index];
        const auto& line = scan.lines[index];
        const auto begin = latest_begin_index.find(entry.txn_id);
        if (entry.type == EntryType::CHECKPOINT ||
            (scan.in_flight.count(entry.txn_id) != 0 &&
             begin != latest_begin_index.end() &&
             index >= begin->second)) {
            keep_lines.push_back(line);
        } else {
            ++removed;
        }
    }

    if (removed == 0) {
        return 0;
    }

    static std::atomic<uint64_t> prune_sequence{0};
    const std::string temporary_path =
        wal_path_ + ".prune." + std::to_string(nowMs()) + "." +
        std::to_string(
            prune_sequence.fetch_add(1, std::memory_order_relaxed));
    std::ofstream out(temporary_path, std::ios::trunc | std::ios::binary);
    if (!out.is_open()) {
        THEMIS_ERROR("CrashRecoveryManager: cannot open prune temporary WAL '{}'",
                     temporary_path);
        return 0;
    }
    for (const auto& l : keep_lines) {
        out << l << '\n';
    }
    if (!out.good()) {
        THEMIS_ERROR("CrashRecoveryManager: prune temporary WAL write failed '{}'",
                     temporary_path);
        out.close();
        std::error_code ignored;
        std::filesystem::remove(temporary_path, ignored);
        return 0;
    }
    out.flush();
    if (!out.good()) {
        THEMIS_ERROR("CrashRecoveryManager: prune temporary WAL flush failed '{}'",
                     temporary_path);
        out.close();
        std::error_code ignored;
        std::filesystem::remove(temporary_path, ignored);
        return 0;
    }
    out.close();
    if (out.fail()) {
        THEMIS_ERROR("CrashRecoveryManager: prune temporary WAL close failed '{}'",
                     temporary_path);
        std::error_code ignored;
        std::filesystem::remove(temporary_path, ignored);
        return 0;
    }

    bool replaced = false;
#ifdef _WIN32
    replaced = ::MoveFileExA(
        temporary_path.c_str(), wal_path_.c_str(),
        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    replaced = ::rename(temporary_path.c_str(), wal_path_.c_str()) == 0;
#endif
    if (!replaced) {
        THEMIS_ERROR("CrashRecoveryManager: prune WAL replacement failed for '{}'",
                     wal_path_);
        std::error_code ignored;
        std::filesystem::remove(temporary_path, ignored);
        return 0;
    }

    metric_prunes_.fetch_add(1, std::memory_order_relaxed);
    THEMIS_INFO("CrashRecoveryManager::pruneLog: removed {} of {} entries",
                removed, scan.entries.size());
    return removed;
}

// ─────────────────────────────────────────────────────────────────────────────
// Metrics / Introspection
// ─────────────────────────────────────────────────────────────────────────────

CrashRecoveryManager::RecoveryMetrics
CrashRecoveryManager::getMetrics() const {
    RecoveryMetrics m;
    m.total_begins_logged    = metric_begins_.load(std::memory_order_relaxed);
    m.total_operations_logged = metric_ops_.load(std::memory_order_relaxed);
    m.total_commits_logged   = metric_commits_.load(std::memory_order_relaxed);
    m.total_aborts_logged    = metric_aborts_.load(std::memory_order_relaxed);
    m.wal_prune_count        = metric_prunes_.load(std::memory_order_relaxed);
    return m;
}

std::vector<CrashRecoveryManager::LogEntry>
CrashRecoveryManager::readAllEntries() const {
    /**
     * @brief Lk.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lk(mutex_);
    std::vector<LogEntry> result;

    /**
     * @brief F.
     * @param[in] wal_path_ Input parameter.
     * @param[in] binary Input parameter.
     * @return Return value.
     */
    std::ifstream f(wal_path_, std::ios::binary);
    if (!f.is_open()) {
      return result;
    }

    std::string line = {};
    while (std::getline(f, line)) {
        auto e = deserialize(line);
        if (e) {
          result.push_back(*e);
        }
    }
    return result;
}

size_t CrashRecoveryManager::pendingTransactionCount() const {
    /**
     * @brief Lk.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lk(mutex_);
    return pending_ops_.size();
}

} // namespace transaction
} // namespace themis

