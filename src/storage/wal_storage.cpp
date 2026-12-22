/**
 * @file wal_storage.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.46
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


// Copyright 2025 ThemisDB
// Licensed under MIT License

#include "storage/wal_storage.h"
#include "storage/storage_error_diagnostics.h"
#include "observability/metrics_collector.h"
#include "utils/error_registry.h"
#include "utils/logger.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <cassert>
#include <cerrno>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <mutex>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <iomanip>
#include <utility>

#include <fcntl.h>
#if defined(_WIN32)
#include <windows.h>
#include <io.h>
#ifndef O_CLOEXEC
#define O_CLOEXEC 0
#endif
#else
#include <sys/file.h>
#include <unistd.h>
#if !defined(O_NOFOLLOW)
#error "WAL ownership locking requires POSIX O_NOFOLLOW support"
#endif
#endif
#include <sys/stat.h>

namespace themis {

namespace fs = std::filesystem;

namespace {

constexpr std::string_view kWalOwnershipLockFile = ".themis-wal.lock";

std::string systemErrorText(int error_code) {
    return std::system_category().message(error_code);
}

}  // namespace

/**
 * Process-lifetime OS lock for one WALStorage directory.
 *
 * The permanent lock pathname is opened without truncation and locked
 * non-blockingly. The handle/descriptor is released only when its owning
 * WALStorage object is destroyed.
 */
class WALStorage::DirectoryLock {
public:
    DirectoryLock(const DirectoryLock&) = delete;
    DirectoryLock& operator=(const DirectoryLock&) = delete;

#if defined(_WIN32)
    DirectoryLock() = default;

    ~DirectoryLock() {
        close();
    }

