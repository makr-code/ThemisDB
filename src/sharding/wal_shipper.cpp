/**
 * @file wal_shipper.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 84/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "sharding/wal_shipper.h"
#include "sharding/wal_replica_apply.h"
#include "sharding/wal_shipping_state.h"
#include "sharding/wal_transport_detail.h"
#include "sharding/prometheus_metrics.h"
#include "utils/lz4_codec.h"
#include "utils/zstd_codec.h"
#include "utils/logger.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <openssl/sha.h>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX 1
#endif
#include <windows.h>
#else
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

namespace themis::sharding {

namespace {

constexpr unsigned int kShippingStateVersion = 3;
constexpr std::uintmax_t kMaximumShippingStateBytes = 64 * 1024;

#if defined(THEMIS_TEST_BUILD)
[[noreturn]] void pauseAtAcknowledgedShippingTestBoundary() {
    const char* marker_path =
        std::getenv("THEMIS_TEST_WAL_PAUSE_AFTER_ACK");
    if (!marker_path || marker_path[0] == '\0') {
        throw std::logic_error(
            "acknowledged shipping test boundary has no marker path");
    }

    std::ofstream marker(marker_path, std::ios::binary | std::ios::trunc);
    if (!marker.is_open()) {
        throw std::runtime_error(
            "could not create acknowledged shipping crash marker");
    }
    marker << "receiver-ack-validated";
    marker.flush();
    if (!marker) {
        throw std::runtime_error(
            "could not publish acknowledged shipping crash marker");
    }
    marker.close();

    for (;;) {
#if defined(_WIN32)
        ::Sleep(INFINITE);
#else
        ::pause();
#endif
    }
}
#endif

void appendBigEndianLength(std::vector<uint8_t>& bytes, size_t length) {
    const auto value = static_cast<uint64_t>(length);
    for (int shift = 56; shift >= 0; shift -= 8) {
        bytes.push_back(static_cast<uint8_t>(
            (value >> static_cast<unsigned int>(shift)) & 0xffu));
    }
}

std::string shippingStateKey(const std::string& primary_id,
                             const std::string& replica_id) {
    std::vector<uint8_t> identity;
    identity.reserve(primary_id.size() + replica_id.size() + 16);
    appendBigEndianLength(identity, primary_id.size());
    identity.insert(identity.end(), primary_id.begin(), primary_id.end());
    appendBigEndianLength(identity, replica_id.size());
    identity.insert(identity.end(), replica_id.begin(), replica_id.end());

    std::array<unsigned char, SHA256_DIGEST_LENGTH> digest{};
    static constexpr uint8_t kEmptyIdentity = 0;
    const auto* data = identity.empty() ? &kEmptyIdentity : identity.data();
    SHA256(data, identity.size(), digest.data());

    std::ostringstream stream;
    for (const auto byte : digest) {
        stream << std::hex << std::setw(2) << std::setfill('0')
               << static_cast<unsigned int>(byte);
    }
    return stream.str();
}

bool validPersistedLsn(const LSN& lsn) {
    return lsn == LSN(0, 0) ||
           (lsn.segment != 0 && lsn.offset != 0);
}

bool pathExists(const std::filesystem::path& path,
                std::filesystem::file_status& status,
                std::string& error) {
    std::error_code filesystem_error;
    status = std::filesystem::symlink_status(path, filesystem_error);
    if (filesystem_error) {
        if (filesystem_error == std::errc::no_such_file_or_directory) {
            status = {};
            return true;
        }
        error = "cannot inspect path '" + path.string() + "': " +
                filesystem_error.message();
        return false;
    }
    return true;
}

bool parseShippingState(const std::string& contents,
                        const std::string& primary_id,
                        uint64_t source_epoch,
                        const std::string& replica_id,
                        const std::string& endpoint,
                        LSN& lsn,
                        std::string& error) {
    error.clear();
    try {
        const auto state = nlohmann::json::parse(contents);
        if (!state.is_object() || state.size() != 6) {
            error = "state record is not the exact versioned object";
            return false;
        }
        if (!state.contains("version") ||
            !state["version"].is_number_unsigned() ||
            state["version"].get<unsigned int>() != kShippingStateVersion ||
            !state.contains("primary_id") ||
            !state["primary_id"].is_string() ||
            !state.contains("source_epoch") ||
            !state["source_epoch"].is_number_unsigned() ||
            !state.contains("replica_id") ||
            !state["replica_id"].is_string() ||
            !state.contains("endpoint") ||
            !state["endpoint"].is_string() ||
            !state.contains("lsn") ||
            !state["lsn"].is_object() ||
            state["lsn"].size() != 2 ||
            !state["lsn"].contains("segment") ||
            !state["lsn"]["segment"].is_number_unsigned() ||
            !state["lsn"].contains("offset") ||
            !state["lsn"]["offset"].is_number_unsigned()) {
            error = "state record has malformed fields or unsupported version";
            return false;
        }
        const auto stored_primary = state["primary_id"].get<std::string>();
        const auto stored_epoch = state["source_epoch"].get<uint64_t>();
        const auto stored_replica = state["replica_id"].get<std::string>();
        const auto stored_endpoint = state["endpoint"].get<std::string>();
        if (stored_primary != primary_id ||
            stored_epoch != source_epoch ||
            stored_replica != replica_id ||
            stored_endpoint != endpoint) {
            error =
                "state record identity does not match "
                "primary_id/source_epoch/replica_id/endpoint";
            return false;
        }

        const LSN parsed(
            state["lsn"]["segment"].get<uint64_t>(),
            state["lsn"]["offset"].get<uint64_t>());
        if (!validPersistedLsn(parsed)) {
            error = "state record contains an invalid LSN";
            return false;
        }
        lsn = parsed;
        return true;
    } catch (const nlohmann::json::exception& exception) {
        error = std::string("cannot parse state record JSON: ") +
                exception.what();
        return false;
    } catch (const std::exception& exception) {
        error = std::string("cannot decode state record: ") + exception.what();
        return false;
    } catch (...) {
        error = "cannot decode state record: unknown error";
        return false;
    }
}

std::string serializeShippingState(const std::string& primary_id,
                                   uint64_t source_epoch,
                                   const std::string& replica_id,
                                   const std::string& endpoint,
                                   const LSN& lsn) {
    nlohmann::json state{
        {"version", kShippingStateVersion},
        {"primary_id", primary_id},
        {"source_epoch", source_epoch},
        {"replica_id", replica_id},
        {"endpoint", endpoint},
        {"lsn",
         {{"segment", lsn.segment}, {"offset", lsn.offset}}}};
    return state.dump();
}

bool syncDirectory(const std::filesystem::path& directory,
                   std::string& error) {
#ifdef _WIN32
    HANDLE handle = CreateFileW(
        directory.c_str(), GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        error = "cannot open state directory for durable flush: " +
                std::error_code(static_cast<int>(GetLastError()),
                                std::system_category()).message();
        return false;
    }
    const auto flushed = FlushFileBuffers(handle);
    const auto flush_error = GetLastError();
    const auto closed = CloseHandle(handle);
    if (!flushed) {
        error = "cannot flush state directory: " +
                std::error_code(static_cast<int>(flush_error),
                                std::system_category()).message();
        return false;
    }
    if (!closed) {
        error = "cannot close state directory: " +
                std::error_code(static_cast<int>(GetLastError()),
                                std::system_category()).message();
        return false;
    }
#else
    int flags = O_RDONLY;
#ifdef O_DIRECTORY
    flags |= O_DIRECTORY;
#endif
#ifdef O_CLOEXEC
    flags |= O_CLOEXEC;
#endif
    const int descriptor = ::open(directory.c_str(), flags);
    if (descriptor < 0) {
        error = "cannot open state directory for durable flush: " +
                std::error_code(errno, std::generic_category()).message();
        return false;
    }
    int sync_result = 0;
    do {
        sync_result = ::fsync(descriptor);
    } while (sync_result != 0 && errno == EINTR);
    const int sync_error = errno;
    const int close_result = ::close(descriptor);
    if (sync_result != 0) {
        error = "cannot flush state directory: " +
                std::error_code(sync_error, std::generic_category()).message();
        return false;
    }
    if (close_result != 0) {
        error = "cannot close state directory: " +
                std::error_code(errno, std::generic_category()).message();
        return false;
    }
#endif
    return true;
}

bool ensureStateDirectory(const std::filesystem::path& directory,
                          std::string& error) {
    std::filesystem::file_status status;
    if (!pathExists(directory, status, error)) {
        return false;
    }
    if (std::filesystem::exists(status)) {
        if (std::filesystem::is_symlink(status) ||
            !std::filesystem::is_directory(status)) {
            error = "shipping state path is not a real directory";
            return false;
        }
        return true;
    }

    std::error_code filesystem_error;
    if (!std::filesystem::create_directory(directory, filesystem_error) ||
        filesystem_error) {
        error = "cannot create shipping state directory: " +
                filesystem_error.message();
        return false;
    }
    return syncDirectory(directory.parent_path(), error);
}

class TemporaryStateFile {
public:
    explicit TemporaryStateFile(std::filesystem::path path)
        : path_(std::move(path)) {}

    TemporaryStateFile(const TemporaryStateFile&) = delete;
    TemporaryStateFile& operator=(const TemporaryStateFile&) = delete;

    ~TemporaryStateFile() {
        if (!published_) {
            std::error_code ignored;
            std::filesystem::remove(path_, ignored);
        }
    }

    const std::filesystem::path& path() const noexcept { return path_; }
    void markPublished() noexcept { published_ = true; }

private:
    std::filesystem::path path_;
    bool published_{false};
};

bool writeTemporaryStateFile(const std::filesystem::path& destination,
                             const std::string& contents,
                             std::filesystem::path& temporary_path,
                             std::string& error) {
    static std::atomic<uint64_t> sequence{0};
    for (size_t attempt = 0; attempt < 128; ++attempt) {
        const auto candidate = destination.string() + ".tmp." +
            std::to_string(std::chrono::steady_clock::now()
                               .time_since_epoch().count()) + "." +
            std::to_string(sequence.fetch_add(1));
#ifdef _WIN32
        HANDLE file = CreateFileW(
            std::filesystem::path(candidate).c_str(), GENERIC_WRITE, 0,
            nullptr, CREATE_NEW,
            FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_WRITE_THROUGH, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            const auto create_error = GetLastError();
            if (create_error == ERROR_FILE_EXISTS ||
                create_error == ERROR_ALREADY_EXISTS) {
                continue;
            }
            error = "cannot create temporary shipping state: " +
                    std::error_code(static_cast<int>(create_error),
                                    std::system_category()).message();
            return false;
        }
        size_t offset = 0;
        bool write_ok = true;
        while (offset < contents.size()) {
            const auto chunk = static_cast<DWORD>(
                std::min<size_t>(contents.size() - offset,
                                 std::numeric_limits<DWORD>::max()));
            DWORD written = 0;
            if (!WriteFile(file, contents.data() + offset, chunk,
                           &written, nullptr) ||
                written == 0) {
                write_ok = false;
                break;
            }
            offset += written;
        }
        const auto write_error = GetLastError();
        if (!write_ok) {
            CloseHandle(file);
            std::error_code ignored;
            std::filesystem::remove(candidate, ignored);
            error = "cannot write temporary shipping state: " +
                    std::error_code(static_cast<int>(write_error),
                                    std::system_category()).message();
            return false;
        }
        if (!FlushFileBuffers(file)) {
            const auto flush_error = GetLastError();
            CloseHandle(file);
            std::error_code ignored;
            std::filesystem::remove(candidate, ignored);
            error = "cannot flush temporary shipping state: " +
                    std::error_code(static_cast<int>(flush_error),
                                    std::system_category()).message();
            return false;
        }
        if (!CloseHandle(file)) {
            const auto close_error = GetLastError();
            std::error_code ignored;
            std::filesystem::remove(candidate, ignored);
            error = "cannot close temporary shipping state: " +
                    std::error_code(static_cast<int>(close_error),
                                    std::system_category()).message();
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
        const int file = ::open(candidate.c_str(), flags, 0600);
        if (file < 0) {
            if (errno == EEXIST) {
                continue;
            }
            error = "cannot create temporary shipping state: " +
                    std::error_code(errno, std::generic_category()).message();
            return false;
        }
        size_t offset = 0;
        bool write_ok = true;
        while (offset < contents.size()) {
            const auto written = ::write(
                file, contents.data() + offset, contents.size() - offset);
            if (written < 0 && errno == EINTR) {
                continue;
            }
            if (written <= 0) {
                write_ok = false;
                break;
            }
            offset += static_cast<size_t>(written);
        }
        const int write_error = errno;
        if (!write_ok) {
            ::close(file);
            std::error_code ignored;
            std::filesystem::remove(candidate, ignored);
            error = "cannot write temporary shipping state: " +
                    std::error_code(write_error, std::generic_category()).message();
            return false;
        }
        int sync_result = 0;
        do {
            sync_result = ::fsync(file);
        } while (sync_result != 0 && errno == EINTR);
        const int sync_error = errno;
        if (sync_result != 0) {
            ::close(file);
            std::error_code ignored;
            std::filesystem::remove(candidate, ignored);
            error = "cannot flush temporary shipping state: " +
                    std::error_code(sync_error, std::generic_category()).message();
            return false;
        }
        if (::close(file) != 0) {
            const int close_error = errno;
            std::error_code ignored;
            std::filesystem::remove(candidate, ignored);
            error = "cannot close temporary shipping state: " +
                    std::error_code(close_error, std::generic_category()).message();
            return false;
        }
#endif
        temporary_path = std::filesystem::path(candidate);
        return true;
    }
    error = "cannot allocate a unique temporary shipping-state file";
    return false;
}

bool replaceStateFile(const std::filesystem::path& temporary,
                      const std::filesystem::path& destination,
                      std::string& error) {
#ifdef _WIN32
    if (!MoveFileExW(
            temporary.c_str(), destination.c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        error = "cannot atomically replace shipping state: " +
                std::error_code(static_cast<int>(GetLastError()),
                                std::system_category()).message();
        return false;
    }
#else
    if (::rename(temporary.c_str(), destination.c_str()) != 0) {
        error = "cannot atomically replace shipping state: " +
                std::error_code(errno, std::generic_category()).message();
        return false;
    }
#endif
    return syncDirectory(destination.parent_path(), error);
}

} // namespace

namespace detail {

WALShippingStateStore::WALShippingStateStore(
    std::filesystem::path wal_directory,
    std::string primary_id,
    uint64_t source_epoch)
    : directory_(std::move(wal_directory) / "shipping_state"),
      primary_id_(std::move(primary_id)),
      source_epoch_(source_epoch) {}

const std::filesystem::path&
WALShippingStateStore::directory() const noexcept {
    return directory_;
}

std::filesystem::path WALShippingStateStore::stateFilePath(
    const std::string& replica_id) const {
    return directory_ /
           ("cursor-v1-" + shippingStateKey(primary_id_, replica_id) + ".json");
}

WALShippingStateLoadResult WALShippingStateStore::load(
    const std::string& replica_id,
    const std::string& endpoint) const {
    WALShippingStateLoadResult result;
    if (primary_id_.empty() || source_epoch_ == 0 ||
        replica_id.empty() || endpoint.empty()) {
        result.status = WALShippingStateLoadStatus::Error;
        result.error =
            "shipping state source, replica and endpoint identities must be non-empty";
        return result;
    }

    std::filesystem::file_status directory_status;
    if (!pathExists(directory_, directory_status, result.error)) {
        result.status = WALShippingStateLoadStatus::Error;
        return result;
    }
    if (!std::filesystem::exists(directory_status)) {
        return result;
    }
    if (std::filesystem::is_symlink(directory_status) ||
        !std::filesystem::is_directory(directory_status)) {
        result.status = WALShippingStateLoadStatus::Error;
        result.error = "shipping state path is not a real directory";
        return result;
    }

    const auto path = stateFilePath(replica_id);
    std::filesystem::file_status file_status;
    if (!pathExists(path, file_status, result.error)) {
        result.status = WALShippingStateLoadStatus::Error;
        return result;
    }
    if (!std::filesystem::exists(file_status)) {
        return result;
    }
    if (std::filesystem::is_symlink(file_status) ||
        !std::filesystem::is_regular_file(file_status)) {
        result.status = WALShippingStateLoadStatus::Error;
        result.error = "shipping state file is not a real regular file";
        return result;
    }

    std::error_code size_error;
    const auto size = std::filesystem::file_size(path, size_error);
    if (size_error || size == 0 || size > kMaximumShippingStateBytes) {
        result.status = WALShippingStateLoadStatus::Error;
        result.error = size_error
            ? "cannot inspect shipping state size: " + size_error.message()
            : "shipping state file has invalid size";
        return result;
    }

    std::ifstream input(path, std::ios::binary);
    if (!input.is_open()) {
        result.status = WALShippingStateLoadStatus::Error;
        result.error = "cannot open shipping state file for reading";
        return result;
    }
    std::string contents(
        (std::istreambuf_iterator<char>(input)),
        std::istreambuf_iterator<char>());
    if (input.bad()) {
        result.status = WALShippingStateLoadStatus::Error;
        result.error = "cannot read shipping state file";
        return result;
    }
    if (contents.size() != size) {
        result.status = WALShippingStateLoadStatus::Error;
        result.error = "shipping state changed while being read";
        return result;
    }

    if (!parseShippingState(
            contents, primary_id_, source_epoch_, replica_id, endpoint,
            result.lsn, result.error)) {
        result.status = WALShippingStateLoadStatus::Error;
        return result;
    }
    result.status = WALShippingStateLoadStatus::Loaded;
    return result;
}

bool WALShippingStateStore::persist(const std::string& replica_id,
                                    const std::string& endpoint,
                                    const LSN& acknowledged_lsn,
                                    std::string& error) const {
    error.clear();
    if (primary_id_.empty() || source_epoch_ == 0 ||
        replica_id.empty() || endpoint.empty()) {
        error =
            "shipping state source, replica and endpoint identities must be non-empty";
        return false;
    }
    if (!validPersistedLsn(acknowledged_lsn)) {
        error = "cannot persist an invalid ACK LSN";
        return false;
    }

    const auto previous = load(replica_id, endpoint);
    if (previous.status == WALShippingStateLoadStatus::Error) {
        error = "cannot validate existing shipping state: " + previous.error;
        return false;
    }
    if (previous.status == WALShippingStateLoadStatus::Loaded &&
        acknowledged_lsn < previous.lsn) {
        error = "refusing to regress the durable shipping ACK cursor";
        return false;
    }
    if (!ensureStateDirectory(directory_, error)) {
        return false;
    }

    const auto path = stateFilePath(replica_id);
    std::string contents;
    try {
        contents =
            serializeShippingState(
                primary_id_, source_epoch_, replica_id,
                endpoint, acknowledged_lsn);
    } catch (const std::exception& exception) {
        error = std::string("cannot encode shipping state: ") + exception.what();
        return false;
    } catch (...) {
        error = "cannot encode shipping state: unknown exception";
        return false;
    }
    std::filesystem::path temporary_path;
    if (!writeTemporaryStateFile(path, contents, temporary_path, error)) {
        return false;
    }
    TemporaryStateFile temporary(std::move(temporary_path));
    if (!replaceStateFile(temporary.path(), path, error)) {
        return false;
    }
    temporary.markPublished();
    return true;
}

bool commitShippingConfirmation(const WALShippingStateStore& store,
                                ReplicaInfo& replica,
                                const LSN& acknowledged_lsn,
                                std::string& error) {
    if (acknowledged_lsn < replica.last_confirmed_lsn) {
        error = "ACK LSN regresses the in-memory shipping cursor";
        return false;
    }
    bool persisted = false;
    try {
        persisted = store.persist(
            replica.replica_id, replica.endpoint, acknowledged_lsn, error);
    } catch (const std::exception& exception) {
        error = std::string("shipping state persistence threw: ") +
                exception.what();
        return false;
    } catch (...) {
        error = "shipping state persistence threw an unknown exception";
        return false;
    }
    if (!persisted) {
        return false;
    }
    replica.last_confirmed_lsn = acknowledged_lsn;
    return true;
}

} // namespace detail

WALShipper::WALShipper(std::shared_ptr<WALManager> wal_manager,
                       const WALShipperConfig& config)
    : config_(config),
      wal_manager_(std::move(wal_manager)) {
    
    if (!wal_manager_) {
        throw std::invalid_argument("WAL manager cannot be null");
    }
    if (config_.primary_id.empty() || config_.source_epoch == 0) {
        throw std::invalid_argument(
            "WAL shipper requires non-empty source identity and positive epoch");
    }
    if (wal_manager_->usesSharedWAL()) {
        throw std::invalid_argument(
            "shared WAL network transport unsupported: protocol lacks "
            "stream_id and stream-local sequence");
    }
    shipping_state_store_ =
        std::make_unique<detail::WALShippingStateStore>(
            std::filesystem::path(wal_manager_->getWalDirectory()),
            config_.primary_id,
            config_.source_epoch);
    
    // Create mTLS client if certificates provided
    if (!config_.cert_path.empty()) {
        MTLSClient::Config mtls_config;
        mtls_config.cert_path = config_.cert_path;
        mtls_config.key_path = config_.key_path;
        mtls_config.ca_cert_path = config_.ca_cert_path;
        mtls_config.verify_hostname = config_.verify_hostname;
        mtls_client_ = std::make_shared<MTLSClient>(mtls_config);
    }
}

WALShipper::~WALShipper() {
    stop();
}

/**
 * @brief Add Replica.
 * @param[in] replica_id Identifier of the replica.
 * @param[in] endpoint Input parameter.
 * @details Calls: lock(), LSN().
 */
