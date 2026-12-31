/**
 * @file audit_logger.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "utils/audit_logger.h"
#include "utils/hash_util.h"
#include <iostream>
#include <stdexcept>
#include "utils/error_contracts.h"
#include "utils/logger.h"
#include "utils/error_contracts.h"
#include "utils/error_registry.h"
#include <fmt/format.h>

#include <filesystem>
#include <iostream>
#include <openssl/sha.h>
#include <sstream>
#include <iostream>
#include <iomanip>
#include <cmath>
#include <algorithm>
#include <array>
#include <curl/curl.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace {

#ifndef _WIN32
struct FdGuard {
    explicit FdGuard(int fd) noexcept : fd_(fd) {}
    ~FdGuard() noexcept { if (fd_ >= 0) ::close(fd_); }
    FdGuard(const FdGuard&) = delete;
    FdGuard& operator=(const FdGuard&) = delete;
    int fd_;
};

inline void flushFdToDisk(int fd) {
#if defined(__APPLE__)
    if (::fsync(fd) != 0) {
        throw std::runtime_error("AuditLogger: fsync failed");
    }
#else
    if (::fdatasync(fd) != 0) {
        throw std::runtime_error("AuditLogger: fdatasync failed");
    }
#endif
}
#endif

void syncFileToDisk(const std::string& path) {
#ifdef _WIN32
    HANDLE handle = CreateFileA(
        path.c_str(), GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        throw std::runtime_error("Unable to open audit file for durability sync");
    }
    const bool synced = FlushFileBuffers(handle) != FALSE;
    CloseHandle(handle);
    if (!synced) {
        throw std::runtime_error("Audit durability sync failed");
    }
#else
    const int fd = ::open(path.c_str(), O_RDWR | O_APPEND | O_CREAT, 0600);
    if (fd < 0) {
        throw std::runtime_error("Unable to open audit file for durability sync");
    }
    FdGuard guard(fd);
#if defined(__APPLE__)
    if (::fsync(guard.fd_) != 0) {
#else
    if (::fdatasync(guard.fd_) != 0) {
#endif
        throw std::runtime_error("Audit durability sync failed");
    }
#endif
}

class AuditDurabilityHandle {
public:
    explicit AuditDurabilityHandle(const std::string& path) {
#ifdef _WIN32
        handle_ = CreateFileA(
            path.c_str(), GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
            OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle_ == INVALID_HANDLE_VALUE) {
            throw std::runtime_error(
                "Unable to pre-open audit file for durability sync");
        }
#else
        handle_ = ::open(path.c_str(), O_WRONLY | O_APPEND | O_CREAT, 0600);
        if (handle_ < 0) {
            throw std::runtime_error(
                "Unable to pre-open audit file for durability sync");
        }
#endif
    }

    AuditDurabilityHandle(const AuditDurabilityHandle&) = delete;
    AuditDurabilityHandle& operator=(const AuditDurabilityHandle&) = delete;

    ~AuditDurabilityHandle() noexcept {
#ifdef _WIN32
        if (handle_ != INVALID_HANDLE_VALUE) {
            CloseHandle(handle_);
        }
#else
        if (handle_ >= 0) {
            ::close(handle_);
        }
#endif
    }

    void sync() const {
#ifdef _WIN32
        if (FlushFileBuffers(handle_) == FALSE) {
            throw std::runtime_error("Audit durability sync failed");
        }
#else
#if defined(__APPLE__)
        if (::fsync(handle_) != 0) {
#else
        if (::fdatasync(handle_) != 0) {
#endif
            throw std::runtime_error("Audit durability sync failed");
        }
#endif
    }

private:
#ifdef _WIN32
    HANDLE handle_ = INVALID_HANDLE_VALUE;
#else
    int handle_ = -1;
#endif
};

struct AuditFileSnapshot {
    bool existed = false;
    std::uintmax_t size = 0;
};

AuditFileSnapshot snapshotAuditFile(const std::string& path) {
    std::error_code error;
    const bool existed = std::filesystem::exists(path, error);
    if (error) {
        throw std::runtime_error("Unable to inspect audit file before append");
    }
    AuditFileSnapshot snapshot;
    snapshot.existed = existed;
    if (existed) {
        snapshot.size = std::filesystem::file_size(path, error);
        if (error) {
            throw std::runtime_error(
                "Unable to size audit file before append");
        }
    }
    return snapshot;
}

void rollbackAuditAppend(
    const std::string& path, const AuditFileSnapshot& snapshot) {
    std::error_code error;
    if (snapshot.existed) {
        std::filesystem::resize_file(path, snapshot.size, error);
    } else {
        std::filesystem::remove(path, error);
    }
    if (error) {
        throw std::runtime_error(
            "Unable to roll back partial audit file append");
    }
}

void replaceAuditFile(
    const std::filesystem::path& temporary,
    const std::filesystem::path& destination) {
#ifdef _WIN32
    if (MoveFileExA(
            temporary.string().c_str(), destination.string().c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) == FALSE) {
        throw std::runtime_error(
            "Unable to atomically replace audit metadata file");
    }
#else
    std::filesystem::rename(temporary, destination);
#endif
}

} // anonymous namespace

namespace themis {
namespace utils {

// Version constant for CEF format.  Injected by CMake as THEMIS_VERSION_STRING
// (-DTHEMIS_VERSION_STRING=...) so it always matches the build; falls back to
// a generic sentinel string when building outside CMake (e.g., IDE or CI stub).
#ifndef THEMIS_VERSION_STRING
#define THEMIS_VERSION_STRING "0.0.0-dev"
#endif
static const char* THEMISDB_VERSION = THEMIS_VERSION_STRING;

namespace {

/**
 * @brief Return a path-free label for externally visible audit diagnostics.
 * @param path Configured audit path. Deliberately not included in the result.
 * @return A constant label that contains neither directory nor filename data.
 * @note Keep this intentionally independent of std::filesystem normalization:
 *       diagnostics must not expose absolute, relative, POSIX, or Windows paths.
 */
std::string auditFileLabel(const std::string& path) {
    (void)path;
    return "[redacted audit file]";
}

struct DerivedAuditChainState {
    std::string head_hash = std::string(64, '0');
    std::uint64_t entry_count = 0;
    std::chrono::system_clock::time_point last_timestamp =
        std::chrono::system_clock::now();
};

std::string hashAuditRecord(
    const std::string& previous_hash, const nlohmann::json& record) {
    std::array<unsigned char, SHA256_DIGEST_LENGTH> digest{};
    const std::string material = previous_hash + record.dump();
    ::SHA256(reinterpret_cast<const unsigned char*>(material.data()),
             material.size(), digest.data());
    return themis::hash::bytes_to_hex(digest.data(), digest.size());
}

DerivedAuditChainState deriveAuditChainState(std::istream& input) {
    DerivedAuditChainState result;
    std::string line;
    std::string expected_previous(64, '0');
    while (std::getline(input, line)) {
        if (line.empty()) {
            throw std::runtime_error("Audit log contains an empty chain entry");
        }
        const auto record = nlohmann::json::parse(line);
        if (!record.is_object() ||
            !record.contains("ts") || !record.at("ts").is_number_integer() ||
            !record.contains("chain_entry") ||
            !record.at("chain_entry").is_number_integer() ||
            !record.contains("prev_hash") ||
            !record.at("prev_hash").is_string()) {
            throw std::runtime_error("Audit log contains malformed chain metadata");
        }
        const auto sequence = record.at("chain_entry").get<std::uint64_t>();
        const auto previous = record.at("prev_hash").get<std::string>();
        if (sequence != result.entry_count || previous != expected_previous) {
            throw std::runtime_error("Audit log chain anchoring is invalid");
        }
        result.head_hash = hashAuditRecord(previous, record);
        expected_previous = result.head_hash;
        const auto timestamp_ms = record.at("ts").get<std::int64_t>();
        if (timestamp_ms < 0) {
            throw std::runtime_error("Audit log contains a negative timestamp");
        }
        result.last_timestamp = std::chrono::system_clock::time_point(
            std::chrono::milliseconds(timestamp_ms));
        ++result.entry_count;
    }
    return result;
}

DerivedAuditChainState deriveAuditChainState(const std::string& log_path) {
    std::ifstream input(log_path, std::ios::binary);
    if (!input.is_open()) {
        throw std::runtime_error("Audit log is unavailable for chain verification");
    }
    return deriveAuditChainState(input);
}

void recoverUncommittedAuditLog(
    const std::string& log_path, const nlohmann::json& anchor) {
    const std::uint64_t committed_count =
        anchor.is_null() ? 0ULL : anchor.value("entry_count", 0ULL);
    const std::string committed_head =
        anchor.is_null() ? std::string(64, '0') :
                           anchor.value("head_hash", std::string());
    std::ifstream input(log_path, std::ios::binary);
    if (!input.is_open()) {
        throw std::runtime_error(
            "Audit log is unavailable for crash recovery");
    }

    DerivedAuditChainState committed;
    std::uintmax_t committed_offset = 0;
    std::size_t trailing_lines = 0;
    std::string line;
    std::string expected_previous(64, '0');
    while (std::getline(input, line)) {
        if (committed.entry_count == committed_count) {
            ++trailing_lines;
            if (trailing_lines > 1) {
                throw std::runtime_error(
                    "Audit log contains multiple uncommitted records");
            }
            continue;
        }
        if (line.empty()) {
            throw std::runtime_error(
                "Audit log contains an empty committed chain entry");
        }
        const auto record = nlohmann::json::parse(line);
        if (!record.is_object() ||
            record.value("chain_entry", committed.entry_count + 1) !=
                committed.entry_count ||
            record.value("prev_hash", std::string()) != expected_previous ||
            !record.contains("ts") ||
            !record.at("ts").is_number_integer()) {
            throw std::runtime_error(
                "Audit log committed prefix is invalid");
        }
        committed.head_hash = hashAuditRecord(expected_previous, record);
        expected_previous = committed.head_hash;
        committed.last_timestamp =
            std::chrono::system_clock::time_point(
                std::chrono::milliseconds(
                    record.at("ts").get<std::int64_t>()));
        ++committed.entry_count;
        committed_offset += line.size() + 1;
    }
    if (committed.entry_count != committed_count ||
        committed.head_hash != committed_head) {
        throw std::runtime_error(
            "Audit log committed prefix diverged from the external anchor");
    }
    if (trailing_lines == 0) {
        return;
    }
    input.close();
    std::filesystem::resize_file(log_path, committed_offset);
    syncFileToDisk(log_path);
}

void syncDirectoryToDisk(const std::filesystem::path& path) {
    const auto directory =
        path.parent_path().empty() ? std::filesystem::path(".") :
                                     path.parent_path();
#ifdef _WIN32
    HANDLE handle = CreateFileA(
        directory.string().c_str(), GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        throw std::runtime_error(
            "Unable to open audit directory for durability sync");
    }
    const bool synced = FlushFileBuffers(handle) != FALSE;
    CloseHandle(handle);
    if (!synced) {
        throw std::runtime_error("Audit directory durability sync failed");
    }
#else
    const int fd = ::open(
        directory.string().c_str(), O_RDONLY | O_DIRECTORY);
    if (fd < 0) {
        throw std::runtime_error(
            "Unable to open audit directory for durability sync");
    }
    FdGuard guard(fd);
    if (::fsync(guard.fd_) != 0) {
        throw std::runtime_error("Audit directory durability sync failed");
    }
#endif
}

} // namespace

/**
 * @brief Base64 encode local.
 * @param[in] data Input parameter.
 * @return Return value.
 * @details Calls: reserve(), size(), push_back().
 */
