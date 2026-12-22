/**
 * @file raft_log.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


// Copyright 2025 ThemisDB
// Licensed under MIT License

#include "sharding/raft_log.h"
#include "sharding/raft_state.h"
#include "sharding/wal_manager.h"
#include <stdexcept>
#include "utils/zstd_codec.h"
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <openssl/sha.h>
#include <spdlog/spdlog.h>
#include <sstream>
#include <string_view>
#include <cstdlib>
#include <limits>
#include <nlohmann/json.hpp>
#include <system_error>
#ifdef _WIN32
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#else
#  include <cerrno>
#  include <fcntl.h>
#  include <sys/file.h>
#  include <sys/stat.h>
#  include <unistd.h>
#endif

namespace themisdb {
namespace sharding {

// ============================================================================
// TIMEOUT CONFIGURATION FOR CONSENSUS OPERATIONS
// ============================================================================
// Environment variable: THEMIS_SHARDING_CONSENSUS_TIMEOUT_MS
// Default: 10000 ms (10 seconds) - consensus ops must complete or timeout quickly
// This prevents indefinite blocking during network partitions or node failures.
// ============================================================================

namespace {
    constexpr std::array<char, 8> kSnapshotV2Magic{
        'T', 'H', 'M', 'S', 'N', 'P', '2', '\0'};
    constexpr uint32_t kMaxSnapshotExtensions = 64;
    constexpr uint32_t kMaxSnapshotExtensionNameBytes = 128;
    constexpr uint32_t kSnapshotChecksumBytes = 64;

    std::string raftJournalChecksum(std::string_view payload) {
        std::array<unsigned char, SHA256_DIGEST_LENGTH> hash{};
        SHA256(reinterpret_cast<const unsigned char*>(payload.data()), payload.size(), hash.data());
        std::ostringstream result;
        result << std::hex << std::setfill('0');
        for (const auto byte : hash) {
            result << std::setw(2) << static_cast<unsigned int>(byte);
        }
        return result.str();
    }

    std::string formatRaftJournalRecord(const std::string& payload) {
        return payload + "|" + raftJournalChecksum(payload) + "\n";
    }

    std::string encodeJournalField(std::string_view value) {
        std::ostringstream encoded;
        encoded << std::hex << std::setfill('0');
        for (const unsigned char byte : value) {
            encoded << std::setw(2) << static_cast<unsigned int>(byte);
        }
        return encoded.str();
    }

    std::string decodeJournalField(std::string_view value) {
        if (value.size() % 2 != 0) {
            throw std::runtime_error("Raft journal contains malformed hex data");
        }
        std::string decoded;
        decoded.reserve(value.size() / 2);
        for (std::size_t offset = 0; offset < value.size(); offset += 2) {
            unsigned int byte = 0;
            std::istringstream parser(std::string(value.substr(offset, 2)));
            parser >> std::hex >> byte;
            if (!parser || !parser.eof() || byte > 0xff) {
                throw std::runtime_error("Raft journal contains malformed hex data");
            }
            decoded.push_back(static_cast<char>(byte));
        }
        return decoded;
    }

    bool validGenesisBinding(std::string_view binding) {
        return binding.size() == 64 &&
            std::all_of(binding.begin(), binding.end(), [](char value) {
                return (value >= '0' && value <= '9') ||
                       (value >= 'a' && value <= 'f');
            });
    }

    std::vector<std::string_view> splitJournalFields(std::string_view record) {
        std::vector<std::string_view> fields;
        std::size_t begin = 0;
        while (true) {
            const auto delimiter = record.find('|', begin);
            fields.emplace_back(record.substr(
                begin, delimiter == std::string_view::npos ? delimiter : delimiter - begin));
            if (delimiter == std::string_view::npos) {
                break;
            }
            begin = delimiter + 1;
        }
        return fields;
    }

    uint64_t parseJournalInteger(std::string_view field) {
        uint64_t value = 0;
        const auto [end, error] = std::from_chars(field.data(), field.data() + field.size(), value);
        if (error != std::errc{} || end != field.data() + field.size()) {
            throw std::runtime_error("Raft journal contains an invalid integer");
        }
        return value;
    }

    bool syncDirectory(const std::filesystem::path& directory_path,
                       std::string& error) {
#ifdef _WIN32
        // FlushFileBuffers is applied to journal/snapshot files on Windows;
        // directory handles do not expose a portable equivalent of POSIX fsync.
        (void)directory_path;
        (void)error;
        return true;
#else
        const auto path = directory_path.empty() ? std::filesystem::path(".") : directory_path;
        int flags = O_RDONLY;
#ifdef O_CLOEXEC
        flags |= O_CLOEXEC;
#endif
#ifdef O_DIRECTORY
        flags |= O_DIRECTORY;
#endif
        const int directory = ::open(path.c_str(), flags);
        if (directory < 0) {
            error = "cannot open directory for durable sync: " +
                    std::error_code(errno, std::generic_category()).message();
            return false;
        }
        const bool synced = ::fsync(directory) == 0;
        const int sync_error = errno;
        const int close_result = ::close(directory);
        if (!synced) {
            error = "cannot sync directory entry: " +
                    std::error_code(sync_error, std::generic_category()).message();
            return false;
        }
        if (close_result != 0) {
            error = "cannot close directory after sync: " +
                    std::error_code(errno, std::generic_category()).message();
            return false;
        }
        return true;
#endif
    }

    bool createDirectoriesDurably(const std::filesystem::path& directory_path,
                                  std::string& error) {
        if (directory_path.empty()) {
            return true;
        }
        std::vector<std::filesystem::path> missing_directories;
        auto current = directory_path;
        while (!current.empty()) {
            std::error_code exists_error;
            if (std::filesystem::exists(current, exists_error)) {
                if (exists_error || !std::filesystem::is_directory(current, exists_error) ||
                    exists_error) {
                    error = "Raft persistence parent is not an accessible directory";
                    return false;
                }
                break;
            }
            if (exists_error) {
                error = "cannot inspect Raft persistence directory: " +
                        exists_error.message();
                return false;
            }
            missing_directories.push_back(current);
            const auto parent = current.parent_path();
            if (parent == current) {
                break;
            }
            current = parent;
        }

        std::error_code create_error;
        std::filesystem::create_directories(directory_path, create_error);
        if (create_error) {
            error = "cannot create Raft persistence directory: " + create_error.message();
            return false;
        }
        for (auto it = missing_directories.rbegin(); it != missing_directories.rend(); ++it) {
            if (!syncDirectory(it->parent_path(), error)) {
                return false;
            }
        }
        return true;
    }

    bool writeDurableTemporaryFile(const std::filesystem::path& path,
                                   std::string_view contents,
                                   std::string& error) {
#ifdef _WIN32
        HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                  FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            error = "cannot create temporary Raft journal";
            return false;
        }
        std::size_t offset = 0;
        while (offset < contents.size()) {
            const auto chunk = static_cast<DWORD>(
                std::min<std::size_t>(contents.size() - offset, MAXDWORD));
            DWORD written = 0;
            if (!WriteFile(file, contents.data() + offset, chunk, &written, nullptr) ||
                written == 0) {
                error = "cannot write temporary Raft journal";
                CloseHandle(file);
                return false;
            }
            offset += written;
        }
        if (!FlushFileBuffers(file)) {
            error = "cannot flush temporary Raft journal";
            CloseHandle(file);
            return false;
        }
        if (!CloseHandle(file)) {
            error = "cannot close temporary Raft journal";
            return false;
        }
#else
        int flags = O_WRONLY | O_CREAT | O_EXCL;
#ifdef O_CLOEXEC
        flags |= O_CLOEXEC;
#endif
#ifdef O_NOFOLLOW
        flags |= O_NOFOLLOW;
#endif
        const int file = ::open(path.c_str(), flags, 0600);
        if (file < 0) {
            error = "cannot create temporary Raft journal: " +
                    std::error_code(errno, std::generic_category()).message();
            return false;
        }
        std::size_t offset = 0;
        while (offset < contents.size()) {
            const auto write_size = std::min<std::size_t>(
                contents.size() - offset,
                static_cast<std::size_t>(std::numeric_limits<ssize_t>::max()));
            const auto written = ::write(file, contents.data() + offset, write_size);
            if (written < 0) {
                if (errno == EINTR) {
                    continue;
                }
                error = "cannot write temporary Raft journal: " +
                        std::error_code(errno, std::generic_category()).message();
                ::close(file);
                return false;
            }
            if (written == 0) {
                error = "cannot write temporary Raft journal: write returned zero bytes";
                ::close(file);
                return false;
            }
            offset += static_cast<std::size_t>(written);
        }
        if (::fsync(file) != 0) {
            error = "cannot sync temporary Raft journal: " +
                    std::error_code(errno, std::generic_category()).message();
            ::close(file);
            return false;
        }
        if (::close(file) != 0) {
            error = "cannot close temporary Raft journal: " +
                    std::error_code(errno, std::generic_category()).message();
            return false;
        }
#endif
        return true;
    }

    bool appendAndSyncFile(const std::filesystem::path& path,
                           std::string_view record,
                           std::string& error) {
        if (!createDirectoriesDurably(path.parent_path(), error)) {
            return false;
        }
#ifdef _WIN32
        HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                                  OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            error = "cannot open Raft journal: " +
                    std::error_code(static_cast<int>(GetLastError()),
                                    std::system_category()).message();
            return false;
        }
        LARGE_INTEGER end{};
        if (!SetFilePointerEx(file, end, nullptr, FILE_END)) {
            error = "cannot seek Raft journal: " +
                    std::error_code(static_cast<int>(GetLastError()),
                                    std::system_category()).message();
            CloseHandle(file);
            return false;
        }
        std::size_t offset = 0;
        while (offset < record.size()) {
            const auto chunk = static_cast<DWORD>(
                std::min<std::size_t>(record.size() - offset, MAXDWORD));
            DWORD written = 0;
            if (!WriteFile(file, record.data() + offset, chunk, &written, nullptr) ||
                written == 0) {
                error = "failed writing Raft journal: " +
                        std::error_code(static_cast<int>(GetLastError()),
                                        std::system_category()).message();
                CloseHandle(file);
                return false;
            }
            offset += written;
        }
        if (!FlushFileBuffers(file)) {
            error = "failed flushing Raft journal: " +
                    std::error_code(static_cast<int>(GetLastError()),
                                    std::system_category()).message();
            CloseHandle(file);
            return false;
        }
        if (!CloseHandle(file)) {
            error = "failed closing Raft journal: " +
                    std::error_code(static_cast<int>(GetLastError()),
                                    std::system_category()).message();
            return false;
        }
#else
        int flags = O_WRONLY | O_APPEND | O_CREAT;
#ifdef O_CLOEXEC
        flags |= O_CLOEXEC;
#endif
#ifdef O_NOFOLLOW
        flags |= O_NOFOLLOW;
#endif
        const int file = ::open(path.c_str(), flags, 0600);
        if (file < 0) {
            error = "cannot open Raft journal: " +
                    std::error_code(errno, std::generic_category()).message();
            return false;
        }
        struct stat status {};
        if (::fstat(file, &status) != 0 || !S_ISREG(status.st_mode)) {
            error = "Raft journal path is not a regular file";
            ::close(file);
            return false;
        }
        std::size_t offset = 0;
        while (offset < record.size()) {
            const auto written = ::write(file, record.data() + offset, record.size() - offset);
            if (written < 0) {
                if (errno == EINTR) {
                    continue;
                }
                error = "failed writing Raft journal: " +
                        std::error_code(errno, std::generic_category()).message();
                ::close(file);
                return false;
            }
            if (written == 0) {
                error = "failed writing Raft journal: write returned zero bytes";
                ::close(file);
                return false;
            }
            offset += static_cast<std::size_t>(written);
        }
        if (::fsync(file) != 0) {
            error = "failed syncing Raft journal: " +
                    std::error_code(errno, std::generic_category()).message();
            ::close(file);
            return false;
        }
        if (::close(file) != 0) {
            error = "failed closing Raft journal: " +
                    std::error_code(errno, std::generic_category()).message();
            return false;
        }
        if (!syncDirectory(path.parent_path(), error)) {
            return false;
        }
#endif
        return true;
    }

    bool installDurableSnapshot(const std::filesystem::path& temporary_path,
                                const std::filesystem::path& snapshot_path,
                                std::string& error,
                                bool replace_existing = true) {
        if (!createDirectoriesDurably(snapshot_path.parent_path(), error)) {
            return false;
        }
#ifdef _WIN32
        HANDLE file = CreateFileW(temporary_path.c_str(), GENERIC_WRITE, FILE_SHARE_READ,
                                  nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            error = "cannot open Raft snapshot for durable flush";
            return false;
        }
        const bool flushed = FlushFileBuffers(file) != 0;
        const int flush_error = static_cast<int>(GetLastError());
        CloseHandle(file);
        if (!flushed) {
            error = "cannot flush Raft snapshot: " +
                    std::error_code(flush_error, std::system_category()).message();
            return false;
        }
        const DWORD flags = MOVEFILE_WRITE_THROUGH |
                            (replace_existing ? MOVEFILE_REPLACE_EXISTING : 0);
        if (!MoveFileExW(temporary_path.c_str(), snapshot_path.c_str(), flags)) {
            error = "cannot atomically install Raft snapshot: " +
                    std::error_code(static_cast<int>(GetLastError()),
                                    std::system_category()).message();
            return false;
        }
#else
        int flags = O_RDONLY;
#ifdef O_CLOEXEC
        flags |= O_CLOEXEC;
#endif
#ifdef O_NOFOLLOW
        flags |= O_NOFOLLOW;
#endif
        const int file = ::open(temporary_path.c_str(), flags);
        if (file < 0) {
            error = "cannot open Raft snapshot for durable sync: " +
                    std::error_code(errno, std::generic_category()).message();
            return false;
        }
        struct stat status {};
        if (::fstat(file, &status) != 0 || !S_ISREG(status.st_mode)) {
            error = "Raft snapshot path is not a regular file";
            ::close(file);
            return false;
        }
        if (::fsync(file) != 0) {
            error = "cannot sync Raft snapshot: " +
                    std::error_code(errno, std::generic_category()).message();
            ::close(file);
            return false;
        }
        if (::close(file) != 0) {
            error = "cannot close Raft snapshot after sync: " +
                    std::error_code(errno, std::generic_category()).message();
            return false;
        }
        if (replace_existing) {
            std::error_code rename_error;
            std::filesystem::rename(temporary_path, snapshot_path, rename_error);
            if (rename_error) {
                error = "cannot atomically install Raft snapshot: " + rename_error.message();
                return false;
            }
        } else {
            if (::link(temporary_path.c_str(), snapshot_path.c_str()) != 0) {
                error = "cannot atomically install Raft snapshot without replacement: " +
                        std::error_code(errno, std::generic_category()).message();
                return false;
            }
            if (::unlink(temporary_path.c_str()) != 0) {
                error = "cannot remove installed Raft snapshot temporary file: " +
                        std::error_code(errno, std::generic_category()).message();
                return false;
            }
        }
        if (!syncDirectory(snapshot_path.parent_path(), error)) {
            return false;
        }
#endif
        return true;
    }

    struct SnapshotStaging {
        std::filesystem::path directory;
        std::filesystem::path file;

        ~SnapshotStaging() {
            if (directory.empty()) {
                return;
            }
            std::error_code error;
            std::filesystem::remove(file, error);
            if (error) {
                spdlog::warn("RaftSnapshotManager: cannot remove staged file {}: {}",
                             file.string(), error.message());
            }
            error.clear();
            std::filesystem::remove(directory, error);
            if (error) {
                spdlog::warn("RaftSnapshotManager: cannot remove staging directory {}: {}",
                             directory.string(), error.message());
            }
        }
    };

    /**
     * @brief Get Consensus Timeout.
     * @return Return value.
     * @details Calls: std::getenv(), std::stol(), std::chrono::milliseconds(), spdlog::warn().
     */
    std::chrono::milliseconds getConsensusTimeout() {
        const char* env_timeout = std::getenv("THEMIS_SHARDING_CONSENSUS_TIMEOUT_MS");
        if (env_timeout) {
            try {
                long timeout_ms = std::stol(env_timeout);
                if (timeout_ms > 0 && timeout_ms <= 120000) {  // 2 minute max
                    return std::chrono::milliseconds(timeout_ms);
                }
            } catch (...) {
                spdlog::warn("Invalid THEMIS_SHARDING_CONSENSUS_TIMEOUT_MS: {}; using default", env_timeout);
            }
        }
        return std::chrono::milliseconds(10000);  // Default: 10 seconds
    }
}