void WALShipper::addReplica(const std::string& replica_id, const std::string& endpoint) {
    if (config_.primary_id.empty()) {
        throw std::invalid_argument(
            "WALShipper primary_id must be non-empty before registering replicas");
    }
    if (replica_id.empty()) {
        throw std::invalid_argument(
            "WALShipper replica_id must be non-empty");
    }
    if (endpoint.empty()) {
        throw std::invalid_argument(
            "WALShipper replica endpoint must be non-empty");
    }
    if (replica_id == config_.primary_id) {
        throw std::invalid_argument(
            "WALShipper replica identity must differ from primary_id");
    }

    std::lock_guard<std::mutex> lock(replicas_mutex_);
    if (replicas_.find(replica_id) != replicas_.end()) {
        throw std::invalid_argument(
            "WALShipper replica identity collision: " + replica_id);
    }

    ReplicaInfo info;
    info.replica_id = replica_id;
    info.endpoint = endpoint;
    info.last_confirmed_lsn = LSN(0, 0);

    detail::WALShippingStateLoadResult recovered;
    try {
        recovered = shipping_state_store_->load(replica_id, endpoint);
    } catch (const std::exception& exception) {
        recovered.status = detail::WALShippingStateLoadStatus::Error;
        recovered.error =
            std::string("shipping state read threw: ") + exception.what();
    } catch (...) {
        recovered.status = detail::WALShippingStateLoadStatus::Error;
        recovered.error = "shipping state read threw an unknown exception";
    }
    if (recovered.status == detail::WALShippingStateLoadStatus::Loaded) {
        const auto tail = wal_manager_->getCurrentLSN();
        if (recovered.lsn >= tail) {
            info.is_healthy = false;
            info.shipping_blocked = true;
            info.last_error =
                "Recovered shipping ACK " + recovered.lsn.toString() +
                " is at or ahead of WAL tail " + tail.toString();
        } else {
            info.last_confirmed_lsn = recovered.lsn;
        }
    } else if (recovered.status == detail::WALShippingStateLoadStatus::Error) {
        info.is_healthy = false;
        info.shipping_blocked = true;
        info.last_error =
            "Cannot recover durable shipping ACK state: " + recovered.error;
    } else {
        std::string binding_error;
        bool bound = false;
        try {
            bound = shipping_state_store_->persist(
                replica_id, endpoint, LSN(0, 0), binding_error);
        } catch (const std::exception& exception) {
            binding_error =
                std::string("shipping state publication threw: ") +
                exception.what();
        } catch (...) {
            binding_error =
                "shipping state publication threw an unknown exception";
        }
        if (!bound) {
            info.is_healthy = false;
            info.shipping_blocked = true;
            info.last_error =
                "Cannot durably bind replica endpoint to shipping state: " +
                binding_error;
        }
    }

    replicas_.emplace(replica_id, info);
    if (info.shipping_blocked) {
        std::cerr << "WALShipper: replica " << replica_id
                  << " registration is unhealthy: " << info.last_error
                  << std::endl;
    }
}