static std::string base64_encode_local(const std::vector<uint8_t>& data) {
    static const char b64_table[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out = {};
    out.reserve(((data.size() + 2) / 3) * 4);
    size_t i = 0;
    while (i + 3 <= data.size()) {
        uint32_t n = (data[i] << 16) | (data[i + 1] << 8) | (data[i + 2]);
        out.push_back(b64_table[(n >> 18) & 63]);
        out.push_back(b64_table[(n >> 12) & 63]);
        out.push_back(b64_table[(n >> 6) & 63]);
        out.push_back(b64_table[n & 63]);
        i += 3;
    }
    if (i + 1 == data.size()) {
        uint32_t n = (data[i] << 16);
        out.push_back(b64_table[(n >> 18) & 63]);
        out.push_back(b64_table[(n >> 12) & 63]);
        out.push_back('=');
        out.push_back('=');
    } else if (i + 2 == data.size()) {
        uint32_t n = (data[i] << 16) | (data[i + 1] << 8);
        out.push_back(b64_table[(n >> 18) & 63]);
        out.push_back(b64_table[(n >> 12) & 63]);
        out.push_back(b64_table[(n >> 6) & 63]);
        out.push_back('=');
    }
    return out;
}

/**
 * @brief Base64 decode local.
 * @param[in] s Input parameter.
 * @return Return value.
 * @details Calls: reserve(), size(), push_back().
 */
static std::string base64_decode_local(const std::string& s) {
    static constexpr signed char kDecTable[256] = {
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63,
        52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-1,-1,-1,
        -1,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,
        15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,
        -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,
        41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1
    };

    std::string out = {};
    out.reserve((s.size() * 3) / 4);
    int val = 0;
    int valb = -8;
    for (unsigned char c : s) {
        if (c == '=') {
            break;
        }
        int d = kDecTable[c];
        if (d < 0) {
            continue;
        }
        val = (val << 6) + d;
        valb += 6;
        if (valb >= 0) {
            out.push_back(static_cast<char>((val >> valb) & 0xFF));
            valb -= 8;
        }
    }
    return out;
}

AuditLogger::AuditLogger(std::shared_ptr<themis::FieldEncryption> enc,
                         std::shared_ptr<VCCPKIClient> pki,
                         AuditLoggerConfig cfg)
    : enc_(std::move(enc)), pki_(std::move(pki)), cfg_(std::move(cfg)) {

    if (cfg_.enabled) {
        if (cfg_.log_path.empty()) {
            throw std::invalid_argument("Audit log path must not be empty");
        }
        if (cfg_.encrypt_then_sign && !enc_) {
            throw std::invalid_argument(
                "Encrypted audit logging requires an encryption provider");
        }
        if (!pki_) {
            throw std::invalid_argument(
                "Audit logging requires a PKI signing provider");
        }
        if (cfg_.encrypt_then_sign) {
            try {
                enc_->encrypt("themis-audit-readiness", cfg_.key_id);
            } catch (const std::exception& error) {
                throw std::runtime_error(
                    std::string("Audit encryption readiness failed: ") +
                    error.what());
            }
        }
        const std::string readiness =
            "themis-audit-signing-readiness";
        const std::vector<std::uint8_t> readiness_bytes(
            readiness.begin(), readiness.end());
        const auto signature = pki_->signHash(sha256(readiness_bytes));
        if (!signature.ok) {
            throw std::runtime_error(
                "Audit PKI signing readiness failed");
        }
        if (!pki_->verifyHash(sha256(readiness_bytes), signature)) {
            throw std::runtime_error(
                "Audit PKI signer verification readiness failed");
        }

        const auto parent = std::filesystem::path(cfg_.log_path).parent_path();
        if (!parent.empty()) {
            std::filesystem::create_directories(parent);
        }
        std::ofstream probe(cfg_.log_path, std::ios::app | std::ios::binary);
        probe.flush();
        if (!probe) {
            throw std::runtime_error("Audit log backend is not writable");
        }
        probe.close();
        if (cfg_.enable_fsync) {
            syncFileToDisk(cfg_.log_path);
        }
    }

    // Load hash chain state if tamper-proofing is enabled
    if (cfg_.enable_hash_chain) {
        if (cfg_.chain_state_file.empty()) {
            throw std::invalid_argument(
                "Audit hash chaining requires a chain state path");
        }
        if (cfg_.checkpoint_anchor_path.empty()) {
            throw std::invalid_argument(
                "Audit hash chaining requires an external checkpoint anchor path");
        }
        const auto log_directory =
            std::filesystem::path(cfg_.log_path).parent_path().lexically_normal();
        const auto anchor_directory =
            std::filesystem::path(cfg_.checkpoint_anchor_path)
                .parent_path().lexically_normal();
        if (anchor_directory == log_directory) {
            throw std::invalid_argument(
                "Audit checkpoint anchor must use an independently protected directory");
        }
        std::error_code anchor_error;
        const auto anchor_status =
            std::filesystem::symlink_status(
                cfg_.checkpoint_anchor_path, anchor_error);
        if (anchor_error ||
            !std::filesystem::is_regular_file(anchor_status) ||
            std::filesystem::is_symlink(anchor_status)) {
            throw std::runtime_error(
                "Operator-provisioned audit checkpoint anchor is unavailable");
        }
        recoverPurgeCrash();
        loadChainState();

        if (std::filesystem::exists(cfg_.log_path)) {
            THEMIS_INFO("Verifying audit log chain integrity...");
            const auto checkpoint = loadLastCheckpoint();
            const auto external_anchor = loadCheckpointAnchor();
            const auto committed_checkpoint =
                !checkpoint.is_null() ? checkpoint : external_anchor;
            recoverUncommittedAuditLog(
                cfg_.log_path, committed_checkpoint);
            const auto derived = deriveAuditChainState(cfg_.log_path);
            if (derived.entry_count != 0 || entry_count_ != 0 ||
                !checkpoint.is_null()) {
                if (checkpoint.is_null() ||
                    checkpoint.value("head_hash", std::string()) !=
                        derived.head_hash ||
                    checkpoint.value("entry_count", 0ULL) !=
                        derived.entry_count) {
                    throw std::runtime_error(
                        "Audit log diverged from the external monotonic checkpoint");
                }
            }
            {
                std::lock_guard<std::mutex> lock(chain_mu_);
                const bool state_missing =
                    !std::filesystem::exists(cfg_.chain_state_file);
                const bool state_changed =
                    last_hash_ != derived.head_hash ||
                    entry_count_ != derived.entry_count ||
                    last_timestamp_ != derived.last_timestamp;
                if (state_missing || state_changed) {
                    THEMIS_WARN(
                        "Reconciling audit chain state from verified log head");
                    last_hash_ = derived.head_hash;
                    entry_count_ = derived.entry_count;
                    last_timestamp_ = derived.last_timestamp;
                    saveChainState(false);
                }
            }
            THEMIS_INFO(
                "Audit log chain integrity verified OK ({} entries)",
                derived.entry_count);
        }
    }
}

void AuditLogger::provisionCheckpointAnchor(
    std::shared_ptr<VCCPKIClient> pki,
    const AuditLoggerConfig& cfg) {
    if (!pki) {
        throw std::invalid_argument(
            "Audit checkpoint provisioning requires a signing provider");
    }
    if (cfg.checkpoint_anchor_path.empty()) {
        throw std::invalid_argument(
            "Audit checkpoint provisioning requires an anchor path");
    }
    const auto anchor_path =
        std::filesystem::path(cfg.checkpoint_anchor_path);
    const auto log_directory =
        std::filesystem::path(cfg.log_path).parent_path().lexically_normal();
    const auto anchor_directory =
        anchor_path.parent_path().lexically_normal();
    if (anchor_directory == log_directory) {
        throw std::invalid_argument(
            "Audit checkpoint anchor must use an independently protected directory");
    }
    std::error_code error;
    const auto parent_status =
        std::filesystem::symlink_status(anchor_directory, error);
    if (error ||
        !std::filesystem::is_directory(parent_status) ||
        std::filesystem::is_symlink(parent_status)) {
        throw std::runtime_error(
            "Audit checkpoint anchor parent must be operator-provisioned");
    }
    if (std::filesystem::exists(anchor_path, error)) {
        if (error) {
            throw std::runtime_error(
                "Unable to inspect audit checkpoint anchor");
        }
        throw std::runtime_error(
            "Audit checkpoint anchor already exists");
    }

    nlohmann::json checkpoint = {
        {"generation", 0ULL},
        {"operation", "genesis"},
        {"head_hash", std::string(64, '0')},
        {"entry_count", 0ULL},
        {"last_timestamp_ms", 0}
    };
    const auto payload = checkpoint.dump();
    const std::vector<std::uint8_t> payload_bytes(
        payload.begin(), payload.end());
    const auto signature = pki->signHash(sha256(payload_bytes));
    if (!signature.ok || signature.signature_b64.empty()) {
        throw std::runtime_error(
            "Unable to sign audit genesis checkpoint");
    }
    checkpoint["signature"] = {
        {"signature_id", signature.signature_id},
        {"algorithm", signature.algorithm},
        {"signature_b64", signature.signature_b64},
        {"cert_serial", signature.cert_serial}
    };

    const auto temporary =
        std::filesystem::path(cfg.checkpoint_anchor_path + ".provision.tmp");
    std::ofstream output(
        temporary, std::ios::trunc | std::ios::binary);
    output << checkpoint.dump();
    output.flush();
    if (!output) {
        throw std::runtime_error(
            "Unable to persist audit genesis checkpoint");
    }
    output.close();
    if (cfg.enable_fsync) {
        syncFileToDisk(temporary.string());
    }
    replaceAuditFile(temporary, anchor_path);
    if (cfg.enable_fsync) {
        syncDirectoryToDisk(anchor_path);
    }
}

void AuditLogger::verifyAuditLogSnapshotAgainstCheckpointAnchor(
    std::shared_ptr<VCCPKIClient> pki,
    const std::string& log_snapshot,
    const std::string& checkpoint_anchor_path) {
    if (!pki) {
        throw std::runtime_error(
            "Audit checkpoint verification provider is unavailable");
    }
    std::ifstream anchor_input(
        checkpoint_anchor_path, std::ios::binary);
    if (!anchor_input.is_open()) {
        throw std::runtime_error(
            "Operator-provisioned audit checkpoint anchor is unavailable");
    }
    nlohmann::json anchor;
    anchor_input >> anchor;
    if (!anchor.is_object() ||
        !anchor.contains("signature") ||
        !anchor.at("signature").is_object() ||
        !anchor.contains("head_hash") ||
        !anchor.at("head_hash").is_string() ||
        !anchor.contains("entry_count") ||
        !anchor.at("entry_count").is_number_unsigned()) {
        throw std::runtime_error(
            "Audit checkpoint anchor is malformed");
    }
    const auto& encoded_signature = anchor.at("signature");
    if (!encoded_signature.contains("signature_b64") ||
        !encoded_signature.at("signature_b64").is_string() ||
        !encoded_signature.contains("algorithm") ||
        !encoded_signature.at("algorithm").is_string()) {
        throw std::runtime_error(
            "Audit checkpoint signature is malformed");
    }
    auto signed_anchor = anchor;
    signed_anchor.erase("signature");
    const auto payload = signed_anchor.dump();
    SignatureResult signature;
    signature.ok = true;
    signature.signature_id =
        encoded_signature.value("signature_id", std::string());
    signature.algorithm =
        encoded_signature.at("algorithm").get<std::string>();
    signature.signature_b64 =
        encoded_signature.at("signature_b64").get<std::string>();
    signature.cert_serial =
        encoded_signature.value("cert_serial", std::string());
    const std::vector<std::uint8_t> payload_bytes(
        payload.begin(), payload.end());
    if (signature.signature_b64.empty() ||
        !pki->verifyHash(sha256(payload_bytes), signature)) {
        throw std::runtime_error(
            "Audit checkpoint signature verification failed");
    }
    std::istringstream snapshot(log_snapshot);
    const auto derived = deriveAuditChainState(snapshot);
    if (derived.entry_count != anchor.value("entry_count", 0ULL) ||
        derived.head_hash != anchor.value("head_hash", std::string())) {
        throw std::runtime_error(
            "Audit log diverged from the external monotonic checkpoint");
    }
}

/**
 * @brief Sha256.
 * @param[in] data Input parameter.
 * @return Return value.
 * @details Calls: out(), SHA256(), data(), size().
 */
std::vector<uint8_t> AuditLogger::sha256(const std::vector<uint8_t>& data) {
    std::vector<uint8_t> out(SHA256_DIGEST_LENGTH);
    ::SHA256(data.data(),data.size(), out.data());
    return out;
}

/**
 * @brief Append Json Line.
 * @param[in] j Input parameter.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: lk(), std::filesystem::create_directories(), std::filesystem::path(), parent_path(), themis::utils::makeErrorContext(), std::to_string(), themis::utils::logErrorWithContext(), rotateLogIfNeeded().
 */
void AuditLogger::appendJsonLine(const nlohmann::json& j) {
    std::scoped_lock lk(file_mu_);
    const auto primary_parent =
        std::filesystem::path(cfg_.log_path).parent_path();
    if (!primary_parent.empty()) {
        std::filesystem::create_directories(primary_parent);
    }
    if (!cfg_.secondary_log_path.empty()) {
        const auto secondary_parent =
            std::filesystem::path(cfg_.secondary_log_path).parent_path();
        if (!secondary_parent.empty()) {
            std::filesystem::create_directories(secondary_parent);
        }
    }

    // Bounded queue check: enforce max_queued_events before the file write so
    // callers get an explicit error rather than an unbounded disk fill.
    if (cfg_.max_queued_events > 0 && entry_count_ >= cfg_.max_queued_events) {
        auto ctx = themis::utils::makeErrorContext(
            themis::utils::ErrorCode::AUDIT_BUFFER_OVERFLOW,
            "Audit event queue at capacity (" + std::to_string(cfg_.max_queued_events) +
            ") – event rejected (fail-closed); file=" + auditFileLabel(cfg_.log_path),
            "AuditLogger::appendJsonLine",
            themis::utils::ErrorSeverity::Critical,
            false);
        themis::utils::logErrorWithContext(ctx);
        throw std::runtime_error(
            "AuditLogger: event queue at capacity (" +
            std::to_string(cfg_.max_queued_events) +
            "); fail-closed — event rejected");
    }

    // Rotate the primary log file if it has grown beyond the configured limit
    rotateLogIfNeeded();

    const std::string line = j.dump() + "\n";
    const auto primary_snapshot = snapshotAuditFile(cfg_.log_path);
    const auto secondary_snapshot =
        cfg_.secondary_log_path.empty()
            ? AuditFileSnapshot{}
            : snapshotAuditFile(cfg_.secondary_log_path);

    std::optional<AuditDurabilityHandle> primary_durability;
    std::optional<AuditDurabilityHandle> secondary_durability;
    if (cfg_.enable_fsync) {
        primary_durability.emplace(cfg_.log_path);
        if (!cfg_.secondary_log_path.empty()) {
            secondary_durability.emplace(cfg_.secondary_log_path);
        }
    }

    // Open every configured durable sink before writing the primary record.
    std::ofstream secondary;
    if (!cfg_.secondary_log_path.empty()) {
        secondary.open(cfg_.secondary_log_path, std::ios::app | std::ios::binary);
        if (!secondary) {
            throw std::runtime_error("AuditLogger: secondary backend unavailable");
        }
    }

    try {
        // Write primary log file (fail-closed: surface write failures to caller).
        {
            std::ofstream ofs(cfg_.log_path, std::ios::app | std::ios::binary);
            if (!ofs) {
                auto ctx = themis::utils::makeErrorContext(
                    themis::utils::ErrorCode::AUDIT_PERSISTENCE_FAILED,
                    "Failed to open audit log file for append – backend unavailable; file=" +
                        auditFileLabel(cfg_.log_path),
                    "AuditLogger::appendJsonLine",
                    themis::utils::ErrorSeverity::Critical,
                    false);
                themis::utils::logErrorWithContext(ctx);
                throw std::runtime_error(
                    "AuditLogger: cannot open log file '" + auditFileLabel(cfg_.log_path) +
                    "' – audit backend unavailable");
            }
            ofs << line;
            ofs.flush();
            if (!ofs) {
                auto ctx = themis::utils::makeErrorContext(
                    themis::utils::ErrorCode::AUDIT_WRITE_FAILED,
                    "Write to audit log file failed; file=" + auditFileLabel(cfg_.log_path),
                    "AuditLogger::appendJsonLine",
                    themis::utils::ErrorSeverity::Critical,
                    false);
                themis::utils::logErrorWithContext(ctx);
                throw std::runtime_error(
                    "AuditLogger: write failure on log file '" +
                    auditFileLabel(cfg_.log_path) + "'");
            }
        }

        // Flush kernel page-cache to stable storage for crash durability.
        if (cfg_.enable_fsync) {
            primary_durability->sync();
        }

        // Mirror to secondary path (redundancy against primary storage failure).
        if (!cfg_.secondary_log_path.empty()) {
            secondary << line;
            secondary.flush();
            if (!secondary) {
                throw std::runtime_error("AuditLogger: secondary write failed");
            }
            secondary.close();
            if (cfg_.enable_fsync) {
                secondary_durability->sync();
            }
        }
    } catch (...) {
        secondary.close();
        try {
            rollbackAuditAppend(cfg_.log_path, primary_snapshot);
            if (!cfg_.secondary_log_path.empty()) {
                rollbackAuditAppend(
                    cfg_.secondary_log_path, secondary_snapshot);
            }
        } catch (const std::exception& rollback_error) {
            throw std::runtime_error(
                std::string("Audit append failed and rollback was not durable: ") +
                rollback_error.what());
        }
        throw;
    }
}

/**
 * @brief Rotate Log If Needed.
 * @details Calls: std::filesystem::exists(), std::filesystem::file_size(), std::to_string(), std::filesystem::remove(), std::filesystem::rename(), THEMIS_INFO().
 */
void AuditLogger::rotateLogIfNeeded() {
    // Caller must hold file_mu_.
    if (cfg_.max_file_size_bytes == 0) {
      return;
    }

    std::error_code ec = {};
    if (!std::filesystem::exists(cfg_.log_path, ec)) {
      return;
    }

    const auto file_size = std::filesystem::file_size(cfg_.log_path, ec);
    if (ec || file_size < cfg_.max_file_size_bytes) {
      return;
    }

    const auto& base = cfg_.log_path;

    if (cfg_.max_rotated_files > 0) {
        // Remove the oldest rotated file to make room
        auto oldest = base + "." + std::to_string(cfg_.max_rotated_files);
        if (std::filesystem::exists(oldest, ec)) {
            std::filesystem::remove(oldest, ec);
        }
        // Shift existing rotated files upward: file.N-1 -> file.N
        // Loop starts at max_rotated_files (>= 1) and descends to 2; size_t is safe
        // because we never reach 0 (the condition `i > 1` stops at i==1 before decrement).
        for (size_t i = cfg_.max_rotated_files; i > 1; --i) {
            auto from_path = base + "." + std::to_string(i - 1);
            auto to_path   = base + "." + std::to_string(i);
            if (std::filesystem::exists(from_path, ec)) {
                std::filesystem::rename(from_path, to_path, ec);
            }
        }
        // Rotate the current log to .1
        std::filesystem::rename(base, base + ".1", ec);
    } else {
        // No rotated files kept: discard the full log
        std::filesystem::remove(base, ec);
    }

    THEMIS_INFO("Audit log rotated: {}", auditFileLabel(base));
}

/**
 * @brief Log Event.
 * @param[in] event Input parameter.
 * @details Calls: dump(), size(), err_ctx(), logErrorContext(), substr(), std::chrono::system_clock::now(), time_since_epoch(), count().
 */
void AuditLogger::logEvent(const nlohmann::json& event) {
    if (!cfg_.enabled) {
      return;
    }
    try {
        // ─────────────────────────────────────────────────────────────────────
        // Bounded Resource Check: Event size validation (Phase 2.9)
        // ─────────────────────────────────────────────────────────────────────
        std::string plain = event.dump();
        constexpr size_t kMaxEventSize = 10 * 1024 * 1024; // 10MB limit
        
        if (plain.size() > kMaxEventSize) {
            ErrorContext err_ctx(
                themis::utils::ErrorCode::AUDIT_BUFFER_OVERFLOW,
                "Event size exceeds maximum limit",
                "AuditLogger::logEvent"
            );
            err_ctx.resource_limit = kMaxEventSize;
            err_ctx.resource_current = plain.size();
            err_ctx.severity = ErrorSeverity::Critical;
            err_ctx.is_recoverable = false;
            err_ctx.recovery_hint = "Event rejected; reduce event size";
            logErrorContext(err_ctx);
            throw std::runtime_error("Audit event exceeds maximum size");
        }

        nlohmann::json record;
        record["ts"] = std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::system_clock::now().time_since_epoch()).count();
        record["category"] = "AUDIT";
        
        if (cfg_.encrypt_then_sign && !enc_) {
            ErrorContext enc_err(
                themis::utils::ErrorCode::AUDIT_ENCRYPTION_FAILED,
                "Encryption is enabled but no encryption provider is available",
                "AuditLogger::logEvent[encryption]");
            enc_err.severity = ErrorSeverity::Critical;
            enc_err.is_recoverable = false;
            enc_err.recovery_hint = "Event rejected; plaintext fallback is prohibited";
            std::cerr << enc_err.toJSON() << std::endl;
            throw std::runtime_error(
                "AuditLogger: encryption provider is unavailable");
        }

        if (cfg_.encrypt_then_sign) {
            // Encrypt plaintext JSON with configured key
            try {
                auto blob = enc_->encrypt(plain, cfg_.key_id);

                // Build bytes for hashing: iv || ciphertext || tag
                std::vector<uint8_t> to_hash = {};

                to_hash.reserve(blob.iv.size() + blob.ciphertext.size() + blob.tag.size() );
                to_hash.insert(to_hash.end(), blob.iv.begin(), blob.iv.end());
                to_hash.insert(to_hash.end(), blob.ciphertext.begin(), blob.ciphertext.end());
                to_hash.insert(to_hash.end(), blob.tag.begin(), blob.tag.end());

                auto hash = sha256(to_hash);
                SignatureResult sig = {};
                sig = pki_->signHash(hash);
                if (!sig.ok) {
                    throw std::runtime_error(
                        "PKI failed to sign encrypted audit event");
                }

                auto jblob = themis::EncryptedBlob{blob}.toJson();
                // Persist encrypted payload and signature metadata
                record["payload"] = {
                    {"type", "ciphertext"},
                    {"key_id", blob.key_id},
                    {"key_version", blob.key_version},
                    {"iv_b64", jblob["iv"]},
                    {"ciphertext_b64", jblob["ciphertext"]},
                    {"tag_b64", jblob["tag"]}
                };
                record["signature"] = {
                    {"ok", sig.ok},
                    {"id", sig.signature_id},
                    {"algorithm", sig.algorithm},
                    {"sig_b64", sig.signature_b64},
                    {"cert_serial", sig.cert_serial}
                };
            }
            catch (const std::exception&) {
                ErrorContext enc_err(
                    themis::utils::ErrorCode::AUDIT_ENCRYPTION_FAILED,
                    "Encryption failed while preparing encrypted audit payload",
                    "AuditLogger::logEvent[encryption]"
                );
                enc_err.severity = ErrorSeverity::Critical;
                enc_err.is_recoverable = false;
                enc_err.recovery_hint = "Event rejected; plaintext fallback is prohibited";
                std::cerr << enc_err.toJSON() << std::endl;
                throw std::runtime_error(
                    "AuditLogger: encryption of audit event failed");
            }
        } else {
            // Plaintext is still mandatory sign-before-persist.
            try {
                std::vector<uint8_t> bytes(plain.begin(), plain.end());
                auto hash = sha256(bytes);
                SignatureResult sig = {};
                sig = pki_->signHash(hash);
                if (!sig.ok) {
                    throw std::runtime_error(
                        "PKI failed to sign plaintext audit event");
                }
                record["payload"] = {
                    {"type", "plaintext"},
                    {"data_b64", base64_encode_local(bytes)}
                };
                record["signature"] = {
                    {"ok", sig.ok},
                    {"id", sig.signature_id},
                    {"algorithm", sig.algorithm},
                    {"sig_b64", sig.signature_b64},
                    {"cert_serial", sig.cert_serial}
                };
            }
            catch (const std::exception&) {
                ErrorContext err(
                    themis::utils::ErrorCode::AUDIT_VALIDATION_FAILED,
                    "Plaintext serialization failed while building audit payload",
                    "AuditLogger::logEvent[plaintext_serialize]"
                );
                err.severity = ErrorSeverity::Error;
                logErrorContext(err);
                throw;
            }
        }
        
        {
            std::lock_guard<std::mutex> lock(chain_mu_);
            std::string next_hash;
            if (cfg_.enable_hash_chain) {
                record["chain_entry"] = entry_count_;
                record["prev_hash"] = last_hash_;
                next_hash = computeEntryHash(record);
            }

            const auto primary_snapshot = snapshotAuditFile(cfg_.log_path);
            const auto secondary_snapshot =
                cfg_.secondary_log_path.empty()
                    ? AuditFileSnapshot{}
                    : snapshotAuditFile(cfg_.secondary_log_path);
            const auto state_snapshot =
                snapshotAuditFile(cfg_.chain_state_file);
            const auto journal_snapshot =
                snapshotAuditFile(checkpointJournalPath());
            const auto previous_hash = last_hash_;
            const auto previous_entry_count = entry_count_;
            const auto previous_timestamp = last_timestamp_;
            const auto previous_checkpoint = last_checkpoint_;

            appendJsonLine(record);

            if (cfg_.enable_hash_chain) {
                try {
                    last_hash_ = std::move(next_hash);
                    entry_count_++;
                    last_timestamp_ = std::chrono::system_clock::now();
                    saveChainState();
                } catch (...) {
                    try {
                        rollbackAuditAppend(
                            checkpointJournalPath(), journal_snapshot);
                        rollbackAuditAppend(
                            cfg_.chain_state_file, state_snapshot);
                        rollbackAuditAppend(
                            cfg_.log_path, primary_snapshot);
                        if (!cfg_.secondary_log_path.empty()) {
                            rollbackAuditAppend(
                                cfg_.secondary_log_path, secondary_snapshot);
                        }
                    } catch (const std::exception& rollback_error) {
                        throw std::runtime_error(
                            std::string(
                                "Audit event persistence rollback failed: ") +
                            rollback_error.what());
                    }
                    last_hash_ = previous_hash;
                    entry_count_ = previous_entry_count;
                    last_timestamp_ = previous_timestamp;
                    last_checkpoint_ = previous_checkpoint;
                    last_checkpoint_loaded_ = true;
                    throw;
                }
            }
        }
        
        // Forward to SIEM if enabled
        if (cfg_.enable_siem) {
            forwardToSiem(event);
        }
    }
    catch (const std::exception&) {
        // Final fallback: log to stderr
        ErrorContext fatal_err(
            themis::utils::ErrorCode::AUDIT_PERSISTENCE_FAILED,
            "Unexpected error in logEvent while persisting audit data",
            "AuditLogger::logEvent[fatal]"
        );
        fatal_err.severity = ErrorSeverity::Fatal;
        fatal_err.is_recoverable = false;
        std::cerr << fatal_err.toJSON() << std::endl;
        throw std::runtime_error(
            "AuditLogger: persistence failed");
    }
}