RaftLog::RaftLog(const std::string& persistence_path,
                 std::optional<std::string> genesis_binding,
                 bool allow_genesis_bootstrap)
    : RaftLog(
          persistence_path,
          nullptr,
          {},
          {},
          std::move(genesis_binding),
          allow_genesis_bootstrap) {}

RaftLog::RaftLog(
    std::shared_ptr<themis::sharding::WALManagerSharedOwner> shared_owner,
    std::string stream_id,
    std::string shard_id,
    std::optional<std::string> genesis_binding,
    bool allow_genesis_bootstrap)
    : RaftLog(
          {},
          std::move(shared_owner),
          std::move(stream_id),
          std::move(shard_id),
          std::move(genesis_binding),
          allow_genesis_bootstrap) {}

RaftLog::RaftLog(
    std::string persistence_path,
    std::shared_ptr<themis::sharding::WALManagerSharedOwner> shared_owner,
    std::string stream_id,
    std::string shard_id,
    std::optional<std::string> genesis_binding,
    bool allow_genesis_bootstrap)
    : commit_index_(0),
      persistence_path_(std::move(persistence_path)),
      genesis_binding_(std::move(genesis_binding)) {
    if (!shared_owner &&
        (!stream_id.empty() || !shard_id.empty())) {
        throw std::invalid_argument(
            "Raft shared WAL stream and shard identities require a shared owner");
    }
    if (shared_owner && !persistence_path_.empty()) {
        throw std::invalid_argument(
            "Raft journal cannot configure both a dedicated file and a shared WAL owner");
    }
    if (shared_owner && (stream_id.empty() || shard_id.empty())) {
        throw std::invalid_argument(
            "shared Raft journal requires explicit stream and shard identities");
    }
    if (genesis_binding_ && !validGenesisBinding(*genesis_binding_)) {
        throw std::invalid_argument(
            "Raft genesis binding must be a 64-character lowercase SHA-256 digest");
    }
    if (genesis_binding_ &&
        persistence_path_.empty() &&
        !shared_owner) {
        throw std::invalid_argument(
            "Raft genesis binding requires durable journal storage");
    }
    if (allow_genesis_bootstrap && !genesis_binding_) {
        throw std::invalid_argument(
            "Raft genesis bootstrap requires a configured genesis binding");
    }
    if (shared_owner) {
        bool first_record = true;
        bool genesis_record_seen = false;
        themis::sharding::WALManagerConfig wal_config;
        wal_config.shared_owner = std::move(shared_owner);
        wal_config.shared_stream_id = std::move(stream_id);
        wal_config.shared_codec_id =
            std::string(themis::sharding::kRaftSharedWALCodec);
        wal_config.shared_shard_id = std::move(shard_id);
        wal_config.max_in_memory_entries = 0;
        wal_config.max_in_memory_bytes = 0;
        wal_config.sync_on_write = true;
        wal_config.recovery_callback =
            [this, &first_record, &genesis_record_seen](
                const themis::sharding::WALEntry& entry) {
                const auto record =
                    entry.data.at("record").get<std::string>();
                applyJournalPayload(
                    record, first_record, genesis_record_seen);
                return true;
            };
        shared_wal_ =
            std::make_unique<themis::sharding::WALManager>(
                wal_config, themis::sharding::WALTypeDomain::RAFT);

        if (genesis_binding_ && !genesis_record_seen) {
            if (!allow_genesis_bootstrap) {
                throw std::runtime_error(
                    "Raft shared stream is missing; explicit genesis bootstrap is required");
            }
            appendDurableRecord("G|" + *genesis_binding_);
            first_record = false;
            genesis_record_seen = true;
        }
        if (genesis_binding_ && !genesis_record_seen) {
            throw std::runtime_error(
                "Raft shared stream is missing its genesis binding");
        }
        validateRecoveredTerms();
        return;
    }
    if (!persistence_path_.empty()) {
        try {
            acquirePersistenceLock();
            std::error_code exists_error;
            const bool journal_exists =
                std::filesystem::exists(persistence_path_, exists_error);
            if (exists_error) {
                throw std::runtime_error(
                    "cannot inspect Raft journal before recovery: " +
                    exists_error.message());
            }
            if (genesis_binding_ && !journal_exists) {
                if (!allow_genesis_bootstrap) {
                    throw std::runtime_error(
                        "Raft journal is missing; explicit genesis bootstrap is required");
                }
                persistJournalState(
                    log_, commit_index_, snapshot_index_, snapshot_term_,
                    persisted_hard_state_present_, persisted_term_, persisted_vote_);
            }
            replayJournal();
        } catch (...) {
            releasePersistenceLock();
            throw;
        }
    }
}

RaftLog::~RaftLog() {
    releasePersistenceLock();
}

bool RaftLog::validateSharedJournalRecords(
    const std::vector<std::string>& records,
    std::string& error) {
    error.clear();
    try {
        RaftLog validator;
        bool first_record = true;
        bool genesis_record_seen = false;
        for (const auto& record : records) {
            if (first_record) {
                const auto fields = splitJournalFields(record);
                if (fields.size() == 2 &&
                    fields[0] == "G") {
                    if (!validGenesisBinding(fields[1])) {
                        error =
                            "Raft shared journal genesis binding is invalid";
                        return false;
                    }
                    validator.genesis_binding_ = fields[1];
                }
            }
            validator.applyJournalPayload(
                record, first_record, genesis_record_seen);
        }
        if (validator.genesis_binding_ &&
            !genesis_record_seen) {
            error =
                "Raft shared journal genesis binding is missing";
            return false;
        }
        validator.validateRecoveredTerms();
        return true;
    } catch (const std::exception& exception) {
        error = exception.what();
        return false;
    } catch (...) {
        error = "unknown Raft shared journal replay failure";
        return false;
    }
}