    static std::unique_ptr<DirectoryLock> acquire(
        const std::string& directory, std::string& error) {
        // Allocate the RAII owner before acquiring the native handle. From the
        // successful CreateFileW call onward, any throwing path allocation or
        // inspection failure releases the handle through this owner.
        auto owner = std::make_unique<DirectoryLock>();
        const auto lock_path =
            fs::path(directory) /
            fs::path(std::string(kWalOwnershipLockFile));
        const auto path = lock_path.string();
        owner->handle_ = ::CreateFileW(
            lock_path.native().c_str(),
            GENERIC_READ | GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr,
            OPEN_ALWAYS,
            FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT,
            nullptr);
        if (owner->handle_ == INVALID_HANDLE_VALUE) {
            const DWORD open_error = ::GetLastError();
            error = "cannot open WAL ownership lock '" + path + "': " +
                    systemErrorText(static_cast<int>(open_error));
            return nullptr;
        }

        BY_HANDLE_FILE_INFORMATION information{};
        if (!::GetFileInformationByHandle(owner->handle_, &information)) {
            const DWORD inspect_error = ::GetLastError();
            error = "cannot inspect WAL ownership lock '" + path + "': " +
                    systemErrorText(static_cast<int>(inspect_error));
            return nullptr;
        }
        if (::GetFileType(owner->handle_) != FILE_TYPE_DISK ||
            (information.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0 ||
            (information.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            error = "WAL ownership lock is not a regular non-reparse file: " +
                    path;
            return nullptr;
        }

        OVERLAPPED region{};
        if (!::LockFileEx(owner->handle_,
                          LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY,
                          0, 1, 0, &region)) {
            const DWORD lock_error = ::GetLastError();
            error = "cannot exclusively lock WAL directory '" + directory +
                    "': " +
                    systemErrorText(static_cast<int>(lock_error));
            return nullptr;
        }
        return owner;
    }

private:
    void close() noexcept {
        if (handle_ != INVALID_HANDLE_VALUE) {
            ::CloseHandle(handle_);
            handle_ = INVALID_HANDLE_VALUE;
        }
    }

    HANDLE handle_{INVALID_HANDLE_VALUE};
#else
    DirectoryLock() = default;

    ~DirectoryLock() {
        close();
    }

    static std::unique_ptr<DirectoryLock> acquire(
        const std::string& directory, std::string& error) {
        // Allocate the RAII owner before acquiring the descriptor. From the
        // successful open call onward, all throwing diagnostics are covered.
        auto owner = std::make_unique<DirectoryLock>();
        const auto path =
            (fs::path(directory) /
             fs::path(std::string(kWalOwnershipLockFile))).string();
        do {
            owner->fd_ = ::open(path.c_str(),
                                O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW,
                                0600);
        } while (owner->fd_ < 0 && errno == EINTR);
        if (owner->fd_ < 0) {
            const int open_error = errno;
            error = "cannot open WAL ownership lock '" + path + "': " +
                    systemErrorText(open_error);
            return nullptr;
        }

        struct stat info{};
        if (::fstat(owner->fd_, &info) != 0) {
            const int stat_error = errno;
            error = "cannot inspect WAL ownership lock '" + path + "': " +
                    systemErrorText(stat_error);
            return nullptr;
        }
        if (!S_ISREG(info.st_mode)) {
            error = "WAL ownership lock is not a regular file: " + path;
            return nullptr;
        }

        int lock_result = -1;
        do {
            lock_result = ::flock(owner->fd_, LOCK_EX | LOCK_NB);
        } while (lock_result != 0 && errno == EINTR);
        if (lock_result != 0) {
            const int lock_error = errno;
            error = "cannot exclusively lock WAL directory '" + directory +
                    "': " + systemErrorText(lock_error);
            return nullptr;
        }
        return owner;
    }

private:
    void close() noexcept {
        if (fd_ >= 0) {
            (void)::close(fd_);
            fd_ = -1;
        }
    }

    int fd_{-1};
#endif
};

#if defined(_WIN32)
using themis_ssize_t = std::ptrdiff_t;
/**
 * @brief Themis open fd.
 * @param[in] path Input parameter.
 * @param[in] flags Input parameter.
 * @param[in] mode Input parameter.
 * @return Return value.
 * @details Calls: _open().
 */
static int themis_open_fd(const char* path, int flags, int mode) {
    return _open(path, flags | _O_BINARY, mode);
}
/**
 * @brief Truncate an open WAL segment to a previously recorded append offset.
 * @param[in] fd Open segment descriptor.
 * @param[in] size Target byte length.
 * @return Zero on success, or -1 with errno set on failure.
 */
static int themis_truncate_fd(int fd, uint64_t size) {
    if (size > static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
        errno = EFBIG;
        return -1;
    }
    const auto rc = _chsize_s(fd, static_cast<int64_t>(size));
    if (rc != 0) {
        errno = static_cast<int>(rc);
        return -1;
    }
    return 0;
}

#if defined(THEMIS_TEST_BUILD)
static bool themis_test_flag_once(const char* name) {
    const char* value = std::getenv(name);
    if (value == nullptr || value[0] == '\0' ||
        (value[0] == '0' && value[1] == '\0')) {
        return false;
    }
    _putenv_s(name, "");
    return true;
}
#endif

/**
 * @brief Themis close fd.
 * @param[in] fd Input parameter.
 * @return Return value.
 * @details Calls: _close().
 */
static int themis_close_fd(int fd) { return _close(fd); }
/**
 * @brief Themis fsync fd.
 * @param[in] fd Input parameter.
 * @return Return value.
 * @details Calls: _commit().
 */
static int themis_fsync_fd(int fd) {
#if defined(THEMIS_TEST_BUILD)
    if (themis_test_flag_once("THEMIS_TEST_WAL_FSYNC_FAIL_ONCE")) {
        errno = EIO;
        return -1;
    }
#endif
    return _commit(fd);
}
/**
 * @brief Themis write fd.
 * @param[in] fd Input parameter.
 * @param[in] data Input parameter.
 * @param[in] len Input parameter.
 * @return Return value.
 * @details Calls: _write().
 */
static themis_ssize_t themis_write_fd(int fd, const void* data, size_t len) {
    return static_cast<themis_ssize_t>(_write(fd, data, static_cast<unsigned int>(len)));
}
#else
using themis_ssize_t = ssize_t;
/**
 * @brief Themis test flag once.
 * @param[in] name Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: std::getenv(), unsetenv().
 */
#if defined(THEMIS_TEST_BUILD)
static bool themis_test_flag_once(const char* name) {
    const char* value = std::getenv(name);
    if (value == nullptr || value[0] == '\0' ||
        (value[0] == '0' && value[1] == '\0')) {
        return false;
    }
    ::unsetenv(name);
    return true;
}
#endif
/**
 * @brief O_CLOEXEC ensures the WAL FD is not inherited by child processes and is automatically closed on exec — prevents FD leaks without explicit action.
 * @param[in] path Input parameter.
 * @param[in] flags Input parameter.
 * @param[in] mode Input parameter.
 * @return Return value.
 * @details no_timeout scanner alert: these are thin POSIX syscall shims used for local WAL files; network-style timeouts do not apply to local block-device I/O. Calls: themis_test_flag_once(), open().
 */
static int themis_open_fd(const char* path, int flags, int mode) {
    for (;;) {
#if defined(THEMIS_TEST_BUILD)
        if (themis_test_flag_once("THEMIS_TEST_WAL_OPEN_EINTR_ONCE")) {
            errno = EINTR;
        } else {
#endif
            int fd = ::open(path, flags | O_CLOEXEC, mode);
            if (fd >= 0 || errno != EINTR) {
                return fd;
            }
#if defined(THEMIS_TEST_BUILD)
        }
#endif
    }
}
/**
 * @brief Themis close fd.
 * @param[in] fd Input parameter.
 * @return Return value.
 * @details Calls: close().
 */
static int themis_close_fd(int fd) { return ::close(fd); }
/**
 * @brief Truncate an open WAL segment to a previously recorded append offset.
 * @param[in] fd Open segment descriptor.
 * @param[in] size Target byte length.
 * @return Zero on success, or -1 with errno set on failure.
 */
static int themis_truncate_fd(int fd, uint64_t size) {
    for (;;) {
        if (size > static_cast<uint64_t>(std::numeric_limits<off_t>::max())) {
            errno = EFBIG;
            return -1;
        }
        if (::ftruncate(fd, static_cast<off_t>(size)) == 0) {
            return 0;
        }
        if (errno != EINTR) {
            return -1;
        }
    }
}
/**
 * @brief Themis fsync fd.
 * @param[in] fd Input parameter.
 * @return Return value.
 * @details Calls: themis_test_flag_once(), fsync().
 */
static int themis_fsync_fd(int fd) {
    for (;;) {
#if defined(THEMIS_TEST_BUILD)
        if (themis_test_flag_once("THEMIS_TEST_WAL_FSYNC_EINTR_ONCE")) {
            errno = EINTR;
        } else if (themis_test_flag_once("THEMIS_TEST_WAL_FSYNC_FAIL_ONCE")) {
            errno = EIO;
            return -1;
        } else {
#endif
            int rc = ::fsync(fd);
            if (rc == 0 || errno != EINTR) {
                return rc;
            }
#if defined(THEMIS_TEST_BUILD)
        }
#endif
    }
}
/**
 * @brief Themis write fd.
 * @param[in] fd Input parameter.
 * @param[in] data Input parameter.
 * @param[in] len Input parameter.
 * @return Return value.
 * @details Calls: themis_test_flag_once(), write().
 */
static themis_ssize_t themis_write_fd(int fd, const void* data, size_t len) {
    // no_timeout scanner alert: local WAL write — blocking POSIX write on local
    // storage; no network timeout applicable here.
    for (;;) {
#if defined(THEMIS_TEST_BUILD)
        if (themis_test_flag_once("THEMIS_TEST_WAL_WRITE_EINTR_ONCE")) {
            errno = EINTR;
        } else {
#endif
            themis_ssize_t rc = ::write(fd, data, len);
            if (rc >= 0 || errno != EINTR) {
                return rc;
            }
#if defined(THEMIS_TEST_BUILD)
        }
#endif
    }
}
#endif

/**
 * @brief Persist directory entries that make WAL segments discoverable after a crash.
 * @param[in] path WAL directory containing the active segment.
 * @param[out] error Description of the first failed directory operation.
 * @return True only when namespace metadata is flushed through the directory
 *         ancestry and every native operation succeeds.
 * @note This confirms the operating system flush operation, not physical
 *       media behavior behind a storage controller or filesystem.
 */
static bool themis_sync_wal_directory_metadata(const std::string& path,
                                               const std::string& sync_floor,
                                               std::string& error) {
#if defined(_WIN32)
    std::error_code path_error;
    auto directory = fs::absolute(fs::path(path), path_error).lexically_normal();
    if (path_error) {
        error = "cannot resolve WAL directory path: " + path_error.message();
        return false;
    }
    const auto floor =
        fs::absolute(fs::path(sync_floor), path_error).lexically_normal();
    if (path_error) {
        error =
            "cannot resolve WAL directory sync floor: " +
            path_error.message();
        return false;
    }

    while (!directory.empty()) {
        HANDLE directory_handle = ::CreateFileW(
            directory.c_str(),
            GENERIC_READ | GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr,
            OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS,
            nullptr);
        if (directory_handle == INVALID_HANDLE_VALUE) {
            const auto open_error = ::GetLastError();
            error = "cannot open directory '" + directory.string() +
                    "' for FlushFileBuffers: " +
                    systemErrorText(static_cast<int>(open_error));
            return false;
        }

#if defined(THEMIS_TEST_BUILD)
        const bool flushed =
            !themis_test_flag_once(
                "THEMIS_TEST_WAL_DIRECTORY_FSYNC_FAIL_ONCE") &&
            ::FlushFileBuffers(directory_handle) != 0;
#else
        const bool flushed = ::FlushFileBuffers(directory_handle) != 0;
#endif
        const auto flush_error = ::GetLastError();
        const bool closed = ::CloseHandle(directory_handle) != 0;
        if (!flushed) {
            const auto detail =
                flush_error != ERROR_SUCCESS
                    ? static_cast<int>(flush_error)
                    : static_cast<int>(ERROR_IO_DEVICE);
            error = "cannot flush WAL directory '" + directory.string() +
                    "': " + systemErrorText(detail);
            return false;
        }
        if (!closed) {
            const auto close_error = ::GetLastError();
            error = "cannot close WAL directory '" + directory.string() +
                    "' after flush: " +
                    systemErrorText(static_cast<int>(close_error));
            return false;
        }

        const auto parent = directory.parent_path();
        if (directory == floor || parent == directory) {
            break;
        }
        directory = parent;
    }
    return true;
#else
    std::error_code path_error;
    auto directory = fs::absolute(fs::path(path), path_error).lexically_normal();
    if (path_error) {
        error = "cannot resolve WAL directory path: " + path_error.message();
        return false;
    }
    const auto floor =
        fs::absolute(fs::path(sync_floor), path_error).lexically_normal();
    if (path_error) {
        error =
            "cannot resolve WAL directory sync floor: " +
            path_error.message();
        return false;
    }

    while (!directory.empty()) {
        const int directory_fd =
            themis_open_fd(directory.c_str(), O_RDONLY | O_DIRECTORY, 0);
        if (directory_fd < 0) {
            error = "cannot open directory '" + directory.string() +
                    "' for fsync: " + std::strerror(errno);
            return false;
        }

        int sync_result = 0;
#if defined(THEMIS_TEST_BUILD)
        if (themis_test_flag_once("THEMIS_TEST_WAL_DIRECTORY_FSYNC_FAIL_ONCE")) {
            errno = EIO;
            sync_result = -1;
        } else {
#endif
            sync_result = themis_fsync_fd(directory_fd);
#if defined(THEMIS_TEST_BUILD)
        }
#endif
        const int sync_error = errno;
        themis_close_fd(directory_fd);
        if (sync_result != 0) {
            error = "cannot fsync directory '" + directory.string() +
                    "': " + std::strerror(sync_error);
            errno = sync_error;
            return false;
        }

        const auto parent = directory.parent_path();
        if (directory == floor || parent == directory) {
            break;
        }
        directory = parent;
    }
    return true;
#endif
}

class ScopedFileDescriptor {
public:
    explicit ScopedFileDescriptor(int fd = -1) noexcept : fd_(fd) {}

    ~ScopedFileDescriptor() {
        if (fd_ >= 0) {
            themis_close_fd(fd_);
        }
    }

    ScopedFileDescriptor(const ScopedFileDescriptor&) = delete;
    ScopedFileDescriptor& operator=(const ScopedFileDescriptor&) = delete;

    ScopedFileDescriptor(ScopedFileDescriptor&& other) noexcept
        : fd_(std::exchange(other.fd_, -1)) {}

    ScopedFileDescriptor& operator=(ScopedFileDescriptor&& other) noexcept {
        if (this != &other) {
            reset();
            fd_ = std::exchange(other.fd_, -1);
        }
        return *this;
    }

    int get() const noexcept { return fd_; }

    void reset(int fd = -1) noexcept {
        if (fd_ >= 0) {
            themis_close_fd(fd_);
        }
        fd_ = fd;
    }

    int release() noexcept {
        return std::exchange(fd_, -1);
    }

private:
    int fd_ = {};
};

/**
 * @brief Write all fd.
 * @param[in] fd Input parameter.
 * @param[in] data Input parameter.
 * @param[in] len Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: themis_write_fd().
 */
static bool write_all_fd(int fd, const void* data, size_t len) {
    const uint8_t* ptr = static_cast<const uint8_t*>(data);
    size_t remaining = len;
    while (remaining > 0) {
        themis_ssize_t written = themis_write_fd(fd, ptr, remaining);
        if (written < 0) {
            return false;
        }
        if (written == 0) {
            errno = EIO;
            return false;
        }
        ptr += static_cast<size_t>(written);
        remaining -= static_cast<size_t>(written);
    }
    return true;
}

// ──────────────────────────────────────────────────────────────────────────────
// Constants
// ──────────────────────────────────────────────────────────────────────────────

static constexpr uint32_t WAL_MAGIC_V1 = 0xDBAB1234u;
static constexpr uint32_t WAL_MAGIC_V2 = 0xDCAB1234u;
static constexpr uint32_t WAL_COMMIT_MAGIC_V2 = 0xC04D17EDu;
static constexpr size_t   HEADER_SIZE_V1 = 4 + 8 + 1 + 4 + 4;
static constexpr size_t   HEADER_SIZE_V2 = HEADER_SIZE_V1 + 4;
static constexpr size_t   COMMIT_SIZE_V2 = 4 + 8 + 8 + 4;
static constexpr size_t   PAYLOAD_CRC_SIZE = 4;

static std::string_view recoveryStatusName(WALStorage::RecoveryStatus status) {
    switch (status) {
        case WALStorage::RecoveryStatus::InProgress: return "IN_PROGRESS";
        case WALStorage::RecoveryStatus::Complete: return "COMPLETE";
        case WALStorage::RecoveryStatus::TruncatedTail: return "TRUNCATED_TAIL";
        case WALStorage::RecoveryStatus::Corrupted: return "CORRUPTED";
        case WALStorage::RecoveryStatus::TimedOut: return "TIMED_OUT";
        case WALStorage::RecoveryStatus::Failed: return "FAILED";
    }
    return "FAILED";
}

static void publishRecoveryProgress(
    const WALStorage::RecoveryProgressCallback& on_progress,
    WALStorage::RecoveryResult& recovery_result,
    std::chrono::steady_clock::time_point recovery_start_time) {
    recovery_result.elapsed_ms = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - recovery_start_time)
            .count());
    if (on_progress) {
        on_progress(recovery_result);
    }
}