/**
 * @brief Remove Replica.
 * @param[in] replica_id Identifier of the replica.
 * @details Calls: lock(), erase().
 */
void WALShipper::removeReplica(const std::string& replica_id) {
    std::lock_guard<std::mutex> lock(replicas_mutex_);
    replicas_.erase(replica_id);
}

/**
 * @brief Start.
 * @details Implements start without additional internal calls.
 */
void WALShipper::start() {
    if (running_) {
        return;  // Already running
    }
    
    running_ = true;
    shipper_thread_ = std::make_unique<std::thread>(&WALShipper::shippingLoop, this);
}

bool WALShipper::verifyReplicaReadiness(std::string& error) {
    error.clear();
    if (!mtls_client_ || !mtls_client_->isReady()) {
        error = "configured replica readiness requires a complete mTLS client";
        return false;
    }

    std::lock_guard<std::mutex> lock(replicas_mutex_);
    if (replicas_.empty()) {
        error = "configured replica readiness has no registered target";
        return false;
    }
    for (auto& [replica_id, replica] : replicas_) {
        (void)replica_id;
        if (replica.shipping_blocked) {
            error =
                "replica " + replica.replica_id +
                " is blocked: " + replica.last_error;
            return false;
        }
        healthCheck(replica);
        if (!replica.is_healthy) {
            error =
                "replica " + replica.replica_id +
                " did not confirm mTLS health at " + replica.endpoint;
            replica.last_error = error;
            return false;
        }
        replica.last_error.clear();
    }
    return true;
}