void RaftLog::acquirePersistenceLock() {
    const std::filesystem::path journal_path(persistence_path_);
    std::string directory_error;
    if (!createDirectoriesDurably(journal_path.parent_path(), directory_error)) {
        throw std::runtime_error(directory_error);
    }
    const auto lock_path = std::filesystem::path(persistence_path_ + ".lock");
#ifdef _WIN32
    HANDLE lock_file = CreateFileW(lock_path.c_str(), GENERIC_READ | GENERIC_WRITE, 0,
                                   nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (lock_file == INVALID_HANDLE_VALUE) {
        throw std::runtime_error("Raft journal is already owned or its lock cannot be opened");
    }
    persistence_lock_handle_ = lock_file;
#else
    int flags = O_CREAT | O_RDWR;
#ifdef O_CLOEXEC
    flags |= O_CLOEXEC;
#endif
#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif
    persistence_lock_fd_ = ::open(lock_path.c_str(), flags, 0600);
    if (persistence_lock_fd_ < 0) {
        throw std::runtime_error("cannot open Raft journal lock: " +
                                 std::error_code(errno, std::generic_category()).message());
    }
    if (::flock(persistence_lock_fd_, LOCK_EX | LOCK_NB) != 0) {
        const int lock_error = errno;
        releasePersistenceLock();
        throw std::runtime_error("Raft journal is already owned: " +
                                 std::error_code(lock_error, std::generic_category()).message());
    }
#endif
}

void RaftLog::releasePersistenceLock() noexcept {
#ifdef _WIN32
    if (persistence_lock_handle_ != nullptr) {
        CloseHandle(static_cast<HANDLE>(persistence_lock_handle_));
        persistence_lock_handle_ = nullptr;
    }
#else
    if (persistence_lock_fd_ >= 0) {
        ::close(persistence_lock_fd_);
        persistence_lock_fd_ = -1;
    }
#endif
}

void RaftLog::appendDurableRecord(const std::string& payload) {
    if (!persistence_healthy_) {
        throw std::runtime_error("Raft persistence is unhealthy");
    }
    if (shared_wal_) {
        themis::sharding::WALEntry entry;
        entry.type = themis::sharding::WALEntryType::INSERT;
        entry.data = {
            {"representation", "raft-journal-v1"},
            {"record", payload}
        };
        try {
            (void)shared_wal_->append(entry);
        } catch (...) {
            persistence_healthy_ = false;
            throw;
        }
        return;
    }
    if (persistence_path_.empty()) {
        return;
    }
    const std::string record = formatRaftJournalRecord(payload);
    std::string error;
    if (!appendAndSyncFile(persistence_path_, record, error)) {
        persistence_healthy_ = false;
        throw std::runtime_error(error);
    }
}

void RaftLog::applyJournalPayload(
    std::string_view payload,
    bool& first_record,
    bool& genesis_record_seen) {
    const auto fields = splitJournalFields(payload);
    if (fields.empty()) {
        persistence_healthy_ = false;
        throw std::runtime_error("Raft journal contains an empty record");
    }

    if (first_record) {
        if (genesis_binding_) {
            if (fields.size() != 2 || fields[0] != "G" ||
                fields[1] != *genesis_binding_) {
                persistence_healthy_ = false;
                throw std::runtime_error(
                    "Raft journal genesis binding is missing or does not match");
            }
            genesis_record_seen = true;
        } else if (fields[0] == "G") {
            persistence_healthy_ = false;
            throw std::runtime_error(
                "Raft journal requires a configured genesis binding");
        }
        first_record = false;
    } else if (fields[0] == "G") {
        persistence_healthy_ = false;
        throw std::runtime_error("Raft journal genesis record is out of order");
    }

    if (fields[0] == "G" && fields.size() == 2) {
        return;
    }
    if (fields[0] == "B" && fields.size() == 3) {
        const uint64_t index = parseJournalInteger(fields[1]);
        const uint64_t term = parseJournalInteger(fields[2]);
        if (!log_.empty() || snapshot_index_ != 0 || commit_index_ != 0 ||
            persisted_hard_state_present_) {
            persistence_healthy_ = false;
            throw std::runtime_error("Raft journal base record is out of order");
        }
        snapshot_index_ = index;
        snapshot_term_ = term;
        commit_index_ = index;
        return;
    }
    if (fields[0] == "E" && fields.size() == 5) {
        LogEntry entry;
        entry.term = parseJournalInteger(fields[1]);
        entry.index = parseJournalInteger(fields[2]);
        entry.timestamp_ns = parseJournalInteger(fields[3]);
        entry.command = decodeJournalField(fields[4]);
        const uint64_t last_index =
            log_.empty() ? snapshot_index_ : log_.rbegin()->first;
        if (entry.index != last_index + 1) {
            persistence_healthy_ = false;
            throw std::runtime_error(
                "Raft journal log indexes are not contiguous");
        }
        log_.emplace(entry.index, std::move(entry));
        return;
    }
    if (fields[0] == "T" && fields.size() == 2) {
        const uint64_t index = parseJournalInteger(fields[1]);
        const uint64_t last_index =
            log_.empty() ? snapshot_index_ : log_.rbegin()->first;
        if (index <= commit_index_ || index > last_index + 1) {
            persistence_healthy_ = false;
            throw std::runtime_error(
                "Raft journal truncation boundary is invalid");
        }
        log_.erase(log_.lower_bound(index), log_.end());
        return;
    }
    if (fields[0] == "C" && fields.size() == 2) {
        const uint64_t index = parseJournalInteger(fields[1]);
        const uint64_t last_index =
            log_.empty() ? snapshot_index_ : log_.rbegin()->first;
        if (index < commit_index_ || index > last_index) {
            persistence_healthy_ = false;
            throw std::runtime_error("Raft journal commit index is invalid");
        }
        commit_index_ = index;
        return;
    }
    if ((fields[0] == "S" || fields[0] == "K") &&
        fields.size() == 3) {
        const uint64_t index = parseJournalInteger(fields[1]);
        const uint64_t term = parseJournalInteger(fields[2]);
        const auto snapshot_entry = log_.find(index);
        const bool has_matching_entry =
            index == snapshot_index_
                ? term == snapshot_term_
                : snapshot_entry != log_.end() &&
                  snapshot_entry->second.term == term;
        if (index < snapshot_index_ ||
            index > commit_index_ ||
            !has_matching_entry) {
            persistence_healthy_ = false;
            throw std::runtime_error(
                "Raft journal snapshot boundary is invalid");
        }
        snapshot_index_ = index;
        snapshot_term_ = term;
        if (fields[0] == "K") {
            log_.erase(log_.begin(), log_.upper_bound(index));
        }
        return;
    }
    if (fields[0] == "H" && fields.size() == 3) {
        const uint64_t term = parseJournalInteger(fields[1]);
        const std::string vote = decodeJournalField(fields[2]);
        if (term < persisted_term_) {
            persistence_healthy_ = false;
            throw std::runtime_error(
                "Raft journal hard-state term regressed");
        }
        if (term == persisted_term_ &&
            !persisted_vote_.empty() &&
            vote != persisted_vote_) {
            persistence_healthy_ = false;
            throw std::runtime_error(
                "Raft journal contains conflicting votes in one term");
        }
        persisted_term_ = term;
        persisted_vote_ = vote;
        persisted_hard_state_present_ = true;
        return;
    }
    if (fields[0] == "J" && fields.size() == 2) {
        nlohmann::json checkpoint;
        try {
            checkpoint = nlohmann::json::parse(
                decodeJournalField(fields[1]));
        } catch (const std::exception&) {
            persistence_healthy_ = false;
            throw std::runtime_error(
                "Raft shared journal checkpoint is malformed");
        }
        if (!checkpoint.is_object() ||
            checkpoint.value("codec", std::string{}) !=
                "themis.raft-checkpoint/v1" ||
            !checkpoint.contains("commit_index") ||
            !checkpoint.at("commit_index").is_number_unsigned() ||
            !checkpoint.contains("snapshot_index") ||
            !checkpoint.at("snapshot_index").is_number_unsigned() ||
            !checkpoint.contains("snapshot_term") ||
            !checkpoint.at("snapshot_term").is_number_unsigned() ||
            !checkpoint.contains("hard_state_present") ||
            !checkpoint.at("hard_state_present").is_boolean() ||
            !checkpoint.contains("hard_state_term") ||
            !checkpoint.at("hard_state_term").is_number_unsigned() ||
            !checkpoint.contains("hard_state_vote") ||
            !checkpoint.at("hard_state_vote").is_string() ||
            !checkpoint.contains("authoritative_snapshot") ||
            !checkpoint.at("authoritative_snapshot").is_boolean() ||
            !checkpoint.contains("entries") ||
            !checkpoint.at("entries").is_array() ||
            checkpoint.size() != 9) {
            persistence_healthy_ = false;
            throw std::runtime_error(
                "Raft shared journal checkpoint identity is invalid");
        }
        std::map<uint64_t, LogEntry> retained;
        uint64_t previous_index =
            checkpoint.at("snapshot_index").get<uint64_t>();
        for (const auto& encoded : checkpoint.at("entries")) {
            if (!encoded.is_object() ||
                encoded.size() != 4 ||
                !encoded.contains("term") ||
                !encoded.at("term").is_number_unsigned() ||
                !encoded.contains("index") ||
                !encoded.at("index").is_number_unsigned() ||
                !encoded.contains("timestamp_ns") ||
                !encoded.at("timestamp_ns").is_number_unsigned() ||
                !encoded.contains("command") ||
                !encoded.at("command").is_string()) {
                persistence_healthy_ = false;
                throw std::runtime_error(
                    "Raft shared journal checkpoint entry is invalid");
            }
            LogEntry entry;
            entry.term = encoded.at("term").get<uint64_t>();
            entry.index = encoded.at("index").get<uint64_t>();
            entry.timestamp_ns =
                encoded.at("timestamp_ns").get<uint64_t>();
            entry.command =
                decodeJournalField(
                    encoded.at("command").get<std::string>());
            if (entry.index != previous_index + 1 ||
                entry.term == 0) {
                persistence_healthy_ = false;
                throw std::runtime_error(
                    "Raft shared journal checkpoint entries are inconsistent");
            }
            retained.emplace(entry.index, std::move(entry));
            previous_index = entry.index;
        }
        const auto commit_index =
            checkpoint.at("commit_index").get<uint64_t>();
        const auto snapshot_index =
            checkpoint.at("snapshot_index").get<uint64_t>();
        const auto snapshot_term =
            checkpoint.at("snapshot_term").get<uint64_t>();
        const auto hard_state_term =
            checkpoint.at("hard_state_term").get<uint64_t>();
        const bool hard_state_present =
            checkpoint.at("hard_state_present").get<bool>();
        const auto hard_state_vote =
            checkpoint.at("hard_state_vote").get<std::string>();
        const bool authoritative_snapshot =
            checkpoint.at("authoritative_snapshot").get<bool>();
        if (commit_index < snapshot_index ||
            (commit_index > snapshot_index &&
             (retained.rbegin() == retained.rend() ||
              commit_index > retained.rbegin()->first)) ||
            (snapshot_index > 0 && snapshot_term == 0) ||
            (hard_state_present && hard_state_term == 0) ||
            (!hard_state_present &&
             (hard_state_term != 0 || !hard_state_vote.empty()))) {
            persistence_healthy_ = false;
            throw std::runtime_error(
                "Raft shared journal checkpoint boundaries are invalid");
        }
        if (snapshot_index < snapshot_index_ ||
            commit_index < commit_index_ ||
            (snapshot_index == snapshot_index_ &&
             snapshot_term != snapshot_term_) ||
            (persisted_hard_state_present_ &&
             (!hard_state_present ||
              hard_state_term < persisted_term_)) ||
            (hard_state_term == persisted_term_ &&
             !persisted_vote_.empty() &&
             hard_state_vote != persisted_vote_) ||
            (!log_.empty() &&
             hard_state_term < log_.rbegin()->second.term)) {
            persistence_healthy_ = false;
            throw std::runtime_error(
                "Raft shared journal checkpoint regresses authoritative state");
        }
        if (authoritative_snapshot &&
            snapshot_index <= commit_index_) {
            persistence_healthy_ = false;
            throw std::runtime_error(
                "Raft shared authoritative snapshot must advance beyond the previous commit index");
        }
        if (snapshot_index > snapshot_index_) {
            const auto boundary = log_.find(snapshot_index);
            const uint64_t local_committed_term =
                commit_index_ == snapshot_index_
                    ? snapshot_term_
                    : [&] {
                          const auto committed =
                              log_.find(commit_index_);
                          if (committed == log_.end()) {
                              persistence_healthy_ = false;
                              throw std::runtime_error(
                                  "Raft shared journal committed boundary is missing");
                          }
                          return committed->second.term;
                      }();
            if ((!authoritative_snapshot &&
                 (boundary == log_.end() ||
                  boundary->second.term != snapshot_term)) ||
                (authoritative_snapshot &&
                 (snapshot_index <= commit_index_ ||
                  snapshot_term < local_committed_term))) {
                persistence_healthy_ = false;
                throw std::runtime_error(
                    "Raft shared journal checkpoint snapshot boundary conflicts with history");
            }
        }
        if (!authoritative_snapshot) {
            for (const auto& [index, entry] : log_) {
                (void)entry;
                if (index > snapshot_index &&
                    retained.find(index) == retained.end()) {
                    persistence_healthy_ = false;
                    throw std::runtime_error(
                        "Raft shared journal checkpoint drops retained log suffix");
                }
            }
        }
        for (const auto& [index, entry] : retained) {
            const auto previous = log_.find(index);
            if (previous != log_.end() &&
                (previous->second.term != entry.term ||
                 previous->second.timestamp_ns != entry.timestamp_ns ||
                 previous->second.command != entry.command)) {
                persistence_healthy_ = false;
                throw std::runtime_error(
                    "Raft shared journal checkpoint rewrites retained Raft history");
            }
            if (entry.term < snapshot_term ||
                entry.term > hard_state_term ||
                entry.term == 0) {
                persistence_healthy_ = false;
                throw std::runtime_error(
                    "Raft shared journal checkpoint term is invalid");
            }
        }
        log_ = std::move(retained);
        commit_index_ = commit_index;
        snapshot_index_ = snapshot_index;
        snapshot_term_ = snapshot_term;
        persisted_hard_state_present_ = hard_state_present;
        persisted_term_ = hard_state_term;
        persisted_vote_ = hard_state_vote;
        return;
    }
    persistence_healthy_ = false;
    throw std::runtime_error("Raft journal contains an unknown record");
}

void RaftLog::replayJournal() {
    std::ifstream input(persistence_path_, std::ios::binary);
    if (!input) {
        if (std::filesystem::exists(persistence_path_)) {
            persistence_healthy_ = false;
            throw std::runtime_error("cannot read existing Raft journal");
        }
        return;
    }

    std::string line;
    bool first_record = true;
    bool genesis_record_seen = false;
    while (std::getline(input, line)) {
        if (input.eof()) {
            persistence_healthy_ = false;
            throw std::runtime_error("Raft journal ends with an incomplete record");
        }
        const auto checksum_separator = line.rfind('|');
        if (checksum_separator == std::string::npos ||
            line.substr(checksum_separator + 1) !=
                raftJournalChecksum(std::string_view(line).substr(0, checksum_separator))) {
            persistence_healthy_ = false;
            throw std::runtime_error("Raft journal checksum validation failed");
        }
        applyJournalPayload(
            std::string_view(line).substr(0, checksum_separator),
            first_record,
            genesis_record_seen);
    }
    if (input.bad()) {
        persistence_healthy_ = false;
        throw std::runtime_error("failed while reading Raft journal");
    }
    if (genesis_binding_ && !genesis_record_seen) {
        persistence_healthy_ = false;
        throw std::runtime_error("Raft journal is missing its genesis binding");
    }
}

bool RaftLog::isPersistenceHealthy() const {
    std::lock_guard<std::timed_mutex> lock(mutex_);
    return persistence_healthy_;
}

std::pair<uint64_t, std::string> RaftLog::getHardState() const {
    std::lock_guard<std::timed_mutex> lock(mutex_);
    return {persisted_term_, persisted_vote_};
}

void RaftLog::validateRecoveredTerms() const {
    std::lock_guard<std::timed_mutex> lock(mutex_);
    uint64_t previous_term = 0;
    for (const auto& [index, entry] : log_) {
        const bool snapshot_conflict = snapshot_index_ != 0 &&
            ((index < snapshot_index_ && entry.term > snapshot_term_) ||
             (index == snapshot_index_ && entry.term != snapshot_term_) ||
             (index > snapshot_index_ && entry.term < snapshot_term_));
        if (entry.term == 0 || entry.term > persisted_term_ ||
            entry.term < previous_term || snapshot_conflict) {
            throw std::runtime_error(
                "Raft recovered log term is invalid at index " + std::to_string(index));
        }
        previous_term = entry.term;
    }
}

void RaftLog::persistHardState(uint64_t term, const std::string& voted_for) {
    std::lock_guard<std::timed_mutex> lock(mutex_);
    if (term < persisted_term_) {
        throw std::runtime_error("Raft hard-state term cannot regress");
    }
    if (term == persisted_term_ && !persisted_vote_.empty() &&
        voted_for != persisted_vote_) {
        throw std::runtime_error("Raft node cannot change its vote within one term");
    }
    if (hasDurableJournal()) {
        appendDurableRecord("H|" + std::to_string(term) + "|" + encodeJournalField(voted_for));
        persisted_hard_state_present_ = true;
    }
    persisted_term_ = term;
    persisted_vote_ = voted_for;
}

void RaftLog::compactJournal() {
    persistJournalState(
        log_, commit_index_, snapshot_index_, snapshot_term_,
        persisted_hard_state_present_, persisted_term_, persisted_vote_);
}

void RaftLog::persistJournalState(
    const std::map<uint64_t, LogEntry>& log,
    uint64_t commit_index,
    uint64_t snapshot_index,
    uint64_t snapshot_term,
    bool hard_state_present,
    uint64_t hard_state_term,
    const std::string& hard_state_vote,
    bool authoritative_snapshot) {
    if (shared_wal_) {
        nlohmann::json checkpoint = {
            {"codec", "themis.raft-checkpoint/v1"},
            {"commit_index", commit_index},
            {"snapshot_index", snapshot_index},
            {"snapshot_term", snapshot_term},
            {"hard_state_present", hard_state_present},
            {"hard_state_term", hard_state_term},
            {"hard_state_vote", hard_state_vote},
            {"authoritative_snapshot", authoritative_snapshot},
            {"entries", nlohmann::json::array()}
        };
        for (const auto& [index, entry] : log) {
            checkpoint["entries"].push_back({
                {"term", entry.term},
                {"index", index},
                {"timestamp_ns", entry.timestamp_ns},
                {"command", encodeJournalField(entry.command)}
            });
        }
        appendDurableRecord(
            "J|" + encodeJournalField(checkpoint.dump()));
        return;
    }
    if (persistence_path_.empty()) {
        return;
    }
    if (!persistence_healthy_) {
        throw std::runtime_error("Raft persistence is unhealthy");
    }

    std::string contents;
    if (genesis_binding_) {
        contents += formatRaftJournalRecord("G|" + *genesis_binding_);
    }
    if (snapshot_index > 0) {
        contents += formatRaftJournalRecord(
            "B|" + std::to_string(snapshot_index) + "|" + std::to_string(snapshot_term));
    }
    if (hard_state_present) {
        contents += formatRaftJournalRecord(
            "H|" + std::to_string(hard_state_term) + "|" +
            encodeJournalField(hard_state_vote));
    }
    for (const auto& [index, entry] : log) {
        contents += formatRaftJournalRecord(
            "E|" + std::to_string(entry.term) + "|" + std::to_string(index) + "|" +
            std::to_string(entry.timestamp_ns) + "|" + encodeJournalField(entry.command));
    }
    if (commit_index > 0) {
        contents += formatRaftJournalRecord("C|" + std::to_string(commit_index));
    }

    const auto temporary_path = std::filesystem::path(
        persistence_path_ + ".compact-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::string write_error;
    if (!writeDurableTemporaryFile(temporary_path, contents, write_error)) {
        std::error_code remove_error;
        std::filesystem::remove(temporary_path, remove_error);
        persistence_healthy_ = false;
        throw std::runtime_error(write_error);
    }

    std::string install_error;
    if (!installDurableSnapshot(temporary_path, persistence_path_, install_error)) {
        std::error_code remove_error;
        std::filesystem::remove(temporary_path, remove_error);
        persistence_healthy_ = false;
        throw std::runtime_error("cannot atomically install Raft journal: " + install_error);
    }
}

/**
 * @brief Append.
 * @param[in] entry Input parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: lock(), getConsensusTimeout(), try_lock_for(), std::to_string(), count(), spdlog::error().
 */
uint64_t RaftLog::append(const LogEntry& entry) {
    // TIMEOUT ENFORCEMENT: Use try_lock_for to prevent indefinite blocking
    // during consensus operations. If timeout expires, throw exception to
    // allow caller to handle consensus abort.
    std::unique_lock<std::timed_mutex> lock(mutex_, std::defer_lock);
    auto timeout = getConsensusTimeout();
    
    if (!lock.try_lock_for(timeout)) {
        std::string error_msg = "RaftLog::append timeout after " + 
                               std::to_string(timeout.count()) + "ms";
        spdlog::error("{}", error_msg);
        throw std::runtime_error(error_msg);
    }
    
    const uint64_t last_index = log_.empty() ? snapshot_index_ : log_.rbegin()->first;
    if (hasDurableJournal() &&
        (entry.index <= snapshot_index_ || entry.index != last_index + 1)) {
        throw std::runtime_error("persistent Raft log append must extend the current tail");
    }
    if (hasDurableJournal()) {
        appendDurableRecord("E|" + std::to_string(entry.term) + "|" +
                            std::to_string(entry.index) + "|" +
                            std::to_string(entry.timestamp_ns) + "|" +
                            encodeJournalField(entry.command));
    }
    log_[entry.index] = entry;
    return entry.index;
}

std::optional<std::pair<LogEntry, uint64_t>> RaftLog::appendProposal(
    uint64_t term, const std::string& command) {
    std::unique_lock<std::timed_mutex> lock(mutex_, std::defer_lock);
    const auto timeout = getConsensusTimeout();
    if (!lock.try_lock_for(timeout)) {
        const auto error_msg = "RaftLog::appendProposal timeout after " +
                               std::to_string(timeout.count()) + "ms";
        spdlog::error("{}", error_msg);
        throw std::runtime_error(error_msg);
    }

    const uint64_t last_index = log_.empty() ? snapshot_index_ : log_.rbegin()->first;
    const uint64_t previous_term = log_.empty() ? snapshot_term_ : log_.rbegin()->second.term;
    if (last_index == std::numeric_limits<uint64_t>::max()) {
        throw std::overflow_error("Raft log index exhausted");
    }

    if (previous_term > term) {
        return std::nullopt;
    }

    LogEntry entry(term, last_index + 1, command);
    if (hasDurableJournal() &&
        (entry.index <= snapshot_index_ || entry.index != last_index + 1)) {
        throw std::runtime_error("persistent Raft log append must extend the current tail");
    }
    if (hasDurableJournal()) {
        appendDurableRecord("E|" + std::to_string(entry.term) + "|" +
                            std::to_string(entry.index) + "|" +
                            std::to_string(entry.timestamp_ns) + "|" +
                            encodeJournalField(entry.command));
    }
    log_[entry.index] = entry;
    return std::make_pair(std::move(entry), previous_term);
}

std::optional<LogEntry> RaftLog::getEntry(uint64_t index) const {
    /**
     * @brief TIMEOUT ENFORCEMENT: Use try_lock_for for consistent timeout behavior
     * @param[in] mutex_ Input parameter.
     * @param[in] defer_lock Input parameter.
     * @return Return value.
     */
    std::unique_lock<std::timed_mutex> lock(mutex_, std::defer_lock);
    auto timeout = getConsensusTimeout();
    
    if (!lock.try_lock_for(timeout)) {
        spdlog::error("RaftLog::getEntry timeout after {}ms retrieving index {}",
                     timeout.count(), index);
        return std::nullopt;
    }
    
    auto it = log_.find(index);
    if (it != log_.end()) {
        return it->second;
    }
    return std::nullopt;
}

std::vector<LogEntry> RaftLog::getEntries(uint64_t start_index, uint64_t end_index) const {
    /**
     * @brief TIMEOUT ENFORCEMENT: Batch read operation with timeout
     * @param[in] mutex_ Input parameter.
     * @param[in] defer_lock Input parameter.
     * @return Return value.
     */
    std::unique_lock<std::timed_mutex> lock(mutex_, std::defer_lock);
    auto timeout = getConsensusTimeout();
    
    if (!lock.try_lock_for(timeout)) {
        spdlog::error("RaftLog::getEntries timeout after {}ms retrieving range [{}, {}]",
                     timeout.count(), start_index, end_index);
        return {};  // Return empty vector on timeout
    }
    
    std::vector<LogEntry> entries;
    
    // FIXED: Add bounds validation to prevent unbounded iteration and data races
    if (start_index > end_index) {
        return entries;  // Invalid range
    }
    
    // Cap iteration to prevent memory exhaustion
    uint64_t max_entries = 10000;
    if (end_index - start_index + 1 > max_entries) {
        end_index = start_index + max_entries - 1;
        spdlog::warn("RaftLog::getEntries range capped at {} entries", max_entries);
    }
    
    for (uint64_t i = start_index; i <= end_index; ++i) {
        auto it = log_.find(i);
        if (it != log_.end()) {
            entries.push_back(it->second);
        } else {
            break;  // Stop at first missing entry
        }
    }
    
    return entries;
}

bool RaftLog::hasEntry(uint64_t index, uint64_t term) const {
    /**
     * @brief TIMEOUT ENFORCEMENT: Consensus query with timeout
     * @param[in] mutex_ Input parameter.
     * @param[in] defer_lock Input parameter.
     * @return Return value.
     */
    std::unique_lock<std::timed_mutex> lock(mutex_, std::defer_lock);
    auto timeout = getConsensusTimeout();
    
    if (!lock.try_lock_for(timeout)) {
        spdlog::error("RaftLog::hasEntry timeout after {}ms checking index={} term={}",
                     timeout.count(), index, term);
        return false;
    }
    
    // Special case: index 0 always matches (no previous entry)
    if (index == 0) {
        return true;
    }

    // If the index is exactly the snapshot boundary, match against snapshot term
    if (index == snapshot_index_) {
        return term == snapshot_term_;
    }
    
    auto it = log_.find(index);
    if (it == log_.end()) {
        return false;
    }
    
    return it->second.term == term;
}

/**
 * @brief Truncate From.
 * @param[in] index Input parameter.
 * @details Calls: lock(), getConsensusTimeout(), try_lock_for(), spdlog::error(), count(), lower_bound(), erase(), end().
 */
void RaftLog::truncateFrom(uint64_t index) {
    // TIMEOUT ENFORCEMENT: Consensus write with timeout
    std::unique_lock<std::timed_mutex> lock(mutex_, std::defer_lock);
    auto timeout = getConsensusTimeout();
    
    if (!lock.try_lock_for(timeout)) {
        spdlog::error("RaftLog::truncateFrom timeout after {}ms truncating from index={}",
                     timeout.count(), index);
        if (hasDurableJournal()) {
            throw std::runtime_error("persistent Raft log truncation timed out");
        }
        return;  // Log truncation timeout - caller should handle
    }
    
    // Erase all entries from index onward
    if (hasDurableJournal()) {
        if (index <= commit_index_) {
            throw std::runtime_error("persistent Raft log cannot truncate committed entries");
        }
        const uint64_t last_index = log_.empty() ? snapshot_index_ : log_.rbegin()->first;
        if (index > last_index + 1) {
            throw std::runtime_error("persistent Raft truncation boundary exceeds the log tail");
        }
        appendDurableRecord("T|" + std::to_string(index));
    }
    auto it = log_.lower_bound(index);
    log_.erase(it, log_.end());
    if (!hasDurableJournal() && commit_index_ >= index) {
        commit_index_ = index > 0 ? index - 1 : 0;
    }
}

/**
 * @brief Set Commit Index.
 * @param[in] index Input parameter.
 * @details Calls: lock(), getConsensusTimeout(), try_lock_for(), spdlog::error(), count(), spdlog::warn(), empty(), rbegin().
 */
void RaftLog::setCommitIndex(uint64_t index) {
    // TIMEOUT ENFORCEMENT: Consensus commit update with timeout
    std::unique_lock<std::timed_mutex> lock(mutex_, std::defer_lock);
    auto timeout = getConsensusTimeout();
    
    if (!lock.try_lock_for(timeout)) {
        spdlog::error("RaftLog::setCommitIndex timeout after {}ms setting index={}",
                     timeout.count(), index);
        if (hasDurableJournal()) {
            throw std::runtime_error("persistent Raft commit update timed out");
        }
        return;
    }
    
    // RLOG-2: Reject attempts to regress or jump past the last appended entry.
    if (index < commit_index_) {
        spdlog::warn("RaftLog::setCommitIndex: rejecting regression from {} to {}",
                     commit_index_, index);
        if (hasDurableJournal()) {
            throw std::runtime_error("persistent Raft commit index cannot regress");
        }
        return;
    }
    const uint64_t last = log_.empty() ? snapshot_index_ : log_.rbegin()->first;
    if (index > last) {
        spdlog::error("RaftLog::setCommitIndex: index {} exceeds last log entry {} – ignored",
                      index, last);
        if (hasDurableJournal()) {
            throw std::runtime_error("persistent Raft commit index exceeds the log tail");
        }
        return;
    }
    if (hasDurableJournal()) {
        appendDurableRecord("C|" + std::to_string(index));
    }
    commit_index_ = index;
}

uint64_t RaftLog::getCommitIndex() const {
    /**
     * @brief TIMEOUT ENFORCEMENT: Fast read with timeout
     * @param[in] mutex_ Input parameter.
     * @param[in] defer_lock Input parameter.
     * @return Return value.
     */
    std::unique_lock<std::timed_mutex> lock(mutex_, std::defer_lock);
    auto timeout = getConsensusTimeout();
    
    if (!lock.try_lock_for(timeout)) {
        spdlog::error("RaftLog::getCommitIndex timeout after {}ms", timeout.count());
        return 0;  // Return 0 on timeout (nothing committed)
    }
    return commit_index_;
}

std::optional<uint64_t> RaftLog::getCommitIndexChecked() const {
    std::unique_lock<std::timed_mutex> lock(mutex_, std::defer_lock);
    const auto timeout = getConsensusTimeout();
    if (!lock.try_lock_for(timeout)) {
        spdlog::error("RaftLog::getCommitIndexChecked timeout after {}ms", timeout.count());
        return std::nullopt;
    }
    return commit_index_;
}

uint64_t RaftLog::getLastLogIndex() const {
    /**
     * @brief TIMEOUT ENFORCEMENT: Fast read with timeout
     * @param[in] mutex_ Input parameter.
     * @param[in] defer_lock Input parameter.
     * @return Return value.
     */
    std::unique_lock<std::timed_mutex> lock(mutex_, std::defer_lock);
    auto timeout = getConsensusTimeout();
    
    if (!lock.try_lock_for(timeout)) {
        spdlog::error("RaftLog::getLastLogIndex timeout after {}ms", timeout.count());
        return snapshot_index_;  // Return snapshot index on timeout
    }
    if (log_.empty()) {
        // RLOG-1: After snapshot compaction the in-memory log is empty but
        // snapshot_index_ marks the last included entry. Return it so that
        // callers (e.g. propose()) compute the correct next log slot.
        return snapshot_index_;
    }
    return log_.rbegin()->first;
}

uint64_t RaftLog::getLastLogTerm() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::timed_mutex> lock(mutex_);
    if (log_.empty()) {
        return snapshot_term_;
    }
    return log_.rbegin()->second.term;
}

size_t RaftLog::size() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::timed_mutex> lock(mutex_);
    return log_.size();
}