nlohmann::json AuditLogger::getEvents(int64_t, int64_t, const std::string&) const {
    return nlohmann::json::array();
}

size_t AuditLogger::getTotalEventCount() const {
    return 0;
}

/**
 * @brief Clear.
 * @details Implements clear without additional internal calls.
 */
void AuditLogger::clear() {
    // Default no-op; concrete audit loggers may override.
}


/**
 * @brief Security Event Type To String.
 * @param[in] type Input parameter.
 * @return Return value.
 * @details Implements securityEventTypeToString without additional internal calls.
 */
std::string AuditLogger::securityEventTypeToString(SecurityEventType type) {
    switch (type) {
        case SecurityEventType::LOGIN_SUCCESS: return "LOGIN_SUCCESS";
        case SecurityEventType::LOGIN_FAILED: return "LOGIN_FAILED";
        case SecurityEventType::LOGOUT: return "LOGOUT";
        case SecurityEventType::TOKEN_CREATED: return "TOKEN_CREATED";
        case SecurityEventType::TOKEN_REVOKED: return "TOKEN_REVOKED";
        case SecurityEventType::UNAUTHORIZED_ACCESS: return "UNAUTHORIZED_ACCESS";
        case SecurityEventType::PERMISSION_DENIED: return "PERMISSION_DENIED";
        // MFA Events (Phase 3)
        case SecurityEventType::MFA_ENROLLED: return "MFA_ENROLLED";
        case SecurityEventType::MFA_ENABLED: return "MFA_ENABLED";
        case SecurityEventType::MFA_DISABLED: return "MFA_DISABLED";
        case SecurityEventType::MFA_TOTP_SUCCESS: return "MFA_TOTP_SUCCESS";
        case SecurityEventType::MFA_TOTP_FAILED: return "MFA_TOTP_FAILED";
        case SecurityEventType::MFA_RECOVERY_CODE_USED: return "MFA_RECOVERY_CODE_USED";
        case SecurityEventType::MFA_RECOVERY_CODES_REGENERATED: return "MFA_RECOVERY_CODES_REGENERATED";
        case SecurityEventType::MFA_BACKUP_CODES_VIEWED: return "MFA_BACKUP_CODES_VIEWED";
        // Privilege Escalation
        case SecurityEventType::PRIVILEGE_ESCALATION_ATTEMPT: return "PRIVILEGE_ESCALATION_ATTEMPT";
        case SecurityEventType::ROLE_CHANGED: return "ROLE_CHANGED";
        case SecurityEventType::SCOPE_GRANTED: return "SCOPE_GRANTED";
        case SecurityEventType::SCOPE_REVOKED: return "SCOPE_REVOKED";
        // Key Management
        case SecurityEventType::KEY_CREATED: return "KEY_CREATED";
        case SecurityEventType::KEY_ROTATED: return "KEY_ROTATED";
        case SecurityEventType::KEY_DELETED: return "KEY_DELETED";
        case SecurityEventType::KEY_ACCESS: return "KEY_ACCESS";
        // Data Access
        case SecurityEventType::DATA_READ: return "DATA_READ";
        case SecurityEventType::DATA_WRITE: return "DATA_WRITE";
        case SecurityEventType::DATA_DELETE: return "DATA_DELETE";
        case SecurityEventType::BULK_EXPORT: return "BULK_EXPORT";
        case SecurityEventType::EXPORT_DENIED: return "EXPORT_DENIED";
        case SecurityEventType::BULK_IMPORT: return "BULK_IMPORT";
        case SecurityEventType::BULK_IMPORT_COMPLETED: return "BULK_IMPORT_COMPLETED";
        // Graph & Vector Operations (Phase 1)
        case SecurityEventType::GRAPH_TRAVERSAL: return "GRAPH_TRAVERSAL";
        case SecurityEventType::BULK_NODE_ACCESS: return "BULK_NODE_ACCESS";
        case SecurityEventType::BULK_EDGE_ACCESS: return "BULK_EDGE_ACCESS";
        case SecurityEventType::EMBEDDING_QUERY: return "EMBEDDING_QUERY";
        case SecurityEventType::EMBEDDING_EXPORT: return "EMBEDDING_EXPORT";
        case SecurityEventType::GRAPH_EXPORT: return "GRAPH_EXPORT";
        case SecurityEventType::TEMPORAL_QUERY: return "TEMPORAL_QUERY";
        // GPU/VRAM Security (Phase 2)
        case SecurityEventType::VRAM_ALLOCATED: return "VRAM_ALLOCATED";
        case SecurityEventType::VRAM_DEALLOCATED: return "VRAM_DEALLOCATED";
        case SecurityEventType::VRAM_SECURE_CLEAR: return "VRAM_SECURE_CLEAR";
        case SecurityEventType::GPU_MEMORY_EXHAUSTION: return "GPU_MEMORY_EXHAUSTION";
        // PII
        case SecurityEventType::PII_ACCESSED: return "PII_ACCESSED";
        case SecurityEventType::PII_REVEALED: return "PII_REVEALED";
        case SecurityEventType::PII_ERASED: return "PII_ERASED";
        // Configuration
        case SecurityEventType::CONFIG_CHANGED: return "CONFIG_CHANGED";
        case SecurityEventType::POLICY_UPDATED: return "POLICY_UPDATED";
        case SecurityEventType::ENCRYPTION_SCHEMA_CHANGED: return "ENCRYPTION_SCHEMA_CHANGED";
        // Security Incidents
        case SecurityEventType::BRUTE_FORCE_DETECTED: return "BRUTE_FORCE_DETECTED";
        case SecurityEventType::RATE_LIMIT_EXCEEDED: return "RATE_LIMIT_EXCEEDED";
        case SecurityEventType::SUSPICIOUS_ACTIVITY: return "SUSPICIOUS_ACTIVITY";
        case SecurityEventType::INTEGRITY_VIOLATION: return "INTEGRITY_VIOLATION";
        // Binary Integrity (Phase 5)
        case SecurityEventType::BINARY_SIGNATURE_VERIFIED: return "BINARY_SIGNATURE_VERIFIED";
        case SecurityEventType::BINARY_SIGNATURE_FAILED: return "BINARY_SIGNATURE_FAILED";
        case SecurityEventType::MANIFEST_UPDATED: return "MANIFEST_UPDATED";
        // System Events
        case SecurityEventType::SERVER_STARTED: return "SERVER_STARTED";
        case SecurityEventType::SERVER_STOPPED: return "SERVER_STOPPED";
        case SecurityEventType::BACKUP_CREATED: return "BACKUP_CREATED";
        case SecurityEventType::RESTORE_COMPLETED: return "RESTORE_COMPLETED";
        // Task Scheduler Events
        case SecurityEventType::TASK_REGISTERED: return "TASK_REGISTERED";
        case SecurityEventType::TASK_UNREGISTERED: return "TASK_UNREGISTERED";
        case SecurityEventType::TASK_ENABLED: return "TASK_ENABLED";
        case SecurityEventType::TASK_DISABLED: return "TASK_DISABLED";
        case SecurityEventType::TASK_UPDATED: return "TASK_UPDATED";
        case SecurityEventType::TASK_EXECUTED_SUCCESS: return "TASK_EXECUTED_SUCCESS";
        case SecurityEventType::TASK_EXECUTED_FAILURE: return "TASK_EXECUTED_FAILURE";
        case SecurityEventType::TASK_CRON_TRIGGERED: return "TASK_CRON_TRIGGERED";
        case SecurityEventType::TASK_CDC_TRIGGERED: return "TASK_CDC_TRIGGERED";
        case SecurityEventType::TASK_MANUAL_TRIGGERED: return "TASK_MANUAL_TRIGGERED";
        case SecurityEventType::TASK_TIMEOUT: return "TASK_TIMEOUT";
        case SecurityEventType::TASK_RESOURCE_LIMIT_EXCEEDED: return "TASK_RESOURCE_LIMIT_EXCEEDED";
        case SecurityEventType::TASK_ANOMALY_DETECTED: return "TASK_ANOMALY_DETECTED";
        // Sharding Events
        case SecurityEventType::SHARD_SPLIT: return "SHARD_SPLIT";
        case SecurityEventType::SHARD_MERGE: return "SHARD_MERGE";
        case SecurityEventType::SHARD_LIVE_MIGRATION_STARTED: return "SHARD_LIVE_MIGRATION_STARTED";
        case SecurityEventType::SHARD_LIVE_MIGRATION_COMPLETED: return "SHARD_LIVE_MIGRATION_COMPLETED";
        case SecurityEventType::SHARD_LIVE_MIGRATION_FAILED: return "SHARD_LIVE_MIGRATION_FAILED";
        case SecurityEventType::AI_TOOL_CALL: return "AI_TOOL_CALL";
        case SecurityEventType::AI_APPROVAL_REQUIRED: return "AI_APPROVAL_REQUIRED";
        case SecurityEventType::AI_OPERATION_EXECUTED: return "AI_OPERATION_EXECUTED";
        case SecurityEventType::AI_SNAPSHOT_CREATED: return "AI_SNAPSHOT_CREATED";
        case SecurityEventType::AI_OPERATION_DENIED: return "AI_OPERATION_DENIED";
        case SecurityEventType::AI_OPERATION_EXPIRED: return "AI_OPERATION_EXPIRED";
        case SecurityEventType::AI_ROLLBACK_EXECUTED: return "AI_ROLLBACK_EXECUTED";
        case SecurityEventType::AI_CLEANUP_EXECUTED: return "AI_CLEANUP_EXECUTED";
        // Generic
        case SecurityEventType::CUSTOM_EVENT: return "CUSTOM_EVENT";
        // Auth Wave4B additions (A4, A5, A6)
        case SecurityEventType::PERMISSION_CHANGED: return "PERMISSION_CHANGED";
        case SecurityEventType::KEY_ROTATION_FAILED: return "KEY_ROTATION_FAILED";
        case SecurityEventType::KEY_REVOCATION_FAILED: return "KEY_REVOCATION_FAILED";
        default: return "UNKNOWN";
    }
}