bool WALShipper::preflightLogicalBatch(
    size_t entry_count,
    size_t serialized_bytes,
    std::string& error) const {
    error.clear();
    if (entry_count == 0) {
        error = "logical WAL batch is empty";
        return false;
    }
    if (entry_count > config_.batch_size) {
        error =
            "logical WAL batch entry count " +
            std::to_string(entry_count) +
            " exceeds configured entry limit " +
            std::to_string(config_.batch_size);
        return false;
    }
    if (serialized_bytes == 0 ||
        serialized_bytes > config_.max_batch_bytes) {
        error =
            "logical WAL batch serialized size " +
            std::to_string(serialized_bytes) +
            " exceeds configured byte limit " +
            std::to_string(config_.max_batch_bytes);
        return false;
    }
    return true;
}

/**
 * @brief Stop.
 * @details Calls: notify_all(), joinable(), join().
 */
void WALShipper::stop() {
    if (!running_) {
        return;
    }
    
    running_ = false;
    cv_.notify_all();
    
    if (shipper_thread_ && shipper_thread_->joinable()) {
        shipper_thread_->join();
    }
}

bool WALShipper::isRunning() const {
    return running_;
}

void WALShipper::setAcknowledgmentCallback(AcknowledgmentCallback callback) {
    std::lock_guard<std::mutex> lock(acknowledgment_callback_mutex_);
    acknowledgment_callback_ = std::move(callback);
}

void WALShipper::notifyAcknowledgment(
    const ReplicationAcknowledgment& acknowledgment) {
    std::lock_guard<std::mutex> lock(acknowledgment_callback_mutex_);
    if (acknowledgment_callback_) {
        acknowledgment_callback_(acknowledgment);
    }
}

std::string WALShipper::getPrimaryId() const {
    return config_.primary_id;
}

uint64_t WALShipper::getSourceEpoch() const {
    return config_.source_epoch;
}

std::optional<ReplicationAcknowledgment> WALShipper::parseAcknowledgment(
    const nlohmann::json& body,
    const std::string& expected_replica_id,
    const std::string& expected_primary_id,
    uint64_t expected_source_epoch,
    const LSN& expected_lsn) {
    try {
        if (!body.is_object() ||
            !body.value("success", false) ||
            body.value("replica_id", std::string()) != expected_replica_id ||
            body.value("primary_id", std::string()) != expected_primary_id ||
            body.value("source_epoch", uint64_t{0}) != expected_source_epoch ||
            expected_source_epoch == 0 ||
            body.value("outcome", std::string()) != "applied") {
            return std::nullopt;
        }
        const auto applied_lsn =
            LSN::fromString(body.at("last_applied_lsn").get<std::string>());
        if (applied_lsn < expected_lsn) {
            return std::nullopt;
        }
        return ReplicationAcknowledgment{
            expected_replica_id,
            expected_primary_id,
            expected_source_epoch,
            applied_lsn,
            "applied"};
    } catch (...) {
        return std::nullopt;
    }
}