size_t RaftLog::estimatedSizeBytes() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::timed_mutex> lock(mutex_);
    // Fixed overhead per entry: two uint64_t (term + index) + one uint64_t (timestamp)
    constexpr size_t kEntryOverhead = sizeof(uint64_t) * 3;
    size_t total = 0;
    for (const auto& [idx, entry] : log_) {
        total += kEntryOverhead + entry.command.size() ;
    }
    return total;
}

/**
 * @brief Compact Up To.
 * @param[in] snapshot_index Input parameter.
 * @param[in] snapshot_term Input parameter.
 * @details Calls: lock(), spdlog::error(), upper_bound(), erase(), begin().
 */
void RaftLog::compactUpTo(uint64_t snapshot_index, uint64_t snapshot_term) {
    std::lock_guard<std::timed_mutex> lock(mutex_);

    // Safety: never compact past committed entries.  The caller must ensure
    // that snapshot_index <= commit_index before invoking this method.
    if (snapshot_index > commit_index_) {
        spdlog::error("RaftLog::compactUpTo: snapshot_index ({}) > commit_index ({}) – "
                      "refusing to compact uncommitted entries",
                      snapshot_index, commit_index_);
        if (hasDurableJournal()) {
            throw std::runtime_error("persistent Raft snapshot exceeds the commit index");
        }
        return;
    }
    if (hasDurableJournal() && snapshot_index < snapshot_index_) {
        throw std::runtime_error("persistent Raft snapshot index cannot regress");
    }
    if (hasDurableJournal()) {
        const auto snapshot_entry = log_.find(snapshot_index);
        const bool has_matching_entry =
            snapshot_index == snapshot_index_ ? snapshot_term == snapshot_term_
            : snapshot_entry != log_.end() && snapshot_entry->second.term == snapshot_term;
        if (!has_matching_entry) {
            throw std::runtime_error("persistent Raft snapshot term does not match the log");
        }
    }

    if (!persistence_path_.empty()) {
        appendDurableRecord("K|" + std::to_string(snapshot_index) + "|" +
                            std::to_string(snapshot_term));
    }

    // Erase all entries at or below snapshot_index
    auto it = log_.upper_bound(snapshot_index);
    log_.erase(log_.begin(), it);

    // Record snapshot anchor so hasEntry() and prevLogIndex checks still work
    snapshot_index_ = snapshot_index;
    snapshot_term_  = snapshot_term;
    // commit_index_ is deliberately NOT advanced here: the caller already
    // verified snapshot_index <= commit_index, so commit_index_ is already
    // correct and we must not move it forward.
    compactJournal();
}