/**
 * @brief Log a security event.
 * @param[in] event_type Security event type.
 * @param[in] user_id Identifier of the user.
 * @param[in] resource Input parameter.
 * @param[in] details Event payload/details.
 * @details Calls: securityEventTypeToString(), std::chrono::system_clock::now(), time_since_epoch(), count(), is_null(), empty(), THEMIS_WARN(), logEvent().
 */
void AuditLogger::logSecurityEvent(
    SecurityEventType event_type,
    const std::string& user_id,
    const std::string& resource,
    const nlohmann::json& details
) {
    nlohmann::json event = {
        {"event_type", securityEventTypeToString(event_type)},
        {"user_id", user_id},
        {"resource", resource},
        {"timestamp", std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count()}
    };
    
    if (!details.is_null() && !details.empty()) {
        event["details"] = details;
    }
    
    // Log severity based on event type
    if (event_type == SecurityEventType::LOGIN_FAILED ||
        event_type == SecurityEventType::UNAUTHORIZED_ACCESS ||
        event_type == SecurityEventType::PRIVILEGE_ESCALATION_ATTEMPT ||
        event_type == SecurityEventType::BRUTE_FORCE_DETECTED ||
        event_type == SecurityEventType::INTEGRITY_VIOLATION) {
        event["severity"] = "HIGH";
        THEMIS_WARN("Security event: {} - User: {} - Resource: {}", 
            securityEventTypeToString(event_type), user_id, resource);
    } else if (event_type == SecurityEventType::RATE_LIMIT_EXCEEDED ||
               event_type == SecurityEventType::PERMISSION_DENIED ||
               event_type == SecurityEventType::EXPORT_DENIED ||
               event_type == SecurityEventType::SUSPICIOUS_ACTIVITY) {
        event["severity"] = "MEDIUM";
    } else {
        event["severity"] = "LOW";
    }
    
    logEvent(event);
}

std::string AuditLogger::checkpointJournalPath() const {
    return cfg_.chain_state_file + ".journal";
}

nlohmann::json AuditLogger::loadLastCheckpoint() const {
    if (last_checkpoint_loaded_) {
        return last_checkpoint_;
    }

    const auto anchor = loadCheckpointAnchor();
    const auto journal_path = checkpointJournalPath();
    std::error_code error;
    if (!std::filesystem::exists(journal_path, error)) {
        if (error) {
            throw std::runtime_error(
                "Unable to inspect audit checkpoint journal");
        }
        if (!anchor.is_null() &&
            (anchor.value("generation", 1ULL) != 0ULL ||
             anchor.value("operation", std::string()) != "genesis" ||
             anchor.value("entry_count", 1ULL) != 0ULL ||
             anchor.value("head_hash", std::string()) !=
                 std::string(64, '0'))) {
            throw std::runtime_error(
                "Audit checkpoint journal is missing behind an external anchor");
        }
        last_checkpoint_ = nullptr;
        last_checkpoint_loaded_ = true;
        return nullptr;
    }

    std::ifstream input(journal_path, std::ios::binary);
    if (!input.is_open()) {
        throw std::runtime_error(
            "Unable to open audit checkpoint journal");
    }
    nlohmann::json last = nullptr;
    std::uint64_t expected_generation = 1;
    bool anchor_matched = false;
    std::uintmax_t anchor_offset = 0;
    std::uintmax_t journal_offset = 0;
    std::size_t uncommitted_records = 0;
    std::size_t records_seen = 0;
    std::string line;
    while (std::getline(input, line)) {
        ++records_seen;
        if (anchor_matched) {
            ++uncommitted_records;
            if (uncommitted_records > 1) {
                throw std::runtime_error(
                    "Audit checkpoint journal contains multiple uncommitted records");
            }
        }
        if (line.empty()) {
            if (anchor_matched) {
                break;
            }
            throw std::runtime_error(
                "Audit checkpoint journal contains an empty record");
        }
        nlohmann::json checkpoint;
        try {
            checkpoint = nlohmann::json::parse(line);
        } catch (...) {
            if (anchor_matched && uncommitted_records == 1) {
                break;
            }
            throw;
        }
        if (!checkpoint.is_object() ||
            checkpoint.value("generation", 0ULL) != expected_generation ||
            !checkpoint.contains("head_hash") ||
            !checkpoint.at("head_hash").is_string() ||
            !checkpoint.contains("entry_count") ||
            !checkpoint.at("entry_count").is_number_unsigned() ||
            !checkpoint.contains("operation") ||
            !checkpoint.at("operation").is_string() ||
            !checkpoint.contains("last_timestamp_ms") ||
            !checkpoint.at("last_timestamp_ms").is_number_integer() ||
            !checkpoint.contains("signature") ||
            !checkpoint.at("signature").is_object()) {
            throw std::runtime_error(
                "Audit checkpoint journal is malformed or non-monotonic");
        }
        verifyCheckpointSignature(checkpoint);
        last = checkpoint;
        journal_offset += line.size() + 1;
        if (anchor.is_object() && checkpoint == anchor) {
            anchor_matched = true;
            anchor_offset = journal_offset;
        }
        ++expected_generation;
    }
    const bool anchor_is_genesis =
        !anchor.is_null() &&
        anchor.value("generation", 1ULL) == 0ULL &&
        anchor.value("operation", std::string()) == "genesis" &&
        anchor.value("entry_count", 1ULL) == 0ULL;
    if (anchor.is_null()) {
        throw std::runtime_error(
            "Audit checkpoint external anchor is unavailable");
    }
    if (!anchor_is_genesis && !anchor_matched) {
        throw std::runtime_error(
            "Audit checkpoint journal diverged from the external anchor");
    }
    if (anchor_matched && (uncommitted_records != 0 || last != anchor)) {
        input.close();
        std::filesystem::resize_file(journal_path, anchor_offset);
        syncFileToDisk(journal_path);
        last = anchor;
    } else if (anchor_is_genesis && !last.is_null()) {
        input.close();
        if (records_seen > 1) {
            throw std::runtime_error(
                "Audit checkpoint journal contains multiple uncommitted records");
        }
        std::filesystem::resize_file(journal_path, 0);
        syncFileToDisk(journal_path);
        last = nullptr;
    }
    last_checkpoint_ = last;
    last_checkpoint_loaded_ = true;
    return last;
}

void AuditLogger::verifyCheckpointSignature(
    const nlohmann::json& checkpoint) const {
    if (!checkpoint.contains("signature") ||
        !checkpoint.at("signature").is_object()) {
        throw std::runtime_error("Audit checkpoint signature is malformed");
    }
    const auto& encoded_signature = checkpoint.at("signature");
    if (!encoded_signature.contains("signature_id") ||
        !encoded_signature.at("signature_id").is_string() ||
        !encoded_signature.contains("algorithm") ||
        !encoded_signature.at("algorithm").is_string() ||
        !encoded_signature.contains("signature_b64") ||
        !encoded_signature.at("signature_b64").is_string() ||
        !encoded_signature.contains("cert_serial") ||
        !encoded_signature.at("cert_serial").is_string()) {
        throw std::runtime_error("Audit checkpoint signature is malformed");
    }
    if (!pki_) {
        throw std::runtime_error(
            "Audit checkpoint verification provider is unavailable");
    }
    auto signed_checkpoint = checkpoint;
    signed_checkpoint.erase("signature");
    const auto payload = signed_checkpoint.dump();
    const std::vector<std::uint8_t> payload_bytes(
        payload.begin(), payload.end());
    SignatureResult signature;
    signature.ok = true;
    signature.signature_id =
        encoded_signature.at("signature_id").get<std::string>();
    signature.algorithm =
        encoded_signature.at("algorithm").get<std::string>();
    signature.signature_b64 =
        encoded_signature.at("signature_b64").get<std::string>();
    signature.cert_serial =
        encoded_signature.at("cert_serial").get<std::string>();
    if (signature.signature_b64.empty() ||
        !pki_->verifyHash(sha256(payload_bytes), signature)) {
        throw std::runtime_error(
            "Audit checkpoint signature verification failed");
    }
}

nlohmann::json AuditLogger::loadCheckpointAnchor() const {
    std::error_code error;
    if (!std::filesystem::exists(cfg_.checkpoint_anchor_path, error)) {
        if (error) {
            throw std::runtime_error(
                "Unable to inspect audit checkpoint anchor");
        }
        return nullptr;
    }
    std::ifstream input(
        cfg_.checkpoint_anchor_path, std::ios::binary);
    if (!input.is_open()) {
        throw std::runtime_error(
            "Unable to open audit checkpoint anchor");
    }
    nlohmann::json anchor;
    input >> anchor;
    verifyCheckpointSignature(anchor);
    return anchor;
}

void AuditLogger::appendCheckpoint(
    const std::string& operation,
    const std::string& head_hash,
    std::uint64_t entry_count,
    std::int64_t last_timestamp_ms) {
    const auto journal_path = checkpointJournalPath();
    std::filesystem::create_directories(
        std::filesystem::path(journal_path).parent_path());
    const auto previous = loadLastCheckpoint();
    const auto external_anchor = loadCheckpointAnchor();
    if (operation == "append") {
        const auto anchored_count =
            external_anchor.value("entry_count", 0ULL);
        const auto anchored_generation =
            external_anchor.value("generation", 0ULL);
        if (external_anchor.is_null() ||
            entry_count != anchored_count + 1 ||
            (previous.is_null() && anchored_generation != 0ULL) ||
            (!previous.is_null() && previous != external_anchor)) {
            throw std::runtime_error(
                "Audit append checkpoint is not a monotonic advance");
        }
    } else if (operation == "purge") {
        if (external_anchor.is_null() ||
            previous.is_null() ||
            previous != external_anchor ||
            entry_count >= external_anchor.value("entry_count", 0ULL)) {
            throw std::runtime_error(
                "Audit purge checkpoint is not bound to the current anchor");
        }
    }
    nlohmann::json checkpoint = {
        {"generation", previous.is_null()
                           ? 1ULL
                           : previous.at("generation").get<std::uint64_t>() + 1},
        {"operation", operation},
        {"head_hash", head_hash},
        {"entry_count", entry_count},
        {"last_timestamp_ms", last_timestamp_ms}
    };
    if (!pki_) {
        throw std::runtime_error(
            "Audit checkpoint signing provider is unavailable");
    }
    const auto payload = checkpoint.dump();
    const std::vector<std::uint8_t> payload_bytes(
        payload.begin(), payload.end());
    const auto signature = pki_->signHash(sha256(payload_bytes));
    if (!signature.ok || signature.signature_b64.empty()) {
        throw std::runtime_error(
            "Unable to sign audit checkpoint");
    }
    checkpoint["signature"] = {
        {"signature_id", signature.signature_id},
        {"algorithm", signature.algorithm},
        {"signature_b64", signature.signature_b64},
        {"cert_serial", signature.cert_serial}
    };
    const auto journal_snapshot = snapshotAuditFile(journal_path);
    const auto anchor_snapshot =
        snapshotAuditFile(cfg_.checkpoint_anchor_path);
    try {
        std::ofstream output(journal_path, std::ios::app | std::ios::binary);
        if (!output) {
            throw std::runtime_error(
                "Unable to open audit checkpoint journal");
        }
        output << checkpoint.dump() << '\n';
        output.flush();
        if (!output) {
            throw std::runtime_error(
                "Unable to persist audit checkpoint");
        }
        output.close();
        if (cfg_.enable_fsync) {
            syncFileToDisk(journal_path);
        }

        const auto anchor_path =
            std::filesystem::path(cfg_.checkpoint_anchor_path);
        const auto anchor_parent = anchor_path.parent_path();
        if (!anchor_parent.empty()) {
            std::filesystem::create_directories(anchor_parent);
        }
        const auto anchor_temporary =
            std::filesystem::path(cfg_.checkpoint_anchor_path + ".tmp");
        std::ofstream anchor_output(
            anchor_temporary, std::ios::trunc | std::ios::binary);
        if (!anchor_output) {
            throw std::runtime_error(
                "Unable to open audit checkpoint anchor");
        }
        anchor_output << checkpoint.dump();
        anchor_output.flush();
        if (!anchor_output) {
            throw std::runtime_error(
                "Unable to persist audit checkpoint anchor");
        }
        anchor_output.close();
        if (cfg_.enable_fsync) {
            syncFileToDisk(anchor_temporary.string());
        }
        replaceAuditFile(anchor_temporary, anchor_path);
        if (cfg_.enable_fsync) {
            syncDirectoryToDisk(anchor_path);
        }
        last_checkpoint_ = checkpoint;
        last_checkpoint_loaded_ = true;
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove(
            std::filesystem::path(cfg_.checkpoint_anchor_path + ".tmp"),
            ignored);
        try {
            rollbackAuditAppend(journal_path, journal_snapshot);
            rollbackAuditAppend(
                cfg_.checkpoint_anchor_path, anchor_snapshot);
        } catch (const std::exception& rollback_error) {
            throw std::runtime_error(
                std::string("Audit checkpoint rollback failed: ") +
                rollback_error.what());
        }
        throw;
    }
}