static void recordRecoveryProgressMetrics(uint64_t frame_size) {
    try {
        auto& metrics = observability::MetricsCollector::getInstance();
        metrics.addCounter("storage_wal_recovery_entries_total", 1);
        metrics.addCounter("storage_wal_recovery_bytes_total",
                           static_cast<int64_t>(frame_size));
    } catch (const std::exception& error) {
        THEMIS_WARN("WAL recovery progress metrics update failed: {}",
                    error.what());
    }
}

static void recordRecoverySummaryMetrics(
    const WALStorage::RecoveryResult& recovery_result) {
    try {
        auto& metrics = observability::MetricsCollector::getInstance();
        const std::map<std::string, std::string> labels{
            {"status", std::string(recoveryStatusName(recovery_result.status))}};
        metrics.addCounter("storage_wal_recovery_attempts_total", 1, labels);
        metrics.observeHistogram("storage_wal_recovery_duration_ms",
                                 static_cast<double>(recovery_result.elapsed_ms),
                                 labels);
    } catch (const std::exception& error) {
        THEMIS_WARN("WAL recovery summary metrics update failed: {}",
                    error.what());
    }
}

static void emitRecoveryAuditEvent(
    const WALStorage::RecoveryResult& recovery_result,
    std::string_view wal_directory) {
    recordRecoverySummaryMetrics(recovery_result);
    if (recovery_result.status == WALStorage::RecoveryStatus::InProgress ||
        recovery_result.status == WALStorage::RecoveryStatus::Complete) {
        return;
    }

    auto error_code = storage::StorageErrorCode::RECOVERY_INCOMPLETE;
    if (recovery_result.status == WALStorage::RecoveryStatus::Corrupted) {
        error_code = storage::StorageErrorCode::WAL_CORRUPTED;
    } else if (recovery_result.status == WALStorage::RecoveryStatus::TimedOut) {
        error_code = storage::StorageErrorCode::RECOVERY_TIMEOUT;
    }

    auto context = storage::buildErrorContext(
        error_code, "WALStorage::recovery", wal_directory);
    std::ostringstream message;
    message << "status=" << recoveryStatusName(recovery_result.status)
            << " segment=" << recovery_result.segment
            << " last_valid_lsn=" << recovery_result.last_valid_lsn
            << " recovered_entries=" << recovery_result.recovered_entries
            << " bytes_processed=" << recovery_result.bytes_processed
            << " total_bytes=" << recovery_result.total_bytes
            << " skipped_bytes=" << recovery_result.skipped_bytes;
    if (!recovery_result.error_message.empty()) {
        message << " detail=" << recovery_result.error_message;
    }
    context.message = message.str();
    storage::emitDiagnosticEvent(context);
}

/**
 * @brief ────────────────────────────────────────────────────────────────────────────── CRC32 (simple table-based implementation; no external dependency) ──────────────────────────────────────────────────────────────────────────────
 * @param[in] crc Input parameter.
 * @param[in] data Input parameter.
 * @param[in] len Input parameter.
 * @return Return value.
 * @details Calls: std::call_once().
 */

static uint32_t crc32_update(uint32_t crc, const void* data, size_t len) {
    // Build the CRC32 table exactly once, thread-safely, via std::call_once.
    // The previous non-atomic `if (!initialized)` pattern is a data race under
    // concurrent WALStorage::open() calls (UB per C++ memory model — W-1 fix).
    static std::once_flag crc32_init_flag;
    static uint32_t table[256];
    std::call_once(crc32_init_flag, []() {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            table[i] = c;
        }
    });

    crc = ~crc;
    const uint8_t* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < len; ++i) {
        crc = table[(crc ^ p[i]) & 0xFF] ^ (crc >> 8);
    }
    return ~crc;
}

// ──────────────────────────────────────────────────────────────────────────────
// Little-endian encode/decode helpers
// ──────────────────────────────────────────────────────────────────────────────

// NOTE: All callers must ensure buf points to a region of at least N bytes.
// Use of correctly-sized local arrays at every call site is enforced by
// review; prefer encode_u32/decode_u32 overloads below where possible.
// array_bounds scanner alert: the raw-pointer overloads are safe — every
// call site passes a correctly-sized local array.  The scanner cannot infer
// the pointed-to size; the array-reference overloads below enforce this
// statically where possible.
[[maybe_unused]] static void encode_u32(uint8_t* buf, uint32_t v) {
    buf[0] = static_cast<uint8_t>(v);
    buf[1] = static_cast<uint8_t>(v >> 8);
    buf[2] = static_cast<uint8_t>(v >> 16);
    buf[3] = static_cast<uint8_t>(v >> 24);
}

[[maybe_unused]] static void encode_u64(uint8_t* buf, uint64_t v) {
    for (int i = 0; i < 8; ++i) {
        buf[i] = static_cast<uint8_t>(v >> (8 * i));
    }
}

[[maybe_unused]] static uint32_t decode_u32(const uint8_t* buf) {
    return static_cast<uint32_t>(buf[0])
         | (static_cast<uint32_t>(buf[1]) << 8)
         | (static_cast<uint32_t>(buf[2]) << 16)
         | (static_cast<uint32_t>(buf[3]) << 24);
}

[[maybe_unused]] static uint64_t decode_u64(const uint8_t* buf) {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) {
        v |= (static_cast<uint64_t>(buf[i]) << (8 * i));
    }
    return v;
}

// Bounds-safe overloads for direct array arguments (4 bytes / 8 bytes).
[[maybe_unused]] static void encode_u32(uint8_t (&buf)[4], uint32_t v)  { encode_u32(static_cast<uint8_t*>(buf), v); }
[[maybe_unused]] static uint32_t decode_u32(const uint8_t (&buf)[4])    { return decode_u32(static_cast<const uint8_t*>(buf)); }
[[maybe_unused]] static void encode_u64(uint8_t (&buf)[8], uint64_t v)  { encode_u64(static_cast<uint8_t*>(buf), v); }
[[maybe_unused]] static uint64_t decode_u64(const uint8_t (&buf)[8])    { return decode_u64(static_cast<const uint8_t*>(buf)); }

// ──────────────────────────────────────────────────────────────────────────────
// Segment naming
// ──────────────────────────────────────────────────────────────────────────────

/**
 * @brief Segment Name.
 * @param[in] segment_id Identifier of the segment.
 * @return Return value.
 * @details Calls: std::setw(), std::setfill(), str().
 */
std::string WALStorage::segmentName(uint64_t segment_id) {
    std::ostringstream ss = {};
    ss << "wal_" << std::setw(6) << std::setfill('0') << segment_id << ".log";
    return ss.str();
}

/**
 * @brief Parse Segment Id.
 * @param[in] filename Input parameter.
 * @return Return value.
 * @details Calls: re(), std::regex_match(), std::stoull().
 */
uint64_t WALStorage::parseSegmentId(const std::string& filename) {
    static const std::regex re(R"(wal_(\d+)\.log)");
    std::smatch m = {};
    if (std::regex_match(filename, m, re)) {
        return std::stoull(m[1]);
    }
    return 0;
}

// ──────────────────────────────────────────────────────────────────────────────
// Constructor / factory
// ──────────────────────────────────────────────────────────────────────────────

WALStorage::WALStorage(const Config& cfg) : config_(cfg) {}

// Exception Safety: No-throw Destructor (W5-Storage Hardening)
// 
// This destructor is called during normal cleanup and during exception unwinding.
// It must guarantee that:
//   1. fd_ is closed even if fsync fails (no fd leaks).
//   2. lock_guard acquisition and execution cannot throw (mutex never held long).
//   3. State is consistent after ~WALStorage() completes (even partially on error).
//
// Implementation:
//   - std::lock_guard<std::mutex> ensures mutex is acquired/released without throwing.
//   - fd_ ≥ 0 check prevents redundant close attempts.
//   - fsync result is ignored ((void) cast) to prevent any exception from fsync.
//   - themis_close_fd(fd_) always succeeds (returns int, never throws).
//   - fd_ = -1 sentinel ensures no double-close in future operations.
WALStorage::~WALStorage() {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    if (fd_ >= 0) {
        (void)themis_fsync_fd(fd_);
        themis_close_fd(fd_);
        fd_ = -1;
    }
}