void RaftLog::installSnapshotWithHardState(
    uint64_t snapshot_index,
    uint64_t snapshot_term,
    uint64_t hard_state_term,
    const std::string& hard_state_vote) {
    std::lock_guard<std::timed_mutex> lock(mutex_);

    if (!hasDurableJournal()) {
        throw std::runtime_error(
            "Raft snapshot installation requires a durable journal");
    }
    if (!persistence_healthy_) {
        throw std::runtime_error("Raft snapshot installation requires a healthy journal");
    }
    if (hard_state_term < persisted_term_ ||
        (hard_state_term == persisted_term_ && !persisted_vote_.empty() &&
         hard_state_vote != persisted_vote_)) {
        throw std::runtime_error("Raft snapshot installation contains regressing hard state");
    }
    installSnapshotLocked(
        snapshot_index,
        snapshot_term,
        hard_state_term,
        hard_state_vote,
        true);
}

void RaftLog::installSnapshotLocked(
    uint64_t snapshot_index,
    uint64_t snapshot_term,
    uint64_t hard_state_term,
    const std::string& hard_state_vote,
    bool hard_state_present) {
    if (snapshot_index == 0 || snapshot_term == 0 ||
        snapshot_index < snapshot_index_) {
        throw std::runtime_error("Raft snapshot boundary is empty or regresses");
    }
    if (snapshot_index == snapshot_index_) {
        if (snapshot_term != snapshot_term_) {
            throw std::runtime_error("Raft snapshot term conflicts with the installed anchor");
        }
        if (hard_state_present != persisted_hard_state_present_ ||
            hard_state_term != persisted_term_ ||
            hard_state_vote != persisted_vote_) {
            persistJournalState(
                log_, commit_index_, snapshot_index_, snapshot_term_,
                hard_state_present, hard_state_term, hard_state_vote);
            persisted_hard_state_present_ = hard_state_present;
            persisted_term_ = hard_state_term;
            persisted_vote_ = hard_state_vote;
        }
        return;
    }

    // A later position cannot have a term older than the committed prefix.
    // This is only a necessary consistency check, not proof of shared history.
    if (snapshot_index > commit_index_ && commit_index_ != 0) {
        uint64_t committed_term = snapshot_term_;
        if (commit_index_ != snapshot_index_) {
            const auto committed = log_.find(commit_index_);
            if (committed == log_.end()) {
                throw std::runtime_error(
                    "Raft committed boundary is missing from the retained log");
            }
            committed_term = committed->second.term;
        }
        if (snapshot_term < committed_term) {
            throw std::runtime_error(
                "Raft snapshot term regresses behind the committed boundary");
        }
    }

    const auto boundary = log_.find(snapshot_index);
    const bool matching_boundary =
        boundary != log_.end() && boundary->second.term == snapshot_term;
    if (snapshot_index <= commit_index_ && !matching_boundary) {
        throw std::runtime_error(
            "Raft snapshot conflicts with committed local history");
    }

    std::map<uint64_t, LogEntry> retained_entries;
    if (matching_boundary) {
        retained_entries.insert(log_.upper_bound(snapshot_index), log_.end());
    }
    const uint64_t installed_commit_index =
        matching_boundary ? std::max(commit_index_, snapshot_index) : snapshot_index;

    persistJournalState(
        retained_entries,
        installed_commit_index,
        snapshot_index,
        snapshot_term,
        hard_state_present,
        hard_state_term,
        hard_state_vote,
        !matching_boundary);

    log_.swap(retained_entries);
    commit_index_ = installed_commit_index;
    snapshot_index_ = snapshot_index;
    snapshot_term_ = snapshot_term;
    persisted_hard_state_present_ = hard_state_present;
    persisted_term_ = hard_state_term;
    persisted_vote_ = hard_state_vote;
}

/**
 * @brief Set Snapshot Meta.
 * @param[in] index Input parameter.
 * @param[in] term Input parameter.
 * @details Calls: lock().
 */