void AuditLogger::recoverPurgeCrash() {
    const auto log_backup =
        std::filesystem::path(cfg_.log_path + ".purge.backup");
    const auto state_backup =
        std::filesystem::path(cfg_.chain_state_file + ".purge.backup");
    const auto log_temporary =
        std::filesystem::path(cfg_.log_path + ".purge.tmp");
    const auto state_temporary =
        std::filesystem::path(cfg_.chain_state_file + ".purge.tmp");
    const bool has_log_backup = std::filesystem::exists(log_backup);
    const bool has_state_backup = std::filesystem::exists(state_backup);
    if (!has_log_backup && has_state_backup) {
        throw std::runtime_error(
            "Audit purge recovery found orphaned chain-state backup");
    }

    if (has_log_backup) {
        const auto checkpoint = loadLastCheckpoint();
        const auto backup = deriveAuditChainState(log_backup.string());
        const bool checkpoint_is_backup =
            !checkpoint.is_null() &&
            checkpoint.value("head_hash", std::string()) == backup.head_hash &&
            checkpoint.value("entry_count", 0ULL) == backup.entry_count;

        const bool active_is_commit =
            std::filesystem::exists(cfg_.log_path) &&
            [&] {
                try {
                    const auto active =
                        deriveAuditChainState(cfg_.log_path);
                    return !checkpoint.is_null() &&
                           checkpoint.value("head_hash", std::string()) ==
                               active.head_hash &&
                           checkpoint.value("entry_count", 0ULL) ==
                               active.entry_count;
                } catch (...) {
                    return false;
                }
            }();

        if (active_is_commit && !checkpoint_is_backup) {
            std::filesystem::remove(log_backup);
            if (has_state_backup) {
                std::filesystem::remove(state_backup);
            }
        } else {
            std::error_code error;
            std::filesystem::remove(cfg_.log_path, error);
            std::filesystem::rename(log_backup, cfg_.log_path, error);
            if (error) {
                throw std::runtime_error(
                    "Unable to roll back interrupted audit purge log");
            }
            if (has_state_backup) {
                std::filesystem::remove(cfg_.chain_state_file, error);
                std::filesystem::rename(
                    state_backup, cfg_.chain_state_file, error);
                if (error) {
                    throw std::runtime_error(
                        "Unable to roll back interrupted audit purge state");
                }
            }
        }
        if (cfg_.enable_fsync) {
            syncFileToDisk(cfg_.log_path);
            if (std::filesystem::exists(cfg_.chain_state_file)) {
                syncFileToDisk(cfg_.chain_state_file);
            }
            syncDirectoryToDisk(std::filesystem::path(cfg_.log_path));
            syncDirectoryToDisk(
                std::filesystem::path(cfg_.chain_state_file));
        }
    }

    std::error_code ignored;
    std::filesystem::remove(log_temporary, ignored);
    std::filesystem::remove(state_temporary, ignored);
    if (cfg_.enable_fsync) {
        syncDirectoryToDisk(log_temporary);
        syncDirectoryToDisk(state_temporary);
    }
}


/**
 * @brief Load Chain State.
 * @details Calls: lock(), std::filesystem::exists(), std::string(), std::chrono::system_clock::now(), ifs(), value(), contains(), std::chrono::system_clock::time_point().
 */
void AuditLogger::loadChainState() {
    std::lock_guard<std::mutex> lock(chain_mu_);

    std::error_code file_status_error;
    const bool state_exists =
        std::filesystem::exists(cfg_.chain_state_file, file_status_error);
    if (file_status_error) {
        throw std::runtime_error("Unable to inspect audit chain state file");
    }
    if (!state_exists) {
        // Initialize empty chain
        last_hash_ = std::string(64, '0'); // Genesis hash
        entry_count_ = 0;
        last_timestamp_ = std::chrono::system_clock::now();
        return;
    }
    
    try {
        std::ifstream ifs(cfg_.chain_state_file);
        nlohmann::json state;
        ifs >> state;
        
        last_hash_ = state.value("last_hash", std::string(64, '0'));
        entry_count_ = state.value("entry_count", 0ull);
        
        if (state.contains("last_timestamp_ms")) {
            auto ms = state["last_timestamp_ms"].get<uint64_t>();
            last_timestamp_ = std::chrono::system_clock::time_point(
                std::chrono::milliseconds(ms));
        }
        
        THEMIS_INFO("Loaded audit chain state: {} entries, last_hash={}...", 
            entry_count_, last_hash_.substr(0, 16));
    } catch (const std::exception&) {
        THEMIS_WARN(
            "Audit chain state {} is invalid; startup will reconcile it "
            "from the verified log head",
            auditFileLabel(cfg_.chain_state_file));
        last_hash_ = std::string(64, '0');
        entry_count_ = 0;
        last_timestamp_ = std::chrono::system_clock::now();
    }
}

/**
 * @brief Save Chain State.
 * @details Calls: time_since_epoch(), count(), std::filesystem::path(), std::filesystem::create_directories(), parent_path(), ofs(), dump(), THEMIS_ERROR().
 */
void AuditLogger::saveChainState(bool publish_checkpoint) {
    // Assumes chain_mu_ is already locked by caller
    nlohmann::json state = {
        {"last_hash", last_hash_},
        {"entry_count", entry_count_},
        {"last_timestamp_ms", std::chrono::duration_cast<std::chrono::milliseconds>(
            last_timestamp_.time_since_epoch()).count()}
    };
    
    try {
        auto path = std::filesystem::path(cfg_.chain_state_file);
        std::filesystem::create_directories(path.parent_path());
        
        std::ofstream ofs(cfg_.chain_state_file, std::ios::trunc | std::ios::binary);
        ofs << state.dump(2);
        ofs.flush();
        if (!ofs) {
            throw std::runtime_error("Audit chain state write failed");
        }
        ofs.close();
        if (cfg_.enable_fsync) {
            syncFileToDisk(cfg_.chain_state_file);
        }
        if (publish_checkpoint) {
            appendCheckpoint(
                "append",
                last_hash_,
                entry_count_,
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    last_timestamp_.time_since_epoch()).count());
        }
    } catch (const std::exception&) {
        THEMIS_ERROR("Failed to save audit chain state file {}",
                     auditFileLabel(cfg_.chain_state_file));
        throw;
    }
}

std::string AuditLogger::computeEntryHash(const nlohmann::json& entry) const {
    // Hash the JSON entry concatenated with previous hash
    std::string to_hash = last_hash_ + entry.dump();
    std::vector<uint8_t> bytes(to_hash.begin(), to_hash.end());
    auto hash_bytes = sha256(bytes);
    
    // Convert to hex string
    std::ostringstream oss = {};
    for (auto b : hash_bytes) {
        oss << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(b);
    }
    return oss.str();
}

/**
 * @brief Verify Chain Integrity.
 * @return True when the operation succeeds.
 * @details Calls: std::filesystem::exists(), ifs(), std::string(), std::getline(), empty(), nlohmann::json::parse(), contains(), THEMIS_WARN().
 */
bool AuditLogger::verifyChainIntegrity() {
    if (!cfg_.enable_hash_chain) {
        return true; // Chain disabled, nothing to verify
    }
    
    std::error_code file_status_error;
    if (!std::filesystem::exists(cfg_.log_path, file_status_error)) {
        if (file_status_error) {
            THEMIS_ERROR("Unable to inspect audit log file {}",
                         auditFileLabel(cfg_.log_path));
            return false;
        }
        return true; // No log file yet, chain is valid
    }
    
    try {
        std::ifstream ifs(cfg_.log_path);
        std::string line = {};
        std::string expected_prev_hash = std::string(64, '0'); // Genesis
        uint64_t line_num = 0;
        
        while (std::getline(ifs, line)) {
            if (line.empty()) {
              continue;
            }
            
            line_num++;
            nlohmann::json entry = nlohmann::json::parse(line);
            
            if (!entry.contains("chain_entry") || !entry.contains("prev_hash")) {
                THEMIS_ERROR(
                    "Entry {} missing required chain fields", line_num);
                return false;
            }
            
            std::string prev_hash = entry["prev_hash"];
            if (prev_hash != expected_prev_hash) {
                THEMIS_ERROR("Chain integrity violation at entry {}: expected prev_hash={}, got={}",
                    line_num, expected_prev_hash.substr(0, 16), prev_hash.substr(0, 16));
                return false;
            }
            
            // Compute hash for this entry
            std::string to_hash = prev_hash + entry.dump();
            std::vector<uint8_t> bytes(to_hash.begin(), to_hash.end());
            auto hash_bytes = sha256(bytes);
            
            expected_prev_hash = themis::hash::bytes_to_hex(hash_bytes.data(), hash_bytes.size());
        }
        
        THEMIS_INFO("Audit log chain verified: {} entries, last_hash={}...", 
            line_num, expected_prev_hash.substr(0, 16));
        return true;
        
    } catch (const std::exception&) {
        THEMIS_ERROR("Audit chain verification failed for {}",
                     auditFileLabel(cfg_.log_path));
        return false;
    }
}

nlohmann::json AuditLogger::getChainState() const {
    /**
     * @brief Lock.
     * @param[in] chain_mu_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(chain_mu_);
    return {
        {"last_hash", last_hash_},
        {"entry_count", entry_count_},
        {"last_timestamp_ms", std::chrono::duration_cast<std::chrono::milliseconds>(
            last_timestamp_.time_since_epoch()).count()},
        {"chain_enabled", cfg_.enable_hash_chain}
    };
}


/**
 * @brief Forward To Siem.
 * @param[in] event Input parameter.
 * @details Calls: contains(), formatAsCef(), formatAsSyslog(), formatAsJson(), socket(), THEMIS_ERROR(), htons(), inet_pton().
 */
void AuditLogger::forwardToSiem(const nlohmann::json& event) {
    if (!cfg_.enable_siem) {
        return;
    }
    
    // Determine event type if available
    SecurityEventType event_type = SecurityEventType::CUSTOM_EVENT;
    if (event.contains("event_type")) {
        std::string event_type_str = event["event_type"].get<std::string>();
        // Map string back to enum for formatting (simplified approach)
        // In production, might want a proper reverse mapping
    }
    
    // Format the message based on configured format
    std::string formatted_message = {};
    if (cfg_.siem_format == "cef") {
        formatted_message = formatAsCef(event, event_type);
    } else if (cfg_.siem_format == "syslog") {
        formatted_message = formatAsSyslog(event, event_type);
    } else { // json (default)
        formatted_message = formatAsJson(event);
    }
    
    if (cfg_.siem_type == "syslog") {
        // RFC 5424 Syslog format (POSIX only)
#ifndef _WIN32
        int sock = socket(AF_INET, SOCK_DGRAM, 0);
        if (sock < 0) {
            THEMIS_ERROR("Failed to create syslog socket");
            return;
        }

        struct sockaddr_in addr;
        addr.sin_family = AF_INET;
        addr.sin_port = htons(cfg_.siem_port);
        inet_pton(AF_INET, cfg_.siem_host.c_str(), &addr.sin_addr);

        sendto(sock, formatted_message.c_str(),formatted_message.size(), 0,
               (struct sockaddr*)&addr, sizeof(addr));

        close(sock);
#else
        THEMIS_WARN("Syslog SIEM forwarding is not supported on Windows");
#endif
        
    } else if (cfg_.siem_type == "splunk") {
        // Splunk HEC (HTTP Event Collector) via libcurl
        {
            // Wrap the formatted event in a Splunk HEC envelope
            nlohmann::json hec_payload;
            hec_payload["event"] = formatted_message;
            hec_payload["sourcetype"] = "_json";
            hec_payload["source"]     = "themisdb";
            std::string body = hec_payload.dump();

            std::string url = "https://" + cfg_.siem_host + ":" +
                              std::to_string(cfg_.siem_port) + "/services/collector/event";

            CURL* curl = curl_easy_init();
            if (!curl) {
                THEMIS_ERROR("Splunk SIEM: failed to init curl");
                return;
            }

            struct curl_slist* headers = nullptr;
            std::string auth_header = "Authorization: Splunk " + cfg_.splunk_token;
            headers = curl_slist_append(headers, "Content-Type: application/json");
            headers = curl_slist_append(headers, auth_header.c_str());

            curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
            curl_easy_setopt(curl, CURLOPT_POST, 1L);
            curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.c_str());
            curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(body.size()));
            curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
            curl_easy_setopt(curl, CURLOPT_TIMEOUT, 5L);
            curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 3L);
            curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
            curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
            // Use the configured CA bundle when provided; otherwise libcurl falls
            // back to the system default bundle.  Warn if neither is available.
            if (!cfg_.siem_ca_bundle_path.empty()) {
                curl_easy_setopt(curl, CURLOPT_CAINFO, cfg_.siem_ca_bundle_path.c_str());
            } else {
                THEMIS_WARN("Splunk SIEM: siem_ca_bundle_path not set – relying on system CA bundle");
            }
            // Discard response body
            curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION,
                             +[](char*, size_t s, size_t n, void*) -> size_t { return s * n; });

            CURLcode rc = curl_easy_perform(curl);
            if (rc != CURLE_OK) {
                THEMIS_WARN("Splunk SIEM forward failed: {}", curl_easy_strerror(rc));
            }

            curl_slist_free_all(headers);
            curl_easy_cleanup(curl);
        }
        
    } else if (cfg_.siem_type == "elastic") {
        // Elasticsearch _doc API via libcurl
        {
            std::string url = "http://" + cfg_.siem_host + ":" +
                              std::to_string(cfg_.siem_port) + "/" +
                              cfg_.elastic_index + "/_doc";

            CURL* curl = curl_easy_init();
            if (!curl) {
                THEMIS_ERROR("Elasticsearch SIEM: failed to init curl");
                return;
            }

            struct curl_slist* headers = nullptr;
            headers = curl_slist_append(headers, "Content-Type: application/json");

            curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
            curl_easy_setopt(curl, CURLOPT_POST, 1L);
            curl_easy_setopt(curl, CURLOPT_POSTFIELDS, formatted_message.c_str());
            curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE,
                             static_cast<long>(formatted_message.size()));
            curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
            curl_easy_setopt(curl, CURLOPT_TIMEOUT, 5L);
            curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 3L);
            curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION,
                             +[](char*, size_t s, size_t n, void*) -> size_t { return s * n; });

            CURLcode rc = curl_easy_perform(curl);
            if (rc != CURLE_OK) {
                THEMIS_WARN("Elasticsearch SIEM forward failed: {}", curl_easy_strerror(rc));
            }

            curl_slist_free_all(headers);
            curl_easy_cleanup(curl);
        }
    }
}