std::vector<ReplicaInfo> WALShipper::getReplicaInfo() const {
    /**
     * @brief Lock.
     * @param[in] replicas_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(replicas_mutex_);
    
    std::vector<ReplicaInfo> result = {};

    for (const auto& [id, info] : replicas_) {
        result.push_back(info);
    }
    
    return result;
}

WALShipperStats WALShipper::getStatistics() const {
    /**
     * @brief Lock.
     * @param[in] stats_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(stats_mutex_);
    return stats_;
}

/**
 * @brief Force Ship.
 * @details Calls: notify_all().
 */
void WALShipper::forceShip() {
    cv_.notify_all();
}

/**
 * @brief Set Metrics Exporter.
 * @param[in] metrics Input parameter.
 * @details Implements setMetricsExporter without additional internal calls.
 */
void WALShipper::setMetricsExporter(std::shared_ptr<PrometheusMetrics> metrics) {
    metrics_ = metrics;
}

void WALShipper::setAcknowledgementObserver(
    AcknowledgementObserver observer, const void* owner) {
    std::lock_guard<std::mutex> lock(acknowledgement_observer_mutex_);
    acknowledgement_observer_ = std::move(observer);
    acknowledgement_observer_owner_ = owner;
}

void WALShipper::clearAcknowledgementObserver(const void* owner) {
    std::lock_guard<std::mutex> lock(acknowledgement_observer_mutex_);
    if (acknowledgement_observer_owner_ == owner) {
        acknowledgement_observer_ = {};
        acknowledgement_observer_owner_ = nullptr;
    }
}

void WALShipper::notifyAcknowledgement(
    const std::string& replica_id, const LSN& confirmed_lsn) {
    try {
        std::lock_guard<std::mutex> lock(acknowledgement_observer_mutex_);
        if (acknowledgement_observer_) {
            acknowledgement_observer_(replica_id, confirmed_lsn);
        }
    } catch (const std::exception& exception) {
        THEMIS_ERROR(
            "WALShipper acknowledgement observer failed for replica {} at {}: {}",
            replica_id, confirmed_lsn.toString(), exception.what());
    } catch (...) {
        THEMIS_ERROR(
            "WALShipper acknowledgement observer failed for replica {} at {}",
            replica_id, confirmed_lsn.toString());
    }
}

/**
 * @brief Shipping Loop.
 * @details Calls: std::chrono::steady_clock::now(), lock(), push_back(), find(), end(), shipToReplica(), count(), std::chrono::milliseconds().
 */
void WALShipper::shippingLoop() {
    while (running_) {
        auto start_time = std::chrono::steady_clock::now();
        
        // Get list of replicas to ship to
        std::vector<std::string> replica_ids;
        {
            std::lock_guard<std::mutex> lock(replicas_mutex_);
            for (const auto& [id, info] : replicas_) {
                replica_ids.push_back(id);
            }
        }
        
        // Ship to each replica
        for (const auto& replica_id : replica_ids) {
            if (!running_) {
              break;
            }

            ReplicaInfo snapshot;
            {
                std::lock_guard<std::mutex> lock(replicas_mutex_);
                auto it = replicas_.find(replica_id);
                if (it == replicas_.end()) {
                    continue;
                }
                snapshot = it->second;
            }

            std::vector<LSN> confirmed_lsns;
            shipToReplica(replica_id, snapshot, confirmed_lsns);

            {
                std::lock_guard<std::mutex> lock(replicas_mutex_);
                auto it = replicas_.find(replica_id);
                if (it != replicas_.end() && it->second.endpoint == snapshot.endpoint) {
                    it->second = std::move(snapshot);
                }
            }

            // Invoke outside replicas_mutex_. A persisted cursor is already
            // visible in ReplicaInfo, so observers can safely race with a
            // pending-write registration without entering the shipper lock.
            for (const auto& confirmed_lsn : confirmed_lsns) {
                notifyAcknowledgement(replica_id, confirmed_lsn);
                notifyAcknowledgment(ReplicationAcknowledgment{
                    replica_id,
                    config_.primary_id,
                    config_.source_epoch,
                    confirmed_lsn,
                    "applied"});
            }
        }
        
        // Calculate average ship time
        auto end_time = std::chrono::steady_clock::now();
        auto duration = std::chrono::duration_cast<std::chrono::milliseconds>(
            end_time - start_time
        );
        
        {
            std::lock_guard<std::mutex> lock(stats_mutex_);
            if (stats_.avg_ship_time.count() == 0) {
                stats_.avg_ship_time = duration;
            } else {
                // Moving average
                stats_.avg_ship_time = std::chrono::milliseconds(
                    (stats_.avg_ship_time.count() * 9 + duration.count()) / 10
                );
            }
        }
        
        // Wait for next interval
        std::unique_lock<std::mutex> cv_lock(cv_mutex_);
        cv_.wait_for(cv_lock, std::chrono::milliseconds(config_.ship_interval_ms),
                    [this] { return !running_; });
    }
}

/**
 * @brief Ship To Replica.
 * @param[in] param Input parameter.
 * @param[in,out] replica Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: readShippingWindow(), empty(), size(), shipBatch(),
 *          updateReplicaStatus(), back(), clear().
 */
bool WALShipper::shipToReplica(
    const std::string& /*replica_id*/,
    ReplicaInfo& replica,
    std::vector<LSN>& confirmed_lsns) {
    if (replica.shipping_blocked) {
        return false;
    }

    LSN next_lsn = replica.last_confirmed_lsn;
    next_lsn.offset++;  // Start from next dedicated entry; 0/0 includes 1/1.

    WALShippingWindow window;
    try {
        if (!wal_manager_->readShippingWindow(next_lsn, window)) {
            replica.is_healthy = false;
            replica.last_error =
                "WAL serving history is incomplete; shipping halted";
            std::cerr << "WALShipper: " << replica.last_error
                      << " for " << replica.replica_id << std::endl;
            updateReplicaStatus(replica, false, 0);
            return false;
        }
    } catch (const std::exception& error) {
        replica.is_healthy = false;
        replica.last_error =
            std::string("Unable to prove WAL serving completeness: ") +
            error.what();
        std::cerr << "WALShipper: " << replica.last_error
                  << " for " << replica.replica_id << std::endl;
        updateReplicaStatus(replica, false, 0);
        return false;
    } catch (...) {
        replica.is_healthy = false;
        replica.last_error =
            "Unable to prove WAL serving completeness: unknown error";
        std::cerr << "WALShipper: " << replica.last_error
                  << " for " << replica.replica_id << std::endl;
        updateReplicaStatus(replica, false, 0);
        return false;
    }

    // The snapshot proves source completeness and captures one half-open tail.
    if (replica.last_confirmed_lsn >= window.tail_lsn) {
        return true;  // Nothing new to ship
    }

    if (window.entries.empty()) {
        // No logical records belong to this stream after the confirmation.
        // Shared physical gaps or storage-control records must not manufacture
        // an acknowledgement or advance last_confirmed_lsn.
        return true;
    }

    const auto& entries = window.entries;
    
    auto shipAndConfirm = [&](const std::vector<WALEntry>& candidate,
                              size_t candidate_bytes) {
        size_t wire_bytes = 0;
        size_t uncompressed_bytes = 0;
        if (!shipBatch(
                replica.replica_id, replica.endpoint, candidate,
                wire_bytes, uncompressed_bytes)) {
            replica.last_error =
                "Replica rejected transport request or transport failed";
            updateReplicaStatus(replica, false, 0);
            return false;
        }

#if defined(THEMIS_TEST_BUILD)
        if (const char* boundary =
                std::getenv("THEMIS_TEST_WAL_PAUSE_AFTER_ACK");
            boundary && boundary[0] != '\0') {
            pauseAtAcknowledgedShippingTestBoundary();
        }
#endif

        std::string persistence_error;
        if (!detail::commitShippingConfirmation(
                *shipping_state_store_, replica, candidate.back().lsn,
                persistence_error)) {
            replica.is_healthy = false;
            replica.last_error =
                "Replica ACK received but durable sender cursor commit failed: " +
                persistence_error;
            std::cerr << "WALShipper: " << replica.last_error
                      << " for " << replica.replica_id << std::endl;
            updateReplicaStatus(replica, false, 0);
            return false;
        }
        confirmed_lsns.push_back(candidate.back().lsn);
        {
            std::lock_guard<std::mutex> lock(stats_mutex_);
            stats_.total_batches++;
            stats_.total_entries_shipped += candidate.size();
            stats_.total_bytes_uncompressed += uncompressed_bytes;
            stats_.total_bytes_shipped += wire_bytes;
        }
        updateReplicaStatus(replica, true, candidate_bytes);
        return true;
    };

    std::vector<WALEntry> batch;
    size_t batch_bytes = 0;
    for (size_t entry_index = 0; entry_index < entries.size();) {
        const auto& entry = entries[entry_index];
        GraphWALBatchIdentity graph_identity;
        std::string graph_identity_error;
        EntityWALBatchIdentity identity;
        std::string identity_error;
        if (!parseGraphWALBatchIdentity(
                entry, graph_identity, graph_identity_error)) {
            replica.last_error =
                "Malformed graph WAL batch identity at " +
                entry.lsn.toString() + ": " + graph_identity_error;
            std::cerr << "WALShipper: " << replica.last_error
                      << " for " << replica.replica_id << std::endl;
            updateReplicaStatus(replica, false, 0);
            return false;
        }
        if (!parseEntityWALBatchIdentity(
                entry, identity, identity_error)) {
            replica.last_error =
                "Malformed entity WAL batch identity at " +
                entry.lsn.toString() + ": " + identity_error;
            std::cerr << "WALShipper: " << replica.last_error
                      << " for " << replica.replica_id << std::endl;
            updateReplicaStatus(replica, false, 0);
            return false;
        }
        const bool graph_batch = graph_identity.present;
        const bool entity_batch = identity.present;
        if (graph_batch || entity_batch) {
            if (!batch.empty() &&
                !shipAndConfirm(batch, batch_bytes)) {
                return false;
            }
            batch.clear();
            batch_bytes = 0;
            const uint64_t logical_batch_size =
                graph_batch
                    ? graph_identity.batch_size
                    : identity.batch_size;
            const char* logical_batch_name =
                graph_batch ? "Graph" : "Entity";
            if (logical_batch_size >
                static_cast<uint64_t>(
                    std::numeric_limits<size_t>::max()) ||
                logical_batch_size >
                    static_cast<uint64_t>(
                        config_.batch_size)) {
                replica.last_error =
                    std::string(logical_batch_name) +
                    " WAL logical batch exceeds configured entry limit";
                std::cerr << "WALShipper: " << replica.last_error
                          << " for " << replica.replica_id << std::endl;
                updateReplicaStatus(replica, false, 0);
                return false;
            }
            const size_t group_size =
                static_cast<size_t>(logical_batch_size);
            if (group_size >
                    entries.size() - entry_index) {
                replica.last_error =
                    std::string(logical_batch_name) +
                    " WAL logical batch is incomplete in the serving window";
                std::cerr << "WALShipper: " << replica.last_error
                          << " for " << replica.replica_id << std::endl;
                updateReplicaStatus(replica, false, 0);
                return false;
            }
            std::vector<WALEntry> group;
            group.reserve(group_size);
            size_t group_bytes = 0;
            for (size_t member_index = 0;
                 member_index < group_size;
                 ++member_index) {
                const auto& member =
                    entries[entry_index + member_index];
                size_t member_size = 0;
                std::string size_error;
                if (!detail::transportEntrySize(
                        member, member_size, size_error)) {
                    replica.last_error =
                        "Unable to size WAL logical batch member " +
                        member.lsn.toString() + ": " + size_error;
                    updateReplicaStatus(replica, false, 0);
                    return false;
                }
                if (member_size > config_.max_batch_bytes - group_bytes) {
                    replica.last_error =
                        std::string(logical_batch_name) +
                        " WAL logical batch exceeds configured byte limit";
                    std::cerr << "WALShipper: " << replica.last_error
                              << " for " << replica.replica_id << std::endl;
                    updateReplicaStatus(replica, false, 0);
                    return false;
                }
                group_bytes += member_size;
                group.push_back(member);
            }
            std::string group_error;
            bool group_valid = false;
            if (graph_batch) {
                GraphWALBatchIdentity validated_identity;
                group_valid = validateGraphWALBatch(
                    group, validated_identity, group_error);
            } else {
                EntityWALBatchIdentity validated_identity;
                group_valid = validateEntityWALBatch(
                    group, validated_identity, group_error);
            }
            if (!group_valid) {
                replica.last_error =
                    std::string(logical_batch_name) +
                    " WAL logical batch is invalid: " + group_error;
                std::cerr << "WALShipper: " << replica.last_error
                          << " for " << replica.replica_id << std::endl;
                updateReplicaStatus(replica, false, 0);
                return false;
            }
            if (!shipAndConfirm(group, group_bytes)) {
                return false;
            }
            entry_index += group_size;
            continue;
        }

        size_t entry_size = 0;
        std::string size_error;
        if (!detail::transportEntrySize(entry, entry_size, size_error)) {
            replica.last_error =
                std::string("Unable to size WAL entry ") +
                entry.lsn.toString() + ": " + size_error;
            std::cerr << "WALShipper: " << replica.last_error
                      << " for " << replica.replica_id << std::endl;
            updateReplicaStatus(replica, false, 0);
            return false;
        }
        if (entry_size > config_.max_batch_bytes) {
            replica.last_error =
                "WAL entry exceeds configured batch byte limit: " +
                entry.lsn.toString();
            updateReplicaStatus(replica, false, 0);
            return false;
        }
        if (!batch.empty() && 
            (batch.size() >= config_.batch_size || 
             batch_bytes + entry_size > config_.max_batch_bytes)) {
            if (!shipAndConfirm(batch, batch_bytes)) {
                return false;
            }
            batch.clear();
            batch_bytes = 0;
        }
        batch.push_back(entry);
        batch_bytes += entry_size;
        ++entry_index;
    }
    
    if (!batch.empty()) {
        if (!shipAndConfirm(batch, batch_bytes)) {
            return false;
        }
    }
    
    // Calculate lag
    calculateLag(replica);
    
    return true;
}

/**
 * @brief Ship Batch.
 * @param[in] endpoint Input parameter.
 * @param[in] entries Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: isReady(), nlohmann::json::array(), toString(), push_back(), dump(), size(), utils::zstd_compress(), empty().
 */
std::optional<ReplicationAcknowledgment> WALShipper::shipBatch(
    const std::string& replica_id,
    const std::string& endpoint,
    const std::vector<WALEntry>& entries,
    size_t& wire_bytes,
    size_t& uncompressed_bytes) {
    wire_bytes = 0;
    uncompressed_bytes = 0;
    if (!mtls_client_ || !mtls_client_->isReady()) {
        std::cerr << "WALShipper: mTLS client not ready" << std::endl;
        return std::nullopt;
    }
    
    nlohmann::json request;
    std::string validation_error;
    if (!detail::buildTransportRequest(
            entries, config_.primary_id, config_.source_epoch,
            config_.compression,
            config_.compression_level,
            request, validation_error)) {
        std::cerr << "WALShipper: Cannot serialize WAL request: "
                  << validation_error << std::endl;
        return std::nullopt;
    }
    request["replica_id"] = replica_id;

    // The successful transport acknowledgment is the authority for
    // cursor advancement, not merely an HTTP 2xx response.
    MTLSClient::Response response;
    try {
        response =
            config_.authorization_header.empty()
                ? mtls_client_->post(
                      endpoint, "/api/v1/wal/apply", request)
                : mtls_client_->post(
                      endpoint, "/api/v1/wal/apply", request,
                      config_.authorization_header);
    } catch (const std::exception& exception) {
        std::cerr << "WALShipper: mTLS transport exception for "
                  << endpoint << ": " << exception.what() << std::endl;
        return std::nullopt;
    } catch (...) {
        std::cerr << "WALShipper: unknown mTLS transport exception for "
                  << endpoint << std::endl;
        return std::nullopt;
    }
    if (!response.success) {
        std::cerr << "WALShipper: Failed to ship batch to " << endpoint
                  << " - " << response.error << std::endl;
        return std::nullopt;
    }

    const auto expected_last_lsn = entries.back().lsn;
    const auto acknowledgment = parseAcknowledgment(
        response.body, replica_id, config_.primary_id,
        config_.source_epoch, expected_last_lsn);
    if (!acknowledgment) {
        std::cerr << "WALShipper: Invalid verified apply acknowledgement from "
                  << endpoint << std::endl;
        return std::nullopt;
    }
    if (!detail::validateTransportAcknowledgement(
            response.raw_body, entries, validation_error)) {
        std::cerr << "WALShipper: Invalid apply acknowledgement from "
                  << endpoint << " - " << validation_error << std::endl;
        return std::nullopt;
    }

    uncompressed_bytes = request.value("uncompressed_size", size_t(0));
    wire_bytes = request.dump().size();
    return acknowledgment;
}

bool detail::buildTransportRequest(
    const std::vector<WALEntry>& entries,
    const std::string& primary_id,
    uint64_t source_epoch,
    WALShipperConfig::CompressionType compression,
    int compression_level,
    nlohmann::json& request,
    std::string& error) {
    error.clear();
    request = nlohmann::json{};
    if (entries.empty()) {
        error = "WAL batch is empty";
        return false;
    }
    if (primary_id.empty() || source_epoch == 0) {
        error = "WAL source identity and positive epoch are required";
        request = nlohmann::json{};
        return false;
    }

    try {
        nlohmann::json batch_json = nlohmann::json::array();

        for (const auto& entry : entries) {
            nlohmann::json entry_json;
            entry_json["lsn"] = entry.lsn.toString();
            entry_json["type"] = static_cast<int>(entry.type);
            entry_json["timestamp"] = entry.timestamp;
            entry_json["transaction_id"] = entry.transaction_id;
            entry_json["data"] = entry.data;

            batch_json.push_back(entry_json);
        }

        const std::string serialized_entries = batch_json.dump();
        const size_t uncompressed_size = serialized_entries.size();
        request = nlohmann::json::object();
        request["primary_id"] = primary_id;
        request["source_epoch"] = source_epoch;
        request["uncompressed_size"] = uncompressed_size;
        if (compression == WALShipperConfig::CompressionType::None ||
            uncompressed_size <= 1024) {
            request["entries"] = std::move(batch_json);
            request["compression"] = "none";
            return true;
        }

        std::vector<uint8_t> compressed;
        if (compression == WALShipperConfig::CompressionType::Zstd) {
            auto result = utils::zstd_compress_safe(
                reinterpret_cast<const uint8_t*>(serialized_entries.data()),
                serialized_entries.size(), compression_level);
            if (!result) {
                error = std::string("WAL zstd compression failed: ") +
                        result.error().message();
                request = nlohmann::json{};
                return false;
            }
            compressed = std::move(*result);
            request["compression"] = "zstd";
        } else if (compression == WALShipperConfig::CompressionType::LZ4) {
            auto result = utils::lz4_compress_safe(
                reinterpret_cast<const uint8_t*>(serialized_entries.data()),
                serialized_entries.size(), compression_level);
            if (!result) {
                error = std::string("WAL LZ4 compression failed: ") +
                        result.error().message();
                request = nlohmann::json{};
                return false;
            }
            compressed = std::move(*result);
            request["compression"] = "lz4";
        } else {
            error = "WAL compression policy is unsupported";
            request = nlohmann::json{};
            return false;
        }

        request["entries_compressed"] = std::move(compressed);
        return true;
    } catch (const std::exception& exception) {
        request = nlohmann::json{};
        error = std::string("WAL request serialization failed: ") +
                exception.what();
        return false;
    } catch (...) {
        request = nlohmann::json{};
        error = "WAL request serialization failed with unknown exception";
        return false;
    }
}

bool detail::transportEntrySize(
    const WALEntry& entry, size_t& size, std::string& error) {
    size = 0;
    error.clear();
    try {
        size = entry.size();
        return true;
    } catch (const std::exception& exception) {
        error = exception.what();
        return false;
    } catch (...) {
        error = "unknown exception";
        return false;
    }
}

bool detail::decodeTransportEntries(
    const nlohmann::json& payload,
    size_t max_output_bytes,
    nlohmann::json& entries,
    std::string& error) {
    entries = nlohmann::json{};
    error.clear();

    try {
        if (!payload.is_object()) {
            error = "WAL request payload is not an object";
            return false;
        }

        const bool has_raw = payload.contains("entries");
        const bool has_compressed = payload.contains("entries_compressed");
        if (has_raw == has_compressed) {
            error = "WAL request must contain exactly one entry representation";
            return false;
        }

        if (has_raw) {
            const auto compression = payload.value("compression", "none");
            if (compression != "none") {
                error = "Raw WAL entries require compression 'none'";
                return false;
            }
            if (!payload["entries"].is_array()) {
                error = "Raw WAL entries are not an array";
                return false;
            }
            entries = payload["entries"];
            return true;
        }

        const auto compression = payload.value("compression", "");
        if (compression != "zstd" && compression != "lz4") {
            error = "Compressed WAL entries require zstd or lz4 compression";
            return false;
        }
        if (!payload.contains("uncompressed_size") ||
            !payload["uncompressed_size"].is_number_unsigned()) {
            error = "Compressed WAL entries require unsigned uncompressed_size";
            return false;
        }
        const auto original_size =
            payload["uncompressed_size"].get<size_t>();
        if (original_size == 0 || original_size > max_output_bytes) {
            error = "Compressed WAL entries exceed the decoded size limit";
            return false;
        }
        if (!payload["entries_compressed"].is_array()) {
            error = "Compressed WAL entries are not a byte array";
            return false;
        }
        if (payload["entries_compressed"].size() > max_output_bytes) {
            error = "Compressed WAL entries exceed the encoded size limit";
            return false;
        }

        std::vector<uint8_t> compressed;
        compressed.reserve(payload["entries_compressed"].size());
        for (const auto& byte : payload["entries_compressed"]) {
            if (!byte.is_number_unsigned() || byte.get<unsigned int>() > 255u) {
                error = "Compressed WAL entries contain a non-byte value";
                return false;
            }
            compressed.push_back(static_cast<uint8_t>(byte.get<unsigned int>()));
        }
        if (compressed.empty()) {
            error = "Compressed WAL entries are empty";
            return false;
        }

        std::vector<uint8_t> decompressed;
        if (compression == "zstd") {
            auto result = utils::zstd_decompress_safe(
                compressed, max_output_bytes);
            if (!result) {
                error = std::string("WAL zstd decompression failed: ") +
                        result.error().message();
                return false;
            }
            decompressed = std::move(*result);
        } else {
            auto result = utils::lz4_decompress_safe(
                compressed, original_size);
            if (!result) {
                error = std::string("WAL LZ4 decompression failed: ") +
                        result.error().message();
                return false;
            }
            decompressed = std::move(*result);
        }
        if (decompressed.size() != original_size) {
            error = "Decoded WAL payload size does not match uncompressed_size";
            return false;
        }

        entries = nlohmann::json::parse(
            decompressed.begin(), decompressed.end());
        if (!entries.is_array()) {
            error = "Decoded WAL entries are not an array";
            entries = nlohmann::json{};
            return false;
        }
        return true;
    } catch (const std::exception& exception) {
        entries = nlohmann::json{};
        error = std::string("WAL request decoding failed: ") + exception.what();
        return false;
    } catch (...) {
        entries = nlohmann::json{};
        error = "WAL request decoding failed with unknown exception";
        return false;
    }
}

bool detail::parseReplicaApplyEntry(
    const nlohmann::json& value,
    WALEntry& entry,
    std::string& error) {
    entry = {};
    error.clear();
    if (!value.is_object()) {
        error = "WAL entry is not an object";
        return false;
    }

    static const std::array<std::string_view, 5> kAllowedFields = {
        "lsn", "type", "timestamp", "transaction_id", "data"};
    for (const auto& [field, ignored] : value.items()) {
        (void)ignored;
        if (std::find(
                kAllowedFields.begin(), kAllowedFields.end(), field) ==
            kAllowedFields.end()) {
            error = "WAL entry contains unknown field '" + field + "'";
            return false;
        }
    }
    if (!value.contains("lsn") ||
        !value.contains("type") ||
        !value.contains("data")) {
        error = "WAL entry requires lsn, type and data";
        return false;
    }
    if (!value["lsn"].is_string() ||
        !parseWalReplicaLSN(
            value["lsn"].get<std::string>(),
            entry.lsn,
            error)) {
        if (error.empty()) {
            error = "WAL lsn must be a string";
        }
        return false;
    }

    if (!value["type"].is_number_integer()) {
        error = "WAL type must be an integer";
        return false;
    }
    int64_t signed_type = 0;
    uint64_t raw_type = 0;
    if (value["type"].is_number_unsigned()) {
        raw_type = value["type"].get<uint64_t>();
    } else {
        signed_type = value["type"].get<int64_t>();
        if (signed_type < 0) {
            error = "WAL type is unknown";
            return false;
        }
        raw_type = static_cast<uint64_t>(signed_type);
    }
    if (raw_type == 0 ||
        raw_type > static_cast<uint64_t>(WALEntryType::COMMIT_INTENT)) {
        error = "WAL type is unknown";
        return false;
    }
    entry.type = static_cast<WALEntryType>(raw_type);

    if (value.contains("timestamp")) {
        if (!value["timestamp"].is_number_integer()) {
            error = "WAL timestamp must be an unsigned integer";
            return false;
        }
        if (value["timestamp"].is_number_unsigned()) {
            entry.timestamp = value["timestamp"].get<uint64_t>();
        } else {
            const int64_t timestamp =
                value["timestamp"].get<int64_t>();
            if (timestamp < 0) {
                error = "WAL timestamp must be an unsigned integer";
                return false;
            }
            entry.timestamp = static_cast<uint64_t>(timestamp);
        }
    }

    if (value.contains("transaction_id")) {
        if (!value["transaction_id"].is_string()) {
            error = "WAL transaction_id must be a string";
            return false;
        }
        entry.transaction_id =
            value["transaction_id"].get<std::string>();
    }
    entry.data = value["data"];
    return validateWalReplicaApplyEntry(entry, error);
}

bool detail::validateTransportAcknowledgement(
    std::string_view raw_body,
    const std::vector<WALEntry>& entries,
    std::string& error) {
    error.clear();
    if (entries.empty()) {
        error = "Cannot acknowledge an empty sent batch";
        return false;
    }

    nlohmann::json acknowledgement;
    try {
        acknowledgement = nlohmann::json::parse(raw_body);
    } catch (const nlohmann::json::exception& exception) {
        error = std::string("Invalid acknowledgement JSON: ") +
                exception.what();
        return false;
    } catch (const std::exception& exception) {
        error = std::string("Acknowledgement processing failed: ") +
                exception.what();
        return false;
    } catch (...) {
        error = "Acknowledgement processing failed with unknown exception";
        return false;
    }
    if (!acknowledgement.is_object()) {
        error = "Acknowledgement is not a JSON object";
        return false;
    }
    if (!acknowledgement.contains("success") ||
        !acknowledgement["success"].is_boolean() ||
        !acknowledgement["success"].get<bool>()) {
        error = "Acknowledgement success is missing or false";
        return false;
    }
    if (!acknowledgement.contains("entries_applied") ||
        !acknowledgement["entries_applied"].is_number_unsigned()) {
        error = "Acknowledgement entries_applied is missing or not unsigned";
        return false;
    }
    if (acknowledgement["entries_applied"].get<size_t>() != entries.size()) {
        error = "Acknowledgement entries_applied does not match batch size";
        return false;
    }
    if (!acknowledgement.contains("last_applied_lsn") ||
        !acknowledgement["last_applied_lsn"].is_string() ||
        acknowledgement["last_applied_lsn"].get<std::string>() !=
            entries.back().lsn.toString()) {
        error = "Acknowledgement last_applied_lsn does not match batch tail";
        return false;
    }
    return true;
}

/**
 * @brief Update Replica Status.
 * @param[in,out] replica Input/output parameter.
 * @param[in] success Input parameter.
 * @param[in] bytes_shipped Input parameter.
 * @details Calls: std::chrono::system_clock::now(), time_since_epoch(), count(), recordWalShipBatch(), lock().
 */
void WALShipper::updateReplicaStatus(ReplicaInfo& replica, bool success, size_t bytes_shipped) {
    auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()
    ).count();
    
    // Record metrics if exporter available
    if (metrics_) {
        metrics_->recordWalShipBatch(replica.replica_id, 
                                     success ? 1 : 0, 
                                     success ? bytes_shipped : 0, 
                                     success);
    }
    
    if (success) {
        replica.is_healthy = true;
        replica.last_success_ts = now;
        replica.consecutive_failures = 0;
        replica.last_error.clear();
    } else {
        replica.consecutive_failures++;
        
        if (replica.consecutive_failures >= config_.max_retries) {
            replica.is_healthy = false;
        }
        
        {
            std::lock_guard<std::mutex> lock(stats_mutex_);
            stats_.failed_ships++;
        }
    }
}