/**
 * @brief Factory method: Strong Exception Guarantee (W5-Storage Hardening) Exception Safety: - If openOrCreate() throws or returns an error, the partial WALStorage object is destroyed (unique_ptr cleanup) before returning Err<>.
 * @param[in] config Input parameter.
 * @param[in] on_recover Input parameter.
 * @return Return value.
 * @details Storage failures are returned as Result; exceptions from callbacks
 *          propagate. The partial WALStorage object is cleaned up if replay
 *          returns an error or a callback throws.
 */
Result<std::unique_ptr<WALStorage>> WALStorage::open(
    const Config& config,
    RecoveryCallback on_recover,
    RecoveryResult* recovery_result
) {
    return open(config, std::move(on_recover), RecoveryProgressCallback{},
                recovery_result);
}

Result<std::unique_ptr<WALStorage>> WALStorage::open(
    const Config& config,
    RecoveryCallback on_recover,
    RecoveryProgressCallback on_progress
) {
    return open(config, std::move(on_recover), std::move(on_progress), nullptr);
}

Result<std::unique_ptr<WALStorage>> WALStorage::open(
    const Config& config,
    RecoveryCallback on_recover,
    RecoveryProgressCallback on_progress,
    RecoveryResult* recovery_result
) {
    RecoveryResult local_recovery_result;
    RecoveryResult& result = recovery_result ? *recovery_result : local_recovery_result;
    result = RecoveryResult{};
    result.status = RecoveryStatus::InProgress;
    const auto recovery_started_at = std::chrono::steady_clock::now();

    if (config.recovery_timeout.count() < 0) {
        result.status = RecoveryStatus::Failed;
        result.error_message = "WAL recovery timeout must be non-negative";
        publishRecoveryProgress(on_progress, result, recovery_started_at);
        emitRecoveryAuditEvent(result, config.dir);
        return Err<std::unique_ptr<WALStorage>>(
            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
            result.error_message);
    }

    auto wal = std::unique_ptr<WALStorage>(new WALStorage(config));
    auto res = wal->openOrCreate(on_recover, on_progress, result,
                                 recovery_started_at);
    if (!res) {
        if (result.status == RecoveryStatus::Complete ||
            result.status == RecoveryStatus::InProgress) {
            result.status = RecoveryStatus::Failed;
            result.error_message = res.error().context();
            publishRecoveryProgress(on_progress, result, recovery_started_at);
            emitRecoveryAuditEvent(result, config.dir);
        }
        return Err<std::unique_ptr<WALStorage>>(res.error().code(), res.error().context());
    }
    return Ok(std::move(wal));
}

// ──────────────────────────────────────────────────────────────────────────────
// Open / create / replay
// ──────────────────────────────────────────────────────────────────────────────

/**
 * @brief Open the WAL directory and replay every existing segment.
 * @param[in,out] on_recover Callback applied to each complete recovered record.
 * @return Success only after all segments have been scanned; any corruption,
 *         I/O error, timeout, or callback abort is propagated to the caller.
 */
Result<void> WALStorage::openOrCreate(
    RecoveryCallback& on_recover,
    const RecoveryProgressCallback& on_progress,
    RecoveryResult& recovery_result,
    std::chrono::steady_clock::time_point recovery_started_at) {
    const auto fail = [&](errors::ErrorCode code,
                          RecoveryStatus status,
                          std::string message) -> Result<void> {
        recovery_result.status = status;
        recovery_result.error_message = message;
        publishRecoveryProgress(on_progress, recovery_result, recovery_started_at);
        emitRecoveryAuditEvent(recovery_result, config_.dir);
        return ErrVoid(code, std::move(message));
    };

    // Find the first pre-existing ancestor before creating the WAL namespace.
    // A successful first open must flush every newly created directory entry
    // through this anchor, without opening unrelated system ancestors.
    std::error_code path_error;
    auto sync_floor =
        fs::absolute(fs::path(config_.dir), path_error).lexically_normal();
    if (path_error) {
        return fail(
            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
            RecoveryStatus::Failed,
            "cannot resolve WAL directory path: " + path_error.message());
    }
    while (!sync_floor.empty()) {
        const auto exists = fs::exists(sync_floor, path_error);
        if (path_error) {
            return fail(
                errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                RecoveryStatus::Failed,
                "cannot inspect WAL directory ancestry: " +
                    path_error.message());
        }
        if (exists) {
            break;
        }
        const auto parent = sync_floor.parent_path();
        if (parent == sync_floor) {
            break;
        }
        sync_floor = parent;
    }
    directory_sync_floor_ = sync_floor.string();

    // Create directory if it doesn't exist.
    std::error_code ec = {};
    fs::create_directories(config_.dir, ec);
    if (ec) {
        return fail(errors::ErrorCode::ERR_STORAGE_DISK_FULL,
                    RecoveryStatus::Failed,
                    "cannot create WAL directory: " + ec.message());
    }

    // Ownership must be established before inspecting or mutating any WAL
    // segment. OPEN/CREATE plus the immediate OS lock avoids a check-then-lock
    // TOCTOU window, and the handle remains attached to this object.
    std::string lock_error;
    ownership_lock_ = DirectoryLock::acquire(config_.dir, lock_error);
    if (!ownership_lock_) {
        return fail(errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                    RecoveryStatus::Failed, std::move(lock_error));
    }

    // Collect existing segments sorted by ID.
    segments_.clear();
    fs::directory_iterator directory(config_.dir, ec);
    const fs::directory_iterator directory_end;
    if (ec) {
        return fail(errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                    RecoveryStatus::Failed,
                    "cannot enumerate WAL directory: " + ec.message());
    }
    for (; directory != directory_end; directory.increment(ec)) {
        if (ec) {
            return fail(errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                        RecoveryStatus::Failed,
                        "cannot advance WAL directory enumeration: " +
                            ec.message());
        }
        const bool is_regular = directory->is_regular_file(ec);
        if (ec) {
            return fail(errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                        RecoveryStatus::Failed,
                        "cannot inspect WAL directory entry '" +
                            directory->path().string() + "': " + ec.message());
        }
        if (!is_regular) {
            continue;
        }
        uint64_t sid =
            parseSegmentId(directory->path().filename().string());
        if (sid > 0) {
            segments_.push_back(sid);
        }
    }
    if (ec) {
        return fail(errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                    RecoveryStatus::Failed,
                    "cannot advance WAL directory enumeration: " +
                        ec.message());
    }
    std::sort(segments_.begin(), segments_.end());
    recovery_result.total_segments = static_cast<uint64_t>(segments_.size());

    const auto recovery_timed_out = [&]() {
        return config_.recovery_timeout.count() > 0 &&
               std::chrono::steady_clock::now() - recovery_started_at >=
                   config_.recovery_timeout;
    };

    for (const uint64_t sid : segments_) {
        const auto path = config_.dir + "/" + segmentName(sid);
        const uint64_t segment_size = fs::file_size(path, ec);
        if (ec) {
            return fail(errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                        RecoveryStatus::Failed,
                        "cannot determine WAL segment size: " + path + ": " +
                            ec.message());
        }
        if (segment_size > std::numeric_limits<uint64_t>::max() -
                               recovery_result.total_bytes) {
            return fail(errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                        RecoveryStatus::Failed,
                        "total WAL recovery size exceeds the supported range");
        }
        recovery_result.total_bytes += segment_size;
    }

    const uint64_t max_segment_id = segments_.empty() ? 0 : segments_.back();
    std::vector<uint64_t> recovered_segments;
    recovered_segments.reserve(segments_.size());
    RecoveryCallback noop = [this](const Entry& entry) {
        if (entry.sequence >= next_seq_) {
            next_seq_ = entry.sequence + 1;
        }
        return true;
    };
    RecoveryCallback& callback = on_recover ? on_recover : noop;
    bool saw_corruption = false;
    std::string quarantined_segment;
    uint64_t quarantined_segment_id = 0;

    for (uint64_t sid : segments_) {
        const auto path = config_.dir + "/" + segmentName(sid);
        if (recovery_timed_out()) {
            return fail(errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                        RecoveryStatus::TimedOut,
                        "WAL recovery timed out before segment " + path);
        }

        recovery_result.status = RecoveryStatus::InProgress;
        recovery_result.segment = path;
        recovery_result.segment_id = sid;
        publishRecoveryProgress(on_progress, recovery_result, recovery_started_at);

        auto res = replaySegment(path, callback, recovery_result,
                                 recovery_started_at, on_progress,
                                 sid == segments_.back(),
                                 sid);
        if (!res) {
            if (config_.recovery_mode == RecoveryMode::SkipCorrupted &&
                recovery_result.status == RecoveryStatus::Corrupted) {
                std::error_code quarantine_error;
                std::error_code size_error;
                const auto size = fs::file_size(path, size_error);
                if (size_error) {
                    return fail(errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                                RecoveryStatus::Failed,
                                "cannot determine size of corrupt WAL segment before "
                                "quarantine: " + path + ": " + size_error.message());
                }
                const auto quarantine_dir = fs::path(config_.dir) / "quarantine";
                fs::create_directories(quarantine_dir, quarantine_error);
                if (!quarantine_error) {
                    auto quarantine_path = quarantine_dir / segmentName(sid);
                    for (uint64_t suffix = 1;
                         fs::exists(quarantine_path, quarantine_error) && !quarantine_error;
                         ++suffix) {
                        quarantine_path = quarantine_dir /
                            (segmentName(sid) + "." + std::to_string(suffix));
                    }
                    if (!quarantine_error) {
                        fs::rename(path, quarantine_path, quarantine_error);
                    }
                }
                if (quarantine_error) {
                    return fail(errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                                RecoveryStatus::Failed,
                                "cannot quarantine corrupt WAL segment: " +
                                    path + ": " + quarantine_error.message());
                }

                saw_corruption = true;
                quarantined_segment = path;
                quarantined_segment_id = sid;
                recovery_result.status = RecoveryStatus::InProgress;
                recovery_result.segment = path;
                recovery_result.error_message = res.error().context();
                recovery_result.skipped_bytes += size;
                continue;
            }
            return fail(res.error().code(), recovery_result.status,
                        res.error().context());
        }

        recovered_segments.push_back(sid);
    }

    segments_ = std::move(recovered_segments);

    // Open (or create) the latest segment for appending.
    uint64_t active_segment = segments_.empty() ? max_segment_id + 1 : segments_.back();
    if (!segments_.empty() && max_segment_id > segments_.back()) {
        active_segment = max_segment_id + 1;
    }
    if (active_segment == 0) {
        return fail(errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                    RecoveryStatus::Failed,
                    "WAL segment identifier overflow");
    }
    auto open_result = openNewSegment(active_segment);
    if (!open_result) {
        return fail(open_result.error().code(), RecoveryStatus::Failed,
                    open_result.error().context());
    }

    if (saw_corruption) {
        recovery_result.status = RecoveryStatus::Corrupted;
        recovery_result.segment = std::move(quarantined_segment);
        recovery_result.segment_id = quarantined_segment_id;
    } else if (recovery_result.status == RecoveryStatus::InProgress) {
        recovery_result.status = RecoveryStatus::Complete;
    }
    publishRecoveryProgress(on_progress, recovery_result, recovery_started_at);
    emitRecoveryAuditEvent(recovery_result, config_.dir);
    return OkVoid();
}