/**
 * @brief Flush.
 * @details Calls: lock().
 */
void AuditLogger::flush() {
    std::lock_guard<std::mutex> lock(file_mu_);
    // flush() is already called within appendJsonLine when file is opened
    // This method is kept for API compatibility
}


/**
 * @brief Log Error Context.
 * @param[in] ctx Input parameter.
 * @details Calls: nlohmann::json::parse(), toJSON(), lock(), appendJsonLine(), what().
 */
void AuditLogger::logErrorContext(const ErrorContext& ctx) {
    // Create an audit event representing the error context
    nlohmann::json error_event = nlohmann::json::parse(ctx.toJSON());
    error_event["event_type"] = "DIAGNOSTIC_ERROR";
    error_event["severity_level"] = static_cast<int>(ctx.severity);
    error_event["is_recoverable"] = ctx.is_recoverable;
    
    // Log diagnostically - use simplified path to avoid recursion
    try {
        // Append directly without full encryption/chain processing
        // to prevent recursive failures during error logging. appendJsonLine
        // owns the file lock.
        std::lock_guard<std::mutex> lock(chain_mu_);
        appendJsonLine(error_event);
    }
    catch (const std::exception &) {
        std::cerr << "AUDIT_ERROR_CONTEXT_FAILED: audit backend unavailable; code="
                  << static_cast<unsigned int>(ctx.code) << std::endl;
    }
}


std::vector<AuditLogger::AuditLogEntry> AuditLogger::enumerateEntries() const {
    std::vector<AuditLogEntry> entries;
    
    std::error_code file_status_error;
    if (!std::filesystem::exists(cfg_.log_path, file_status_error)) {
        if (file_status_error) {
            THEMIS_ERROR("Unable to inspect audit log file {}",
                         auditFileLabel(cfg_.log_path));
        }
        return entries;
    }
    
    try {
        std::ifstream ifs(cfg_.log_path);
        std::string line = {};
        uint64_t entry_num = 0;
        
        while (std::getline(ifs, line)) {
            if (line.empty()) {
              continue;
            }
            
            try {
                nlohmann::json record = nlohmann::json::parse(line);
                
                AuditLogEntry entry;
                entry.entry_number = entry_num++;
                entry.record = record;
                
                // Extract timestamp from record
                if (record.contains("ts")) {
                    auto ts_ms = record["ts"].get<uint64_t>();
                    entry.timestamp = std::chrono::system_clock::time_point(
                        std::chrono::milliseconds(ts_ms));
                } else {
                    // Missing timestamp is suspicious - log warning and use current time
                    THEMIS_WARN("Audit log entry at line {} missing timestamp field - possible data corruption", entry_num + 1);
                    entry.timestamp = std::chrono::system_clock::now();
                }
                
                entries.push_back(entry);
                
            } catch (const std::exception& e) {
                THEMIS_WARN("Failed to parse audit log entry {}: {}", entry_num, e.what());
            }
        }
        
        THEMIS_INFO("Enumerated {} audit log entries from {}",
                    entries.size(), auditFileLabel(cfg_.log_path));
        
    } catch (const std::exception&) {
        THEMIS_ERROR("Failed to enumerate audit entries from {}",
                     auditFileLabel(cfg_.log_path));
    }
    
    return entries;
}

/**
 * @brief Archive Old Entries.
 * @param[in] older_than Input parameter.
 * @param[in] archive_path Path to the archive.
 * @return Return value.
 * @details Calls: lock(), std::filesystem::exists(), ifs(), std::getline(), empty(), nlohmann::json::parse(), contains(), std::chrono::system_clock::time_point().
 */
size_t AuditLogger::archiveOldEntries(std::chrono::system_clock::time_point older_than,
                                      const std::string& archive_path) {
    std::scoped_lock lock(file_mu_);
    
    std::error_code file_status_error;
    if (!std::filesystem::exists(cfg_.log_path, file_status_error)) {
        if (file_status_error) {
            THEMIS_ERROR("Unable to inspect audit log file {}",
                         auditFileLabel(cfg_.log_path));
        }
        return 0;
    }
    
    try {
        // Read all entries
        std::ifstream ifs(cfg_.log_path);
        std::string line = {};
        std::vector<std::string> kept_entries;
        std::vector<std::string> archived_entries;
        
        while (std::getline(ifs, line)) {
            if (line.empty()) {
              continue;
            }
            
            try {
                nlohmann::json record = nlohmann::json::parse(line);
                
                // Extract timestamp
                std::chrono::system_clock::time_point entry_ts;
                if (record.contains("ts")) {
                    auto ts_ms = record["ts"].get<uint64_t>();
                    entry_ts = std::chrono::system_clock::time_point(
                        std::chrono::milliseconds(ts_ms));
                } else {
                    // If no timestamp, keep the entry (don't archive unknown)
                    kept_entries.push_back(line);
                    continue;
                }
                
                // Check if entry should be archived
                if (entry_ts < older_than) {
                    archived_entries.push_back(line);
                } else {
                    kept_entries.push_back(line);
                }
                
            } catch (const nlohmann::json::exception &) {
                // Keep unparseable entries to avoid data loss
                kept_entries.push_back(line);
            } catch (const std::exception &) {
                // Keep unparseable entries to avoid data loss
                kept_entries.push_back(line);
            } catch (const std::string &) {
                // Keep unparseable entries to avoid data loss
                kept_entries.push_back(line);
            } catch (const char *) {
                // Keep unparseable entries to avoid data loss
                kept_entries.push_back(line);
            }
        }
        ifs.close();
        
        // If nothing to archive, return early
        if (archived_entries.empty()) {
            return 0;
        }
        
        // Write archived entries to archive file (append)
        auto archive_dir = std::filesystem::path(archive_path).parent_path();
        std::filesystem::create_directories(archive_dir);
        
        std::ofstream archive_ofs(archive_path, std::ios::app);
        if (!archive_ofs.is_open() || !archive_ofs.good()) {
            THEMIS_ERROR("Failed to open audit archive file for writing: {}",
                         auditFileLabel(archive_path));
            return 0;
        }
        
        for (const auto& entry : archived_entries) {
            archive_ofs << entry << "\n";
        }
        archive_ofs.close();
        
        // Rewrite main log file with only kept entries
        std::ofstream main_ofs(cfg_.log_path, std::ios::trunc);
        if (!main_ofs.is_open() || !main_ofs.good()) {
            THEMIS_ERROR("Failed to open main audit log file for rewriting: {}",
                         auditFileLabel(cfg_.log_path));
            return 0;
        }
        
        for (const auto& entry : kept_entries) {
            main_ofs << entry << "\n";
        }
        main_ofs.close();
        
        THEMIS_INFO("Archived {} audit log entries to {} (kept {} entries)",
                    archived_entries.size(), auditFileLabel(archive_path),kept_entries.size());
        
        return archived_entries.size();
        
    } catch (const std::exception&) {
        THEMIS_ERROR("Failed to archive audit entries from {}",
                     auditFileLabel(cfg_.log_path));
        return 0;
    }
}

/**
 * @brief Purge Old Entries.
 * @param[in] older_than Input parameter.
 * @return Return value.
 * @details Calls: lock(), std::filesystem::exists(), ifs(), std::getline(), empty(), nlohmann::json::parse(), contains(), std::chrono::system_clock::time_point().
 */
size_t AuditLogger::purgeOldEntries(std::chrono::system_clock::time_point older_than) {
    std::scoped_lock lock(chain_mu_, file_mu_);

    const auto original = deriveAuditChainState(cfg_.log_path);
    if (original.entry_count == 0) {
        return 0;
    }
    const auto checkpoint = loadLastCheckpoint();
    const auto external_anchor = loadCheckpointAnchor();
    if (checkpoint.is_null() ||
        checkpoint != external_anchor ||
        checkpoint.value("head_hash", std::string()) != original.head_hash ||
        checkpoint.value("entry_count", 0ULL) != original.entry_count ||
        last_hash_ != original.head_hash ||
        entry_count_ != original.entry_count) {
        throw std::runtime_error(
            "Audit purge source diverged from the external checkpoint");
    }

    std::ifstream input(cfg_.log_path, std::ios::binary);
    if (!input.is_open()) {
        throw std::runtime_error("Audit log is unavailable for purge");
    }

    std::vector<std::string> rewritten_entries;
    std::size_t purged_count = 0;
    std::string previous_hash(64, '0');
    std::int64_t last_timestamp_ms = 0;
    std::string line;
    while (std::getline(input, line)) {
        if (line.empty()) {
            throw std::runtime_error("Audit purge found an empty record");
        }
        auto record = nlohmann::json::parse(line);
        if (!record.is_object() ||
            !record.contains("ts") || !record.at("ts").is_number_integer()) {
            throw std::runtime_error(
                "Audit purge found a record with invalid timestamp");
        }
        const auto timestamp_ms = record.at("ts").get<std::int64_t>();
        const auto timestamp = std::chrono::system_clock::time_point(
            std::chrono::milliseconds(timestamp_ms));
        if (timestamp < older_than) {
            ++purged_count;
            continue;
        }

        record["chain_entry"] =
            static_cast<std::uint64_t>(rewritten_entries.size());
        record["prev_hash"] = previous_hash;
        const auto rewritten = record.dump();
        rewritten_entries.push_back(rewritten);
        previous_hash = hashAuditRecord(previous_hash, record);
        last_timestamp_ms = timestamp_ms;
    }
    input.close();

    if (purged_count == 0) {
        return 0;
    }

    const auto log_path = std::filesystem::path(cfg_.log_path);
    const auto state_path = std::filesystem::path(cfg_.chain_state_file);
    const auto temporary_log =
        log_path.string() + ".purge.tmp";
    const auto temporary_state =
        state_path.string() + ".purge.tmp";
    const auto backup_log =
        log_path.string() + ".purge.backup";
    const auto backup_state =
        state_path.string() + ".purge.backup";
    const auto journal_snapshot =
        snapshotAuditFile(checkpointJournalPath());
    const auto anchor_snapshot =
        snapshotAuditFile(cfg_.checkpoint_anchor_path);
    const auto previous_checkpoint = last_checkpoint_;
    std::error_code ignored;
    std::filesystem::remove(temporary_log, ignored);
    std::filesystem::remove(temporary_state, ignored);
    std::filesystem::remove(backup_log, ignored);
    std::filesystem::remove(backup_state, ignored);

    {
        std::ofstream output(
            temporary_log, std::ios::trunc | std::ios::binary);
        if (!output) {
            throw std::runtime_error("Audit purge cannot create replacement log");
        }
        for (const auto& record : rewritten_entries) {
            output << record << '\n';
        }
        output.flush();
        if (!output) {
            throw std::runtime_error("Audit purge replacement log write failed");
        }
    }
    if (cfg_.enable_fsync) {
        syncFileToDisk(temporary_log);
    }

    const auto new_entry_count =
        static_cast<std::uint64_t>(rewritten_entries.size());
    const nlohmann::json state = {
        {"last_hash", previous_hash},
        {"entry_count", new_entry_count},
        {"last_timestamp_ms",
         new_entry_count == 0
             ? 0
             : last_timestamp_ms}
    };
    {
        std::ofstream output(
            temporary_state, std::ios::trunc | std::ios::binary);
        if (!output) {
            throw std::runtime_error(
                "Audit purge cannot create replacement chain state");
        }
        output << state.dump(2);
        output.flush();
        if (!output) {
            throw std::runtime_error(
                "Audit purge replacement chain state write failed");
        }
    }
    if (cfg_.enable_fsync) {
        syncFileToDisk(temporary_state);
    }

    std::filesystem::rename(log_path, backup_log);
    bool state_backed_up = false;
    try {
        if (std::filesystem::exists(state_path)) {
            std::filesystem::rename(state_path, backup_state);
            state_backed_up = true;
        }
        std::filesystem::rename(temporary_log, log_path);
        std::filesystem::rename(temporary_state, state_path);
        if (cfg_.enable_fsync) {
            syncFileToDisk(cfg_.log_path);
            syncFileToDisk(cfg_.chain_state_file);
        }
        const auto verified = deriveAuditChainState(cfg_.log_path);
        if (verified.head_hash != previous_hash ||
            verified.entry_count != new_entry_count) {
            throw std::runtime_error(
                "Audit purge produced an invalid chain");
        }
        appendCheckpoint(
            "purge",
            previous_hash,
            new_entry_count,
            new_entry_count == 0 ? 0 : last_timestamp_ms);
        if (cfg_.enable_fsync) {
            syncDirectoryToDisk(log_path);
            syncDirectoryToDisk(state_path);
        }
    } catch (...) {
        std::error_code rollback_error;
        std::filesystem::remove(log_path, rollback_error);
        std::filesystem::rename(backup_log, log_path, rollback_error);
        if (state_backed_up) {
            std::filesystem::remove(state_path, rollback_error);
            std::filesystem::rename(backup_state, state_path, rollback_error);
        } else {
            std::filesystem::remove(state_path, rollback_error);
        }
        if (rollback_error) {
            throw std::runtime_error(
                "Audit purge replacement failed and rollback was incomplete");
        }
        try {
            rollbackAuditAppend(
                checkpointJournalPath(), journal_snapshot);
            rollbackAuditAppend(
                cfg_.checkpoint_anchor_path, anchor_snapshot);
        } catch (const std::exception& rollback_error) {
            throw std::runtime_error(
                std::string(
                    "Audit purge checkpoint rollback failed: ") +
                rollback_error.what());
        }
        last_checkpoint_ = previous_checkpoint;
        last_checkpoint_loaded_ = true;
        throw std::runtime_error(
            "Audit purge replacement failed; original files restored");
    }

    std::error_code cleanup_error;
    std::filesystem::remove(backup_log, cleanup_error);
    if (cleanup_error) {
        throw std::runtime_error(
            "Audit purge committed but backup cleanup failed");
    }
    if (state_backed_up) {
        cleanup_error.clear();
        std::filesystem::remove(backup_state, cleanup_error);
        if (cleanup_error) {
            throw std::runtime_error(
                "Audit purge committed but state backup cleanup failed");
        }
    }
    if (cfg_.enable_fsync) {
        syncFileToDisk(cfg_.log_path);
        syncFileToDisk(cfg_.chain_state_file);
        syncDirectoryToDisk(log_path);
        syncDirectoryToDisk(state_path);
    }
    last_hash_ = previous_hash;
    entry_count_ = new_entry_count;
    last_timestamp_ = new_entry_count == 0
        ? std::chrono::system_clock::now()
        : std::chrono::system_clock::time_point(
              std::chrono::milliseconds(last_timestamp_ms));
    THEMIS_INFO(
        "Purged {} audit log entries atomically (kept {} entries)",
        purged_count, rewritten_entries.size());
    return purged_count;
}


/**
 * @brief Log Task Scheduler Event.
 * @param[in] event_type Input parameter.
 * @param[in] task_id Identifier of the task.
 * @param[in] user_id Identifier of the user.
 * @param[in] details Input parameter.
 * @details Calls: securityEventTypeToString(), std::chrono::system_clock::now(), time_since_epoch(), count(), is_null(), empty(), items(), contains().
 */