/**
 * @brief Calculate Lag.
 * @param[in,out] replica Input/output parameter.
 * @details Calls: getCurrentLSN(), std::chrono::system_clock::now(), time_since_epoch(), count(), lock(), std::chrono::milliseconds(), recordWalReplicationLag(), setWalBacklogBytes().
 */
void WALShipper::calculateLag(ReplicaInfo& replica) {
    LSN current_lsn = wal_manager_->getCurrentLSN();
    
    // Calculate byte lag
    if (replica.last_confirmed_lsn.segment == current_lsn.segment) {
        replica.lag_bytes = current_lsn.offset - replica.last_confirmed_lsn.offset;
    } else {
        // Approximate lag (segment size * segment difference + offset difference)
        uint64_t segment_diff = current_lsn.segment - replica.last_confirmed_lsn.segment;
        replica.lag_bytes = segment_diff * 16 * 1024 * 1024 + current_lsn.offset;
    }
    
    // Calculate time lag
    auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()
    ).count();
    
    if (replica.last_success_ts > 0) {
        replica.lag_ms = now - replica.last_success_ts;
        
        // Update max lag statistic
        std::lock_guard<std::mutex> lock(stats_mutex_);
        if (std::chrono::milliseconds(replica.lag_ms) > stats_.max_lag) {
            stats_.max_lag = std::chrono::milliseconds(replica.lag_ms);
        }
    }
    
    // Record lag metrics if exporter available
    if (metrics_) {
        metrics_->recordWalReplicationLag(replica.replica_id, replica.lag_ms / 1000.0);
        metrics_->setWalBacklogBytes(replica.replica_id, static_cast<int64_t>(replica.lag_bytes));
    }
}