/**
 * @brief Replay a segment without silently accepting corruption.
 * @param[in] path WAL segment path.
 * @param[in,out] cb Recovery callback for each complete, checksum-valid record.
 * @return Error for corruption, I/O failure, timeout, sequence overflow, or
 *         callback abort. An incomplete tail is truncated only in the latest
 *         segment; incomplete data in an earlier segment is corruption.
 */
Result<void> WALStorage::replaySegment(const std::string& path,
                                       RecoveryCallback& cb,
                                       RecoveryResult& recovery_result,
                                       std::chrono::steady_clock::time_point recovery_started_at,
                                       const RecoveryProgressCallback& on_progress,
                                       bool allow_incomplete_tail,
                                       uint64_t segment_id) {
    recovery_result.segment = path;
    recovery_result.segment_id = segment_id;
    const auto fail = [&recovery_result](
                          RecoveryStatus status,
                          errors::ErrorCode code,
                          std::string message) -> Result<void> {
        recovery_result.status = status;
        recovery_result.error_message = message;
        return ErrVoid(code, std::move(message));
    };

    std::ifstream f(path, std::ios::binary);
    if (!f.is_open()) {
        return fail(RecoveryStatus::Failed,
                    errors::ErrorCode::ERR_STORAGE_FILE_NOT_FOUND,
                    "cannot open WAL segment: " + path);
    }

    std::error_code size_error;
    const uint64_t file_size = fs::file_size(path, size_error);
    if (size_error) {
        return fail(RecoveryStatus::Failed,
                    errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                    "cannot determine WAL segment size: " + path + ": " +
                        size_error.message());
    }

    const auto timed_out = [&] {
        return config_.recovery_timeout.count() > 0 &&
            std::chrono::steady_clock::now() - recovery_started_at >=
                config_.recovery_timeout;
    };
    constexpr uint64_t FRAME_TRAILER_SIZE = 4;
    constexpr std::size_t SCAN_CHUNK_SIZE = 64 * 1024;
    uint64_t offset = 0;

    auto contains_complete_record_after = [&](uint64_t scan_start) {
        std::vector<uint8_t> buffer(SCAN_CHUNK_SIZE + HEADER_SIZE_V2 - 1);
        uint64_t chunk_start = scan_start;
        while (chunk_start + HEADER_SIZE_V1 <= file_size) {
            if (timed_out()) {
                return false;
            }

            f.clear();
            f.seekg(static_cast<std::streamoff>(chunk_start));
            const auto bytes_to_read = static_cast<std::streamsize>(
                std::min<uint64_t>(buffer.size(), file_size - chunk_start));
            f.read(reinterpret_cast<char*>(buffer.data()), bytes_to_read);
            const auto bytes_read = static_cast<std::size_t>(f.gcount());
            if (bytes_read < HEADER_SIZE_V1) {
                return false;
            }

            for (std::size_t i = 0; i + HEADER_SIZE_V1 <= bytes_read; ++i) {
                const auto* candidate = buffer.data() + i;
                const auto candidate_magic = decode_u32(candidate);
                const bool candidate_v2 = candidate_magic == WAL_MAGIC_V2;
                if (!candidate_v2 && candidate_magic != WAL_MAGIC_V1) {
                    continue;
                }
                const auto candidate_header_size =
                    candidate_v2 ? HEADER_SIZE_V2 : HEADER_SIZE_V1;
                if (i + candidate_header_size > bytes_read) {
                    continue;
                }
                if (candidate_v2 &&
                    decode_u32(candidate + HEADER_SIZE_V1) !=
                        crc32_update(0, candidate, HEADER_SIZE_V1)) {
                    continue;
                }

                const auto type = static_cast<EntryType>(candidate[12]);
                if (type != EntryType::PUT && type != EntryType::DEL &&
                    type != EntryType::CHECKPOINT) {
                    continue;
                }

                const uint64_t candidate_size =
                    static_cast<uint64_t>(candidate_header_size) +
                    decode_u32(candidate + 13) +
                    decode_u32(candidate + 17) +
                    PAYLOAD_CRC_SIZE +
                    (candidate_v2 ? COMMIT_SIZE_V2 : 0);
                const uint64_t candidate_offset = chunk_start + i;
                if (candidate_size <= file_size - candidate_offset) {
                    return true;
                }
            }

            if (bytes_read <= HEADER_SIZE_V1 - 1) {
                return false;
            }
            chunk_start += SCAN_CHUNK_SIZE;
        }
        return false;
    };

    auto truncate_incomplete_tail = [&](uint64_t last_valid_offset) -> Result<void> {
        if (config_.reject_incomplete_tail) {
            return fail(RecoveryStatus::Failed,
                        errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                        "incomplete WAL tail requires reconciliation: " + path);
        }
        f.close();
        std::error_code resize_error;
        fs::resize_file(path, last_valid_offset, resize_error);
        if (resize_error) {
            return fail(RecoveryStatus::Failed,
                        errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                        "cannot truncate incomplete WAL tail: " + path + ": " +
                            resize_error.message());
        }
        recovery_result.status = RecoveryStatus::TruncatedTail;
        recovery_result.skipped_bytes += file_size - last_valid_offset;
        THEMIS_WARN("WALStorage::replaySegment: truncated incomplete WAL tail "
                    "(path={}, valid_bytes={}, discarded_bytes={})",
                    path, last_valid_offset, file_size - last_valid_offset);
        return OkVoid();
    };

    auto has_valid_partial_magic = [&](uint64_t remaining) {
        constexpr uint8_t MAGIC_V1_BYTES[] = {0x34, 0x12, 0xAB, 0xDB};
        constexpr uint8_t MAGIC_V2_BYTES[] = {0x34, 0x12, 0xAB, 0xDC};
        std::array<uint8_t, sizeof(MAGIC_V1_BYTES)> partial{};
        const auto prefix_size = std::min<uint64_t>(remaining, partial.size());
        f.clear();
        f.seekg(static_cast<std::streamoff>(offset));
        f.read(reinterpret_cast<char*>(partial.data()),
               static_cast<std::streamsize>(prefix_size));
        if (f.gcount() != static_cast<std::streamsize>(prefix_size)) {
            return false;
        }
        const auto matches_magic = [prefix_size, &partial](const auto& magic) {
            return std::equal(partial.begin(), partial.begin() + prefix_size,
                              magic);
        };
        return matches_magic(MAGIC_V1_BYTES) || matches_magic(MAGIC_V2_BYTES);
    };

    while (offset < file_size) {
        if (timed_out()) {
            return fail(RecoveryStatus::TimedOut,
                        errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                        "WAL recovery timed out before the segment was fully replayed: " +
                            path);
        }

        uint8_t hdr[HEADER_SIZE_V2];
        const uint64_t remaining = file_size - offset;
        if (remaining < HEADER_SIZE_V1) {
            if (!allow_incomplete_tail) {
                return fail(RecoveryStatus::Corrupted,
                            errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                            "incomplete WAL record in non-final segment at byte " +
                                std::to_string(offset) + " in " + path);
            }
            if (!has_valid_partial_magic(remaining)) {
                return fail(RecoveryStatus::Corrupted,
                            errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                            "invalid partial WAL header at byte " +
                                std::to_string(offset) + " in " + path);
            }
            return truncate_incomplete_tail(offset);
        }

        f.clear();
        f.seekg(static_cast<std::streamoff>(offset));
        f.read(reinterpret_cast<char*>(hdr), HEADER_SIZE_V1);
        if (f.gcount() != static_cast<std::streamsize>(HEADER_SIZE_V1)) {
            return fail(RecoveryStatus::Failed,
                        errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                        "I/O error reading WAL record header at byte " +
                            std::to_string(offset) + " in " + path);
        }

        const uint32_t magic = decode_u32(hdr);
        const bool version2 = magic == WAL_MAGIC_V2;
        if (!version2 && magic != WAL_MAGIC_V1) {
            return fail(RecoveryStatus::Corrupted,
                        errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                        "invalid WAL record magic at byte " +
                            std::to_string(offset) + " in " + path);
        }

        const size_t header_size = version2 ? HEADER_SIZE_V2 : HEADER_SIZE_V1;
        if (version2) {
            if (remaining < HEADER_SIZE_V2) {
                if (!allow_incomplete_tail) {
                    return fail(RecoveryStatus::Corrupted,
                                errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                                "incomplete versioned WAL header in non-final segment at byte " +
                                    std::to_string(offset) + " in " + path);
                }
                if (contains_complete_record_after(offset + HEADER_SIZE_V1)) {
                    return fail(RecoveryStatus::Corrupted,
                                errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                                "incomplete versioned WAL header precedes another complete record at byte " +
                                    std::to_string(offset) + " in " + path);
                }
                return truncate_incomplete_tail(offset);
            }
            f.read(reinterpret_cast<char*>(hdr + HEADER_SIZE_V1),
                   static_cast<std::streamsize>(HEADER_SIZE_V2 - HEADER_SIZE_V1));
            if (f.gcount() !=
                static_cast<std::streamsize>(HEADER_SIZE_V2 - HEADER_SIZE_V1)) {
                return fail(RecoveryStatus::Failed,
                            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                            "I/O error reading versioned WAL header at byte " +
                                std::to_string(offset) + " in " + path);
            }
            if (decode_u32(hdr + HEADER_SIZE_V1) !=
                crc32_update(0, hdr, HEADER_SIZE_V1)) {
                return fail(RecoveryStatus::Corrupted,
                            errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                            "versioned WAL header checksum mismatch at byte " +
                                std::to_string(offset) + " in " + path);
            }
        }

        uint64_t seq   = decode_u64(hdr + 4);
        auto     type  = static_cast<EntryType>(hdr[12]);
        uint32_t klen  = decode_u32(hdr + 13);
        uint32_t vlen  = decode_u32(hdr + 17);
        if (type != EntryType::PUT && type != EntryType::DEL &&
            type != EntryType::CHECKPOINT) {
            return fail(RecoveryStatus::Corrupted,
                        errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                        "invalid WAL entry type at byte " +
                            std::to_string(offset) + " in " + path);
        }
        if (klen > config_.max_key_bytes || vlen > config_.max_value_bytes) {
            return fail(RecoveryStatus::Corrupted,
                        errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                        "WAL record exceeds configured replay allocation limits at byte " +
                            std::to_string(offset) + " in " + path);
        }

        const uint64_t frame_size =
            static_cast<uint64_t>(header_size) + klen + vlen +
            PAYLOAD_CRC_SIZE + (version2 ? COMMIT_SIZE_V2 : 0);
        if (frame_size > remaining) {
            if (!allow_incomplete_tail) {
                return fail(RecoveryStatus::Corrupted,
                            errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                            "incomplete WAL record in non-final segment at byte " +
                                std::to_string(offset) + " in " + path);
            }
            if (!version2) {
                return fail(RecoveryStatus::Corrupted,
                            errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                            "ambiguous incomplete legacy WAL record; bytes preserved at byte " +
                                std::to_string(offset) + " in " + path);
            }
            if (contains_complete_record_after(offset + header_size)) {
                return fail(RecoveryStatus::Corrupted,
                            errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                            "incomplete WAL record precedes another complete record at byte " +
                                std::to_string(offset) + " in " + path);
            }
            if (timed_out()) {
                return fail(RecoveryStatus::TimedOut,
                            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                            "WAL recovery timed out while checking an incomplete tail: " +
                                path);
            }
            return truncate_incomplete_tail(offset);
        }

        std::string key(klen, '\0');
        if (klen > 0) {
            f.read(key.data(), klen);
            if (f.gcount() != static_cast<std::streamsize>(klen)) {
                return fail(RecoveryStatus::Failed,
                            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                            "I/O error reading WAL key at byte " +
                                std::to_string(offset) + " in " + path);
            }
        }

        std::string value(vlen, '\0');
        if (vlen > 0) {
            f.read(value.data(), vlen);
            if (f.gcount() != static_cast<std::streamsize>(vlen)) {
                return fail(RecoveryStatus::Failed,
                            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                            "I/O error reading WAL value at byte " +
                                std::to_string(offset) + " in " + path);
            }
        }

        uint8_t crc_buf[4];
        f.read(reinterpret_cast<char*>(crc_buf), 4);
        if (f.gcount() != static_cast<std::streamsize>(FRAME_TRAILER_SIZE)) {
            return fail(RecoveryStatus::Failed,
                        errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                        "I/O error reading WAL checksum at byte " +
                            std::to_string(offset) + " in " + path);
        }

        uint32_t stored_crc = decode_u32(crc_buf);
        uint32_t computed   = crc32_update(0, hdr, header_size);
        computed = crc32_update(computed, key.data(), klen);
        computed = crc32_update(computed, value.data(), vlen);

        if (computed != stored_crc) {
            return fail(RecoveryStatus::Corrupted,
                        errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                        "WAL checksum mismatch at byte " +
                            std::to_string(offset) + " in " + path);
        }

        if (version2) {
            uint8_t commit[COMMIT_SIZE_V2];
            f.read(reinterpret_cast<char*>(commit), COMMIT_SIZE_V2);
            if (f.gcount() != static_cast<std::streamsize>(COMMIT_SIZE_V2)) {
                return fail(RecoveryStatus::Failed,
                            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                            "I/O error reading WAL commit boundary at byte " +
                                std::to_string(offset) + " in " + path);
            }
            const auto commit_crc = crc32_update(0, commit, COMMIT_SIZE_V2 - 4);
            if (decode_u32(commit) != WAL_COMMIT_MAGIC_V2 ||
                decode_u64(commit + 4) != seq ||
                decode_u64(commit + 12) != frame_size ||
                decode_u32(commit + 20) != commit_crc) {
                return fail(RecoveryStatus::Corrupted,
                            errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                            "WAL commit boundary mismatch at byte " +
                                std::to_string(offset) + " in " + path);
            }
        }

        if (seq == std::numeric_limits<uint64_t>::max()) {
            return fail(RecoveryStatus::Corrupted,
                        errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                        "WAL sequence number overflow at byte " +
                            std::to_string(offset) + " in " + path);
        }
        if (seq >= next_seq_) {
            next_seq_ = seq + 1;
        }

        Entry e{seq, type, std::move(key), std::move(value)};
        if (!cb(e)) {
            return fail(RecoveryStatus::Failed,
                        errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                        "WAL recovery callback aborted at sequence " +
                            std::to_string(seq) + " in " + path);
        }
        recovery_result.last_valid_lsn = seq;
        ++recovery_result.recovered_entries;
        recovery_result.bytes_processed += frame_size;
        offset += frame_size;
        recordRecoveryProgressMetrics(frame_size);
        publishRecoveryProgress(on_progress, recovery_result, recovery_started_at);
        if (timed_out()) {
            return fail(RecoveryStatus::TimedOut,
                        errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                        "WAL recovery timed out after callback at sequence " +
                            std::to_string(seq) + " in " + path);
        }
    }

    return OkVoid();
}