void RaftLog::setSnapshotMeta(uint64_t index, uint64_t term) {
    std::lock_guard<std::timed_mutex> lock(mutex_);
    if (hasDurableJournal()) {
        if (index < snapshot_index_ || index > commit_index_ ||
            (index == snapshot_index_ && term != snapshot_term_)) {
            throw std::runtime_error("persistent Raft snapshot boundary is invalid");
        }
        if (index > snapshot_index_) {
            const auto snapshot_entry = log_.find(index);
            if (snapshot_entry == log_.end() || snapshot_entry->second.term != term) {
                throw std::runtime_error("persistent Raft snapshot term does not match the log");
            }
        }
        appendDurableRecord("S|" + std::to_string(index) + "|" +
                            std::to_string(term));
    }
    snapshot_index_ = index;
    snapshot_term_  = term;
}

uint64_t RaftLog::getSnapshotIndex() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::timed_mutex> lock(mutex_);
    return snapshot_index_;
}

uint64_t RaftLog::getSnapshotTerm() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::timed_mutex> lock(mutex_);
    return snapshot_term_;
}

/**
 * @brief Clear.
 * @details Calls: lock().
 */
void RaftLog::clear() {
    std::lock_guard<std::timed_mutex> lock(mutex_);
    if (hasDurableJournal()) {
        throw std::runtime_error("RaftLog::clear is unavailable for persistent journals");
    }
    log_.clear();
    commit_index_ = 0;
    snapshot_index_ = 0;
    snapshot_term_ = 0;
}

// ============================================================================
// RaftSnapshotManager
// ============================================================================

namespace {

/**
 * @brief Sha256 Hex.
 * @param[in] data Input parameter.
 * @param[in] size Input parameter.
 * @return Return value.
 * @details Calls: SHA256(), std::setw(), std::setfill(), str().
 */
std::string sha256Hex(const uint8_t* data, size_t size) {
    unsigned char hash[SHA256_DIGEST_LENGTH];
    if (size == 0) {
        // SHA-256 of empty input is well-defined; use a static 0-length buffer.
        static const uint8_t kEmpty[1] = {0};
        SHA256(kEmpty, 0, hash);
    } else {
        SHA256(data, size, hash);
    }
    std::ostringstream oss = {};
    for (int i = 0; i < SHA256_DIGEST_LENGTH; ++i) {
        oss << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(hash[i]);
    }
    return oss.str();
}

}  // namespace

RaftSnapshotManager::RaftSnapshotManager(const Config& config)
    : config_(config) {
    if (config_.max_snapshots == 0) {
        throw std::invalid_argument("RaftSnapshotManager: max_snapshots must be positive");
    }
    if (config_.max_uncompressed_snapshot_bytes == 0) {
        throw std::invalid_argument(
            "RaftSnapshotManager: max_uncompressed_snapshot_bytes must be positive");
    }
    if (config_.chunk_size_bytes == 0) {
        spdlog::warn("RaftSnapshotManager: chunk_size_bytes=0 is invalid; "
                     "clamping to default 4 MB");
        config_.chunk_size_bytes = kDefaultChunkSizeBytes;
    }
    std::string directory_error;
    if (!createDirectoriesDurably(config_.snapshot_directory, directory_error)) {
        throw std::runtime_error(directory_error);
    }
}

/* static */ std::string RaftSnapshotManager::computeChecksum(const uint8_t* data, size_t size) {
    return sha256Hex(data, size);
}

std::string RaftSnapshotManager::snapshotPath(uint64_t snapshot_index) const {
    return config_.snapshot_directory + "/raft_snapshot_" +
           std::to_string(snapshot_index) + ".bin";
}

bool RaftSnapshotManager::shouldCompact(const RaftLog& log) const {
    return log.estimatedSizeBytes() >= config_.compaction_threshold_bytes;
}

/**
 * @brief Create And Install.
 * @param[in,out] log Input/output parameter.
 * @param[in] snapshot_index Input parameter.
 * @param[in] snapshot_term Input parameter.
 * @param[in] state_data Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), spdlog::error(), getCommitIndex(), getEntry(), getSnapshotIndex(), getSnapshotTerm(), empty(), spdlog::warn().
 */
bool RaftSnapshotManager::createAndInstall(RaftLog& log,
                                            uint64_t snapshot_index,
                                            uint64_t snapshot_term,
                                            const std::vector<uint8_t>& state_data) {
    return createAndInstall(log, snapshot_index, snapshot_term, state_data, {});
}

bool RaftSnapshotManager::createAndInstall(
    RaftLog& log,
    uint64_t snapshot_index,
    uint64_t snapshot_term,
    const std::vector<uint8_t>& state_data,
    const RaftSnapshotExtensions& extensions) {
    return createAndInstallImpl(
        log, snapshot_index, snapshot_term, state_data, extensions,
        [&log, snapshot_index, snapshot_term] {
            log.compactUpTo(snapshot_index, snapshot_term);
        });
}

bool RaftSnapshotManager::createAndInstall(RaftState& state,
                                            uint64_t snapshot_index,
                                            uint64_t snapshot_term,
                                            const std::vector<uint8_t>& state_data) {
    return createAndInstall(state, snapshot_index, snapshot_term, state_data, {});
}

bool RaftSnapshotManager::createAndInstall(
    RaftState& state,
    uint64_t snapshot_index,
    uint64_t snapshot_term,
    const std::vector<uint8_t>& state_data,
    const RaftSnapshotExtensions& extensions) {
    return createAndInstallImpl(
        state.getLog(), snapshot_index, snapshot_term, state_data, extensions,
        [&state, snapshot_index, snapshot_term] {
            state.compactLogForSnapshot(snapshot_index, snapshot_term);
        });
}

bool RaftSnapshotManager::createAndInstallImpl(
    const RaftLog& log,
    uint64_t snapshot_index,
    uint64_t snapshot_term,
    const std::vector<uint8_t>& state_data,
    const RaftSnapshotExtensions& extensions,
    const std::function<void()>& compact_log) {
    std::lock_guard<std::mutex> lock(mutex_);

    try {
        // 1. Validate preconditions
        if (snapshot_index == 0) {
            spdlog::error("RaftSnapshotManager: snapshot_index must be > 0");
            return false;
        }
        // Compaction must only cover committed entries; refuse if the caller
        // attempts to snapshot beyond what has been committed.
        if (snapshot_index > log.getCommitIndex()) {
            spdlog::error("RaftSnapshotManager: snapshot_index ({}) > commit_index ({}) – "
                          "refusing to snapshot uncommitted entries",
                          snapshot_index, log.getCommitIndex());
            return false;
        }
        // The snapshot_term must match the term of the entry at snapshot_index
        // (or the existing snapshot anchor if the entry was already compacted).
        if (auto entry = log.getEntry(snapshot_index)) {
            if (entry->term != snapshot_term) {
                spdlog::error("RaftSnapshotManager: snapshot_term ({}) does not match "
                              "log[{}].term ({}) – Raft safety violation",
                              snapshot_term, snapshot_index, entry->term);
                return false;
            }
        } else {
            if (log.getSnapshotIndex() != snapshot_index ||
                log.getSnapshotTerm() != snapshot_term) {
                spdlog::error("RaftSnapshotManager: snapshot boundary ({}, {}) does not "
                              "match a retained entry or the existing anchor ({}, {})",
                              snapshot_index, snapshot_term,
                              log.getSnapshotIndex(), log.getSnapshotTerm());
                return false;
            }
        }
        if (state_data.empty()) {
            spdlog::warn("RaftSnapshotManager: creating snapshot with empty state data");
        }
        if (state_data.size() > config_.max_uncompressed_snapshot_bytes) {
            spdlog::error(
                "RaftSnapshotManager: snapshot payload exceeds configured "
                "decompressed size limit ({} > {})",
                state_data.size(), config_.max_uncompressed_snapshot_bytes);
            return false;
        }
        if (extensions.size() > kMaxSnapshotExtensions) {
            spdlog::error("RaftSnapshotManager: too many snapshot extensions ({})",
                          extensions.size());
            return false;
        }
        for (const auto& [name, payload] : extensions) {
            if (name.empty() || name.size() > kMaxSnapshotExtensionNameBytes ||
                name.find('\0') != std::string::npos ||
                name.size() > std::numeric_limits<uint32_t>::max() ||
                payload.size() >
                    static_cast<size_t>(std::numeric_limits<std::streamsize>::max())) {
                spdlog::error("RaftSnapshotManager: invalid snapshot extension name or size");
                return false;
            }
        }

        // 2. Compute checksum of raw (pre-compression) state data
        const std::string checksum = computeChecksum(state_data.data(),state_data.size());

        const std::string path = snapshotPath(snapshot_index);
        if (std::filesystem::exists(path)) {
            const auto existing = loadSnapshotLocked(snapshot_index);
            if (!existing || existing->snapshot_index != snapshot_index ||
                existing->snapshot_term != snapshot_term ||
                existing->uncompressed_size != state_data.size() ||
                existing->checksum != checksum || existing->extensions != extensions) {
                spdlog::error("RaftSnapshotManager: conflicting or invalid snapshot {} already exists",
                              snapshot_index);
                return false;
            }
            compact_log();
            cleanupOldSnapshots(snapshot_index);
            return true;
        }

        // 3. Compress with ZSTD level 3
        auto compressed = themis::utils::zstd_compress(state_data, config_.compression_level);
        if (compressed.empty() && !state_data.empty()) {
            spdlog::error("RaftSnapshotManager: ZSTD compression failed for snapshot {}",
                          snapshot_index);
            return false;
        }

        // 4. Build a versioned binary layout. The application payload remains
        //    independently compressed; extensions are stored as checked blocks.
        const uint32_t checksum_len = static_cast<uint32_t>(checksum.size());
        const uint64_t uncompressed_size = state_data.size();
        const uint64_t ts = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count());

        const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto staging_path =
            std::filesystem::path(config_.snapshot_directory) /
            (".local-" + std::to_string(snapshot_index) + "-" + std::to_string(nonce));
        std::error_code staging_error;
        if (!std::filesystem::create_directory(staging_path, staging_error)) {
            spdlog::error("RaftSnapshotManager: cannot create local staging directory: {}",
                          staging_error ? staging_error.message() : "already exists");
            return false;
        }
        SnapshotStaging staging{staging_path, staging_path / "snapshot.tmp"};
        const auto temp_path = staging.file.string();
        const bool has_extensions = !extensions.empty();

        std::ofstream file(temp_path, std::ios::binary | std::ios::trunc);
        if (!file.is_open()) {
            spdlog::error("RaftSnapshotManager: cannot open {} for writing", temp_path);
            return false;
        }

        auto write64 = [&](uint64_t v) -> bool {
            file.write(reinterpret_cast<const char*>(&v), sizeof(v));
            return file.good();
        };
        auto write32 = [&](uint32_t v) -> bool {
            file.write(reinterpret_cast<const char*>(&v), sizeof(v));
            return file.good();
        };

        if (has_extensions) {
            file.write(kSnapshotV2Magic.data(),
                       static_cast<std::streamsize>(kSnapshotV2Magic.size()));
        }
        if (!file.good() ||
            !write64(snapshot_index) ||
            !write64(snapshot_term) ||
            !write64(uncompressed_size) ||
            !write64(ts) ||
            !write32(checksum_len) ||
            (has_extensions &&
             !write32(static_cast<uint32_t>(extensions.size())))) {
            spdlog::error("RaftSnapshotManager: header write failed for {}", temp_path);
            file.close();
            std::error_code ec = {};
            std::filesystem::remove(temp_path, ec);
            return false;
        }

        for (const auto& [name, payload] : extensions) {
            const auto extension_checksum =
                computeChecksum(payload.data(), payload.size());
            if (!write32(static_cast<uint32_t>(name.size())) ||
                !write64(static_cast<uint64_t>(payload.size())) ||
                !write32(kSnapshotChecksumBytes)) {
                spdlog::error("RaftSnapshotManager: extension header write failed for {}",
                              temp_path);
                file.close();
                std::error_code ec = {};
                std::filesystem::remove(temp_path, ec);
                return false;
            }
            file.write(name.data(), static_cast<std::streamsize>(name.size()));
            file.write(extension_checksum.data(),
                       static_cast<std::streamsize>(extension_checksum.size()));
            if (!payload.empty()) {
                file.write(reinterpret_cast<const char*>(payload.data()),
                           static_cast<std::streamsize>(payload.size()));
            }
            if (!file.good()) {
                spdlog::error("RaftSnapshotManager: extension write failed for {}",
                              temp_path);
                file.close();
                std::error_code ec = {};
                std::filesystem::remove(temp_path, ec);
                return false;
            }
        }

        file.write(checksum.data(), static_cast<std::streamsize>(checksum_len));
        if (!file.good()) {
            spdlog::error("RaftSnapshotManager: checksum write failed for {}", temp_path);
            file.close();
            std::error_code ec = {};
            std::filesystem::remove(temp_path, ec);
            return false;
        }

        if (!compressed.empty()) {
            file.write(reinterpret_cast<const char*>(compressed.data()),
                       static_cast<std::streamsize>(compressed.size()));
            if (!file.good()) {
                spdlog::error("RaftSnapshotManager: payload write failed for {}", temp_path);
                file.close();
                std::error_code ec = {};
                std::filesystem::remove(temp_path, ec);
                return false;
            }
        }

        file.flush();
        if (!file.good()) {
            spdlog::error("RaftSnapshotManager: flush failed for {}", temp_path);
            file.close();
            std::error_code ec = {};
            std::filesystem::remove(temp_path, ec);
            return false;
        }
        file.close();
        if (file.fail()) {
            spdlog::error("RaftSnapshotManager: close failed for {}", temp_path);
            std::error_code ec = {};
            std::filesystem::remove(temp_path, ec);
            return false;
        }

        std::string install_error;
        if (!installDurableSnapshot(temp_path, path, install_error, false)) {
            spdlog::error("RaftSnapshotManager: durable install failed {} -> {}: {}",
                          temp_path, path, install_error);
            std::error_code ec = {};
            std::filesystem::remove(temp_path, ec);
            return false;
        }

        const double ratio = uncompressed_size > 0
            ? static_cast<double>(uncompressed_size) / std::max<size_t>(1,compressed.size())
            : 1.0;

        spdlog::info("RaftSnapshotManager: created snapshot index={} term={} "
                     "uncompressed={}B compressed={}B ratio={:.2f}x path={}",
                     snapshot_index, snapshot_term,
                     uncompressed_size,compressed.size(), ratio, path);

        // 5. Compact the Raft log and, when available, synchronize RaftState metadata.
        compact_log();

        // 6. Remove old snapshots beyond retention limit
        cleanupOldSnapshots(snapshot_index);

        return true;

    } catch (const std::exception& e) {
        spdlog::error("RaftSnapshotManager: exception creating snapshot: {}", e.what());
        return false;
    }
}