void AuditLogger::logTaskSchedulerEvent(
    SecurityEventType event_type,
    const std::string& task_id,
    const std::string& user_id,
    const nlohmann::json& details
) {
    if (!cfg_.enabled || !cfg_.enable_task_scheduler_audit) {
        return;
    }
    
    nlohmann::json event = {
        {"event_type", securityEventTypeToString(event_type)},
        {"task_id", task_id},
        {"user_id", user_id},
        {"timestamp", std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count()},
        {"category", "TASK_SCHEDULER"}
    };
    
    // Add all details
    if (!details.is_null() && !details.empty()) {
        for (auto& [key, value] : details.items()) {
            event[key] = value;
        }
    }
    
    // Calculate anomaly score if enabled and execution metrics are present
    if (cfg_.enable_anomaly_detection && 
        details.contains("execution_time_ms") && 
        event_type == SecurityEventType::TASK_EXECUTED_SUCCESS) {
        
        double execution_time = details["execution_time_ms"].get<double>();
        double anomaly_score = calculateAnomalyScore(task_id, execution_time, details);
        event["anomaly_score"] = anomaly_score;
        
        // If anomaly detected, log separate anomaly event
        if (anomaly_score > cfg_.anomaly_threshold) {
            nlohmann::json anomaly_details = details;
            anomaly_details["anomaly_score"] = anomaly_score;
            anomaly_details["threshold"] = cfg_.anomaly_threshold;
            
            logSecurityEvent(
                SecurityEventType::TASK_ANOMALY_DETECTED,
                user_id,
                task_id,
                anomaly_details
            );
        }
    }
    
    // Set severity based on event type
    if (event_type == SecurityEventType::TASK_EXECUTED_FAILURE ||
        event_type == SecurityEventType::TASK_TIMEOUT ||
        event_type == SecurityEventType::TASK_RESOURCE_LIMIT_EXCEEDED ||
        event_type == SecurityEventType::TASK_ANOMALY_DETECTED) {
        event["severity"] = "HIGH";
        THEMIS_WARN("Task scheduler event: {} - Task: {} - User: {}", 
            securityEventTypeToString(event_type), task_id, user_id);
    } else if (event_type == SecurityEventType::TASK_UNREGISTERED ||
               event_type == SecurityEventType::TASK_DISABLED ||
               event_type == SecurityEventType::TASK_UPDATED) {
        event["severity"] = "MEDIUM";
    } else {
        event["severity"] = "LOW";
    }
    
    logEvent(event);
}

/**
 * @brief Calculate Anomaly Score.
 * @param[in] task_id Identifier of the task.
 * @param[in] execution_time_ms Input parameter.
 * @param[in] param Input parameter.
 * @return Return value.
 * @details Calls: lock(), updateTaskBaseline(), calculateZScore(), std::chrono::system_clock::now(), count(), std::max(), std::abs().
 */
double AuditLogger::calculateAnomalyScore(
    const std::string& task_id,
    double execution_time_ms,
    const nlohmann::json& /*resource_usage*/
) {
    std::lock_guard<std::mutex> lock(baselines_mu_);
    
    auto& baseline = task_baselines_[task_id];
    
    // Need at least 10 executions to establish baseline
    if (baseline.execution_count < 10) {
        updateTaskBaseline(task_id, execution_time_ms);
        return 0.0; // No anomaly for new tasks
    }
    
    // Calculate z-score for execution time
    double time_zscore = calculateZScore(
        execution_time_ms,
        baseline.avg_execution_time_ms,
        baseline.stddev_execution_time_ms
    );
    
    // Check execution frequency anomaly
    double frequency_zscore = 0.0;
    auto now = std::chrono::system_clock::now();
    if (baseline.execution_count > 1) {
        auto time_since_last = std::chrono::duration_cast<std::chrono::seconds>(
            now - baseline.last_execution
        ).count();
        
        if (baseline.avg_frequency_seconds > 0) {
            frequency_zscore = calculateZScore(
                static_cast<double>(time_since_last),
                baseline.avg_frequency_seconds,
                baseline.avg_frequency_seconds * 0.5 // Assume 50% stddev
            );
        }
    }
    
    // Update baseline
    updateTaskBaseline(task_id, execution_time_ms);
    
    // Return maximum z-score as anomaly score
    return std::max(std::abs(time_zscore), std::abs(frequency_zscore));
}

/**
 * @brief Update Task Baseline.
 * @param[in] task_id Identifier of the task.
 * @param[in] execution_time_ms Input parameter.
 * @details Calls: std::chrono::system_clock::now(), count(), std::sqrt().
 */
void AuditLogger::updateTaskBaseline(const std::string& task_id, double execution_time_ms) {
    auto& baseline = task_baselines_[task_id];
    
    auto now = std::chrono::system_clock::now();
    
    // Update frequency tracking
    if (baseline.execution_count > 0) {
        auto time_since_last = std::chrono::duration_cast<std::chrono::seconds>(
            now - baseline.last_execution
        ).count();
        
        // Update average frequency using exponential moving average
        if (baseline.avg_frequency_seconds == 0.0) {
            baseline.avg_frequency_seconds = static_cast<double>(time_since_last);
        } else {
            baseline.avg_frequency_seconds = 
                0.9 * baseline.avg_frequency_seconds + 0.1 * time_since_last;
        }
    }
    
    baseline.last_execution = now;
    
    // Update execution time statistics
    size_t n = baseline.execution_count;
    double old_mean = baseline.avg_execution_time_ms;
    
    // Welford's online algorithm for mean and variance
    baseline.execution_count++;
    double delta = execution_time_ms - old_mean;
    baseline.avg_execution_time_ms = old_mean + delta / baseline.execution_count;
    
    if (n > 0) {
        double delta2 = execution_time_ms - baseline.avg_execution_time_ms;
        double variance = (n * baseline.stddev_execution_time_ms * baseline.stddev_execution_time_ms + 
                          delta * delta2) / baseline.execution_count;
        baseline.stddev_execution_time_ms = std::sqrt(variance);
    }
}

double AuditLogger::calculateZScore(double value, double mean, double stddev) const {
    if (stddev < 0.001) { // Avoid division by zero
        return 0.0;
    }
    return (value - mean) / stddev;
}

// ============================================================================
// SIEM Format Converters
// ============================================================================

std::string AuditLogger::formatAsJson(const nlohmann::json& event) const {
    return event.dump();
}

std::string AuditLogger::formatAsCef(const nlohmann::json& event, SecurityEventType event_type) const {
    // CEF Format: CEF:Version|Device Vendor|Device Product|Device Version|Signature ID|Name|Severity|Extension
    std::ostringstream cef = {};
    
    cef << "CEF:0|ThemisDB|TaskScheduler|" << THEMISDB_VERSION << "|";
    
    // Signature ID (event type)
    cef << securityEventTypeToString(event_type) << "|";
    
    // Name (human-readable event name)
    std::string name = securityEventTypeToString(event_type);
    std::replace(name.begin(), name.end(), '_', ' ');
    cef << name << "|";
    
    // Severity (0-10 scale)
    std::string severity_str = event.value("severity", "LOW");
    int severity = 0;
    if (severity_str == "HIGH") {
      severity = 8;
    }
    else if (severity_str == "MEDIUM") severity = 5;
    else severity = 2;
    cef << severity << "|";
    
    // Extension fields
    std::vector<std::string> extensions;
    
    if (event.contains("task_id")) {
        extensions.push_back("taskId=" + event["task_id"].get<std::string>());
    }
    if (event.contains("user_id")) {
        extensions.push_back("suser=" + event["user_id"].get<std::string>());
    }
    if (event.contains("timestamp")) {
        extensions.push_back("rt=" + std::to_string(event["timestamp"].get<uint64_t>()));
    }
    if (event.contains("execution_time_ms")) {
        extensions.push_back("executionTime=" + std::to_string(event["execution_time_ms"].get<double>()));
    }
    if (event.contains("anomaly_score")) {
        extensions.push_back("anomalyScore=" + std::to_string(event["anomaly_score"].get<double>()));
    }
    if (event.contains("error_message")) {
        std::string msg = event["error_message"].get<std::string>();
        // Escape special characters in CEF
        std::replace(msg.begin(), msg.end(), '=', ':');
        std::replace(msg.begin(), msg.end(), '|', '/');
        extensions.push_back("msg=" + msg);
    }
    if (event.contains("source_ip")) {
        extensions.push_back("src=" + event["source_ip"].get<std::string>());
    }
    
    // Join extensions
    for (size_t i = 0; i < extensions.size(); ++i) {
        if (i > 0) {
          cef << " ";
        }
        cef << extensions[i];
    }
    
    return cef.str();
}

std::string AuditLogger::formatAsSyslog(const nlohmann::json& event, SecurityEventType event_type) const {
    // RFC 5424 Syslog format
    std::ostringstream syslog = {};
    
    // Priority: Facility (16 = local use 0) * 8 + Severity
    std::string severity_str = event.value("severity", "LOW");
    int severity = 6; // Informational
    if (severity_str == "HIGH") severity = 2; // Critical
    else if (severity_str == "MEDIUM") severity = 4; // Warning
    
    int priority = 16 * 8 + severity;
    syslog << "<" << priority << ">1 ";
    
    // Timestamp (ISO 8601)
    auto now = std::chrono::system_clock::now();
    auto time_t = std::chrono::system_clock::to_time_t(now);
    std::tm tm = {};
    #ifdef _WIN32
    gmtime_s(&tm, &time_t);
    #else
    gmtime_r(&time_t, &tm);
    #endif
    
    syslog << std::put_time(&tm, "%Y-%m-%dT%H:%M:%S") << "Z ";
    
    // Hostname
    syslog << "themisdb-server ";
    
    // App name
    syslog << "task-scheduler ";
    
    // Process ID
    syslog << "- ";
    
    // Message ID
    syslog << securityEventTypeToString(event_type) << " ";
    
    // Structured data
    syslog << "[themis@32473";
    if (event.contains("task_id")) {
        syslog << " taskId=\"" << event["task_id"].get<std::string>() << "\"";
    }
    if (event.contains("user_id")) {
        syslog << " userId=\"" << event["user_id"].get<std::string>() << "\"";
    }
    if (event.contains("anomaly_score")) {
        syslog << " anomalyScore=\"" << event["anomaly_score"].get<double>() << "\"";
    }
    syslog << "] ";
    
    // Message
    syslog << "Task Scheduler Event: " << securityEventTypeToString(event_type);
    
    return syslog.str();
}

// ─────────────────────────────────────────────────────────────────────────────
// Phase 3: Audit Search & Compliance Reporting
// ─────────────────────────────────────────────────────────────────────────────

std::vector<AuditLogger::AuditLogEntry> AuditLogger::searchEntries(
    const SearchQuery& query) const {

    std::vector<AuditLogEntry> results = {};

    std::error_code file_status_error;
    if (!std::filesystem::exists(cfg_.log_path, file_status_error)) {
        if (file_status_error) {
            THEMIS_ERROR("Unable to inspect audit log file {}",
                         auditFileLabel(cfg_.log_path));
        }
        return results;
    }

    /**
     * @brief Lk.
     * @param[in] file_mu_ Input parameter.
     * @return Return value.
     */
    std::scoped_lock lk(file_mu_);
    std::ifstream ifs(cfg_.log_path);
    std::string line = {};
    uint64_t entry_num = 0;

    while (std::getline(ifs, line)) {
        if (line.empty()) {
          continue;
        }
        try {
            auto record = nlohmann::json::parse(line);
            ++entry_num;

            // Timestamp filter
            std::chrono::system_clock::time_point ts;
            if (record.contains("ts")) {
                auto ms = record["ts"].get<int64_t>();
                ts = std::chrono::system_clock::time_point(
                    std::chrono::milliseconds(ms));
            }
            if (query.from && ts < *query.from) {
              continue;
            }
            if (query.to   && ts >= *query.to) {
              continue;
            }

            // Extract payload for field-based filters (only plaintext entries)
            nlohmann::json payload;
            if (record.contains("payload")) {
                const auto& p = record["payload"];
                if (p.contains("type") && p["type"] == "plaintext") {
                    if (p.contains("data")) {
                        payload = p["data"];
                    } else if (p.contains("data_b64")) {
                        auto decoded = base64_decode_local(p["data_b64"].get<std::string>());
                        payload = nlohmann::json::parse(decoded);
                    }
                }
            }

            // User filter
            if (!query.user_id.empty()) {
                std::string uid = payload.value("user", payload.value("user_id", std::string{}));
                if (uid != query.user_id) {
                  continue;
                }
            }

            // Action filter
            if (!query.action.empty()) {
                std::string action = payload.value("action",
                    payload.value("event_type", std::string{}));
                if (action.find(query.action) == std::string::npos) {
                  continue;
                }
            }

            // Resource prefix filter
            if (!query.resource_prefix.empty()) {
                std::string resource = payload.value("resource", std::string{});
                if (resource.substr(0,query.resource_prefix.size()) != query.resource_prefix) {
                    continue;
                }
            }

            AuditLogEntry entry;
            entry.entry_number = entry_num;
            entry.timestamp    = ts;
            entry.record       = std::move(record);
            results.push_back(std::move(entry));

            if (query.max_results > 0 && results.size() >= query.max_results) {
              break;
            }

        } catch (const nlohmann::json::exception &) {
            // Skip malformed lines
        } catch (const std::exception &) {
            // Skip malformed lines
        } catch (const std::string &) {
            // Skip malformed lines
        } catch (const char *) {
            // Skip malformed lines
        }
    }
    return results;
}

/**
 * @brief Generate Compliance Report.
 * @param[in] from Input parameter.
 * @param[in] to Input parameter.
 * @return Return value.
 * @details Validates the hash chain during the same file pass used to aggregate the report.
 */
AuditLogger::ComplianceReport AuditLogger::generateComplianceReport(
    std::chrono::system_clock::time_point from,
    std::chrono::system_clock::time_point to) {
    return scanComplianceReportWithEntries(from, to, false).report;
}

AuditLogger::ComplianceReportWithEntries AuditLogger::generateComplianceReportWithEntries(
    std::chrono::system_clock::time_point from,
    std::chrono::system_clock::time_point to) const {
    return scanComplianceReportWithEntries(from, to, true);
}