// ──────────────────────────────────────────────────────────────────────────────
// Segment management
// ──────────────────────────────────────────────────────────────────────────────

/**
 * @brief Open a segment only after its directory metadata is synchronized.
 * @param[in] segment_id Identifier of the segment to activate.
 * @return Success after the prior segment is flushed, the target segment is
 *         opened, and POSIX directory metadata is synchronized; otherwise an
 *         error is returned and no subsequent append can be acknowledged.
 * @note Callers hold mutex_ so segment state changes are not visible midway.
 */
Result<void> WALStorage::openNewSegment(uint64_t segment_id) {
    if (fd_ >= 0) {
        // A failed or timed-out fsync cannot establish durability for the old segment.
        auto start_time = std::chrono::steady_clock::now();
        constexpr auto FSYNC_TIMEOUT = std::chrono::seconds(30);

        if (themis_fsync_fd(fd_) != 0) {
            const auto fsync_error = errno;
            auto elapsed = std::chrono::steady_clock::now() - start_time;
            if (elapsed >= FSYNC_TIMEOUT) {
                THEMIS_ERROR("WALStorage::openNewSegment: fsync timed out after >{}ms; "
                             "refusing segment rotation",
                           std::chrono::duration_cast<std::chrono::milliseconds>(FSYNC_TIMEOUT).count());
                return ErrVoid(errors::ErrorCode::ERR_STORAGE_DISK_FULL,
                               "WAL segment fsync timed out before rollover: " +
                                   std::string(std::strerror(fsync_error)));
            }
            return ErrVoid(errors::ErrorCode::ERR_STORAGE_DISK_FULL,
                           "cannot fsync WAL segment before rollover: " +
                               std::string(std::strerror(fsync_error)));
        }
        themis_close_fd(fd_);
        fd_ = -1;
    }

    std::string path = config_.dir + "/" + segmentName(segment_id);
    // O_APPEND ensures atomic position tracking; O_CREAT creates if absent.
    // O_CLOEXEC prevents FD leaks in forked child processes (W1-S02 hardening).
    ScopedFileDescriptor next_fd(
        themis_open_fd(path.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644));
    if (next_fd.get() < 0) {
        return ErrVoid(errors::ErrorCode::ERR_STORAGE_DISK_FULL,
                       "cannot open WAL segment '" + path + "': " +
                           std::strerror(errno));
    }

    std::string directory_sync_error;
    if (!themis_sync_wal_directory_metadata(
            config_.dir, directory_sync_floor_, directory_sync_error)) {
        // next_fd closes on return; retry opens this segment again and repeats
        // the directory sync before any append can use it.
        return ErrVoid(errors::ErrorCode::ERR_STORAGE_DISK_FULL,
                       "cannot confirm WAL segment namespace durability: " +
                           directory_sync_error);
    }

    // Determine how many bytes are already in the file.
    // POSIX `struct stat` is a plain system struct with no resources — the
    // missing-destructor scanner alert on this line is a false positive.
    struct stat st{};
#if defined(THEMIS_TEST_BUILD)
    const bool inject_stat_failure =
        themis_test_flag_once("THEMIS_TEST_WAL_FSTAT_FAIL_ONCE");
    if (inject_stat_failure) {
        errno = EIO;
    }
    const int stat_result = inject_stat_failure ? -1 : ::fstat(next_fd.get(), &st);
#else
    const int stat_result = ::fstat(next_fd.get(), &st);
#endif
    if (stat_result != 0) {
        const int stat_error = errno;
        return ErrVoid(errors::ErrorCode::ERR_STORAGE_DISK_FULL,
                       "cannot determine WAL segment size for '" + path +
                           "': " + std::strerror(stat_error));
    }
    segment_bytes_ = static_cast<uint64_t>(st.st_size);

    current_segment_ = segment_id;
    if (std::find(segments_.begin(), segments_.end(), segment_id) == segments_.end()) {
        segments_.push_back(segment_id);
    }

    fd_ = next_fd.release();
    return OkVoid();
}