/**
 * @brief Health Check.
 * @param[in,out] replica Input/output parameter.
 * @details Calls: isReady(), get().
 */
void WALShipper::healthCheck(ReplicaInfo& replica) {
    if (!mtls_client_ || !mtls_client_->isReady()) {
        replica.is_healthy = false;
        return;
    }

    const auto response =
        config_.authorization_header.empty()
            ? mtls_client_->get(
                  replica.endpoint,
                  "/api/v1/wal/capabilities")
            : mtls_client_->get(
                  replica.endpoint,
                  "/api/v1/wal/capabilities",
                  config_.authorization_header);
    if (!response.success) {
        replica.is_healthy = false;
        return;
    }
    try {
        const auto capabilities =
            nlohmann::json::parse(response.raw_body);
        const bool has_entity_v1 =
            capabilities.contains("representations") &&
            capabilities.at("representations").is_array() &&
            std::any_of(
                capabilities.at("representations").begin(),
                capabilities.at("representations").end(),
                [](const auto& value) {
                    return value.is_string() &&
                           value.template get<std::string>() == "entity-v1";
                });
        const bool has_graph_v1 =
            capabilities.contains("representations") &&
            capabilities.at("representations").is_array() &&
            std::any_of(
                capabilities.at("representations").begin(),
                capabilities.at("representations").end(),
                [](const auto& value) {
                    return value.is_string() &&
                           value.template get<std::string>() == "graph-v1";
                });
        replica.is_healthy =
            capabilities.value("success", false) &&
            capabilities.value("replica_id", std::string{}) ==
                replica.replica_id &&
            has_entity_v1 &&
            has_graph_v1 &&
            capabilities.value("source_id", std::string{}) ==
                config_.primary_id &&
            capabilities.value("source_epoch", uint64_t{0}) ==
                config_.source_epoch;
    } catch (const std::exception&) {
        replica.is_healthy = false;
    }
}