AuditLogger::ComplianceReportWithEntries AuditLogger::scanComplianceReportWithEntries(
    std::chrono::system_clock::time_point from,
    std::chrono::system_clock::time_point to,
    bool include_entries) const {
    ComplianceReportWithEntries result;
    ComplianceReport& report = result.report;
    report.from = from;
    report.to   = to;
    report.chain_intact = true;

    nlohmann::json type_counts = nlohmann::json::object();
    nlohmann::json user_counts = nlohmann::json::object();

    std::error_code file_status_error;
    if (!std::filesystem::exists(cfg_.log_path, file_status_error)) {
        if (file_status_error) {
            THEMIS_ERROR("Unable to inspect audit log file {}",
                         auditFileLabel(cfg_.log_path));
            report.chain_intact = false;
        }
        return result;
    }

    std::scoped_lock lk(file_mu_);
    std::ifstream ifs(cfg_.log_path);
    std::string line = {};
    std::string expected_prev_hash(64, '0');
    uint64_t line_num = 0;
    uint64_t entry_num = 0;
    bool chain_failure_logged = false;

    while (std::getline(ifs, line)) {
        if (line.empty()) {
          continue;
        }
        ++line_num;

        nlohmann::json record;
        try {
            record = nlohmann::json::parse(line);
        } catch (const std::exception &) {
            if (cfg_.enable_hash_chain) {
                report.chain_intact = false;
            }
            continue;
        }
        ++entry_num;

        if (cfg_.enable_hash_chain && report.chain_intact) {
            try {
                if (!record.contains("chain_entry") || !record.contains("prev_hash")) {
                    THEMIS_WARN("Entry {} missing chain fields", line_num);
                } else {
                    const std::string prev_hash = record["prev_hash"];
                    if (prev_hash != expected_prev_hash) {
                        THEMIS_ERROR("Chain integrity violation at entry {}: expected prev_hash={}, got={}",
                                     line_num,
                                     expected_prev_hash.substr(0, 16),
                                     prev_hash.substr(0, 16));
                        report.chain_intact = false;
                        chain_failure_logged = true;
                    } else {
                        const std::string to_hash = prev_hash + record.dump();
                        const std::vector<uint8_t> bytes(to_hash.begin(), to_hash.end());
                        const auto hash_bytes = sha256(bytes);
                        expected_prev_hash =
                            themis::hash::bytes_to_hex(hash_bytes.data(), hash_bytes.size());
                    }
                }
            } catch (const std::exception &) {
                report.chain_intact = false;
            }
        }

        std::chrono::system_clock::time_point ts;
        bool in_window = false;
        try {
            if (record.contains("ts")) {
                auto ms = record["ts"].get<int64_t>();
                ts = std::chrono::system_clock::time_point(
                    std::chrono::milliseconds(ms));
            }
            if (ts < from || ts >= to) {
              continue;
            }
            in_window = true;

            ++report.total_events;

            // Extract plaintext payload for categorisation
            nlohmann::json payload;
            if (record.contains("payload")) {
                const auto& p = record["payload"];
                if (p.value("type", "") == "plaintext") {
                    if (p.contains("data")) {
                        payload = p["data"];
                    } else if (p.contains("data_b64")) {
                        auto decoded = base64_decode_local(p["data_b64"].get<std::string>());
                        payload = nlohmann::json::parse(decoded);
                    }
                }
            }

            std::string event_type = payload.value("event_type",
                payload.value("action", std::string{"unknown"}));

            // Count by type
            type_counts[event_type] = type_counts.value(event_type, 0) + 1;

            // Categorise by event-type string
            if (event_type.find("LOGIN") != std::string::npos ||
                event_type.find("TOKEN") != std::string::npos ||
                event_type.find("LOGOUT") != std::string::npos) {
                ++report.authentication_events;
            } else if (event_type.find("DATA_") != std::string::npos ||
                       event_type.find("BULK_") != std::string::npos) {
                ++report.data_access_events;
            } else if (event_type.find("KEY_") != std::string::npos ||
                       event_type.find("LEK_") != std::string::npos) {
                ++report.key_management_events;
            } else if (event_type.find("PII_") != std::string::npos) {
                ++report.pii_events;
            }

            // Anything with a "severity" field is a security event
            if (payload.contains("severity") ||
                event_type.find("UNAUTHORIZED") != std::string::npos ||
                event_type.find("DENIED") != std::string::npos) {
                ++report.security_events;
            }

            // Track per-user counts
            std::string user = payload.value("user_id", payload.value("user", std::string{"system"}));
            user_counts[user] = user_counts.value(user, 0) + 1;
        } catch (const nlohmann::json::exception &) {
            // Skip malformed lines
        } catch (const std::exception &) {
            // Skip malformed lines
        } catch (const std::string &) {
            // Skip malformed lines
        } catch (const char *) {
            // Skip malformed lines
        }

        if (include_entries && in_window) {
            result.entries.push_back(AuditLogEntry{
                entry_num, ts, std::move(record)});
        }
    }

    if (!report.chain_intact && !chain_failure_logged) {
        THEMIS_ERROR("Audit chain verification failed for {}",
                     auditFileLabel(cfg_.log_path));
    } else if (cfg_.enable_hash_chain) {
        THEMIS_INFO("Audit log chain verified: {} entries, last_hash={}...",
                    line_num, expected_prev_hash.substr(0, 16));
    }

    report.event_counts_by_type = std::move(type_counts);
    report.top_users            = std::move(user_counts);
    return result;
}

// ===========================================================================
// HashChainAuditWriter
// ===========================================================================

/**
 * @brief Sha256.
 * @param[in] data Input parameter.
 * @return Return value.
 * @details Calls: digest(), SHA256(), data(), size().
 */
std::vector<uint8_t> HashChainAuditWriter::sha256(const std::vector<uint8_t>& data) {
    std::vector<uint8_t> digest(SHA256_DIGEST_LENGTH);
    SHA256(data.data(),data.size(), digest.data());
    return digest;
}

/**
 * @brief Bytes To Hex.
 * @param[in] data Input parameter.
 * @return Return value.
 * @details Calls: std::setfill(), std::setw(), str().
 */
std::string HashChainAuditWriter::bytesToHex(const std::vector<uint8_t>& data) {
    std::ostringstream oss = {};
    oss << std::hex << std::setfill('0');
    for (auto b : data) {
      oss << std::setw(2) << static_cast<int>(b);
    }
    return oss.str();
}

/**
 * @brief Load Or Init Chain Head.
 * @param[in] chain_seed Input parameter.
 * @details Calls: fs::exists(), ifs(), content(), empty(), front(), nlohmann::json::parse(), value(), std::string().
 */
void HashChainAuditWriter::loadOrInitChainHead(const std::string& chain_seed) {
    namespace fs = std::filesystem;

    std::error_code file_status_error;
    const bool chain_head_exists = fs::exists(cfg_.chain_head_path, file_status_error);
    if (file_status_error) {
        throw std::runtime_error("Unable to inspect audit chain head file");
    }
    if (chain_head_exists) {
        try {
            std::ifstream ifs(cfg_.chain_head_path);
            std::string content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
            if (!content.empty() && content.front() == '{') {
                auto j = nlohmann::json::parse(content);
                last_hash_ = j.value("last_hash", std::string(64, '0'));
                seq_       = j.value("seq", uint64_t{0});
                return;
            }

            std::istringstream iss(content);
            std::string hash_line = {};
            uint64_t seq = 0;
            if (std::getline(iss, hash_line) && (iss >> seq)) {
                last_hash_ = hash_line.empty() ? std::string(64, '0') : hash_line;
                seq_ = seq;
                return;
            }
        } catch (const nlohmann::json::exception &) {
            // Fall through to re-initialise on corrupted file.
        } catch (const std::exception &) {
            // Fall through to re-initialise on corrupted file.
        } catch (const std::string &) {
            // Fall through to re-initialise on corrupted file.
        } catch (const char *) {
            // Fall through to re-initialise on corrupted file.
        }
    }

    // Initialise: genesis hash = SHA-256(chain_seed) or 64 zeros.
    if (!chain_seed.empty()) {
        std::vector<uint8_t> seed_bytes(chain_seed.begin(), chain_seed.end());
        last_hash_ = bytesToHex(sha256(seed_bytes));
    } else {
        last_hash_ = std::string(64, '0');
    }
    seq_ = 0;
}

/**
 * @brief Save Chain Head.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: is_open(), logErrorWithContext(), makeErrorContext(), seekp(), clear(), flush(), open(), c_str().
 */
void HashChainAuditWriter::saveChainHead() {
    try {
        if (!chain_head_stream_.is_open()) {
            logErrorWithContext(makeErrorContext(
                ErrorCode::AUDIT_PERSISTENCE_FAILED,
                "chain head stream is not open",
                "HashChainAuditWriter::saveChainHead",
                ErrorSeverity::Error,
                /*is_recoverable=*/false));
            throw std::runtime_error("chain head stream is not open");
        }

        chain_head_stream_.seekp(0);
        chain_head_stream_.clear();
        chain_head_stream_ << last_hash_ << '\n' << seq_ << '\n';
        chain_head_stream_.flush();

#ifndef _WIN32
        if (cfg_.fsync_on_write) {
            int fd = ::open(cfg_.chain_head_path.c_str(), O_RDONLY);
            if (fd >= 0) {
                FdGuard guard(fd);
                flushFdToDisk(guard.fd_);
            }
        }
#endif
    } catch (const std::exception&) {
        THEMIS_ERROR("HashChainAuditWriter: failed to save chain head file {}",
                     auditFileLabel(cfg_.chain_head_path));
    }
}

HashChainAuditWriter::HashChainAuditWriter(HashChainAuditWriterConfig cfg,
                                           const std::string& chain_seed)
    : cfg_(std::move(cfg))
{
    namespace fs = std::filesystem;
    try {
        fs::create_directories(fs::path(cfg_.log_path).parent_path());
        fs::create_directories(fs::path(cfg_.chain_head_path).parent_path());
    } catch (const std::filesystem::filesystem_error &) {
    } catch (const std::exception &) {
    } catch (const std::string &) {
    } catch (const char *) {
    }

    loadOrInitChainHead(chain_seed);

    chain_head_stream_.open(cfg_.chain_head_path,
                            std::ios::in | std::ios::out | std::ios::binary | std::ios::trunc);
    if (!chain_head_stream_.is_open()) {
        THEMIS_ERROR("HashChainAuditWriter: failed to open chain head file {}",
                     auditFileLabel(cfg_.chain_head_path));
    } else {
        saveChainHead();
    }

    log_stream_.open(cfg_.log_path, std::ios::app | std::ios::binary);
    if (!log_stream_.is_open()) {
        THEMIS_ERROR("HashChainAuditWriter: failed to open audit log file {}",
                     auditFileLabel(cfg_.log_path));
    }
}

HashChainAuditWriter::~HashChainAuditWriter() = default;

/**
 * @brief Write.
 * @param[in] record Input parameter.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: lk(), dump(), hash_bytes(), begin(), end(), bytesToHex(), sha256(), is_open().
 */
void HashChainAuditWriter::write(nlohmann::json record) {
    std::lock_guard<std::mutex> lk(mu_);

    // Inject chain fields.
    record["chain_seq"]  = seq_;
    record["prev_hash"]  = last_hash_;

    // Compute new chain head: SHA-256(prev_hash || record_json)
    std::string record_json = record.dump();
    std::string hash_input  = last_hash_ + record_json;
    std::vector<uint8_t> hash_bytes(hash_input.begin(), hash_input.end());
    last_hash_ = bytesToHex(sha256(hash_bytes));
    ++seq_;

    // Append record to log file.
    try {
        if (!log_stream_.is_open()) {
            log_stream_.open(cfg_.log_path, std::ios::app | std::ios::binary);
        }
        if (!log_stream_.is_open()) {
            logErrorWithContext(makeErrorContext(
                ErrorCode::AUDIT_PERSISTENCE_FAILED,
                fmt::format("audit log stream could not be opened: {}",
                            auditFileLabel(cfg_.log_path)),
                "HashChainAuditWriter::append",
                ErrorSeverity::Error,
                /*is_recoverable=*/true));
            throw std::runtime_error("log stream is not open");
        }
        log_stream_ << record_json << '\n';
        if (cfg_.fsync_on_write) {
            log_stream_.flush();
        }
    } catch (const std::exception&) {
        logErrorWithContext(makeErrorContext(
            ErrorCode::AUDIT_WRITE_FAILED,
            fmt::format("failed to append audit log to {}",
                        auditFileLabel(cfg_.log_path)),
            "HashChainAuditWriter::append",
            ErrorSeverity::Error,
            /*is_recoverable=*/true));
        THEMIS_ERROR("HashChainAuditWriter: failed to append audit log to {}",
                     auditFileLabel(cfg_.log_path));
    }

    // Persist chain head (fsync if configured).
    saveChainHead();
}

std::string HashChainAuditWriter::headHash() const {
    /**
     * @brief Lk.
     * @param[in] mu_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lk(mu_);
    return last_hash_;
}

uint64_t HashChainAuditWriter::sequenceNumber() const {
    /**
     * @brief Lk.
     * @param[in] mu_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lk(mu_);
    return seq_;
}

// ===========================================================================
// AuditLogVerifier
// ===========================================================================

/**
 * @brief Compute Entry Hash.
 * @param[in] prev_hash Input parameter.
 * @param[in] entry Input parameter.
 * @return Return value.
 * @details Calls: dump(), bytes(), begin(), end(), digest(), SHA256(), data(), size().
 */
std::string AuditLogVerifier::computeEntryHash(const std::string& prev_hash,
                                                const nlohmann::json& entry) {
    std::string record_json = entry.dump();
    std::string hash_input  = prev_hash + record_json;

    std::vector<uint8_t> bytes(hash_input.begin(), hash_input.end());
    std::vector<uint8_t> digest(SHA256_DIGEST_LENGTH);
    SHA256(bytes.data(),bytes.size(), digest.data());

    std::ostringstream oss = {};
    oss << std::hex << std::setfill('0');
    for (auto b : digest) {
      oss << std::setw(2) << static_cast<int>(b);
    }
    return oss.str();
}

AuditVerifyResult AuditLogVerifier::verify_chain(const std::string& log_path,
                                                  const std::string& genesis_hash) const {
    AuditVerifyResult result = {};
    std::error_code file_status_error;

    const bool log_exists = std::filesystem::exists(log_path, file_status_error);
    if (file_status_error) {
        result.ok = false;
        result.error_message = "Cannot inspect audit log file";
        return result;
    }
    if (!log_exists) {
        result.ok            = true;
        result.entries_total = 0;
        return result;
    }

    if (!std::filesystem::is_regular_file(log_path, file_status_error) ||
        file_status_error) {
        result.ok = false;
        result.error_message = "Cannot open audit log file";
        return result;
    }

    /**
     * @brief Ifs.
     * @param[in] log_path Path to the log.
     * @return Return value.
     */
    std::ifstream ifs(log_path);
    if (!ifs) {
        result.ok            = false;
        result.error_message = "Cannot open audit log file: " + auditFileLabel(log_path);
        return result;
    }

    std::string expected_prev_hash = genesis_hash;

    std::string line = {};
    while (std::getline(ifs, line)) {
        if (line.empty()) {
          continue;
        }
        ++result.entries_total;

        nlohmann::json entry = nlohmann::json::parse(line, nullptr, /*allow_exceptions=*/false);
        if (entry.is_discarded()) {
            result.ok            = false;
            result.first_bad_seq = result.entries_total - 1;
            result.error_message = "Malformed JSON at line " +
                                   std::to_string(result.entries_total);
            return result;
        }

        if (!entry.contains("prev_hash") || !entry["prev_hash"].is_string()) {
            // Entry predates hash chain — skip silently.
            ++result.entries_ok;
            continue;
        }

        const std::string& stored_prev = entry["prev_hash"].get_ref<const std::string&>();
        if (stored_prev != expected_prev_hash) {
            result.ok = false;
            // Use chain_seq field if present; otherwise fall back to 1-based line index.
            if (entry.contains("chain_seq") && entry["chain_seq"].is_number_unsigned()) {
                result.first_bad_seq = entry["chain_seq"].get<uint64_t>();
            } else {
                result.first_bad_seq = result.entries_total - 1;
            }
            result.error_message = "Hash chain broken at seq " +
                                   std::to_string(result.first_bad_seq) +
                                   ": expected prev_hash " + expected_prev_hash.substr(0, 16) +
                                   "... got " + stored_prev.substr(0, 16) + "...";
            return result;
        }

        expected_prev_hash = computeEntryHash(expected_prev_hash, entry);
        ++result.entries_ok;
    }

    return result;
}

} // namespace utils
} // namespace themis