std::optional<RaftSnapshot> RaftSnapshotManager::loadSnapshot(uint64_t snapshot_index) const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    return loadSnapshotLocked(snapshot_index);
}

std::optional<RaftSnapshot> RaftSnapshotManager::loadSnapshotLocked(
    uint64_t snapshot_index) const {
    std::string path = snapshotPath(snapshot_index);
    if (!std::filesystem::exists(path)) {
        return std::nullopt;
    }

    try {
        // Minimum valid file: 4×8B (index/term/uncompressed_size/timestamp) + 4B (checksum_len)
        constexpr size_t kMinHeaderBytes = 4 * sizeof(uint64_t) + sizeof(uint32_t);
        // Maximum checksum length we will accept (SHA-256 hex is exactly 64 chars)
        constexpr uint32_t kExpectedChecksumLen = 64;

        const size_t file_size = std::filesystem::file_size(path);
        if (file_size < kMinHeaderBytes) {
            spdlog::error("RaftSnapshotManager: snapshot file too small ({} bytes): {}",
                          file_size, path);
            return std::nullopt;
        }

        /**
         * @brief File.
         * @param[in] path Input parameter.
         * @param[in] binary Input parameter.
         * @return Return value.
         */
        std::ifstream file(path, std::ios::binary);
        if (!file.is_open()) {
            spdlog::error("RaftSnapshotManager: cannot open {} for reading", path);
            return std::nullopt;
        }

        // Helper lambdas that check stream state after every read
        auto read64 = [&](const char* field) -> std::optional<uint64_t> {
            uint64_t v = 0;
            file.read(reinterpret_cast<char*>(&v), sizeof(v));
            if (!file.good() || file.gcount() != static_cast<std::streamsize>(sizeof(v))) {
                spdlog::error("RaftSnapshotManager: failed to read {} from {}", field, path);
                return std::nullopt;
            }
            return v;
        };
        auto read32 = [&](const char* field) -> std::optional<uint32_t> {
            uint32_t v = 0;
            file.read(reinterpret_cast<char*>(&v), sizeof(v));
            if (!file.good() || file.gcount() != static_cast<std::streamsize>(sizeof(v))) {
                spdlog::error("RaftSnapshotManager: failed to read {} from {}", field, path);
                return std::nullopt;
            }
            return v;
        };

        RaftSnapshot snap;
        std::array<char, kSnapshotV2Magic.size()> magic{};
        file.read(magic.data(), static_cast<std::streamsize>(magic.size()));
        const bool is_v2 = file.gcount() == static_cast<std::streamsize>(magic.size()) &&
                           magic == kSnapshotV2Magic;
        if (!is_v2) {
            file.clear();
            file.seekg(0, std::ios::beg);
            if (!file.good()) {
                spdlog::error("RaftSnapshotManager: cannot rewind snapshot {}", path);
                return std::nullopt;
            }
        }

        auto idx = read64("snapshot_index");  if (!idx) return std::nullopt;
        snap.snapshot_index = *idx;

        auto term = read64("snapshot_term");  if (!term) return std::nullopt;
        snap.snapshot_term = *term;

        auto usize = read64("uncompressed_size"); if (!usize) return std::nullopt;
        snap.uncompressed_size = *usize;
        if (snap.uncompressed_size > config_.max_uncompressed_snapshot_bytes) {
            spdlog::error(
                "RaftSnapshotManager: snapshot {} exceeds configured "
                "decompressed size limit ({} > {})",
                snapshot_index, snap.uncompressed_size,
                config_.max_uncompressed_snapshot_bytes);
            return std::nullopt;
        }

        auto ts = read64("timestamp");  if (!ts) return std::nullopt;
        snap.timestamp = *ts;

        auto clen = read32("checksum_len"); if (!clen) return std::nullopt;
        const uint32_t checksum_len = *clen;
        uint32_t extension_count = 0;
        if (is_v2) {
            auto count = read32("extension_count");
            if (!count || *count > kMaxSnapshotExtensions) {
                spdlog::error("RaftSnapshotManager: invalid extension count in {}",
                              path);
                return std::nullopt;
            }
            extension_count = *count;
        }

        // Enforce expected checksum length to prevent large allocations from
        // a corrupt or malicious file.
        if (checksum_len != kExpectedChecksumLen) {
            spdlog::error("RaftSnapshotManager: unexpected checksum_len {} (expected {}) in {}",
                          checksum_len, kExpectedChecksumLen, path);
            return std::nullopt;
        }
        // Verify the file contains enough bytes for the checksum + any data
        if (is_v2) {
            for (uint32_t extension_index = 0;
                 extension_index < extension_count; ++extension_index) {
                const auto name_length = read32("extension_name_length");
                const auto data_length = read64("extension_data_length");
                const auto extension_checksum_length =
                    read32("extension_checksum_length");
                if (!name_length || *name_length == 0 ||
                    *name_length > kMaxSnapshotExtensionNameBytes ||
                    !data_length || !extension_checksum_length ||
                    *extension_checksum_length != kSnapshotChecksumBytes) {
                    spdlog::error("RaftSnapshotManager: invalid extension header in {}",
                                  path);
                    return std::nullopt;
                }

                const auto position = file.tellg();
                if (position < 0 ||
                    static_cast<uint64_t>(position) > file_size) {
                    spdlog::error("RaftSnapshotManager: invalid extension offset in {}",
                                  path);
                    return std::nullopt;
                }
                const auto remaining =
                    file_size - static_cast<size_t>(position);
                const auto fixed_bytes =
                    static_cast<size_t>(*name_length) + kSnapshotChecksumBytes;
                if (fixed_bytes > remaining ||
                    *data_length > remaining - fixed_bytes ||
                    *data_length >
                        std::numeric_limits<size_t>::max() ||
                    *data_length >
                        static_cast<uint64_t>(
                            std::numeric_limits<std::streamsize>::max())) {
                    spdlog::error("RaftSnapshotManager: truncated or oversized extension in {}",
                                  path);
                    return std::nullopt;
                }

                std::string name(*name_length, '\0');
                file.read(name.data(), static_cast<std::streamsize>(name.size()));
                if (!file.good() ||
                    file.gcount() != static_cast<std::streamsize>(name.size()) ||
                    name.find('\0') != std::string::npos) {
                    spdlog::error("RaftSnapshotManager: invalid extension name in {}",
                                  path);
                    return std::nullopt;
                }

                std::string expected_extension_checksum(kSnapshotChecksumBytes, '\0');
                file.read(expected_extension_checksum.data(),
                          static_cast<std::streamsize>(
                              expected_extension_checksum.size()));
                if (!file.good() ||
                    file.gcount() != static_cast<std::streamsize>(
                                         expected_extension_checksum.size())) {
                    spdlog::error("RaftSnapshotManager: truncated extension checksum in {}",
                                  path);
                    return std::nullopt;
                }

                std::vector<uint8_t> extension_data(
                    static_cast<size_t>(*data_length));
                if (!extension_data.empty()) {
                    file.read(reinterpret_cast<char*>(extension_data.data()),
                              static_cast<std::streamsize>(extension_data.size()));
                    if (!file.good() ||
                        file.gcount() != static_cast<std::streamsize>(
                                             extension_data.size())) {
                        spdlog::error("RaftSnapshotManager: truncated extension data in {}",
                                      path);
                        return std::nullopt;
                    }
                }
                const auto actual_extension_checksum =
                    computeChecksum(extension_data.data(), extension_data.size());
                if (actual_extension_checksum != expected_extension_checksum ||
                    !snap.extensions.emplace(std::move(name),
                                             std::move(extension_data)).second) {
                    spdlog::error("RaftSnapshotManager: extension checksum mismatch or duplicate name in {}",
                                  path);
                    return std::nullopt;
                }
            }
        }

        const auto checksum_position = file.tellg();
        if (checksum_position < 0 ||
            static_cast<uint64_t>(checksum_position) > file_size ||
            file_size - static_cast<size_t>(checksum_position) < checksum_len) {
            spdlog::error("RaftSnapshotManager: file too small for checksum in {}", path);
            return std::nullopt;
        }
        snap.checksum.resize(checksum_len);
        file.read(snap.checksum.data(), static_cast<std::streamsize>(checksum_len));
        if (!file.good() || file.gcount() != static_cast<std::streamsize>(checksum_len)) {
            spdlog::error("RaftSnapshotManager: failed to read checksum from {}", path);
            return std::nullopt;
        }

        // Read remaining bytes as compressed data
        const std::streampos data_start = file.tellg();
        file.seekg(0, std::ios::end);
        const std::streampos data_end = file.tellg();
        const size_t data_size = static_cast<size_t>(data_end - data_start);
        file.seekg(data_start);

        snap.data.resize(data_size);
        if (data_size > 0) {
            file.read(reinterpret_cast<char*>(snap.data.data()),
                      static_cast<std::streamsize>(data_size));
            if (file.gcount() != static_cast<std::streamsize>(data_size)) {
                spdlog::error("RaftSnapshotManager: truncated data read from {}", path);
                return std::nullopt;
            }
        }
        file.close();

        // Verify even empty payloads so a malformed zero-byte file cannot bypass
        // the size and application-state checksum contract.
        auto decompressed_result = themis::utils::zstd_decompress_safe(
            snap.data, config_.max_uncompressed_snapshot_bytes);
        if (!decompressed_result) {
            spdlog::error("RaftSnapshotManager: decompression failed for snapshot {}",
                          snapshot_index);
            return std::nullopt;
        }
        auto& decompressed = *decompressed_result;
        if (decompressed.size() != snap.uncompressed_size) {
            spdlog::error("RaftSnapshotManager: decompressed size mismatch for snapshot {}: "
                          "expected {} got {}",
                          snapshot_index, snap.uncompressed_size,decompressed.size());
            return std::nullopt;
        }
        const std::string actual_checksum =
            computeChecksum(decompressed.data(),decompressed.size());
        if (actual_checksum != snap.checksum) {
            spdlog::error("RaftSnapshotManager: checksum mismatch for snapshot {} "
                          "(expected={} actual={})",
                          snapshot_index, snap.checksum, actual_checksum);
            return std::nullopt;
        }

        return snap;

    } catch (const std::exception& e) {
        spdlog::error("RaftSnapshotManager: exception loading snapshot {}: {}",
                      snapshot_index, e.what());
        return std::nullopt;
    }
}