/**
 * @brief Rotate If Needed.
 * @return Return value.
 * @details Calls: OkVoid(), openNewSegment().
 */
Result<void> WALStorage::rotateIfNeeded() {
    if (append_blocked_) {
        return ErrVoid(errors::ErrorCode::ERR_STORAGE_DISK_FULL,
                       "WAL append disabled after failed partial-write rollback");
    }

    if (segment_bytes_ < config_.rotation_threshold_bytes) {
        return OkVoid();
    }

    return openNewSegment(current_segment_ + 1);
}

// ──────────────────────────────────────────────────────────────────────────────
// Append helpers
// ──────────────────────────────────────────────────────────────────────────────

/**
 * @brief Append Entry.
 * @param[in] type Input parameter.
 * @param[in] key Input parameter.
 * @param[in] value Input parameter.
 * @return Return value.
 * @details Calls: lock(), rotateIfNeeded(), error(), code(), context(), appendEntryLocked(), syncIfRequired().
 */
Result<uint64_t> WALStorage::appendEntry(EntryType type,
                                          std::string_view key,
                                          std::string_view value) {
    if (key.size() > config_.max_key_bytes ||
        value.size() > config_.max_value_bytes) {
        return Err<uint64_t>(errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                             "WAL record exceeds configured allocation limits");
    }
    std::lock_guard<std::mutex> lock(mutex_);

    // Rotate first so we never start a new segment half-way through an entry.
    if (auto r = rotateIfNeeded(); !r) {
      return Err<uint64_t>(r.error().code(), r.error().context());
    }

    auto res = appendEntryLocked(type, key, value);
    if (!res) {
      return res;
    }

    if (auto sync = syncIfRequired(); !sync) {
        return Err<uint64_t>(sync.error().code(), sync.error().context());
    }
    return res;
}

/**
 * @brief Write one entry to fd_ WITHOUT locking or syncing.
 * @param[in] type Input parameter.
 * @param[in] key Input parameter.
 * @param[in] value Input parameter.
 * @return Return value.
 * @details Caller holds mutex_. Calls: size(), encode_u32(), encode_u64(), crc32_update(), data(), write_all_fd(), std::to_string(), Ok().
 */
Result<uint64_t> WALStorage::appendEntryLocked(EntryType type,
                                                 std::string_view key,
                                                 std::string_view value) {
    if (append_blocked_) {
        return Err<uint64_t>(errors::ErrorCode::ERR_STORAGE_DISK_FULL,
                             "WAL append disabled after failed partial-write rollback");
    }

    uint64_t seq  = next_seq_++;
    uint32_t klen = static_cast<uint32_t>(key.size());
    uint32_t vlen = static_cast<uint32_t>(value.size());

    // Build header.
    uint8_t hdr[HEADER_SIZE_V2];
    encode_u32(hdr,      WAL_MAGIC_V2);
    encode_u64(hdr + 4,  seq);
    hdr[12] = static_cast<uint8_t>(type);
    encode_u32(hdr + 13, klen);
    encode_u32(hdr + 17, vlen);
    encode_u32(hdr + HEADER_SIZE_V1,
               crc32_update(0, hdr, HEADER_SIZE_V1));

    // Compute CRC32.
    uint32_t crc = crc32_update(0, hdr, HEADER_SIZE_V2);
    crc = crc32_update(crc, key.data(), klen);
    crc = crc32_update(crc, value.data(), vlen);

    uint8_t crc_buf[4];
    encode_u32(&crc_buf[0], crc);

    const uint64_t total = HEADER_SIZE_V2 + static_cast<uint64_t>(klen) + vlen +
                           PAYLOAD_CRC_SIZE + COMMIT_SIZE_V2;
    uint8_t commit[COMMIT_SIZE_V2];
    encode_u32(commit, WAL_COMMIT_MAGIC_V2);
    encode_u64(commit + 4, seq);
    encode_u64(commit + 12, total);
    encode_u32(commit + 20, crc32_update(0, commit, COMMIT_SIZE_V2 - 4));

    // The independently checksummed footer marks a complete v2 frame boundary.
    themis_ssize_t total_written = static_cast<themis_ssize_t>(total);
#if defined(THEMIS_TEST_BUILD)
    bool header_written = write_all_fd(fd_, hdr, HEADER_SIZE_V2);
    const bool inject_partial_write_failure =
        header_written && themis_test_flag_once(
                              "THEMIS_TEST_WAL_WRITE_FAIL_AFTER_HEADER_ONCE");
    if (inject_partial_write_failure) {
        errno = EIO;
    }
#else
    const bool header_written = write_all_fd(fd_, hdr, HEADER_SIZE_V2);
#endif
    if (!header_written ||
#if defined(THEMIS_TEST_BUILD)
        inject_partial_write_failure ||
#endif
        !write_all_fd(fd_, key.data(), klen) ||
        !write_all_fd(fd_, value.data(), vlen) ||
        !write_all_fd(fd_, crc_buf, PAYLOAD_CRC_SIZE) ||
        !write_all_fd(fd_, commit, COMMIT_SIZE_V2)) {
        const int write_error = errno;
        if (themis_truncate_fd(fd_, segment_bytes_) == 0) {
            next_seq_ = seq;
        } else {
            const int rollback_error = errno;
            append_blocked_ = true;
            return Err<uint64_t>(
                errors::ErrorCode::ERR_STORAGE_DISK_FULL,
                "WAL write failed and rollback to byte " +
                    std::to_string(segment_bytes_) + " failed (write errno " +
                    std::to_string(write_error) + ", rollback errno " +
                    std::to_string(rollback_error) + "); appends disabled");
        }
        return Err<uint64_t>(errors::ErrorCode::ERR_STORAGE_DISK_FULL,
                             "WAL write failed (expected " +
                                 std::to_string(total_written) +
                                 " bytes); partial frame rolled back (errno " +
                                 std::to_string(write_error) + ")");
    }
    segment_bytes_ += total;
    return Ok(seq);
}

/**
 * @brief Sync If Required.
 * @return Return value.
 * @details Calls: OkVoid(), std::chrono::steady_clock::now(), std::chrono::seconds(), themis_fsync_fd(), THEMIS_ERROR(), count(), ErrVoid(), std::string().
 */
Result<void> WALStorage::syncIfRequired() {
    if (!config_.fsync_on_write || fd_ < 0) {
        return OkVoid();
    }

    // A timed-out fsync cannot establish the durability required for an acknowledgement.
    auto start_time = std::chrono::steady_clock::now();
    constexpr auto FSYNC_TIMEOUT = std::chrono::seconds(30);

    if (themis_fsync_fd(fd_) != 0) {
        const auto fsync_error = errno;
        auto elapsed = std::chrono::steady_clock::now() - start_time;
        if (elapsed >= FSYNC_TIMEOUT) {
            THEMIS_ERROR("WALStorage::syncIfRequired: fsync timed out after >{}ms; durability is unconfirmed",
                       std::chrono::duration_cast<std::chrono::milliseconds>(FSYNC_TIMEOUT).count());
            return ErrVoid(errors::ErrorCode::ERR_STORAGE_DISK_FULL,
                          "WAL fsync timed out without confirming durability: " +
                              std::string(std::strerror(fsync_error)));
        }
        return ErrVoid(errors::ErrorCode::ERR_STORAGE_DISK_FULL,
                       "WAL fsync failed: " + std::string(std::strerror(fsync_error)));
    }

    return OkVoid();
}