// Phase 3: Adaptive batch sizing
size_t WALShipper::calculateOptimalBatchSize(double network_latency_ms,
                                             double cpu_utilization,
                                             size_t disk_iops_available) const {
    // Base batch size from config
    size_t base_batch_size = config_.batch_size;
    
    if (!config_.adaptive_batch_size) {
        return base_batch_size;
    }
    
    // Factor 1: Network latency adjustment
    // Lower latency = smaller batches (reduce lag)
    // Higher latency = larger batches (amortize overhead)
    double latency_factor = 1.0;
    if (network_latency_ms < 1.0) {
        latency_factor = 0.5;  // Very fast network, use smaller batches
    } else if (network_latency_ms < 5.0) {
        latency_factor = 0.75;
    } else if (network_latency_ms > 50.0) {
        latency_factor = 2.0;  // Slow network, use larger batches
    } else if (network_latency_ms > 20.0) {
        latency_factor = 1.5;
    }
    
    // Factor 2: CPU utilization adjustment
    // Lower CPU = larger batches (more compression)
    // Higher CPU = smaller batches (reduce load)
    double cpu_factor = 1.0;
    if (cpu_utilization < 0.3) {
        cpu_factor = 1.5;  // Low CPU, can handle larger batches
    } else if (cpu_utilization > 0.8) {
        cpu_factor = 0.6;  // High CPU, reduce batch size
    }
    
    // Factor 3: Disk IOPS adjustment
    // Higher IOPS available = larger batches (maximize throughput)
    double iops_factor = 1.0;
    if (disk_iops_available > 50000) {
        iops_factor = 1.5;  // Abundant IOPS, use larger batches
    } else if (disk_iops_available < 10000) {
        iops_factor = 0.7;  // Limited IOPS, smaller batches
    }
    
    // Combine factors
    double combined_factor = latency_factor * cpu_factor * iops_factor;
    size_t optimal_batch_size = static_cast<size_t>(base_batch_size * combined_factor);
    
    // Clamp to configured min/max
    optimal_batch_size = std::max(optimal_batch_size, config_.min_batch_size);
    optimal_batch_size = std::min(optimal_batch_size, config_.max_batch_size);
    
    return optimal_batch_size;
}

// Phase 3: Intelligent compression selection
WALShipperConfig::CompressionType WALShipper::selectCompressionType(
    size_t payload_size,
    bool is_repetitive,
    double cpu_utilization) const {
    
    // Small payloads: No compression (overhead not worth it)
    if (payload_size < 4096) {  // < 4KB
        return WALShipperConfig::CompressionType::None;
    }
    
    // CPU constrained: Use no compression
    if (cpu_utilization > 0.85) {
        return WALShipperConfig::CompressionType::None;
    }
    
    // Medium CPU load and repetitive data: Use Zstd
    if (is_repetitive && cpu_utilization < 0.7) {
        return WALShipperConfig::CompressionType::Zstd;
    }
    
    // High CPU load but still acceptable: Use LZ4
    if (cpu_utilization < 0.85) {
        return WALShipperConfig::CompressionType::LZ4;  // Faster than Zstd
    }
    
    // Default: No compression
    return WALShipperConfig::CompressionType::None;
}

/**
 * @brief ============================================================================ Snapshot transfer: chunked delivery with per-chunk SHA-256 checksums ============================================================================
 * @param[in] data Input parameter.
 * @param[in] size Input parameter.
 * @return Return value.
 * @details Calls: SHA256(), std::setw(), std::setfill(), str().
 */

static std::string chunkSha256(const uint8_t* data, size_t size) {
    unsigned char hash[SHA256_DIGEST_LENGTH];
    if (size == 0) {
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

/* static */ bool WALShipper::verifyChunkChecksum(const SnapshotChunk& chunk) {
    const std::string computed =
        chunkSha256(chunk.data.data(),chunk.data.size());
    return computed == chunk.checksum;
}

SnapshotTransferResult WALShipper::sendSnapshot(
    const std::string& replica_id,
    const std::vector<SnapshotChunk>& chunks) {
    (void)replica_id;
    (void)chunks;

    SnapshotTransferResult result;
    result.error_message =
        "snapshot network transport unsupported: no matching receiver apply "
        "protocol or cursor-anchor binding is available";
    return result;
}

} // namespace themis::sharding