std::optional<RaftSnapshot> RaftSnapshotManager::loadLatestSnapshot() const {
    auto snapshots = listSnapshots();
    if (snapshots.empty()) {
        return std::nullopt;
    }
    return loadSnapshot(snapshots.front());
}

std::vector<uint64_t> RaftSnapshotManager::listSnapshots() const {
    std::vector<uint64_t> ids;
    try {
        if (!std::filesystem::exists(config_.snapshot_directory)) {
            return ids;
        }
        for (const auto& entry :
             std::filesystem::directory_iterator(config_.snapshot_directory)) {
            if (!entry.is_regular_file()) {
              continue;
            }
            const std::string name = entry.path().filename().string();
            // Format: raft_snapshot_<index>.bin
            if (name.rfind("raft_snapshot_", 0) == 0 && name.ends_with(".bin")) {
                const std::string id_str = name.substr(14, name.size() - 18);
                try {
                    ids.push_back(std::stoull(id_str));
                } catch (const std::invalid_argument&) {
                    continue;
                } catch (const std::out_of_range&) {
                    continue;
                }
            }
        }
        std::sort(ids.begin(), ids.end(), std::greater<uint64_t>());
    } catch (const std::exception& e) {
        spdlog::error("RaftSnapshotManager: listSnapshots error: {}", e.what());
    }
    return ids;
}

size_t RaftSnapshotManager::getChunkCount(uint64_t snapshot_index) const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);

    std::string path = snapshotPath(snapshot_index);
    if (!std::filesystem::exists(path)) {
        return 0;
    }
    const size_t file_size = std::filesystem::file_size(path);
    if (file_size == 0) {
        return 0;
    }
    return (file_size + config_.chunk_size_bytes - 1) / config_.chunk_size_bytes;
}

std::optional<RaftSnapshotChunk> RaftSnapshotManager::getChunk(uint64_t snapshot_index,
                                                                 uint64_t chunk_index) const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);

    std::string path = snapshotPath(snapshot_index);
    if (!std::filesystem::exists(path)) {
        return std::nullopt;
    }

    try {
        const size_t file_size = std::filesystem::file_size(path);
        if (file_size == 0) {
            return std::nullopt;
        }

        const size_t total_chunks =
            (file_size + config_.chunk_size_bytes - 1) / config_.chunk_size_bytes;
        if (chunk_index >= total_chunks) {
            return std::nullopt;
        }

        const size_t offset = chunk_index * config_.chunk_size_bytes;
        const size_t length = std::min(config_.chunk_size_bytes, file_size - offset);

        /**
         * @brief File.
         * @param[in] path Input parameter.
         * @param[in] binary Input parameter.
         * @return Return value.
         */
        std::ifstream file(path, std::ios::binary);
        if (!file.is_open()) {
            return std::nullopt;
        }
        file.seekg(static_cast<std::streamoff>(offset));
        if (!file.good()) {
            return std::nullopt;
        }

        RaftSnapshotChunk chunk;
        chunk.snapshot_index = snapshot_index;
        chunk.chunk_index    = chunk_index;
        chunk.total_chunks   = total_chunks;
        chunk.last_chunk     = (chunk_index + 1 == total_chunks);
        chunk.data.resize(length);
        file.read(reinterpret_cast<char*>(chunk.data.data()),
                  static_cast<std::streamsize>(length));
        if (!file.good() || file.gcount() != static_cast<std::streamsize>(length)) {
            return std::nullopt;
        }
        file.close();

        chunk.checksum = computeChecksum(chunk.data.data(),chunk.data.size());
        return chunk;

    } catch (const std::exception& e) {
        spdlog::error("RaftSnapshotManager: getChunk error snapshot={} chunk={}: {}",
                      snapshot_index, chunk_index, e.what());
        return std::nullopt;
    }
}

bool RaftSnapshotManager::installTransferredSnapshot(
    uint64_t expected_index,
    uint64_t expected_term,
    const std::vector<uint8_t>& snapshot_file) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::filesystem::path staging_directory;
    const auto cleanup_staging = [&staging_directory, expected_index]() {
        if (staging_directory.empty()) {
            return;
        }
        std::error_code cleanup_error;
        std::filesystem::remove_all(staging_directory, cleanup_error);
        if (cleanup_error) {
            spdlog::warn("RaftSnapshotManager: cannot clean staging directory for "
                         "snapshot {}: {}",
                         expected_index, cleanup_error.message());
        }
    };

    try {
        if (expected_index == 0 || expected_term == 0 ||
            snapshot_file.empty() ||
            snapshot_file.size() > config_.max_transfer_bytes ||
            snapshot_file.size() >
                static_cast<size_t>(std::numeric_limits<std::streamsize>::max())) {
            spdlog::warn("RaftSnapshotManager: invalid transferred snapshot metadata or size");
            return false;
        }

        const auto transfer_nonce =
            std::chrono::steady_clock::now().time_since_epoch().count();
        auto candidate_directory =
            std::filesystem::path(config_.snapshot_directory) /
            (".incoming-" + std::to_string(expected_index) + "-" +
             std::to_string(transfer_nonce));
        std::error_code create_error;
        if (!std::filesystem::create_directory(candidate_directory, create_error)) {
            spdlog::error("RaftSnapshotManager: cannot create staging directory for "
                          "snapshot {}: {}",
                          expected_index,
                          create_error ? create_error.message() : "already exists");
            return false;
        }
        staging_directory.swap(candidate_directory);
        const auto staging_path =
            staging_directory /
            ("raft_snapshot_" + std::to_string(expected_index) + ".bin");
        const std::string_view file_contents(
            reinterpret_cast<const char*>(snapshot_file.data()),
            snapshot_file.size());
        std::string write_error;
        if (!writeDurableTemporaryFile(staging_path, file_contents, write_error)) {
            spdlog::error("RaftSnapshotManager: cannot stage transferred snapshot {}: {}",
                          expected_index, write_error);
            cleanup_staging();
            return false;
        }

        Config verifier_config;
        verifier_config.snapshot_directory = staging_directory.string();
        verifier_config.max_transfer_bytes = config_.max_transfer_bytes;
        verifier_config.max_uncompressed_snapshot_bytes =
            config_.max_uncompressed_snapshot_bytes;
        RaftSnapshotManager verifier(verifier_config);
        const auto verified_snapshot = verifier.loadSnapshot(expected_index);
        if (!verified_snapshot ||
            verified_snapshot->snapshot_index != expected_index ||
            verified_snapshot->snapshot_term != expected_term) {
            spdlog::warn("RaftSnapshotManager: transferred snapshot {} failed format, "
                         "checksum, or boundary validation",
                         expected_index);
            cleanup_staging();
            return false;
        }

        const auto destination_path = std::filesystem::path(snapshotPath(expected_index));
        if (std::filesystem::exists(destination_path)) {
            const auto existing_size = std::filesystem::file_size(destination_path);
            if (existing_size != snapshot_file.size()) {
                spdlog::warn("RaftSnapshotManager: conflicting transferred snapshot {} "
                             "already exists with a different size",
                             expected_index);
                cleanup_staging();
                return false;
            }

            std::ifstream existing_file(destination_path, std::ios::binary);
            if (!existing_file.is_open()) {
                spdlog::error("RaftSnapshotManager: cannot open existing snapshot {}",
                              expected_index);
                cleanup_staging();
                return false;
            }
            std::array<uint8_t, 64 * 1024> buffer{};
            size_t offset = 0;
            while (offset < snapshot_file.size()) {
                const auto bytes_to_read =
                    std::min(buffer.size(), snapshot_file.size() - offset);
                existing_file.read(
                    reinterpret_cast<char*>(buffer.data()),
                    static_cast<std::streamsize>(bytes_to_read));
                if (existing_file.gcount() !=
                        static_cast<std::streamsize>(bytes_to_read) ||
                    std::memcmp(buffer.data(), snapshot_file.data() + offset,
                                bytes_to_read) != 0) {
                spdlog::warn("RaftSnapshotManager: conflicting transferred snapshot {} "
                             "does not match the existing file",
                             expected_index);
                    cleanup_staging();
                    return false;
                }
                offset += bytes_to_read;
            }
            spdlog::info("RaftSnapshotManager: transferred snapshot {} already installed",
                     expected_index);
            cleanup_staging();
            return true;
        }

        std::string install_error;
        if (!installDurableSnapshot(
                staging_path, destination_path, install_error, false)) {
            spdlog::error("RaftSnapshotManager: cannot install transferred snapshot {}: {}",
                          expected_index, install_error);
            cleanup_staging();
            return false;
        }
        cleanup_staging();
        return true;
    } catch (const std::exception& error) {
        cleanup_staging();
        spdlog::error("RaftSnapshotManager: transferred snapshot {} failed: {}",
                      expected_index, error.what());
        return false;
    }
}

bool RaftSnapshotManager::installTransferredSnapshot(
    uint64_t expected_index,
    uint64_t expected_term,
    const std::vector<RaftSnapshotChunk>& chunks) {
    if (expected_index == 0 || expected_term == 0 || chunks.empty() ||
        chunks.size() > config_.max_transfer_bytes) {
        return false;
    }

    size_t total_bytes = 0;
    const auto expected_chunk_count = static_cast<uint64_t>(chunks.size());

    for (size_t position = 0; position < chunks.size(); ++position) {
        const auto& chunk = chunks[position];
        if (chunk.snapshot_index != expected_index ||
            chunk.chunk_index != position ||
            chunk.total_chunks != expected_chunk_count ||
            chunk.last_chunk != (position + 1 == chunks.size()) ||
            chunk.data.empty() ||
            chunk.data.size() > config_.max_transfer_bytes - total_bytes ||
            chunk.checksum != computeChecksum(chunk.data.data(), chunk.data.size())) {
            return false;
        }

        total_bytes += chunk.data.size();
    }

    std::vector<uint8_t> snapshot_file;
    snapshot_file.reserve(total_bytes);
    for (const auto& chunk : chunks) {
        snapshot_file.insert(
            snapshot_file.end(), chunk.data.begin(), chunk.data.end());
    }

    return installTransferredSnapshot(
        expected_index, expected_term, snapshot_file);
}

/**
 * @brief Cleanup Old Snapshots.
 * @details Calls: std::filesystem::exists(), std::filesystem::directory_iterator(), is_regular_file(), path(), filename(), string(), rfind(), ends_with().
 */
void RaftSnapshotManager::cleanupOldSnapshots(uint64_t installed_index) {
    // NOTE: called with mutex_ held
    try {
        // Build list without taking the lock again (already held by caller)
        std::vector<uint64_t> ids = {};

        if (std::filesystem::exists(config_.snapshot_directory)) {
            for (const auto& entry :
                 std::filesystem::directory_iterator(config_.snapshot_directory)) {
                if (!entry.is_regular_file()) {
                  continue;
                }
                const std::string name = entry.path().filename().string();
                if (name.rfind("raft_snapshot_", 0) == 0 && name.ends_with(".bin")) {
                    const std::string id_str = name.substr(14, name.size() - 18);
                    try {
                        ids.push_back(std::stoull(id_str));
                    } catch (const std::invalid_argument&) {
                        continue;
                    } catch (const std::out_of_range&) {
                        continue;
                    }
                }
            }
        }
        std::sort(ids.begin(), ids.end(), std::greater<uint64_t>());
        size_t retained = 1;
        for (const auto id : ids) {
            if (id == installed_index) {
                continue;
            }
            if (id > installed_index || retained < config_.max_snapshots) {
                ++retained;
                continue;
            }
            const std::string p = snapshotPath(id);
            std::filesystem::remove(p);
            spdlog::info("RaftSnapshotManager: removed old snapshot {}", id);
        }
    } catch (const std::exception& e) {
        spdlog::error("RaftSnapshotManager: cleanupOldSnapshots error: {}", e.what());
    }
}

}  // namespace sharding
}  // namespace themisdb