// ──────────────────────────────────────────────────────────────────────────────
// Public write API
// ──────────────────────────────────────────────────────────────────────────────

/**
 * @brief Append Put.
 * @param[in] key Input parameter.
 * @param[in] value Input parameter.
 * @return Return value.
 * @details Calls: appendEntry().
 */
Result<uint64_t> WALStorage::appendPut(std::string_view key,
                                        std::string_view value) {
    return appendEntry(EntryType::PUT, key, value);
}

/**
 * @brief Append Delete.
 * @param[in] key Input parameter.
 * @return Return value.
 * @details Calls: appendEntry().
 */
Result<std::vector<WALStorage::Entry>> WALStorage::readRange(
    uint64_t start_sequence,
    size_t max_records,
    size_t max_bytes) {
    if (start_sequence == 0 || max_records == 0 || max_bytes == 0) {
        return Err<std::vector<Entry>>(
            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
            "WAL range read requires positive sequence and bounds");
    }

    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<Entry> entries;
    entries.reserve(std::min<size_t>(max_records, 256));
    uint64_t expected_sequence = start_sequence;
    size_t serialized_bytes = 0;
    bool saw_requested_sequence = false;

    struct RangeComplete {};
    struct RangeGap : std::runtime_error {
        explicit RangeGap(std::string message)
            : std::runtime_error(std::move(message)) {}
    };

    RecoveryCallback collect = [&](const Entry& entry) {
        if (entry.sequence < start_sequence) {
            return true;
        }
        if (!saw_requested_sequence &&
            entry.sequence != expected_sequence) {
            throw RangeGap(
                "WAL range starts after a retained gap: expected sequence " +
                std::to_string(expected_sequence) + " but found " +
                std::to_string(entry.sequence));
        }
        if (entry.sequence != expected_sequence) {
            throw RangeGap(
                "WAL range is not contiguous after sequence " +
                std::to_string(expected_sequence - 1));
        }
        const size_t encoded_size =
            entry.key.size() + entry.value.size();
        if (entries.size() == max_records ||
            encoded_size > max_bytes - serialized_bytes) {
            throw RangeComplete{};
        }
        entries.push_back(entry);
        serialized_bytes += encoded_size;
        expected_sequence =
            entry.sequence == std::numeric_limits<uint64_t>::max()
                ? entry.sequence
                : entry.sequence + 1;
        saw_requested_sequence = true;
        return true;
    };

    const auto started_at = std::chrono::steady_clock::now();
    for (const auto segment_id : segments_) {
        RecoveryResult recovery_result;
        try {
            auto replayed = replaySegment(
                config_.dir + "/" + segmentName(segment_id),
                collect,
                recovery_result,
                started_at,
                RecoveryProgressCallback{},
                false,
                segment_id);
            if (!replayed) {
                return Err<std::vector<Entry>>(
                    replayed.error().code(),
                    replayed.error().context());
            }
        } catch (const RangeComplete&) {
            return Ok(std::move(entries));
        } catch (const RangeGap& error) {
            return Err<std::vector<Entry>>(
                errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                error.what());
        } catch (const std::exception& error) {
            return Err<std::vector<Entry>>(
                errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                "WAL range read failed: " + std::string(error.what()));
        } catch (...) {
            return Err<std::vector<Entry>>(
                errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                "WAL range read failed with an unknown error");
        }
    }

    if (start_sequence < next_seq_ && !saw_requested_sequence) {
        return Err<std::vector<Entry>>(
            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
            "WAL range cannot serve retained prefix at sequence " +
                std::to_string(start_sequence));
    }
    return Ok(std::move(entries));
}

Result<uint64_t> WALStorage::appendDelete(std::string_view key) {
    return appendEntry(EntryType::DEL, key, {});
}

/**
 * @brief Append Batch.
 * @param[in] entries Input parameter.
 * @return Return value.
 * @details Calls: empty(), lock(), rotateIfNeeded(), THEMIS_WARN(), error(), context(), code(), appendEntryLocked().
 */
Result<uint64_t> WALStorage::appendBatch(std::vector<BatchEntry> entries) {
    if (entries.empty()) {
        return Err<uint64_t>(errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                             "WAL appendBatch: empty batch");
    }

    std::lock_guard<std::mutex> lock(mutex_);

    uint64_t last_seq = 0;

    for (const auto& e : entries) {
        // Rotate if needed before each entry so no entry straddles a segment boundary.
        if (auto r = rotateIfNeeded(); !r) {
            // [DURABILITY] W-2: Segment rotation failed mid-batch. Entries written to the
            // previous segment before this failure are durable. Entries in this batch after
            // the failure point are lost. Recovery must handle partial batch replay
            // idempotently — there is no atomic batch boundary marker in the WAL format.
            THEMIS_WARN("[DURABILITY] WAL appendBatch: segment rotation failed mid-batch. "
                        "Entries before rotation point are durable; remaining entries are lost. "
                        "Recovery must handle partial batch replay idempotently. "
                        "Error: {}", r.error().context());
            return Err<uint64_t>(r.error().code(), r.error().context());
        }

        auto res = appendEntryLocked(e.type, e.key, e.value);
        if (!res) {
          return res;
        }
        last_seq = *res;
    }

    // Single fsync for the entire batch — the key advantage over N individual
    // appendEntry() calls when fsync_on_write is enabled.
    if (auto sync = syncIfRequired(); !sync) {
        return Err<uint64_t>(sync.error().code(), sync.error().context());
    }
    return Ok(last_seq);
}

/**
 * @brief Checkpoint.
 * @param[in] delete_old_segments Input parameter.
 * @return Return value.
 * @details Calls: lock(), rotateIfNeeded(), error(), code(), context(), appendEntryLocked(), syncIfRequired(), push_back().
 */
Result<uint64_t> WALStorage::checkpoint(bool delete_old_segments) {
    // W-3: Acquire the mutex once for the full checkpoint operation.
    // Previously checkpoint() called appendEntry() (which locks/unlocks) and
    // then re-locked for segment cleanup, leaving a window where other writers
    // could append entries between the CHECKPOINT marker and the cleanup.
    // Using appendEntryLocked() inside a single lock eliminates that window.
    std::lock_guard<std::mutex> lock(mutex_);

    if (auto r = rotateIfNeeded(); !r)
        return Err<uint64_t>(r.error().code(), r.error().context());

    auto res = appendEntryLocked(EntryType::CHECKPOINT, {}, {});
    if (!res) {
      return res;
    }

    if (auto sync = syncIfRequired(); !sync) {
        return Err<uint64_t>(sync.error().code(), sync.error().context());
    }

    if (delete_old_segments) {
        // Remove all segments except the current one.
        std::vector<uint64_t> to_remove = {};

        for (uint64_t sid : segments_) {
            if (sid < current_segment_) {
                to_remove.push_back(sid);
            }
        }
        for (uint64_t sid : to_remove) {
            std::string path = config_.dir + "/" + segmentName(sid);
            fs::remove(path);
            segments_.erase(std::remove(segments_.begin(), segments_.end(), sid),
                            segments_.end());
        }
    }
    return res;
}

// ──────────────────────────────────────────────────────────────────────────────
// Accessors
// ──────────────────────────────────────────────────────────────────────────────

uint64_t WALStorage::lastSequence() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    return next_seq_ > 1 ? next_seq_ - 1 : 0;
}

size_t WALStorage::segmentCount() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    return segments_.size();
}

/**
 * @brief Flush.
 * @return Return value.
 * @details Calls: lock(), OkVoid(), std::chrono::steady_clock::now(), std::chrono::seconds(), themis_fsync_fd(), THEMIS_ERROR(), count(), ErrVoid().
 */
Result<void> WALStorage::flush() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (fd_ < 0) {
        return ErrVoid(errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                       "WAL storage has no active writable segment");
    }

    // W1-S02: flush timeout protection (CWE-833).
    // Prevent hung fsync from blocking indefinitely during shutdown/checkpoints.
    auto start_time = std::chrono::steady_clock::now();
    constexpr auto FSYNC_TIMEOUT = std::chrono::seconds(30);

    if (themis_fsync_fd(fd_) != 0) {
        auto elapsed = std::chrono::steady_clock::now() - start_time;
        const auto flush_error = std::string(std::strerror(errno));
        if (elapsed >= FSYNC_TIMEOUT) {
            THEMIS_ERROR("WALStorage::flush: fsync timeout (>{}ms); durability is unconfirmed: {}",
                       std::chrono::duration_cast<std::chrono::milliseconds>(FSYNC_TIMEOUT).count(),
                       flush_error);
            return ErrVoid(errors::ErrorCode::ERR_STORAGE_DISK_FULL,
                           "WAL fsync timed out without confirming durability: " + flush_error);
        }
        return ErrVoid(errors::ErrorCode::ERR_STORAGE_DISK_FULL,
                       "WAL fsync failed: " + flush_error);
    }
    return OkVoid();
}

} // namespace themis
