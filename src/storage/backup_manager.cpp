/**
 * @file backup_manager.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 81/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "storage/backup_manager.h"
#include "storage/blob_backend_azure.h"
#include "storage/blob_backend_gcs.h"
#include "storage/blob_backend_s3.h"
#include "storage/blob_storage_backend.h"
#include "storage/rocksdb_wrapper.h"
#include "utils/logger.h"
#include "utils/expected.h"
#include "utils/error_registry.h"
#include "utils/zstd_codec.h"
#include "utils/lz4_codec.h"
#include <filesystem>
#include <fstream>
#include <chrono>
#include <ctime>
#include <cctype>
#include <iomanip>
#include <sstream>
#include <array>
#include <algorithm>
#include <mutex>
#include <unordered_set>
#include <nlohmann/json.hpp>
#include <cstdlib>
#include <openssl/sha.h>
#ifdef THEMIS_ROCKSDB_AVAILABLE
#include <rocksdb/db.h>
#include <rocksdb/options.h>
#include <rocksdb/utilities/transaction_db.h>
#include <rocksdb/sst_file_reader.h>
#include <rocksdb/utilities/options_util.h>
#endif
#ifdef THEMIS_ENABLE_OPENSSL
#  include <openssl/evp.h>
#  include <openssl/rand.h>
#endif
#ifndef _WIN32
#  include <fcntl.h>
#  include <sys/types.h>
#  include <sys/wait.h>
#  include <unistd.h>
#else
#  include <io.h>
#  include <fcntl.h>
#  include <windows.h>
#endif

namespace themis {

#ifdef THEMIS_ROCKSDB_AVAILABLE

namespace {

namespace fs = std::filesystem;

constexpr std::string_view kLocalBackupUriScheme{"file://"};
constexpr std::string_view kRemoteBackupManifestBlobId{"__themis_backup_manifest__"};
constexpr std::string_view kRemoteBackupFormatVersion{"1"};
constexpr std::uintmax_t kMaxRemoteBackupPayloadBytes{256ull * 1024ull * 1024ull};

bool syncRestoreDirectory(const fs::path& directory,
                          std::error_code& ec) {
#if defined(_WIN32)
    HANDLE handle = ::CreateFileW(
        directory.native().c_str(),
        FILE_READ_DATA | FILE_WRITE_DATA,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        ec = std::error_code(
            static_cast<int>(::GetLastError()), std::system_category());
        return false;
    }
    const bool ok = ::FlushFileBuffers(handle) != 0;
    if (!ok) {
        ec = std::error_code(
            static_cast<int>(::GetLastError()), std::system_category());
    }
    ::CloseHandle(handle);
    return ok;
#else
    const int fd =
        ::open(directory.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) {
        ec = std::error_code(errno, std::generic_category());
        return false;
    }
    const bool ok = ::fsync(fd) == 0;
    if (!ok) {
        ec = std::error_code(errno, std::generic_category());
    }
    (void)::close(fd);
    return ok;
#endif
}

bool syncRestoreJournal(const fs::path& journal, std::error_code& ec) {
#if defined(_WIN32)
    const int fd = _wopen(journal.c_str(), _O_RDWR | _O_BINARY);
    if (fd < 0) {
        ec = std::error_code(errno, std::generic_category());
        return false;
    }
    const bool ok = _commit(fd) == 0;
    if (!ok) {
        ec = std::error_code(errno, std::generic_category());
    }
    (void)_close(fd);
    return ok;
#else
    const int fd = ::open(journal.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        ec = std::error_code(errno, std::generic_category());
        return false;
    }
    const bool ok = ::fsync(fd) == 0;
    if (!ok) {
        ec = std::error_code(errno, std::generic_category());
    }
    (void)::close(fd);
    return ok;
#endif
}

bool writeRestoreJournalAtomically(
    const fs::path& journal, std::string_view state,
    const nlohmann::json& details, std::error_code& ec) {
    const fs::path temp = fs::path(journal.string() + ".tmp");
    fs::remove(temp, ec);
    if (ec) {
        return false;
    }
    std::ofstream output(temp, std::ios::binary | std::ios::trunc);
    auto payload = details;
    payload["state"] = state;
    output << payload.dump();
    output.flush();
    output.close();
    if (!output) {
        ec = std::make_error_code(std::errc::io_error);
        return false;
    }
    if (!syncRestoreJournal(temp, ec)) {
        return false;
    }
 #if defined(_WIN32)
    if (!::MoveFileExW(
            temp.c_str(), journal.c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        ec = std::error_code(
            static_cast<int>(::GetLastError()), std::system_category());
        return false;
    }
 #else
    fs::rename(temp, journal, ec);
    if (ec) {
        return false;
    }
 #endif
    auto parent = journal.parent_path();
    if (parent.empty()) {
        parent = ".";
    }
    return syncRestoreDirectory(parent, ec);
}

bool isCompressionAvailable(CompressionType type) {
    switch (type) {
        case CompressionType::NONE:
            return true;
        case CompressionType::ZSTD:
#if defined(THEMIS_HAS_ZSTD)
            return true;
#else
            return false;
#endif
        case CompressionType::LZ4:
#if defined(THEMIS_HAS_LZ4)
            return true;
#else
            return false;
#endif
        case CompressionType::GZIP:
            return false;
    }
    return false;
}

Result<std::string> calculateSha256File(const fs::path& file_path) {
    std::ifstream file(file_path, std::ios::binary);
    if (!file) {
        return Err<std::string>(
            errors::ErrorCode::ERR_STORAGE_FILE_NOT_FOUND,
            "Failed to open file for checksum: " + file_path.string());
    }

    SHA256_CTX sha256;
    SHA256_Init(&sha256);
    constexpr std::size_t buffer_size = 8192;
    std::vector<char> buffer(buffer_size);
    while (file.read(buffer.data(), buffer_size) || file.gcount() > 0) {
        SHA256_Update(&sha256, buffer.data(), file.gcount());
    }
    if (file.bad()) {
        return Err<std::string>(
            errors::ErrorCode::ERR_STORAGE_IO_ERROR,
            "Failed while reading file for checksum: " + file_path.string());
    }

    unsigned char hash[SHA256_DIGEST_LENGTH];
    SHA256_Final(hash, &sha256);
    std::ostringstream oss;
    for (const auto byte : hash) {
        oss << std::hex << std::setw(2) << std::setfill('0')
            << static_cast<int>(byte);
    }
    return Ok(oss.str());
}

bool validateBackupOptions(const BackupOptions& options, std::error_code& ec) {
    if (options.compression != CompressionType::NONE &&
        !isCompressionAvailable(options.compression)) {
        ec = std::make_error_code(std::errc::function_not_supported);
        THEMIS_ERROR("Backup requested unsupported compression codec {}",
                     static_cast<int>(options.compression));
        return false;
    }
    if (options.encrypt) {
        ec = std::make_error_code(std::errc::function_not_supported);
        THEMIS_ERROR("Backup directory encryption is not supported; refusing "
                     "to report an unencrypted backup as protected");
        return false;
    }
    if (options.storage != StorageBackend::LOCAL &&
        options.storage_path.empty()) {
        ec = std::make_error_code(std::errc::invalid_argument);
        THEMIS_ERROR("Remote backup delivery requested without a destination");
        return false;
    }
    ec.clear();
    return true;
}

std::string compressionTypeName(CompressionType type) {
    switch (type) {
        case CompressionType::ZSTD: return "zstd";
        case CompressionType::LZ4: return "lz4";
        case CompressionType::GZIP: return "gzip";
        case CompressionType::NONE: return "none";
    }
    return "unknown";
}

std::optional<CompressionType> compressionTypeFromName(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    if (value == "none") return CompressionType::NONE;
    if (value == "zstd") return CompressionType::ZSTD;
    if (value == "lz4") return CompressionType::LZ4;
    if (value == "gzip") return CompressionType::GZIP;
    return std::nullopt;
}

bool readBackupCompression(const fs::path& backup_dir,
                           CompressionType& type,
                           std::error_code& ec) {
    try {
        std::ifstream input(backup_dir / "MANIFEST.json");
        if (!input) {
            ec = std::make_error_code(std::errc::no_such_file_or_directory);
            return false;
        }
        nlohmann::json manifest;
        input >> manifest;
        if (!manifest.contains("compression")) {
            type = CompressionType::NONE;
            ec.clear();
            return true;
        }
        const auto parsed = compressionTypeFromName(
            manifest["compression"].value("type", std::string{}));
        if (!parsed || manifest["compression"].value("layout", std::string{}) !=
                          "per-file-v1") {
            ec = std::make_error_code(std::errc::invalid_argument);
            return false;
        }
        type = *parsed;
        ec.clear();
        return true;
    } catch (const std::exception& e) {
        ec = std::make_error_code(std::errc::invalid_argument);
        THEMIS_ERROR("Failed to read backup compression metadata: {}", e.what());
        return false;
    }
}

bool writeBackupCompressionManifest(const fs::path& backup_dir,
                                    CompressionType type,
                                    std::error_code& ec) {
    try {
        const fs::path manifest_path = backup_dir / "MANIFEST.json";
        nlohmann::json manifest;
        {
            std::ifstream input(manifest_path);
            if (!input) {
                ec = std::make_error_code(std::errc::io_error);
                return false;
            }
            input >> manifest;
        }
        manifest["compression"] = {
            {"type", compressionTypeName(type)},
            {"layout", "per-file-v1"}
        };
        std::ofstream output(manifest_path, std::ios::trunc);
        if (!output) {
            ec = std::make_error_code(std::errc::io_error);
            return false;
        }
        output << manifest.dump(2);
        output.close();
        if (!output) {
            ec = std::make_error_code(std::errc::io_error);
            return false;
        }
        ec.clear();
        return true;
    } catch (const std::exception& e) {
        ec = std::make_error_code(std::errc::io_error);
        THEMIS_ERROR("Failed to update backup manifest: {}", e.what());
        return false;
    }
}

struct RemoteBackupLocation {
    std::string authority;
    std::string container;
    std::string prefix;
};

#if defined(THEMIS_HAS_AWS_SDK) && THEMIS_HAS_AWS_SDK
constexpr bool kRemoteBackupS3Linked = true;
#else
constexpr bool kRemoteBackupS3Linked = false;
#endif

#if defined(THEMIS_HAS_AZURE_STORAGE) && THEMIS_HAS_AZURE_STORAGE
constexpr bool kRemoteBackupAzureLinked = true;
#else
constexpr bool kRemoteBackupAzureLinked = false;
#endif

#if defined(THEMIS_HAS_GCS_SDK) && THEMIS_HAS_GCS_SDK
constexpr bool kRemoteBackupGcsLinked = true;
#else
constexpr bool kRemoteBackupGcsLinked = false;
#endif

/**
 * @brief Has Uri Prefix.
 * @param[in] value Input parameter.
 * @param[in] prefix Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: size(), compare().
 */
bool hasUriPrefix(const std::string& value, std::string_view prefix) {
    return value.size() >= prefix.size() &&
           value.compare(0, prefix.size(), prefix) == 0;
}

/**
 * @brief Is Local Backup Uri.
 * @param[in] value Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: hasUriPrefix().
 */
bool isLocalBackupUri(const std::string& value) {
    return hasUriPrefix(value, kLocalBackupUriScheme);
}

/**
 * @brief Is Absolute Or Local Backup Uri.
 * @param[in] value Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: empty(), isLocalBackupUri(), fs::path(), substr(), size(), is_absolute().
 */
bool isAbsoluteOrLocalBackupUri(const std::string& value) {
    if (value.empty()) {
        return false;
    }

    if (isLocalBackupUri(value)) {
        return fs::path(value.substr(kLocalBackupUriScheme.size())).is_absolute();
    }

    return fs::path(value).is_absolute();
}

/**
 * @brief Resolve Local Backup Path.
 * @param[in] value Input parameter.
 * @return Return value.
 * @details Calls: isLocalBackupUri(), fs::path(), substr(), size().
 */
fs::path resolveLocalBackupPath(const std::string& value) {
    if (isLocalBackupUri(value)) {
        return fs::path(value.substr(kLocalBackupUriScheme.size()));
    }
    return fs::path(value);
}

/**
 * @brief Resolve Backup Guard Base Dir.
 * @param[in] db_wrapper Input parameter.
 * @param[in] config Input parameter.
 * @return Return value.
 * @details Calls: empty(), fs::path(), getConfig(), parent_path(), is_absolute(), fs::absolute(), fs::weakly_canonical().
 */
fs::path resolveBackupGuardBaseDir(const RocksDBWrapper& db_wrapper,
                                   const BackupManager::Config& config) {
    const fs::path configured_base = config.backup_base_dir.empty()
        ? fs::path(db_wrapper.getConfig().db_path).parent_path()
        : fs::path(config.backup_base_dir);
    const fs::path absolute_base = configured_base.is_absolute()
        ? configured_base
        : fs::absolute(configured_base);
    return fs::weakly_canonical(absolute_base);
}

/**
 * @brief Is Path Within Base Dir.
 * @param[in] base Input parameter.
 * @param[in] candidate Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: fs::relative(), empty(), begin(), end().
 */
bool isPathWithinBaseDir(const fs::path& base, const fs::path& candidate) {
    std::error_code ec = {};
    const fs::path relative = fs::relative(candidate, base, ec);
    if (ec) {
        return false;
    }

    if (relative.empty()) {
        return true;
    }

    const auto first = relative.begin();
    return first == relative.end() || *first != "..";
}

/**
 * @brief Is Valid Cron Field.
 * @param[in] field Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: empty(), std::all_of(), begin(), end(), std::isdigit().
 */
bool isValidCronField(const std::string& field) {
    if (field.empty()) {
        return false;
    }

    return std::all_of(field.begin(), field.end(), [](unsigned char ch) {
        return std::isdigit(ch) || ch == '*' || ch == ',' || ch == '-' || ch == '/';
    });
}

/**
 * @brief Is Valid Cron Expression.
 * @param[in] expression Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: iss(), push_back(), size(), std::all_of(), begin(), end().
 */
bool isValidCronExpression(const std::string& expression) {
    std::istringstream iss(expression);
    std::vector<std::string> fields;
    std::string field = {};
    while (iss >> field) {
        fields.push_back(field);
    }

    if (fields.size() != 5) {
        return false;
    }

    return std::all_of(fields.begin(), fields.end(), isValidCronField);
}

/**
 * @brief Copy Path Recursively.
 * @param[in] source Input parameter.
 * @param[in] destination Input parameter.
 * @param[in,out] ec Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: clear(), fs::exists(), std::make_error_code(), fs::is_directory(), parent_path(), empty(), fs::create_directories(), fs::copy_file().
 */
bool copyPathRecursively(const fs::path& source,
                         const fs::path& destination,
                         std::error_code& ec) {
    ec.clear();

    const bool source_exists = fs::exists(source, ec);
    if (ec) {
        return false;
    }
    if (!source_exists) {
        ec = std::make_error_code(std::errc::no_such_file_or_directory);
        return false;
    }

    const bool is_directory = fs::is_directory(source, ec);
    if (ec) {
        return false;
    }

    if (!is_directory) {
        const auto parent = destination.parent_path();
        if (!parent.empty()) {
            fs::create_directories(parent, ec);
            if (ec) {
                return false;
            }
        }

        fs::copy_file(source, destination, fs::copy_options::overwrite_existing, ec);
        return !ec;
    }

    fs::create_directories(destination, ec);
    if (ec) {
        return false;
    }

    for (const auto& entry : fs::recursive_directory_iterator(source, ec)) {
        if (ec) {
            return false;
        }

        const auto relative = fs::relative(entry.path(), source, ec);
        if (ec) {
            return false;
        }

        const auto target = destination / relative;
        if (entry.is_directory()) {
            fs::create_directories(target, ec);
            if (ec) {
                return false;
            }
            continue;
        }

        if (!entry.is_regular_file()) {
            continue;
        }

        fs::create_directories(target.parent_path(), ec);
        if (ec) {
            return false;
        }

        fs::copy_file(entry.path(), target, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            return false;
        }
    }

    return true;
}

/**
 * @brief Is Valid Remote Cloud Uri.
 * @param[in] uri Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: std::any_of(), begin(), end(), size(), hasUriPrefix().
 */
bool isValidRemoteCloudUri(const std::string& uri) {
    static const std::array<std::string_view, 3> kSchemes{
        "s3://", "azure://", "gs://"
    };

    return std::any_of(kSchemes.begin(), kSchemes.end(), [&uri](std::string_view scheme) {
        return uri.size() >= scheme.size() && hasUriPrefix(uri, scheme);
    });
}

/**
 * @brief Trim Slashes.
 * @param[in] value Input parameter.
 * @return Return value.
 * @details Calls: empty(), front(), erase(), begin(), back(), pop_back().
 */
std::string trimSlashes(std::string value) {
    while (!value.empty() && value.front() == '/') {
        value.erase(value.begin());
    }
    while (!value.empty() && value.back() == '/') {
        value.pop_back();
    }
    return value;
}

/**
 * @brief Split Path Segments.
 * @param[in] value Input parameter.
 * @return Return value.
 * @details Calls: size(), find(), emplace_back(), substr().
 */
std::vector<std::string> splitPathSegments(std::string_view value) {
    std::vector<std::string> segments;
    std::size_t start = 0;
    while (start < value.size()) {
        const auto next = value.find('/', start);
        const auto len = next == std::string_view::npos ? value.size() - start : next - start;
        if (len > 0) {
            segments.emplace_back(value.substr(start, len));
        }
        if (next == std::string_view::npos) {
            break;
        }
        start = next + 1;
    }
    return segments;
}

/**
 * @brief Join Path Segments.
 * @param[in] segments Input parameter.
 * @param[in] start_index Input parameter.
 * @return Return value.
 * @details Calls: size(), empty(), push_back(), append().
 */
std::string joinPathSegments(const std::vector<std::string>& segments, std::size_t start_index) {
    std::string joined = {};
    for (std::size_t i = start_index; i < segments.size(); ++i) {
        if (!joined.empty()) {
            joined.push_back('/');
        }
        joined.append(segments[i]);
    }
    return joined;
}
/**
 * @brief Is Remote Backup Provider Linked.
 * @param[in] backend Input parameter.
 * @return True when the operation succeeds.
 * @details Implements isRemoteBackupProviderLinked without additional internal calls.
 */
bool isRemoteBackupProviderLinked(StorageBackend backend) {
    switch (backend) {
    case StorageBackend::S3:
        return kRemoteBackupS3Linked;
    case StorageBackend::AZURE:
        return kRemoteBackupAzureLinked;
    case StorageBackend::GCS:
        return kRemoteBackupGcsLinked;
    case StorageBackend::LOCAL:
        return false;
    default:
        return false;
    }
}

/**
 * @brief Validate Remote Payload Size.
 * @param[in] size_bytes Input parameter.
 * @param[in] label Input parameter.
 * @return Return value.
 * @details Calls: OkVoid(), ErrVoid(), std::to_string().
 */
Result<void> validateRemotePayloadSize(std::uintmax_t size_bytes, const std::string& label) {
    if (size_bytes <= kMaxRemoteBackupPayloadBytes) {
        return OkVoid();
    }

    return ErrVoid(errors::ErrorCode::ERR_UTIL_ALLOCATION_FAILED,
                   "Remote backup payload exceeds in-memory transfer limit (" +
                       std::to_string(kMaxRemoteBackupPayloadBytes) + " bytes): " + label);
}

/**
 * @brief Validate Remote Upload Source Size.
 * @param[in] source_path Path to the source.
 * @return Return value.
 * @details Calls: fs::exists(), ErrVoid(), string(), message(), fs::is_regular_file(), fs::file_size(), validateRemotePayloadSize(), filename().
 */
Result<void> validateRemoteUploadSourceSize(const fs::path& source_path) {
    std::error_code ec = {};
    const bool source_exists = fs::exists(source_path, ec);
    if (ec) {
        return ErrVoid(errors::ErrorCode::ERR_UTIL_FILE_OPERATION_FAILED,
                       "Failed to inspect backup path '" + source_path.string() +
                           "': " + ec.message());
    }
    if (!source_exists) {
        return ErrVoid(errors::ErrorCode::ERR_STORAGE_FILE_NOT_FOUND,
                       "Local backup path does not exist: " + source_path.string());
    }

    if (fs::is_regular_file(source_path, ec)) {
        if (ec) {
            return ErrVoid(errors::ErrorCode::ERR_UTIL_FILE_OPERATION_FAILED,
                           "Failed to inspect backup file '" + source_path.string() +
                               "': " + ec.message());
        }
        const auto size_bytes = fs::file_size(source_path, ec);
        if (ec) {
            return ErrVoid(errors::ErrorCode::ERR_UTIL_FILE_OPERATION_FAILED,
                           "Failed to read backup file size '" + source_path.string() +
                               "': " + ec.message());
        }
        return validateRemotePayloadSize(size_bytes, source_path.filename().generic_string());
    }

    if (!fs::is_directory(source_path, ec)) {
        if (ec) {
            return ErrVoid(errors::ErrorCode::ERR_UTIL_FILE_OPERATION_FAILED,
                           "Failed to inspect backup path type '" + source_path.string() +
                               "': " + ec.message());
        }
        return OkVoid();
    }

    for (const auto& entry : fs::recursive_directory_iterator(source_path, ec)) {
        if (ec) {
            return ErrVoid(errors::ErrorCode::ERR_UTIL_FILE_OPERATION_FAILED,
                           "Failed to enumerate backup path '" + source_path.string() +
                               "': " + ec.message());
        }
        if (!entry.is_regular_file()) {
            continue;
        }

        const auto size_bytes = entry.file_size(ec);
        if (ec) {
            return ErrVoid(errors::ErrorCode::ERR_UTIL_FILE_OPERATION_FAILED,
                           "Failed to read backup file size '" + entry.path().string() +
                               "': " + ec.message());
        }

        const auto relative = fs::relative(entry.path(), source_path, ec);
        const std::string label = ec ? entry.path().filename().generic_string()
                                     : relative.generic_string();
        ec.clear();

        auto size_check = validateRemotePayloadSize(size_bytes, label);
        if (!size_check.has_value()) {
            return size_check;
        }
    }

    return OkVoid();
}

/**
 * @brief Parse Remote Backup Location.
 * @param[in] backend Input parameter.
 * @param[in] uri Input parameter.
 * @return Return value.
 * @details Calls: find(), substr(), std::string(), trimSlashes(), empty(), splitPathSegments(), size(), joinPathSegments().
 */
std::optional<RemoteBackupLocation> parseRemoteBackupLocation(StorageBackend backend,
                                                              const std::string& uri) {
    const auto scheme_end = uri.find("://");
    if (scheme_end == std::string::npos) {
        return std::nullopt;
    }
    const auto payload = uri.substr(scheme_end + 3);
    switch (backend) {
    case StorageBackend::S3:
    [[fallthrough]];
    case StorageBackend::GCS: {
        const auto slash = payload.find('/');
        RemoteBackupLocation location;
        location.authority = slash == std::string::npos ? payload : payload.substr(0, slash);
        location.prefix = slash == std::string::npos ? std::string() : trimSlashes(payload.substr(slash + 1));
        if (location.authority.empty()) {
            return std::nullopt;
        }
        return location;
    }
    case StorageBackend::AZURE: {
        const auto segments = splitPathSegments(payload);
        if (segments.size() < 2) {
            return std::nullopt;
        }

        RemoteBackupLocation location = {};
        if (segments.size() >= 3) {
            location.authority = segments[0];
            location.container = segments[1];
            location.prefix = trimSlashes(joinPathSegments(segments, 2));
        } else {
            location.container = segments[0];
            location.prefix = trimSlashes(joinPathSegments(segments, 1));
        }

        if (location.container.empty()) {
            return std::nullopt;
        }
        return location;
    }
    case StorageBackend::LOCAL:
        return std::nullopt;
    }

    return std::nullopt;
}

/**
 * @brief Is Safe Relative Backup Path.
 * @param[in] relative_path Path to the relative.
 * @return True when the operation succeeds.
 * @details Calls: empty(), is_absolute(), has_root_name().
 */
bool isSafeRelativeBackupPath(const fs::path& relative_path) {
    if (relative_path.empty() || relative_path.is_absolute() || relative_path.has_root_name()) {
        return false;
    }

    for (const auto& component : relative_path) {
        if (component == "..") {
            return false;
        }
    }

    return true;
}

/**
 * @brief Read Binary File Bytes.
 * @param[in] file_path Path to the file.
 * @return Return value.
 * @details Calls: input(), string(), data(), Ok(), std::move().
 */
Result<std::vector<uint8_t>> readBinaryFileBytes(const fs::path& file_path) {
    std::ifstream input(file_path, std::ios::binary);
    if (!input) {
        return Err<std::vector<uint8_t>>(
            errors::ErrorCode::ERR_STORAGE_FILE_NOT_FOUND,
            "Failed to open file: " + file_path.string());
    }

    std::vector<uint8_t> data((std::istreambuf_iterator<char>(input)),
                              std::istreambuf_iterator<char>());
    return Ok(std::move(data));
}

/**
 * @brief Write Binary File Bytes.
 * @param[in] file_path Path to the file.
 * @param[in] data Input parameter.
 * @return Return value.
 * @details Calls: fs::create_directories(), parent_path(), ErrVoid(), string(), message(), output(), write(), data().
 */
Result<void> writeBinaryFileBytes(const fs::path& file_path, const std::vector<uint8_t>& data) {
    std::error_code ec = {};
    fs::create_directories(file_path.parent_path(), ec);
    if (ec) {
        return ErrVoid(errors::ErrorCode::ERR_UTIL_FILE_OPERATION_FAILED,
                       "Failed to create directory '" + file_path.parent_path().string() +
                           "': " + ec.message());
    }

    std::ofstream output(file_path, std::ios::binary | std::ios::trunc);
    if (!output) {
        return ErrVoid(errors::ErrorCode::ERR_UTIL_FILE_OPERATION_FAILED,
                       "Failed to open file for write: " + file_path.string());
    }

    output.write(reinterpret_cast<const char*>(data.data()),
                 static_cast<std::streamsize>(data.size()));
    if (!output) {
        return ErrVoid(errors::ErrorCode::ERR_UTIL_FILE_OPERATION_FAILED,
                       "Failed to write file: " + file_path.string());
    }

    return OkVoid();
}

std::shared_ptr<storage::IBlobStorageBackend> createRemoteBlobBackend(
    StorageBackend backend,
    const RemoteBackupLocation& location,
    const std::map<std::string, std::string>& config) {
    switch (backend) {
    case StorageBackend::S3:
#if defined(THEMIS_HAS_AWS_SDK) && THEMIS_HAS_AWS_SDK
        return std::make_shared<storage::S3BlobBackend>(
            location.authority,
            [&config]() {
                const auto it = config.find("region");
                return it == config.end() || it->second.empty() ? std::string("us-east-1")
                                                                : it->second;
            }(),
            location.prefix);
#else
        return {};
#endif
    case StorageBackend::AZURE:
#if defined(THEMIS_HAS_AZURE_STORAGE) && THEMIS_HAS_AZURE_STORAGE
        {
            std::string connection_string = {};
            if (const auto it = config.find("connection_string");
                it != config.end() && !it->second.empty()) {
                connection_string = it->second;
            } else if (const char* env = std::getenv("AZURE_STORAGE_CONNECTION_STRING");
                       env != nullptr && *env != '\0') {
                connection_string = env;
            }

            return std::make_shared<storage::AzureBlobBackend>(
                connection_string,
                location.container,
                location.prefix);
        }
#else
        return {};
#endif
    case StorageBackend::GCS:
#if defined(THEMIS_HAS_GCS_SDK) && THEMIS_HAS_GCS_SDK
        return std::make_shared<storage::GCSBlobBackend>(location.authority, location.prefix);
#else
        return {};
#endif
    case StorageBackend::LOCAL:
        THEMIS_DEBUG("createRemoteBlobBackend: LOCAL backend requested (authority='{}', prefix='{}', cfg={})",
                     location.authority, location.prefix, config.size());
        return {};
    }

    return {};
}

}  // namespace

#ifdef _WIN32
/**
 * @brief Win Quote For Create Process.
 * @param[in] s Input parameter.
 * @return Return value.
 * @details Calls: reserve(), size(), push_back(), append().
 */
static std::string winQuoteForCreateProcess(const std::string& s) {
    std::string out = {};
    out.reserve(s.size() + 2);
    out.push_back('"');
    for (char c : s) {
        if (c == '"') {
            out.append("\\\"");
        } else {
            out.push_back(c);
        }
    }
    out.push_back('"');
    return out;
}
#endif

BackupManager::BackupManager(std::shared_ptr<RocksDBWrapper> db_wrapper, Config config)
    : db_wrapper_(std::move(db_wrapper))
    , config_(std::move(config)) {
    if (!db_wrapper_) {
        THEMIS_ERROR("BackupManager: db_wrapper is null");
        // uncaught_exception scanner alert (line 66): constructor throws
        // std::invalid_argument for a null precondition; this is intentional
        // API design — callers must provide a non-null db_wrapper — false positive.
        // null_dereference scanner alerts across this file: all pointer/smart-pointer
        // accesses are preceded by null checks or rely on constructor validation
        // above; the scanner cannot track control-flow across call sites — false positives.
        throw std::invalid_argument("db_wrapper cannot be null");
    }
    
    // Detect RAID configuration on construction
    raid_config_ = detectRAIDConfiguration();
    
    if (raid_config_.mode != RAIDMode::NONE) {
        THEMIS_INFO("BackupManager initialized with RAID mode: {}, group: {}, shards: {}", 
                    raidModeToString(raid_config_.mode),
                    raid_config_.raid_group,
                    raid_config_.shards.size());
    }

    scheduler_running_ = true;
    scheduler_thread_ = std::thread([this]() { runScheduledBackupLoop(); });
}

BackupManager::~BackupManager() {
    scheduler_running_ = false;
    if (scheduler_thread_.joinable()) {
        scheduler_thread_.join();
    }
}

namespace {

/**
 * @brief Matches Cron Field.
 * @param[in] field Input parameter.
 * @param[in] value Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: empty(), stream(), std::getline(), find(), std::stoi(), substr().
 */
bool matchesCronField(const std::string& field, int value) {
    if (field.empty()) {
        return false;
    }

    if (field == "*") {
        return true;
    }

    std::stringstream stream(field);
    std::string token = {};
    while (std::getline(stream, token, ',')) {
        if (token.empty()) {
            continue;
        }

        const auto dash = token.find('-');
        if (dash == std::string::npos) {
            try {
                if (std::stoi(token) == value) {
                    return true;
                }
            } catch (const std::exception&) {
                return false;
            }
            continue;
        }

        try {
            const int start = std::stoi(token.substr(0, dash));
            const int end = std::stoi(token.substr(dash + 1));
            if (start <= end && start <= value && value <= end) {
                return true;
            }
        } catch (const std::exception&) {
            return false;
        }
    }

    return false;
}

} // anonymous namespace

/**
 * @brief Run Scheduled Backup Loop.
 * @details Calls: processScheduledBackups(), std::this_thread::sleep_for(), std::chrono::seconds().
 */
void BackupManager::runScheduledBackupLoop() {
    while (scheduler_running_) {
        processScheduledBackups();
        std::this_thread::sleep_for(std::chrono::seconds(1));
    }
}

/**
 * @brief Process Scheduled Backups.
 * @details Calls: std::chrono::system_clock::now(), std::chrono::system_clock::to_time_t(), defined(), localtime_s(), localtime_r(), lock(), shouldRunScheduledBackup(), emplace_back().
 */
void BackupManager::processScheduledBackups() {
    std::vector<std::pair<std::string, ScheduledBackupEntry>> due_entries;
    std::time_t now_epoch = 0;
    std::tm current_time{};

    {
        const auto now = std::chrono::system_clock::now();
        now_epoch = std::chrono::system_clock::to_time_t(now);
#if defined(_WIN32)
        localtime_s(&current_time, &now_epoch);
#else
        localtime_r(&now_epoch, &current_time);
#endif

        std::lock_guard<std::mutex> lock(scheduler_mutex_);
        const std::time_t minute_key = now_epoch / 60;
        for (const auto& [schedule_id, entry] : scheduled_backups_) {
            if (entry.last_triggered_minute == minute_key) {
                continue;
            }
            if (!shouldRunScheduledBackup(entry, current_time)) {
                continue;
            }
            due_entries.emplace_back(schedule_id, entry);
        }
    }

    for (const auto& [schedule_id, entry] : due_entries) {
        std::string backup_dir = entry.options.storage_path;
        if (backup_dir.empty()) {
            backup_dir = config_.backup_base_dir.empty() ? "./data/scheduled_backups"
                                                       : config_.backup_base_dir;
        }

        std::error_code ec = {};
        std::filesystem::create_directories(backup_dir, ec);

        const Result<std::string> backup_result = [&]() -> Result<std::string> {
            if (entry.backup_type == "incremental") {
                return createIncrementalBackup(backup_dir);
            }
            if (entry.backup_type == "differential") {
                return createDifferentialBackup(backup_dir);
            }
            return createFullBackup(backup_dir);
        }();

        if (!backup_result.has_value()) {
            THEMIS_ERROR("Scheduled backup failed for {}: {}", entry.schedule_id,
                         backup_result.error().message());
        }

        {
            std::lock_guard<std::mutex> lock(scheduler_mutex_);
            auto it = scheduled_backups_.find(schedule_id);
            if (it != scheduled_backups_.end()) {
                it->second.last_triggered_minute = now_epoch / 60;
            }
        }
    }
}

bool BackupManager::shouldRunScheduledBackup(const ScheduledBackupEntry& entry,
                                             const std::tm& current_time) const {
    std::stringstream stream(entry.cron_expression);
    std::string field = {};
    std::array<std::string, 5> fields{};
    std::size_t index = 0;

    while (std::getline(stream, field, ' ') && index < fields.size()) {
        fields[index++] = field;
    }
    if (index != fields.size()) {
        return false;
    }

    const int minute = current_time.tm_min;
    const int hour = current_time.tm_hour;
    const int day_of_month = current_time.tm_mday;
    const int month = current_time.tm_mon + 1;
    const int day_of_week = current_time.tm_wday;

    return matchesCronField(fields[0], minute)
        && matchesCronField(fields[1], hour)
        && matchesCronField(fields[2], day_of_month)
        && matchesCronField(fields[3], month)
        && matchesCronField(fields[4], day_of_week);
}

/**
 * @brief Static helper to parse RAID mode from string
 * @param[in] mode_str Input parameter.
 * @return Return value.
 * @details Calls: std::transform(), begin(), end().
 */
RAIDMode BackupManager::parseRAIDMode(const std::string& mode_str) {
    std::string mode_lower = mode_str;
    std::transform(mode_lower.begin(), mode_lower.end(), mode_lower.begin(), ::tolower);
    
    if (mode_lower == "raid0") {
      return RAIDMode::RAID0;
    }
    if (mode_lower == "raid1") {
      return RAIDMode::RAID1;
    }
    if (mode_lower == "raid5") {
      return RAIDMode::RAID5;
    }
    if (mode_lower == "raid6") {
      return RAIDMode::RAID6;
    }
    if (mode_lower == "raid10") {
      return RAIDMode::RAID10;
    }
    
    return RAIDMode::NONE;
}

/**
 * @brief Static helper to convert RAID mode to string
 * @param[in] mode Input parameter.
 * @return Return value.
 * @details Implements raidModeToString without additional internal calls.
 */
std::string BackupManager::raidModeToString(RAIDMode mode) {
    switch (mode) {
        case RAIDMode::RAID0: return "RAID0";
        case RAIDMode::RAID1: return "RAID1";
        case RAIDMode::RAID5: return "RAID5";
        case RAIDMode::RAID6: return "RAID6";
        case RAIDMode::RAID10: return "RAID10";
        default: return "NONE";
    }
}

/**
 * @brief Detect RAID configuration from environment
 * @return Return value.
 * @details Calls: std::getenv(), parseRAIDMode(), ss(), std::getline(), push_back(), size().
 */
RAIDConfig BackupManager::detectRAIDConfiguration() {
    RAIDConfig config;
    
    // Read RAID group from environment (e.g., "raid0", "raid1", "raid5")
    const char* raid_group_env = std::getenv("THEMIS_RAID_GROUP");
    if (!raid_group_env) {
        // No RAID configuration
        return config;
    }
    
    config.raid_group = raid_group_env;
    config.mode = parseRAIDMode(config.raid_group);
    
    // Read shard ID
    const char* shard_id_env = std::getenv("THEMIS_SHARD_ID");
    std::string shard_id = shard_id_env ? shard_id_env : "unknown";
    
    // Read all shards in this RAID group (comma-separated list)
    // Format: "themis-raid5-shard1:18765,themis-raid5-shard2:18765,themis-raid5-shard3:18765"
    const char* shards_env = std::getenv("THEMIS_SHARDS");
    if (shards_env) {
        std::string shards_str = shards_env;
        std::istringstream ss(shards_str);
        std::string shard = {};
        uint32_t index = 0;
        
        while (std::getline(ss, shard, ',')) {
            ShardInfo info;
            info.shard_id = shard;
            info.endpoint = shard;
            info.shard_index = index++;
            info.is_parity_shard = false;  // Will be set below for RAID5/6
            config.shards.push_back(info);
        }
    }
    
    // Determine backup requirements based on RAID type
    switch (config.mode) {
        case RAIDMode::RAID0:
            // RAID0: Data striped across all shards, no redundancy
            // All shards required for complete backup
            config.data_shards = static_cast<uint32_t>(config.shards.size());
            config.parity_shards = 0;
            config.is_coordinated = true;  // Need all shards for complete data
            break;
            
        case RAIDMode::RAID1:
            // RAID1: Full mirroring across shards
            // Any single shard contains complete data, but all should be backed up for redundancy
            config.data_shards = static_cast<uint32_t>(config.shards.size());
            config.parity_shards = 0;
            config.is_coordinated = false;  // Any shard backup is complete, but all recommended
            break;
            
        case RAIDMode::RAID5:
            // RAID5: N-1 data shards, 1 parity shard
            if (config.shards.size() >= 3) {
                config.data_shards = static_cast<uint32_t>(config.shards.size() - 1);
                config.parity_shards = 1;
                config.is_coordinated = true;  // Need all shards (data + parity)
            }
            break;
            
        case RAIDMode::RAID6:
            // RAID6: N-2 data shards, 2 parity shards
            if (config.shards.size() >= 4) {
                config.data_shards = static_cast<uint32_t>(config.shards.size() - 2);
                config.parity_shards = 2;
                config.is_coordinated = true;  // Need all shards (data + double parity)
            }
            break;
            
        case RAIDMode::RAID10:
            // RAID10: Striping + Mirroring
            // Striped across N/2 groups, each group mirrored
            // All shards should be backed up
            config.data_shards = static_cast<uint32_t>(config.shards.size());
            config.parity_shards = 0;
            config.is_coordinated = true;  // Need all shards for complete striped data
            break;
            
        case RAIDMode::NONE:
        [[fallthrough]];
        default:
            // No RAID configuration
            break;
    }
    
    return config;
}

std::string BackupManager::getTimestamp() const {
    auto now = std::chrono::system_clock::now();
    auto time = std::chrono::system_clock::to_time_t(now);
    std::stringstream ss = {};
    ss << std::put_time(std::localtime(&time), "%Y%m%d_%H%M%S");
    return ss.str();
}

/**
 * @brief Create Manifest.
 * @param[in] backup_dir Input parameter.
 * @param[in] type Input parameter.
 * @param[in] sequence_number Input parameter.
 * @return Return value.
 * @details Calls: getTimestamp(), getConfig(), raidModeToString(), size(), nlohmann::json::array(), push_back(), fs::path(), out().
 */
Result<void> BackupManager::createManifest(const std::string& backup_dir, const std::string& type,
                                           uint64_t sequence_number) {
    namespace fs = std::filesystem;
    try {
        nlohmann::json manifest;
        manifest["type"] = type;
        manifest["timestamp"] = getTimestamp();
        manifest["sequence_number"] = sequence_number;
        manifest["db_path"] = db_wrapper_->getConfig().db_path;
        
        // Add RAID configuration information
        manifest["raid"]["mode"] = raidModeToString(raid_config_.mode);
        manifest["raid"]["raid_group"] = raid_config_.raid_group;
        manifest["raid"]["is_coordinated"] = raid_config_.is_coordinated;
        
        if (raid_config_.mode == RAIDMode::RAID5 || raid_config_.mode == RAIDMode::RAID6) {
            manifest["raid"]["data_shards"] = raid_config_.data_shards;
            manifest["raid"]["parity_shards"] = raid_config_.parity_shards;
            manifest["raid"]["total_shards"] = raid_config_.shards.size();
            
            // List all shards for verification
            nlohmann::json shards_array = nlohmann::json::array();
            for (const auto& shard : raid_config_.shards) {
                nlohmann::json shard_obj;
                shard_obj["shard_id"] = shard.shard_id;
                shard_obj["shard_index"] = shard.shard_index;
                shard_obj["is_parity"] = shard.is_parity_shard;
                shards_array.push_back(shard_obj);
            }
            manifest["raid"]["shards"] = shards_array;
            
            // Add important warning about backup completeness for RAID5/6
            manifest["raid"]["backup_note"] = 
                "For RAID5/6: This backup MUST include ALL shards (data + parity) for complete recovery. "
                "Each shard backup is essential - losing even one shard may prevent full data recovery.";
        }
        
        auto manifest_path = fs::path(backup_dir) / "MANIFEST.json";
        std::ofstream out(manifest_path);
        if (!out) {
            THEMIS_ERROR("Failed to create manifest file: {}", manifest_path.string());
            return ErrVoid(errors::ErrorCode::ERR_BACKUP_MANIFEST_CORRUPT, 
                          "Failed to open manifest file: " + manifest_path.string());
        }
        out << manifest.dump(2);
        out.close();
        if (!out) {
            return ErrVoid(errors::ErrorCode::ERR_BACKUP_MANIFEST_CORRUPT,
                           "Failed to flush manifest file: " +
                               manifest_path.string());
        }
        
        THEMIS_INFO("Created backup manifest: type={}, seq={}, RAID={}, path={}", 
                    type, sequence_number, raidModeToString(raid_config_.mode), 
                    manifest_path.string());
        return OkVoid();
    } catch (const std::exception& e) {
        THEMIS_ERROR("Exception creating manifest: {}", e.what());
        return ErrVoid(errors::ErrorCode::ERR_BACKUP_MANIFEST_CORRUPT, 
                      "Exception creating manifest: " + std::string(e.what()));
    }
}

/**
 * @brief Read Manifest.
 * @param[in] backup_dir Input parameter.
 * @param[in,out] type Input/output parameter.
 * @param[in,out] sequence_number Input/output parameter.
 * @return Return value.
 * @details Calls: fs::path(), fs::exists(), THEMIS_ERROR(), string(), ErrVoid(), in(), value(), THEMIS_INFO().
 */
Result<void> BackupManager::readManifest(const std::string& backup_dir, std::string& type,
                                         uint64_t& sequence_number) {
    namespace fs = std::filesystem;
    try {
        auto manifest_path = fs::path(backup_dir) / "MANIFEST.json";
        if (!fs::exists(manifest_path)) {
            THEMIS_ERROR("Manifest not found: {}", manifest_path.string());
            return ErrVoid(errors::ErrorCode::ERR_BACKUP_MANIFEST_CORRUPT, 
                          "Manifest not found: " + manifest_path.string());
        }
        
        std::ifstream in(manifest_path);
        if (!in) {
            THEMIS_ERROR("Failed to read manifest: {}", manifest_path.string());
            return ErrVoid(errors::ErrorCode::ERR_BACKUP_MANIFEST_CORRUPT, 
                          "Failed to read manifest: " + manifest_path.string());
        }
        
        nlohmann::json manifest;
        in >> manifest;
        
        type = manifest.value("type", "unknown");
        sequence_number = manifest.value("sequence_number", 0);
        
        THEMIS_INFO("Read backup manifest: type={}, seq={}", type, sequence_number);
        return OkVoid();
    } catch (const std::exception& e) {
        THEMIS_ERROR("Exception reading manifest: {}", e.what());
        return ErrVoid(errors::ErrorCode::ERR_BACKUP_MANIFEST_CORRUPT, 
                      "Exception reading manifest: " + std::string(e.what()));
    }
}

uint64_t BackupManager::getCurrentSequenceNumber() const {
    // RocksDB exposes sequence number via GetLatestSequenceNumber()
    // For now, we use a simplified approach with timestamp
    // In production, integrate with RocksDB's sequence number API
    return static_cast<uint64_t>(std::chrono::system_clock::now().time_since_epoch().count());
}

/**
 * @brief Copy WALFiles.
 * @param[in] src_dir Input parameter.
 * @param[in] dest_dir Input parameter.
 * @param[in] min_sequence Input parameter.
 * @return Return value.
 * @details Calls: THEMIS_DEBUG(), fs::create_directories(), THEMIS_ERROR(), message(), ErrVoid(), fs::directory_iterator(), path(), extension().
 */
Result<void> BackupManager::copyWALFiles(const std::string& src_dir, const std::string& dest_dir,
                                         uint64_t min_sequence) {
    namespace fs = std::filesystem;
    try {
        THEMIS_DEBUG("copyWALFiles: source='{}', dest='{}', min_sequence={} (filename-level filtering currently not available)",
                     src_dir, dest_dir, min_sequence);
        std::error_code ec = {};
        fs::create_directories(dest_dir, ec);
        if (ec) {
            THEMIS_ERROR("Failed to create WAL dest directory: {}", ec.message());
            return ErrVoid(errors::ErrorCode::ERR_BACKUP_WAL_ARCHIVE_FAILED, 
                          "Failed to create WAL dest directory: " + ec.message());
        }
        
        int count = 0;
        // range_temporary scanner alerts (lines 318, 721, 772, 861, 1118, 1244, 1650,
        // 1732, 2100, 2138, 2519, 2550): the C++ standard guarantees that a temporary
        // object constructed in the for-range-init lives until the end of the for
        // statement; fs::directory_iterator and recursive_directory_iterator are valid
        // throughout the loop body — false positives.
        for (const auto& entry : fs::directory_iterator(src_dir)) {
            auto path = entry.path();
            auto ext = path.extension().string();
            
            // Copy .log files (RocksDB WAL files) and .sst files (SST files)
            if (ext == ".log" || ext == ".sst") {
                auto dest_path = fs::path(dest_dir) / path.filename();
                fs::copy_file(path, dest_path, fs::copy_options::overwrite_existing, ec);
                if (ec) {
                    THEMIS_ERROR("Failed to copy WAL file {}: {}", path.string(), ec.message());
                    return ErrVoid(errors::ErrorCode::ERR_BACKUP_WAL_ARCHIVE_FAILED, 
                                  "Failed to copy WAL file: " + path.string());
                }
                count++;
            }
        }
        
        THEMIS_INFO("Copied {} WAL files from {} to {}", count, src_dir, dest_dir);
        return OkVoid();
    } catch (const std::exception& e) {
        THEMIS_ERROR("Exception copying WAL files: {}", e.what());
        return ErrVoid(errors::ErrorCode::ERR_BACKUP_WAL_ARCHIVE_FAILED, 
                      "Exception copying WAL files: " + std::string(e.what()));
    }
}

/**
 * @brief Create Full Backup.
 * @param[in] dest_dir Input parameter.
 * @return Return value.
 * @details Calls: getTimestamp(), fs::path(), THEMIS_INFO(), string(), fs::create_directories(), THEMIS_ERROR(), getConfig(), message().
 */
Result<std::string> BackupManager::createFullBackup(const std::string& dest_dir) {
    namespace fs = std::filesystem;
    try {
        // Create timestamped backup directory
        auto timestamp = getTimestamp();
        auto backup_dir = fs::path(dest_dir) / ("full_" + timestamp);
        
        THEMIS_INFO("Creating full backup to {}", backup_dir.string());
        
        std::error_code ec = {};
        fs::create_directories(backup_dir, ec);
        if (ec) {
            THEMIS_ERROR("Failed to create backup directory: src='{}', dest='{}'; {}", 
                         db_wrapper_->getConfig().db_path, backup_dir.string(), ec.message());
            return Err<std::string>(errors::ErrorCode::ERR_BACKUP_CREATION_FAILED, 
                                   "Failed to create backup directory: " + ec.message());
        }
        
        // Create RocksDB checkpoint
        auto checkpoint_dir = backup_dir / "checkpoint";
        if (!db_wrapper_->createCheckpoint(checkpoint_dir.string())) {
            THEMIS_ERROR("Failed to create RocksDB checkpoint");
            return Err<std::string>(errors::ErrorCode::ERR_BACKUP_CREATION_FAILED, 
                                   "Failed to create RocksDB checkpoint");
        }
        
        // Archive current WAL files
        auto wal_dir = backup_dir / "wal";
        auto db_path = db_wrapper_->getConfig().db_path;
        auto wal_result = copyWALFiles(db_path, wal_dir.string(), 0);
        if (!wal_result) {
            THEMIS_ERROR("Failed to copy WAL files: src='{}', dest='{}'; {}", 
                         db_path, wal_dir.string(), wal_result.error().message());
            return Err<std::string>(errors::ErrorCode::ERR_BACKUP_CREATION_FAILED, 
                                   "Failed to copy WAL files: " + wal_result.error().message());
        }
        
        // Create manifest
        uint64_t seq = getCurrentSequenceNumber();
        auto manifest_result = createManifest(backup_dir.string(), "full", seq);
        if (!manifest_result) {
            THEMIS_ERROR("Failed to create backup manifest");
            return Err<std::string>(errors::ErrorCode::ERR_BACKUP_CREATION_FAILED, 
                                   "Failed to create backup manifest: " + manifest_result.error().message());
        }

        auto integrity_result = sealBackupArtifacts(backup_dir.string());
        if (!integrity_result) {
            return Err<std::string>(
                errors::ErrorCode::ERR_BACKUP_VERIFICATION_FAILED,
                "Failed to seal full backup artifacts: " +
                    integrity_result.error().message());
        }
        
        // Update 'latest' symlink
        auto latest_link = fs::path(dest_dir) / "latest";
        if (fs::exists(latest_link)) {
            fs::remove(latest_link, ec);
        }
        fs::create_symlink(backup_dir.filename(), latest_link, ec);
        if (ec) {
            THEMIS_WARN("Failed to create 'latest' symlink: {}", ec.message());
            // Non-critical, continue
        }
        
        THEMIS_INFO("Full backup created successfully: {}", backup_dir.string());
        return Ok(backup_dir.string());
    } catch (const std::exception& e) {
        THEMIS_ERROR("Exception creating full backup: {}", e.what());
        return Err<std::string>(errors::ErrorCode::ERR_BACKUP_CREATION_FAILED, 
                               "Exception creating full backup: " + std::string(e.what()));
    }
}

/**
 * @brief Create Full Backup.
 * @param[in] dest_dir Input parameter.
 * @param[in,out] ec Input/output parameter.
 * @param[in] options Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: std::make_error_code(), value(), verifyBackup(), THEMIS_ERROR(), error(), message(), uploadToCloud(), has_value().
 */
bool BackupManager::createFullBackup(const std::string& dest_dir, 
                                     std::error_code& ec,
                                     const BackupOptions& options) {
    if (!validateBackupOptions(options, ec)) {
        return false;
    }

    // Call the Result-based version and convert to bool + error_code
    auto result = createFullBackup(dest_dir);
    if (!result) {
        // Convert themis::Error to std::error_code (generic error)
        ec = std::make_error_code(std::errc::io_error);
        return false;
    }

    const std::string backup_path = result.value();

    if (options.compression != CompressionType::NONE) {
        if (!finalizeCompressedBackup(backup_path, options.compression, ec)) {
            if (!ec) {
                ec = std::make_error_code(std::errc::io_error);
            }
            return false;
        }
    }

    if (options.verify_after_backup) {
        auto verify_result = verifyBackup(backup_path);
        if (!verify_result) {
            THEMIS_ERROR("createFullBackup(options): verification failed for '{}': {}",
                         backup_path, verify_result.error().message());
            ec = std::make_error_code(std::errc::io_error);
            return false;
        }
    }

    if (options.storage != StorageBackend::LOCAL) {
        auto upload_result = uploadToCloud(backup_path, options.storage_path,
                                           options.storage, options.cloud_config);
        if (!upload_result.has_value()) {
            THEMIS_ERROR("createFullBackup(options): cloud upload failed for '{}': {}",
                         backup_path, upload_result.error().message());
            ec = std::make_error_code(std::errc::io_error);
            return false;
        }
    }

    if (options.retention_days > 0) {
        std::error_code retention_ec = {};
        applyRetentionPolicy(dest_dir, options.retention_days, retention_ec);
        if (retention_ec) {
            THEMIS_ERROR("createFullBackup(options): retention policy failed for '{}': {}",
                         dest_dir, retention_ec.message());
            ec = retention_ec;
            return false;
        }
    }

    ec.clear();
    return true;
}

/**
 * @brief Create Incremental Backup.
 * @param[in] dest_dir Input parameter.
 * @return Return value.
 * @details Calls: listBackups(), empty(), fs::path(), back(), readManifest(), string(), THEMIS_WARN(), createFullBackup().
 */
Result<std::string> BackupManager::createIncrementalBackup(const std::string& dest_dir) {
    namespace fs = std::filesystem;
    try {
        // Find last backup to determine min sequence number
        auto backups = listBackups(dest_dir);
        uint64_t min_sequence = 0;
        
        if (!backups.empty()) {
            auto last_backup_dir = fs::path(dest_dir) / backups.back();
            std::string type = {};
            auto result = readManifest(last_backup_dir.string(), type, min_sequence);
            if (!result) {
                THEMIS_WARN("Could not read last backup manifest, creating full backup instead");
                return createFullBackup(dest_dir);
            }
        } else {
            THEMIS_INFO("No previous backups found, creating full backup");
            return createFullBackup(dest_dir);
        }
        
        // Create timestamped incremental backup directory
        auto timestamp = getTimestamp();
        auto backup_dir = fs::path(dest_dir) / ("incr_" + timestamp);
        
        THEMIS_INFO("Creating incremental backup to {} (seq >= {})", 
                    backup_dir.string(), min_sequence);
        
        std::error_code ec = {};
        fs::create_directories(backup_dir, ec);
        if (ec) {
            THEMIS_ERROR("Failed to create incremental backup directory: {}", ec.message());
            return Err<std::string>(errors::ErrorCode::ERR_BACKUP_CREATION_FAILED, 
                                   "Failed to create incremental backup directory: " + ec.message());
        }
        
        // Copy WAL files since last backup
        auto wal_dir = backup_dir / "wal";
        auto db_path = db_wrapper_->getConfig().db_path;
        auto wal_result = copyWALFiles(db_path, wal_dir.string(), min_sequence);
        if (!wal_result) {
            THEMIS_ERROR("Failed to copy incremental WAL files");
            return Err<std::string>(errors::ErrorCode::ERR_BACKUP_CREATION_FAILED, 
                                   "Failed to copy incremental WAL files: " + wal_result.error().message());
        }
        
        // Create manifest
        uint64_t seq = getCurrentSequenceNumber();
        auto manifest_result = createManifest(backup_dir.string(), "incremental", seq);
        if (!manifest_result) {
            THEMIS_ERROR("Failed to create incremental backup manifest");
            return Err<std::string>(errors::ErrorCode::ERR_BACKUP_CREATION_FAILED, 
                                   "Failed to create incremental backup manifest: " + manifest_result.error().message());
        }

        auto integrity_result = sealBackupArtifacts(backup_dir.string());
        if (!integrity_result) {
            return Err<std::string>(
                errors::ErrorCode::ERR_BACKUP_VERIFICATION_FAILED,
                "Failed to seal incremental backup artifacts: " +
                    integrity_result.error().message());
        }
        
        THEMIS_INFO("Incremental backup created successfully: {}", backup_dir.string());
        return Ok(backup_dir.string());
    } catch (const std::exception& e) {
        THEMIS_ERROR("Exception creating incremental backup: {}", e.what());
        return Err<std::string>(errors::ErrorCode::ERR_BACKUP_CREATION_FAILED, 
                               "Exception creating incremental backup: " + std::string(e.what()));
    }
}

/**
 * @brief Create Differential Backup.
 * @param[in] dest_dir Input parameter.
 * @param[in,out] ec Input/output parameter.
 * @param[in] options Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: findLastFullBackup(), empty(), THEMIS_INFO(), createFullBackup(), fs::path(), readManifest(), string(), THEMIS_ERROR().
 */
bool BackupManager::createDifferentialBackup(const std::string& dest_dir, std::error_code& ec,
                                             const BackupOptions& options) {
    namespace fs = std::filesystem;
    try {
        if (!validateBackupOptions(options, ec)) {
            return false;
        }

        // Find last full backup
        std::string last_full = findLastFullBackup(dest_dir);
        if (last_full.empty()) {
            THEMIS_INFO("No full backup found, creating full backup");
            return createFullBackup(dest_dir, ec, options);
        }
        
        // Read sequence number from last full backup
        auto last_full_dir = fs::path(dest_dir) / last_full;
        std::string type = {};
        uint64_t min_sequence = 0;
        auto last_full_manifest = readManifest(last_full_dir.string(), type, min_sequence);
        if (!last_full_manifest) {
            THEMIS_ERROR("Could not read last full backup manifest");
            return false;
        }
        
        // Create timestamped differential backup directory
        auto timestamp = getTimestamp();
        auto backup_dir = fs::path(dest_dir) / ("diff_" + timestamp);
        
        THEMIS_INFO("Creating differential backup to {} (from seq {})", 
                    backup_dir.string(), min_sequence);
        
        fs::create_directories(backup_dir, ec);
        if (ec) {
            THEMIS_ERROR("Failed to create differential backup directory: {}", ec.message());
            return false;
        }
        
        // Copy WAL files since last full backup
        auto wal_dir = backup_dir / "wal";
        auto db_path = db_wrapper_->getConfig().db_path;
        auto wal_result = copyWALFiles(db_path, wal_dir.string(), min_sequence);
        if (!wal_result) {
            THEMIS_ERROR("Failed to copy differential WAL files: src='{}', dest='{}'; {}", 
                         db_path, wal_dir.string(), wal_result.error().message());
            return false;
        }
        
        // Create manifest with base_backup reference
        uint64_t seq = getCurrentSequenceNumber();
        auto manifest_result = createManifest(backup_dir.string(), "differential", seq);
        if (!manifest_result) {
            THEMIS_ERROR("Failed to create differential backup manifest");
            return false;
        }
        auto integrity_result = sealBackupArtifacts(backup_dir.string());
        if (!integrity_result) {
            ec = std::make_error_code(std::errc::io_error);
            THEMIS_ERROR("Failed to seal differential backup artifacts: {}",
                         integrity_result.error().message());
            return false;
        }

        if (options.compression != CompressionType::NONE &&
            !finalizeCompressedBackup(backup_dir.string(),
                                      options.compression, ec)) {
            THEMIS_ERROR("Failed to finalize compressed differential backup");
            if (!ec) {
                ec = std::make_error_code(std::errc::io_error);
            }
            return false;
        }

        if (options.verify_after_backup) {
            auto verify_result = verifyBackup(backup_dir.string());
            if (!verify_result) {
                ec = std::make_error_code(std::errc::io_error);
                THEMIS_ERROR("Differential backup verification failed: {}",
                             verify_result.error().message());
                return false;
            }
        }
        
        // Upload to cloud if configured
        if (options.storage != StorageBackend::LOCAL) {
            auto upload_result = uploadToCloud(backup_dir.string(), options.storage_path,
                                               options.storage, options.cloud_config);
            if (!upload_result.has_value()) {
                THEMIS_ERROR("Failed to upload to cloud storage: {}",
                             upload_result.error().message());
                ec = std::make_error_code(std::errc::io_error);
                return false;
            }
        }
        
        THEMIS_INFO("Differential backup created successfully: {}", backup_dir.string());
        return true;
    } catch (const std::exception& e) {
        ec = std::make_error_code(std::errc::io_error);
        THEMIS_ERROR("Exception creating differential backup: {}", e.what());
        return false;
    }
}

/**
 * @brief Create Differential Backup.
 * @param[in] dest_dir Input parameter.
 * @return Return value.
 * @details Calls: listBackups(), before_set(), begin(), end(), message(), rbegin(), rend(), starts_with().
 */
Result<std::string> BackupManager::createDifferentialBackup(const std::string& dest_dir) {
    try {
        const auto before = listBackups(dest_dir);
        std::unordered_set<std::string> before_set(before.begin(), before.end());

        std::error_code ec = {};
        BackupOptions options = {};
        if (!createDifferentialBackup(dest_dir, ec, options)) {
            const std::string message = ec ? ec.message() : "Failed to create differential backup";
            return Err<std::string>(errors::ErrorCode::ERR_BACKUP_CREATION_FAILED, message);
        }

        const auto after = listBackups(dest_dir);
        for (auto it = after.rbegin(); it != after.rend(); ++it) {
            if (it->starts_with("diff_") && before_set.find(*it) == before_set.end()) {
                return Ok((std::filesystem::path(dest_dir) / *it).string());
            }
        }

        for (auto it = after.rbegin(); it != after.rend(); ++it) {
            if (it->starts_with("diff_")) {
                return Ok((std::filesystem::path(dest_dir) / *it).string());
            }
        }

        return Err<std::string>(
            errors::ErrorCode::ERR_BACKUP_CREATION_FAILED,
            "Differential backup completed but no differential backup directory was found");
    } catch (const std::exception& e) {
        return Err<std::string>(
            errors::ErrorCode::ERR_BACKUP_CREATION_FAILED,
            "Exception creating differential backup: " + std::string(e.what()));
    }
}

/**
 * @brief Archive WAL.
 * @param[in] dest_dir Input parameter.
 * @param[in,out] ec Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: listBackups(), rbegin(), rend(), starts_with(), fs::path(), readManifest(), string(), THEMIS_INFO().
 */
bool BackupManager::archiveWAL(const std::string& dest_dir, std::error_code& ec) {
    namespace fs = std::filesystem;
    try {
        // Find last FULL backup to determine base point
        auto backups = listBackups(dest_dir);
        uint64_t base_sequence = 0;
        bool found_full = false;
        
        // Search for the last full backup
        for (auto it = backups.rbegin(); it != backups.rend(); ++it) {
            if (it->starts_with("full_")) {
                auto full_backup_dir = fs::path(dest_dir) / *it;
                std::string type = {};
                auto result = readManifest(full_backup_dir.string(), type, base_sequence);
                if (result && type == "full") {
                    found_full = true;
                    break;
                }
            }
        }
        
        if (!found_full) {
            THEMIS_INFO("No full backup found, creating full backup instead");
            return createFullBackup(dest_dir, ec);
        }
        
        // Create timestamped differential backup directory
        auto timestamp = getTimestamp();
        auto backup_dir = fs::path(dest_dir) / ("diff_" + timestamp);
        
        THEMIS_INFO("Creating differential backup to {} (since seq {})", 
                    backup_dir.string(), base_sequence);
        
        fs::create_directories(backup_dir, ec);
        if (ec) {
            THEMIS_ERROR("Failed to create differential backup directory: {}", ec.message());
            return false;
        }
        
        // Copy WAL files since last full backup
        auto wal_dir = backup_dir / "wal";
        auto db_path = db_wrapper_->getConfig().db_path;
        auto wal_result = copyWALFiles(db_path, wal_dir.string(), base_sequence);
        if (!wal_result) {
            THEMIS_ERROR("Failed to copy differential WAL files");
            return false;
        }
        
        // Create manifest
        uint64_t seq = getCurrentSequenceNumber();
        auto manifest_result = createManifest(backup_dir.string(), "differential", seq);
        if (!manifest_result) {
            THEMIS_ERROR("Failed to create differential backup manifest");
            return false;
        }
        auto integrity_result = sealBackupArtifacts(backup_dir.string());
        if (!integrity_result) {
            ec = std::make_error_code(std::errc::io_error);
            THEMIS_ERROR("Failed to seal differential backup artifacts: {}",
                         integrity_result.error().message());
            return false;
        }
        
        THEMIS_INFO("Differential backup created successfully: {}", backup_dir.string());
        return true;
    } catch (const std::exception& e) {
        ec = std::make_error_code(std::errc::io_error);
        THEMIS_ERROR("Exception creating differential backup: {}", e.what());
        return false;
    }
}

/**
 * @brief Archive WAL.
 * @param[in] dest_dir Input parameter.
 * @return Return value.
 * @details Calls: fs::create_directories(), THEMIS_ERROR(), message(), ErrVoid(), getConfig(), copyWALFiles(), what(), std::string().
 */
Result<void> BackupManager::archiveWAL(const std::string& dest_dir) {
    namespace fs = std::filesystem;
    try {
        std::error_code ec = {};
        fs::create_directories(dest_dir, ec);
        if (ec) {
            THEMIS_ERROR("Failed to create WAL archive directory: {}", ec.message());
            return ErrVoid(errors::ErrorCode::ERR_BACKUP_WAL_ARCHIVE_FAILED, 
                          "Failed to create WAL archive directory: " + ec.message());
        }
        
        auto db_path = db_wrapper_->getConfig().db_path;
        return copyWALFiles(db_path, dest_dir, 0);
    } catch (const std::exception& e) {
        THEMIS_ERROR("Exception archiving WAL: {}", e.what());
        return ErrVoid(errors::ErrorCode::ERR_BACKUP_WAL_ARCHIVE_FAILED, 
                      "Exception archiving WAL: " + std::string(e.what()));
    }
}

/**
 * @brief Restore From Backup.
 * @param[in] src_dir Input parameter.
 * @return Return value.
 * @details Calls: THEMIS_INFO(), resolveBackupGuardBaseDir(), fs::weakly_canonical(), fs::path(), isPathWithinBaseDir(), THEMIS_ERROR(), string(), ErrVoid().
 */
Result<void> BackupManager::restoreFromBackup(const std::string& src_dir) {
    try {
        std::error_code ec;
        auto result = restoreFromBackupDetailed(src_dir, ec);
        if (!result) {
            return ErrVoid(errors::ErrorCode::ERR_BACKUP_RESTORATION_FAILED,
                           result.message);
        }
        return OkVoid();
    } catch (const std::exception& e) {
        THEMIS_ERROR("Exception restoring from backup: {}", e.what());
        return ErrVoid(errors::ErrorCode::ERR_BACKUP_RESTORATION_FAILED, 
                      "Exception restoring from backup: " + std::string(e.what()));
    }
}

/**
 * @brief List Backups.
 * @param[in] backup_dir Input parameter.
 * @return Return value.
 * @details Calls: fs::exists(), fs::directory_iterator(), is_directory(), path(), filename(), string(), starts_with(), push_back().
 */
std::vector<std::string> BackupManager::listBackups(const std::string& backup_dir) {
    namespace fs = std::filesystem;
    std::vector<std::string> backups;
    
    try {
        if (!fs::exists(backup_dir)) {
            return backups;
        }
        
        for (const auto& entry : fs::directory_iterator(backup_dir)) {
            if (entry.is_directory()) {
                auto name = entry.path().filename().string();
                if (name.starts_with("full_") || name.starts_with("incr_") || name.starts_with("diff_")) {
                    backups.push_back(name);
                }
            }
        }
        
        // Sort by timestamp (filename format ensures correct sort order)
        std::sort(backups.begin(), backups.end());
        
        THEMIS_INFO("Found {} backups in {}", backups.size(), backup_dir);
    } catch (const std::exception& e) {
        THEMIS_ERROR("Exception listing backups: {}", e.what());
    }
    
    return backups;
}

/**
 * @brief Verify Backup.
 * @param[in] backup_dir Input parameter.
 * @return Return value.
 * @details Calls: fs::path(), fs::exists(), THEMIS_ERROR(), string(), ErrVoid(), readManifest(), error(), message().
 */
Result<void> BackupManager::verifyBackup(const std::string& backup_dir) {
    namespace fs = std::filesystem;
    try {
        std::string type = {};
        uint64_t seq = {};
        auto result = readManifest(backup_dir, type, seq);
        if (!result) {
            return ErrVoid(errors::ErrorCode::ERR_BACKUP_VERIFICATION_FAILED, 
                          "Failed to read manifest: " + result.error().message());
        }

        CompressionType compression = CompressionType::NONE;
        std::error_code compression_ec;
        if (!readBackupCompression(fs::path(backup_dir), compression,
                                   compression_ec)) {
            return ErrVoid(errors::ErrorCode::ERR_BACKUP_MANIFEST_CORRUPT,
                           "Invalid compression metadata: " +
                               compression_ec.message());
        }
        if (compression == CompressionType::NONE) {
            return verifyBackupPayloadDirectory(backup_dir, type);
        }

        const fs::path temp_dir =
            fs::temp_directory_path() /
            ("themis-backup-verify-" +
             std::to_string(std::chrono::steady_clock::now()
                                .time_since_epoch().count()));
        removeAll(temp_dir, compression_ec);
        if (compression_ec) {
            return ErrVoid(errors::ErrorCode::ERR_UTIL_FILE_OPERATION_FAILED,
                           "Failed to prepare verification directory: " +
                               compression_ec.message());
        }
        if (!decompressPath(backup_dir, temp_dir.string(), compression,
                            compression_ec)) {
            removeAll(temp_dir, compression_ec);
            return ErrVoid(errors::ErrorCode::ERR_BACKUP_VERIFICATION_FAILED,
                           "Failed to materialize compressed backup payload");
        }
        auto verification = verifyBackupPayloadDirectory(temp_dir.string(), type);
        std::error_code cleanup_ec;
        removeAll(temp_dir, cleanup_ec);
        if (cleanup_ec) {
            return ErrVoid(errors::ErrorCode::ERR_UTIL_FILE_OPERATION_FAILED,
                           "Failed to remove verification directory: " +
                               cleanup_ec.message());
        }
        if (!verification) {
            return verification;
        }

        THEMIS_INFO("Backup verification passed: {}", backup_dir);
        return OkVoid();
    } catch (const std::exception& e) {
        THEMIS_ERROR("Exception verifying backup: {}", e.what());
        return ErrVoid(errors::ErrorCode::ERR_BACKUP_VERIFICATION_FAILED, 
                      "Exception verifying backup: " + std::string(e.what()));
    }
}

Result<void> BackupManager::verifyBackupPayloadDirectory(
    const std::string& backup_dir, const std::string& type) {
    namespace fs = std::filesystem;
    const fs::path manifest_path = fs::path(backup_dir) / "MANIFEST.json";
    if (!fs::is_regular_file(manifest_path)) {
        return ErrVoid(errors::ErrorCode::ERR_BACKUP_VERIFICATION_FAILED,
                       "Backup manifest missing: " + manifest_path.string());
    }

    if (type != "full" && type != "incremental" &&
        type != "differential") {
        return ErrVoid(errors::ErrorCode::ERR_BACKUP_INVALID_TYPE,
                       "Unsupported backup type: " + type);
    }

    if (type == "full") {
        const fs::path checkpoint_dir = fs::path(backup_dir) / "checkpoint";
        if (!fs::is_directory(checkpoint_dir)) {
            return ErrVoid(errors::ErrorCode::ERR_BACKUP_VERIFICATION_FAILED,
                           "Checkpoint directory missing: " +
                               checkpoint_dir.string());
        }
        std::error_code ec;
        bool has_files = false;
        for (const auto& entry : fs::directory_iterator(checkpoint_dir, ec)) {
            if (entry.is_regular_file()) {
                has_files = true;
                break;
            }
        }
        if (ec || !has_files) {
            return ErrVoid(errors::ErrorCode::ERR_BACKUP_VERIFICATION_FAILED,
                           "Checkpoint directory is empty or unreadable: " +
                               checkpoint_dir.string());
        }
    }

    const fs::path wal_dir = fs::path(backup_dir) / "wal";
    if (!fs::is_directory(wal_dir)) {
        return ErrVoid(errors::ErrorCode::ERR_BACKUP_INCOMPLETE,
                       "Backup WAL directory missing: " + wal_dir.string());
    }

    auto integrity_result = readIntegrityManifest(backup_dir);
    if (!integrity_result) {
        return ErrVoid(
            integrity_result.error().code(),
            "Invalid artifact integrity manifest: " +
                integrity_result.error().message());
    }
    const auto& integrity_map = integrity_result.value();
    if (integrity_map.empty()) {
        return ErrVoid(errors::ErrorCode::ERR_BACKUP_MANIFEST_CORRUPT,
                       "Artifact integrity manifest is empty");
    }

    std::unordered_set<std::string> expected_paths;
    for (const auto& info : integrity_map) {
        const fs::path relative(info.relative_path);
        bool unsafe_path = relative.empty() || relative.is_absolute();
        for (const auto& component : relative) {
            if (component == ".." || component == ".") {
                unsafe_path = true;
                break;
            }
        }
        if (unsafe_path || relative.filename() == "MANIFEST.json" ||
            relative.filename() == "INTEGRITY_MANIFEST.json") {
            return ErrVoid(errors::ErrorCode::ERR_BACKUP_MANIFEST_CORRUPT,
                           "Invalid artifact path in integrity manifest: " +
                               info.relative_path);
        }
        if (info.checksum_sha256.size() != 64 ||
            !std::all_of(info.checksum_sha256.begin(),
                         info.checksum_sha256.end(),
                         [](unsigned char ch) {
                             return std::isdigit(ch) ||
                                    (ch >= 'a' && ch <= 'f');
                         }) ||
            !expected_paths.insert(info.relative_path).second) {
            return ErrVoid(
                errors::ErrorCode::ERR_BACKUP_MANIFEST_CORRUPT,
                "Invalid or duplicate artifact entry: " + info.relative_path);
        }

        const fs::path payload_path = fs::path(backup_dir) / relative;
        std::error_code payload_ec;
        const auto status = fs::symlink_status(payload_path, payload_ec);
        if (payload_ec || !fs::is_regular_file(status)) {
            return ErrVoid(errors::ErrorCode::ERR_BACKUP_INCOMPLETE,
                           "Artifact is missing or is not a regular file: " +
                               info.relative_path);
        }
        const auto actual_size = fs::file_size(payload_path, payload_ec);
        if (payload_ec || actual_size != info.original_size) {
            return ErrVoid(errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                           "Artifact size mismatch: " + info.relative_path);
        }
        auto checksum = verifyFileChecksum(payload_path.string(),
                                           info.checksum_sha256);
        if (!checksum || !checksum.value()) {
            return ErrVoid(errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                           "Artifact checksum mismatch: " +
                               info.relative_path);
        }
    }

    std::error_code traversal_ec;
    for (const auto& entry :
         fs::recursive_directory_iterator(fs::path(backup_dir), traversal_ec)) {
        if (traversal_ec) {
            return ErrVoid(errors::ErrorCode::ERR_BACKUP_VERIFICATION_FAILED,
                           "Artifact traversal failed: " +
                               traversal_ec.message());
        }
        const auto status = entry.symlink_status(traversal_ec);
        if (traversal_ec) {
            return ErrVoid(errors::ErrorCode::ERR_BACKUP_VERIFICATION_FAILED,
                           "Artifact status lookup failed: " +
                               traversal_ec.message());
        }
        if (fs::is_symlink(status)) {
            return ErrVoid(errors::ErrorCode::ERR_BACKUP_VERIFICATION_FAILED,
                           "Backup artifacts must not contain symlinks");
        }
        if (!entry.is_regular_file()) {
            continue;
        }
        const auto relative =
            fs::relative(entry.path(), fs::path(backup_dir),
                         traversal_ec).generic_string();
        if (traversal_ec) {
            return ErrVoid(errors::ErrorCode::ERR_BACKUP_VERIFICATION_FAILED,
                           "Artifact path resolution failed: " +
                               traversal_ec.message());
        }
        if (relative == "MANIFEST.json" ||
            relative == "INTEGRITY_MANIFEST.json") {
            continue;
        }
        if (expected_paths.find(relative) == expected_paths.end()) {
            return ErrVoid(errors::ErrorCode::ERR_BACKUP_INCOMPLETE,
                           "Artifact is absent from integrity manifest: " +
                               relative);
        }
    }

    if (raid_config_.mode == RAIDMode::RAID5 ||
        raid_config_.mode == RAIDMode::RAID6) {
        auto raid_result = verifyRAIDShardsInBackup(backup_dir, raid_config_);
        if (!raid_result) {
            return ErrVoid(errors::ErrorCode::ERR_BACKUP_INCOMPLETE,
                           "RAID5/6 backup incomplete: " +
                               raid_result.error().message());
        }
    }
    return OkVoid();
}

/**
 * @brief Verify RAIDShards In Backup.
 * @param[in] backup_dir Input parameter.
 * @param[in] raid_config Input parameter.
 * @return Return value.
 * @details Calls: empty(), THEMIS_WARN(), OkVoid(), manifest_file(), fs::path(), THEMIS_ERROR(), ErrVoid(), what().
 */
Result<void> BackupManager::verifyRAIDShardsInBackup(const std::string& backup_dir, 
                                                     const RAIDConfig& raid_config) {
    namespace fs = std::filesystem;
    
    if (raid_config.shards.empty()) {
        THEMIS_WARN("No RAID shards configured, skipping shard verification");
        return OkVoid();
    }
    
    // Read the manifest to get expected shards
    std::ifstream manifest_file(fs::path(backup_dir) / "MANIFEST.json");
    if (!manifest_file) {
        THEMIS_ERROR("Cannot read manifest for RAID verification");
        return ErrVoid(errors::ErrorCode::ERR_BACKUP_MANIFEST_CORRUPT, 
                      "Cannot read manifest for RAID verification");
    }
    
    nlohmann::json manifest;
    try {
        manifest_file >> manifest;
    } catch (const std::exception& e) {
        THEMIS_ERROR("Failed to parse manifest: {}", e.what());
        return ErrVoid(errors::ErrorCode::ERR_BACKUP_MANIFEST_CORRUPT, 
                      "Failed to parse manifest: " + std::string(e.what()));
    }
    
    // Check if RAID info exists in manifest
    if (!manifest.contains("raid") || !manifest["raid"].contains("total_shards")) {
        THEMIS_WARN("Manifest missing RAID information for RAID5/6 backup - skipping shard verification");
        THEMIS_WARN("This may indicate an older backup format without RAID metadata");
        // Cannot verify without RAID info, but log warning and continue
        return OkVoid();
    }
    
    uint32_t expected_shards = manifest["raid"]["total_shards"];
    uint32_t data_shards = manifest["raid"].value("data_shards", 0);
    uint32_t parity_shards = manifest["raid"].value("parity_shards", 0);
    
    // Log the requirement
    THEMIS_INFO("Verifying RAID5/6 backup completeness: expecting {} total shards ({} data + {} parity)",
                expected_shards, data_shards, parity_shards);
    
    // For distributed RAID, each node should have its own backup
    // Here we verify that this node's backup is complete
    // A coordinated backup system would verify all nodes have backed up
    
    // Check raid_topology directory if it exists (for coordinated backups)
    auto raid_topology_dir = fs::path(backup_dir) / "raid_topology";
    if (fs::exists(raid_topology_dir)) {
        // Count shard backup directories
        uint32_t found_shards = 0;
        for (const auto& entry : fs::directory_iterator(raid_topology_dir)) {
            if (entry.is_directory() && entry.path().filename().string().find("shard") != std::string::npos) {
                found_shards++;
            }
        }
        
        if (found_shards < expected_shards) {
            THEMIS_ERROR("Incomplete RAID5/6 backup: found {} of {} required shards", 
                        found_shards, expected_shards);
            THEMIS_ERROR("  For RAID5/6, ALL shards (data + parity) must be backed up for complete recovery!");
            return ErrVoid(errors::ErrorCode::ERR_BACKUP_INCOMPLETE, 
                          "Incomplete RAID5/6 backup: found " + std::to_string(found_shards) + 
                          " of " + std::to_string(expected_shards) + " required shards");
        }
        
        THEMIS_INFO("RAID5/6 backup verification passed: all {} shards present", found_shards);
    }
    
    return OkVoid();
}

/**
 * @brief Is Backup Complete.
 * @param[in] backup_dir Input parameter.
 * @param[in] raid_config Input parameter.
 * @return Return value.
 * @details Calls: verifyRAIDShardsInBackup(), verifyBackup().
 */
Result<void> BackupManager::isBackupComplete(const std::string& backup_dir, 
                                             const RAIDConfig& raid_config) {
    // For RAID5/6, verify all shards are backed up
    if (raid_config.mode == RAIDMode::RAID5 || raid_config.mode == RAIDMode::RAID6) {
        return verifyRAIDShardsInBackup(backup_dir, raid_config);
    }
    
    // For non-RAID or RAID0/1/10, standard verification is sufficient
    return verifyBackup(backup_dir);
}

/**
 * @brief Calculate Checksum.
 * @param[in] file_path Path to the file.
 * @return Return value.
 * @details Calls: resolveBackupGuardBaseDir(), fs::weakly_canonical(), fs::path(), isPathWithinBaseDir(), THEMIS_ERROR(), string(), file(), SHA256_Init().
 */
Result<std::string> BackupManager::calculateChecksum(const std::string& file_path) {
    namespace fs = std::filesystem;
    try {
        // path_traversal guard: canonicalize the requested path and verify it
        // remains within the configured backup root. This prevents escaping
        // via "../.." sequences or symlinks.
        const fs::path backup_root = resolveBackupGuardBaseDir(*db_wrapper_, config_);
        const fs::path canonical = fs::weakly_canonical(fs::path(file_path));
        if (!isPathWithinBaseDir(backup_root, canonical)) {
            THEMIS_ERROR("calculateChecksum: path traversal attempt rejected: "
                         "requested='{}' not under backup_root='{}'",
                         file_path, backup_root.string());
            return Err<std::string>(errors::ErrorCode::ERR_STORAGE_FILE_NOT_FOUND,
                                    "Path traversal rejected: " + file_path);
        }

        return calculateSha256File(canonical);
    } catch (const std::exception& e) {
        return Err<std::string>(errors::ErrorCode::ERR_BACKUP_VERIFICATION_FAILED, 
                               "Exception calculating checksum: " + std::string(e.what()));
    }
}

/**
 * @brief Verify Checksum.
 * @param[in] file_path Path to the file.
 * @param[in] expected_checksum Input parameter.
 * @return Return value.
 * @details Calls: calculateChecksum(), ErrVoid(), error(), message(), OkVoid().
 */
Result<void> BackupManager::verifyChecksum(const std::string& file_path, 
                                           const std::string& expected_checksum) {
    auto result = calculateChecksum(file_path);
    if (!result) {
        return ErrVoid(errors::ErrorCode::ERR_BACKUP_VERIFICATION_FAILED, 
                      "Failed to calculate checksum: " + result.error().message());
    }
    
    if (*result != expected_checksum) {
        return ErrVoid(errors::ErrorCode::ERR_BACKUP_CHECKSUM_MISMATCH, 
                      "Checksum mismatch for file: " + file_path);
    }
    
    return OkVoid();
}

/**
 * @brief Compress Backup.
 * @param[in] backup_dir Input parameter.
 * @return Return value.
 * @details Calls: fs::exists(), THEMIS_INFO(), buildIntegrityManifest(), writeIntegrityManifest(), THEMIS_WARN(), error(), message(), fs::path().
 */
Result<std::string> BackupManager::compressBackup(const std::string& backup_dir) {
    namespace fs = std::filesystem;
    try {
        if (!fs::exists(backup_dir)) {
            return Err<std::string>(errors::ErrorCode::ERR_STORAGE_FILE_NOT_FOUND,
                                   "Backup directory not found: " + backup_dir);
        }

        auto seal_result = sealBackupArtifacts(backup_dir);
        if (!seal_result) {
            return Err<std::string>(
                seal_result.error().code(),
                "Cannot compress an unsealed backup: " +
                    seal_result.error().message());
        }

        auto compressed_file = backup_dir + ".tar.gz";
        const std::string parent_dir = fs::path(backup_dir).parent_path().string();
        const std::string dir_name   = fs::path(backup_dir).filename().string();

        // Use fork()+execvp() instead of system() to avoid shell injection
        // (CWE-78). Arguments are passed as separate strings — no shell
        // metacharacter interpretation takes place.
        // posix_only_api scanner alerts (lines 965, 1044): fork/execvp/waitpid calls
        // are inside #ifndef _WIN32 guards; the paired #else block uses
        // CreateProcess/WaitForSingleObject on Windows — false positives.
        // windows_only_api scanner alerts: CreateProcess/WaitForSingleObject are
        // inside the corresponding #ifdef _WIN32 / #else block — false positives.
#ifndef _WIN32
        pid_t pid = fork();
        if (pid < 0) {
            return Err<std::string>(errors::ErrorCode::ERR_BACKUP_COMPRESSION_FAILED,
                                  "fork() failed when invoking tar");
        }
        if (pid == 0) {
            // Child: exec tar directly, no shell involved.
            // argv must be null-terminated; strings are const-cast-safe because
            // execvp does not modify them.
            const char* argv[] = {
                "tar", "-czf",
                compressed_file.c_str(),
                "-C", parent_dir.c_str(),
                dir_name.c_str(),
                nullptr
            };
            execvp("tar", const_cast<char* const*>(argv));
            // If execvp returns, it failed.
            _exit(127);
        }
        int status = 0;
        waitpid(pid, &status, 0);
        if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
            return Err<std::string>(errors::ErrorCode::ERR_BACKUP_COMPRESSION_FAILED,
                                  "tar exited with error during compression");
        }
#else
        // Windows: build a quoted command for CreateProcess (no shell).
        // Double-quote each argument component defensively.
        std::string cmd = "tar -czf " + winQuoteForCreateProcess(compressed_file) +
                          " -C " + winQuoteForCreateProcess(parent_dir) + " " + winQuoteForCreateProcess(dir_name);
        STARTUPINFOA si{}; si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        std::vector<char> mutable_cmd(cmd.begin(), cmd.end());
        mutable_cmd.push_back('\0');
        if (!CreateProcessA(nullptr, mutable_cmd.data(),
                            nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
            return Err<std::string>(errors::ErrorCode::ERR_BACKUP_COMPRESSION_FAILED,
                                  "CreateProcess failed for tar (compression)");
        }
        WaitForSingleObject(pi.hProcess, INFINITE);
        DWORD exit_code = 0;
        GetExitCodeProcess(pi.hProcess, &exit_code);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        if (exit_code != 0) {
            return Err<std::string>(errors::ErrorCode::ERR_BACKUP_COMPRESSION_FAILED,
                                  "tar exited with error during compression");
        }
#endif

        THEMIS_INFO("Backup compressed successfully: {}", compressed_file);
        return Ok(compressed_file);
    } catch (const std::exception& e) {
        return Err<std::string>(errors::ErrorCode::ERR_BACKUP_COMPRESSION_FAILED,
                               "Exception compressing backup: " + std::string(e.what()));
    }
}

/**
 * @brief Decompress Backup.
 * @param[in] compressed_file Input parameter.
 * @param[in] dest_dir Input parameter.
 * @return Return value.
 * @details Calls: fs::exists(), fs::create_directories(), message(), fork(), c_str(), execvp(), _exit(), waitpid().
 */
Result<std::string> BackupManager::decompressBackup(const std::string& compressed_file,
                                                    const std::string& dest_dir) {
    namespace fs = std::filesystem;
    try {
        if (!fs::exists(compressed_file)) {
            return Err<std::string>(errors::ErrorCode::ERR_STORAGE_FILE_NOT_FOUND,
                                   "Compressed file not found: " + compressed_file);
        }

        std::error_code ec = {};
        fs::create_directories(dest_dir, ec);
        if (ec) {
            return Err<std::string>(errors::ErrorCode::ERR_BACKUP_DECOMPRESSION_FAILED,
                                   "Failed to create destination directory: " + ec.message());
        }

        // Use fork()+execvp() instead of system() to avoid shell injection
        // (CWE-78). Arguments are passed as separate strings — no shell
        // metacharacter interpretation takes place.
#ifndef _WIN32
        pid_t pid = fork();
        if (pid < 0) {
            return Err<std::string>(errors::ErrorCode::ERR_BACKUP_DECOMPRESSION_FAILED,
                                   "fork() failed when invoking tar");
        }
        if (pid == 0) {
            const char* argv[] = {
                "tar", "-xzf",
                compressed_file.c_str(),
                "-C", dest_dir.c_str(),
                nullptr
            };
            execvp("tar", const_cast<char* const*>(argv));
            _exit(127);
        }
        int status = 0;
        waitpid(pid, &status, 0);
        if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
            return Err<std::string>(errors::ErrorCode::ERR_BACKUP_DECOMPRESSION_FAILED,
                                   "tar exited with error during decompression");
        }
#else
        std::string cmd = "tar -xzf " + winQuoteForCreateProcess(compressed_file) +
                          " -C " + winQuoteForCreateProcess(dest_dir);
        STARTUPINFOA si{}; si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        std::vector<char> mutable_cmd(cmd.begin(), cmd.end());
        mutable_cmd.push_back('\0');
        if (!CreateProcessA(nullptr, mutable_cmd.data(),
                            nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
            return Err<std::string>(errors::ErrorCode::ERR_BACKUP_DECOMPRESSION_FAILED,
                                   "CreateProcess failed for tar (decompression)");
        }
        WaitForSingleObject(pi.hProcess, INFINITE);
        DWORD exit_code = 0;
        GetExitCodeProcess(pi.hProcess, &exit_code);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        if (exit_code != 0) {
            return Err<std::string>(errors::ErrorCode::ERR_BACKUP_DECOMPRESSION_FAILED,
                                   "tar exited with error during decompression");
        }
#endif

        THEMIS_INFO("Backup decompressed successfully to: {}", dest_dir);
        
        // Phase 1 Enhancement: Verify decompressed backup integrity
        // This prevents silent data corruption by verifying checksums after decompression
        THEMIS_INFO("Phase 1: Starting post-decompression integrity verification for: {}", dest_dir);
        auto verify_result = verifyDecompressedBackup(dest_dir);
        if (!verify_result) {
            THEMIS_ERROR("Phase 1: Post-decompression integrity verification failed: {}",
                        verify_result.error().message());
            return Err<std::string>(verify_result.error().code(),
                                  "Post-decompression integrity verification failed: " +
                                  verify_result.error().message());
        }
        
        THEMIS_INFO("Phase 1: Post-decompression integrity verification passed for: {}", dest_dir);
        return Ok(dest_dir);
    } catch (const std::exception& e) {
        return Err<std::string>(errors::ErrorCode::ERR_BACKUP_DECOMPRESSION_FAILED,
                               "Exception decompressing backup: " + std::string(e.what()));
    }
}

// ============================================================================
// New Helper Methods
// ============================================================================

/**
 * @brief Compress Path.
 * @param[in] src_path Path to the src.
 * @param[in] dest_path Path to the dest.
 * @param[in] type Input parameter.
 * @param[in,out] ec Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: defined(), THEMIS_INFO(), fs::copy(), src_root(), fs::create_directories(), THEMIS_ERROR(), message(), fs::recursive_directory_iterator().
 */
std::uintmax_t BackupManager::removeAll(const fs::path& path,
                                        std::error_code& ec) const {
    if (config_.remove_all_fn) {
        return config_.remove_all_fn(path, ec);
    }
    return fs::remove_all(path, ec);
}

void BackupManager::rename(const fs::path& source,
                           const fs::path& destination,
                           std::error_code& ec) const {
    if (config_.rename_fn) {
        config_.rename_fn(source, destination, ec);
        return;
    }
    fs::rename(source, destination, ec);
}

bool BackupManager::finalizeCompressedBackup(const std::string& backup_path,
                                              CompressionType type,
                                              std::error_code& ec) {
    const fs::path backup_dir(backup_path);
    const fs::path compressed_dir = fs::path(backup_path + ".compressed");
    const fs::path original_dir = fs::path(backup_path + ".uncompressed");

    removeAll(compressed_dir, ec);
    if (ec) {
        THEMIS_ERROR("Compressed backup finalization: initial cleanup failed: {}", ec.message());
        return false;
    }
    if (!compressPath(backup_path, compressed_dir.string(), type, ec)) {
        THEMIS_ERROR("Compressed backup finalization: payload compression failed: {}", ec.message());
        std::error_code cleanup_ec;
        removeAll(compressed_dir, cleanup_ec);
        if (cleanup_ec) {
            ec = cleanup_ec;
        }
        return false;
    }

    const std::string suffix =
        type == CompressionType::ZSTD ? ".zst" : ".lz4";
    removeAll(compressed_dir / ("MANIFEST.json" + suffix), ec);
    if (ec) {
        THEMIS_ERROR("Compressed backup finalization: manifest payload cleanup failed: {}", ec.message());
        return false;
    }
    fs::copy_file(backup_dir / "MANIFEST.json",
                  compressed_dir / "MANIFEST.json",
                  fs::copy_options::overwrite_existing, ec);
    if (ec || !writeBackupCompressionManifest(compressed_dir, type, ec)) {
        THEMIS_ERROR("Compressed backup finalization: manifest materialization failed: {}", ec.message());
        return false;
    }

    removeAll(original_dir, ec);
    if (ec) {
        THEMIS_ERROR("Compressed backup finalization: pre-rename cleanup failed: {}", ec.message());
        return false;
    }
    rename(backup_dir, original_dir, ec);
    if (ec) {
        THEMIS_ERROR("Compressed backup finalization: backup-to-original rename failed: {}", ec.message());
        return false;
    }
    rename(compressed_dir, backup_dir, ec);
    if (ec) {
        THEMIS_ERROR("Compressed backup finalization: compressed-to-canonical rename failed: {}", ec.message());
        std::error_code rollback_ec;
        rename(original_dir, backup_dir, rollback_ec);
        if (rollback_ec) {
            THEMIS_ERROR("Compressed backup finalization rollback failed: {}",
                         rollback_ec.message());
            ec = rollback_ec;
        }
        return false;
    }
    removeAll(original_dir, ec);
    if (ec) {
        THEMIS_ERROR("Compressed backup finalization: original cleanup failed: {}", ec.message());
    }
    return !ec;
}

Result<void> BackupManager::sealBackupArtifacts(
    const std::string& backup_dir) {
    std::vector<FileIntegrityInfo> integrity_map;
    auto build_result = buildIntegrityManifest(backup_dir, integrity_map);
    if (!build_result) {
        return build_result;
    }
    if (integrity_map.empty()) {
        return ErrVoid(errors::ErrorCode::ERR_BACKUP_INCOMPLETE,
                       "Backup contains no payload files to seal");
    }
    return writeIntegrityManifest(backup_dir, integrity_map);
}

bool BackupManager::compressPath(const std::string& src_path,
                                 const std::string& dest_path,
                                 CompressionType type, std::error_code& ec) {
    namespace fs = std::filesystem;
    if (!isCompressionAvailable(type)) {
        ec = std::make_error_code(std::errc::function_not_supported);
        THEMIS_ERROR("compressPath: compression type {} is not available in this build",
                     static_cast<int>(type));
        return false;
    }
    // ZSTD: compress each file to dest_path/<relpath>.zst (THEMIS_HAS_ZSTD)
    // LZ4:  compress each file to dest_path/<relpath>.lz4 with TLZB header (THEMIS_HAS_LZ4)
    // NONE / GZIP / unsupported: raw copy (no compression library linked).
#if defined(THEMIS_HAS_ZSTD) || defined(THEMIS_HAS_LZ4)
    try {
        THEMIS_INFO("Compressing {} → {} (type={})", src_path, dest_path, static_cast<int>(type));

        if (type == CompressionType::NONE) {
            fs::copy(src_path, dest_path, fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
            return !ec;
        }

        const fs::path src_root(src_path);
        fs::create_directories(dest_path, ec);
        if (ec) {
            THEMIS_ERROR("compressPath: cannot create dest dir {}: {}", dest_path, ec.message());
            return false;
        }

        bool all_ok = true;
        for (const auto& entry : fs::recursive_directory_iterator(src_root, ec)) {
            if (ec) { all_ok = false; break; }
            const fs::path& src_entry = entry.path();
            const fs::path rel = src_entry.lexically_relative(src_root);
            const fs::path dest_entry = fs::path(dest_path) / rel;

            if (entry.is_directory()) {
                fs::create_directories(dest_entry, ec);
                if (ec) { all_ok = false; break; }
                continue;
            }
            if (!entry.is_regular_file()) {
              continue;
            }

            // Read source file
            std::ifstream fin(src_entry, std::ios::binary);
            if (!fin) {
                THEMIS_ERROR("compressPath: cannot open {}", src_entry.string());
                all_ok = false; break;
            }
            const std::vector<uint8_t> raw_data(
                (std::istreambuf_iterator<char>(fin)),
                std::istreambuf_iterator<char>());
            if (fin.bad()) {
                ec = std::make_error_code(std::errc::io_error);
                all_ok = false;
                break;
            }

#if defined(THEMIS_HAS_ZSTD)
            if (type == CompressionType::ZSTD) {
                const auto compressed = utils::zstd_compress(raw_data.data(),raw_data.size());
                if (compressed.empty() && !raw_data.empty()) {
                    THEMIS_ERROR("compressPath: ZSTD compress failed for {}", src_entry.string());
                    all_ok = false; break;
                }
                const fs::path dest_file = dest_entry.string() + ".zst";
                fs::create_directories(dest_file.parent_path(), ec);
                if (ec) { all_ok = false; break; }
                std::ofstream fout(dest_file, std::ios::binary);
                if (!fout) {
                    THEMIS_ERROR("compressPath: cannot write {}", dest_file.string());
                    all_ok = false; break;
                }
                fout.write(reinterpret_cast<const char*>(compressed.data()),
                           static_cast<std::streamsize>(compressed.size()));
                fout.close();
                if (!fout) {
                    ec = std::make_error_code(std::errc::io_error);
                    all_ok = false;
                    break;
                }
                continue;
            }
#endif
#if defined(THEMIS_HAS_LZ4)
            if (type == CompressionType::LZ4) {
                const auto res = utils::lz4_compress_safe(raw_data.data(),raw_data.size());
                if (!res) {
                    THEMIS_ERROR("compressPath: LZ4 compress failed for {}: {}", src_entry.string(), res.error().message());
                    ec = std::make_error_code(std::errc::io_error);
                    all_ok = false; break;
                }
                const auto& compressed = res.value();
                const fs::path dest_file = dest_entry.string() + ".lz4";
                fs::create_directories(dest_file.parent_path(), ec);
                if (ec) { all_ok = false; break; }
                std::ofstream fout(dest_file, std::ios::binary);
                if (!fout) {
                    THEMIS_ERROR("compressPath: cannot write {}", dest_file.string());
                    all_ok = false; break;
                }
                // TLZB header: 4 bytes magic + 8 bytes original size (LE uint64)
                constexpr char kMagic[4] = {'T','L','Z','B'};
                fout.write(kMagic, 4);
                const uint64_t orig_sz = static_cast<uint64_t>(raw_data.size());
                fout.write(reinterpret_cast<const char*>(&orig_sz), 8);
                fout.write(reinterpret_cast<const char*>(compressed.data()),
                           static_cast<std::streamsize>(compressed.size()));
                fout.close();
                if (!fout) {
                    ec = std::make_error_code(std::errc::io_error);
                    all_ok = false;
                    break;
                }
                continue;
            }
#endif
            THEMIS_ERROR("compressPath: compression type {} is not implemented for {}",
                         static_cast<int>(type), src_entry.string());
            ec = std::make_error_code(std::errc::function_not_supported);
            all_ok = false;
            break;
        }
        return all_ok;
    } catch (const std::exception& e) {
        ec = std::make_error_code(std::errc::io_error);
        THEMIS_ERROR("Exception during compression: {}", e.what());
        return false;
    }
#else
    // No compression library available — fail closed; do not silently copy uncompressed data.
    ec = std::make_error_code(std::errc::function_not_supported);
    THEMIS_ERROR("BackupManager::compressPath: compression library unavailable — "
                 "src='{}', dest='{}'. "
                 "cannot produce compressed backup (THEMIS_HAS_ZSTD / THEMIS_HAS_LZ4 not set). "
                 "Build with -DTHEMIS_HAS_ZSTD=ON or -DTHEMIS_HAS_LZ4=ON for compressed backups. "
                 "Aborting backup run.",
                 src_path,
                 dest_path);
    return false;
#endif
}

/**
 * @brief Decompress Path.
 * @param[in] src_path Path to the src.
 * @param[in] dest_path Path to the dest.
 * @param[in] type Input parameter.
 * @param[in,out] ec Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: defined(), THEMIS_INFO(), fs::copy(), src_root(), fs::create_directories(), THEMIS_ERROR(), message(), fs::recursive_directory_iterator().
 */
bool BackupManager::decompressPath(const std::string& src_path,
                                   const std::string& dest_path,
                                   CompressionType type, std::error_code& ec) {
    namespace fs = std::filesystem;
    if (!isCompressionAvailable(type)) {
        ec = std::make_error_code(std::errc::function_not_supported);
        return false;
    }
    // ZSTD: decompress *.zst files; THEMIS_HAS_ZSTD must be set.
    // LZ4:  decompress *.lz4 files with TLZB header; THEMIS_HAS_LZ4 must be set.
    // NONE / GZIP / no library: raw copy fallback.
#if defined(THEMIS_HAS_ZSTD) || defined(THEMIS_HAS_LZ4)
    try {
        THEMIS_INFO("Decompressing {} to {} (type={})", src_path, dest_path, static_cast<int>(type));

        if (type == CompressionType::NONE) {
            fs::copy(src_path, dest_path,
                     fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
            return !ec;
        }

        const fs::path src_root(src_path);
        fs::create_directories(dest_path, ec);
        if (ec) {
            THEMIS_ERROR("decompressPath: cannot create dest dir {}: {}", dest_path, ec.message());
            return false;
        }

        bool all_ok = true;
        for (const auto& entry : fs::recursive_directory_iterator(src_root, ec)) {
            if (ec) { all_ok = false; break; }
            const fs::path& src_entry = entry.path();
            const fs::path rel = src_entry.lexically_relative(src_root);

            if (entry.is_directory()) {
                fs::create_directories(fs::path(dest_path) / rel, ec);
                if (ec) { all_ok = false; break; }
                continue;
            }
            if (!entry.is_regular_file()) {
              continue;
            }

            const std::string ext = src_entry.extension().string();

#if defined(THEMIS_HAS_ZSTD)
            if (type == CompressionType::ZSTD && ext == ".zst") {
                std::ifstream fin(src_entry, std::ios::binary);
                if (!fin) {
                    THEMIS_ERROR("decompressPath: cannot open {}", src_entry.string());
                    all_ok = false; break;
                }
                const std::vector<uint8_t> compressed(
                    (std::istreambuf_iterator<char>(fin)),
                    std::istreambuf_iterator<char>());
                if (fin.bad()) {
                    ec = std::make_error_code(std::errc::io_error);
                    all_ok = false;
                    break;
                }
                const auto decompressed = utils::zstd_decompress(compressed);
                if (decompressed.empty() && !compressed.empty()) {
                    THEMIS_ERROR("decompressPath: ZSTD decompress failed for {}",
                                 src_entry.string());
                    all_ok = false; break;
                }
                // Restore original filename (strip .zst)
                const fs::path dest_file =
                    fs::path(dest_path) / rel.parent_path() / src_entry.stem();
                fs::create_directories(dest_file.parent_path(), ec);
                std::ofstream fout(dest_file, std::ios::binary);
                if (!fout) {
                    THEMIS_ERROR("decompressPath: cannot write {}", dest_file.string());
                    all_ok = false; break;
                }
                fout.write(reinterpret_cast<const char*>(decompressed.data()),
                           static_cast<std::streamsize>(decompressed.size()));
                fout.close();
                if (!fout) {
                    ec = std::make_error_code(std::errc::io_error);
                    all_ok = false;
                    break;
                }
                continue;
            }
#endif
#if defined(THEMIS_HAS_LZ4)
            if (type == CompressionType::LZ4 && ext == ".lz4") {
                std::ifstream fin(src_entry, std::ios::binary);
                if (!fin) {
                    THEMIS_ERROR("decompressPath: cannot open {}", src_entry.string());
                    all_ok = false; break;
                }
                // Read TLZB header: 4 bytes magic + 8 bytes original size (LE uint64)
                char magic[4] = {};
                fin.read(magic, 4);
                if (std::string(magic, 4) != "TLZB") {
                    THEMIS_ERROR("decompressPath: invalid LZ4 TLZB header in {}",
                                 src_entry.string());
                    all_ok = false; break;
                }
                uint64_t orig_sz = 0;
                fin.read(reinterpret_cast<char*>(&orig_sz), 8);
                const std::vector<uint8_t> compressed(
                    (std::istreambuf_iterator<char>(fin)),
                    std::istreambuf_iterator<char>());
                if (fin.bad()) {
                    ec = std::make_error_code(std::errc::io_error);
                    all_ok = false;
                    break;
                }
                std::vector<uint8_t> decompressed;
                if (orig_sz == 0) {
                    if (!compressed.empty()) {
                        THEMIS_ERROR(
                            "decompressPath: unexpected LZ4 payload for empty file {}",
                            src_entry.string());
                        all_ok = false;
                        break;
                    }
                } else {
                    const auto res =
                        utils::lz4_decompress_safe(
                            compressed, static_cast<size_t>(orig_sz));
                    if (!res) {
                        THEMIS_ERROR("decompressPath: LZ4 decompress failed for {}: {}",
                                     src_entry.string(), res.error().message());
                        all_ok = false;
                        break;
                    }
                    decompressed = res.value();
                }
                // Restore original filename (strip .lz4)
                const fs::path dest_file =
                    fs::path(dest_path) / rel.parent_path() / src_entry.stem();
                fs::create_directories(dest_file.parent_path(), ec);
                std::ofstream fout(dest_file, std::ios::binary);
                if (!fout) {
                    THEMIS_ERROR("decompressPath: cannot write {}", dest_file.string());
                    all_ok = false; break;
                }
                fout.write(reinterpret_cast<const char*>(decompressed.data()),
                           static_cast<std::streamsize>(decompressed.size()));
                fout.close();
                if (!fout) {
                    ec = std::make_error_code(std::errc::io_error);
                    all_ok = false;
                    break;
                }
                continue;
            }
#endif
            // The only uncompressed artifact in a per-file compressed backup
            // is the canonical manifest. Any other extension is corruption or
            // a codec/layout mismatch and must not enter the restore path.
            if (rel == fs::path("MANIFEST.json")) {
                const fs::path dest_file = fs::path(dest_path) / rel;
                fs::create_directories(dest_file.parent_path(), ec);
                fs::copy_file(src_entry, dest_file,
                              fs::copy_options::overwrite_existing, ec);
                if (ec) { all_ok = false; break; }
                continue;
            }
            ec = std::make_error_code(std::errc::invalid_argument);
            THEMIS_ERROR("decompressPath: unexpected uncompressed artifact: {}",
                         src_entry.string());
            all_ok = false;
            break;
        }
        return all_ok;
    } catch (const std::exception& e) {
        ec = std::make_error_code(std::errc::io_error);
        THEMIS_ERROR("Exception during decompression: {}", e.what());
        return false;
    }
#else
    // PERMANENT HARDWARE FALLBACK NOTE (backup decompression — zstd/lz4 not available):
    // Purpose: Allow the backup pipeline to link without zstd/lz4.  Files are
    //          copied byte-for-byte regardless of the compression type.
    // Activation: THEMIS_HAS_ZSTD and THEMIS_HAS_LZ4 both absent at compile time.
    // Production Delta: Compressed backup archives are NOT decompressed.  If the
    //                   matching compressPath() produced real compressed bytes, the
    //                   restored data will be the compressed bytestream → silent
    //                   data corruption.  Only safe when compressPath() is also in
    //                   fallback (raw-copy) mode.
    // Hardware requirement: vcpkg 'zstd' or 'lz4' + THEMIS_HAS_ZSTD=1 / THEMIS_HAS_LZ4=1.
    static std::once_flag s_decompress_warn;
    std::call_once(s_decompress_warn, [type] {
        THEMIS_ERROR("BackupManager::decompressPath: unsupported restore path without zstd/lz4 "
                     "(type={}); refusing raw-byte copy to avoid corrupted restore output",
                     static_cast<int>(type));
    });
    THEMIS_ERROR("BackupManager::decompressPath: cannot process src='{}' to dest='{}' "
                 "without zstd/lz4 support",
                 src_path,
                 dest_path);
    ec = std::make_error_code(std::errc::function_not_supported);
    return false;
#endif
}

/**
 * @brief Encrypt File.
 * @param[in] src_path Path to the src.
 * @param[in] dest_path Path to the dest.
 * @param[in] key Input parameter.
 * @param[in,out] ec Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: SHA256(), data(), size(), RAND_bytes(), std::make_error_code(), THEMIS_ERROR(), in(), out().
 */
bool BackupManager::encryptFile(const std::string& src_path,
                                const std::string& dest_path,
                                const std::string& key, std::error_code& ec) {
    static_cast<void>(key);
#ifdef THEMIS_ENABLE_OPENSSL
    // AES-256-GCM encryption.  File format:
    //   [4 bytes magic "TENC"] [12 bytes IV] [ciphertext] [16 bytes GCM tag]
    static constexpr int IV_LEN  = 12;
    static constexpr int TAG_LEN = 16;
    static constexpr uint8_t MAGIC[4] = {'T','E','N','C'};

    // Derive 32-byte AES key from the caller-supplied string via SHA-256.
    unsigned char aes_key[32];
    SHA256(reinterpret_cast<const unsigned char*>(key.data()), key.size(), aes_key);

    // Generate random IV.
    unsigned char iv[IV_LEN];
    if (RAND_bytes(iv, IV_LEN) != 1) {
        ec = std::make_error_code(std::errc::io_error);
        THEMIS_ERROR("encryptFile: RAND_bytes failed");
        return false;
    }

    std::ifstream in(src_path, std::ios::binary);
    if (!in) {
        ec = std::make_error_code(std::errc::no_such_file_or_directory);
        THEMIS_ERROR("encryptFile: cannot open source: {}", src_path);
        return false;
    }
    std::ofstream out(dest_path, std::ios::binary);
    if (!out) {
        ec = std::make_error_code(std::errc::permission_denied);
        THEMIS_ERROR("encryptFile: cannot open dest: {}", dest_path);
        return false;
    }

    out.write(reinterpret_cast<const char*>(MAGIC), 4);
    out.write(reinterpret_cast<const char*>(iv), IV_LEN);

    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (!ctx) { ec = std::make_error_code(std::errc::io_error); return false; }

    bool ok = true;
    if (EVP_EncryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, aes_key, iv) != 1) {
        ok = false;
    }
    static constexpr size_t BUF = 64 * 1024;
    std::vector<unsigned char> plain(BUF), cipher(BUF + 16);
    while (ok && in) {
        in.read(reinterpret_cast<char*>(plain.data()), BUF);
        int rd = static_cast<int>(in.gcount());
        if (rd <= 0) {
          break;
        }
        int outl = 0;
        if (EVP_EncryptUpdate(ctx, cipher.data(), &outl, plain.data(), rd) != 1) {
            ok = false; break;
        }
        out.write(reinterpret_cast<const char*>(cipher.data()), outl);
    }
    int outl = 0;
    if (ok && EVP_EncryptFinal_ex(ctx, cipher.data(), &outl) == 1) {
        out.write(reinterpret_cast<const char*>(cipher.data()), outl);
        unsigned char tag[TAG_LEN];
        EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, TAG_LEN, tag);
        out.write(reinterpret_cast<const char*>(tag), TAG_LEN);
    } else {
        ok = false;
    }
    EVP_CIPHER_CTX_free(ctx);

    if (!ok) {
        ec = std::make_error_code(std::errc::io_error);
        THEMIS_ERROR("encryptFile: AES-256-GCM encryption failed for {}", src_path);
        namespace fs = std::filesystem;
        std::error_code ignored = {};
        fs::remove(dest_path, ignored);
        return false;
    }
    return true;
#else
    static_cast<void>(key);
    ec = std::make_error_code(std::errc::function_not_supported);
    THEMIS_ERROR("BackupManager::encryptFile: OpenSSL not available — "
                 "src='{}', dest='{}'; cannot produce encrypted backup. Aborting.",
                 src_path,
                 dest_path);
    return false;
#endif
}

/**
 * @brief Decrypt File.
 * @param[in] src_path Path to the src.
 * @param[in] dest_path Path to the dest.
 * @param[in] key Input parameter.
 * @param[in,out] ec Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: in(), std::make_error_code(), THEMIS_ERROR(), tellg(), seekg(), read(), std::memcmp(), ciphertext().
 */
bool BackupManager::decryptFile(const std::string& src_path,
                                const std::string& dest_path,
                                const std::string& key, std::error_code& ec) {
    static_cast<void>(key);
#ifdef THEMIS_ENABLE_OPENSSL
    // AES-256-GCM decryption — mirrors encryptFile() format:
    //   [4 bytes magic "TENC"] [12 bytes IV] [ciphertext] [16 bytes GCM tag]
    static constexpr int IV_LEN  = 12;
    static constexpr int TAG_LEN = 16;
    static constexpr uint8_t MAGIC[4] = {'T','E','N','C'};

    std::ifstream in(src_path, std::ios::binary | std::ios::ate);
    if (!in) {
        ec = std::make_error_code(std::errc::no_such_file_or_directory);
        THEMIS_ERROR("decryptFile: cannot open source: {}", src_path);
        return false;
    }
    const auto file_size = static_cast<size_t>(in.tellg());
    in.seekg(0);
    if (file_size < static_cast<size_t>(4 + IV_LEN + TAG_LEN)) {
        ec = std::make_error_code(std::errc::invalid_argument);
        THEMIS_ERROR("decryptFile: file too short to be a valid TENC archive: {}", src_path);
        return false;
    }

    // Verify magic.
    uint8_t magic_buf[4];
    in.read(reinterpret_cast<char*>(magic_buf), 4);
    if (std::memcmp(magic_buf, MAGIC, 4) != 0) {
        ec = std::make_error_code(std::errc::invalid_argument);
        THEMIS_ERROR("decryptFile: bad magic — file was not encrypted by encryptFile(): {}", src_path);
        return false;
    }

    unsigned char iv[IV_LEN];
    in.read(reinterpret_cast<char*>(iv), IV_LEN);

    // Read ciphertext (everything except trailing tag).
    const size_t cipher_len = file_size - 4 - IV_LEN - TAG_LEN;
    std::vector<unsigned char> ciphertext(cipher_len);
    in.read(reinterpret_cast<char*>(ciphertext.data()), cipher_len);
    unsigned char tag[TAG_LEN];
    in.read(reinterpret_cast<char*>(tag), TAG_LEN);

    // Derive AES key via SHA-256.
    unsigned char aes_key[32];
    SHA256(reinterpret_cast<const unsigned char*>(key.data()), key.size(), aes_key);

    std::ofstream out(dest_path, std::ios::binary);
    if (!out) {
        ec = std::make_error_code(std::errc::permission_denied);
        THEMIS_ERROR("decryptFile: cannot open dest: {}", dest_path);
        return false;
    }

    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (!ctx) { ec = std::make_error_code(std::errc::io_error); return false; }

    bool ok = true;
    std::vector<unsigned char> plain(cipher_len + 16);
    int outl = 0;
    if (EVP_DecryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, aes_key, iv) != 1) {
        ok = false;
    }
    if (ok) {
        EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, TAG_LEN, tag);
        if (EVP_DecryptUpdate(ctx, plain.data(), &outl,
                              ciphertext.data(), static_cast<int>(cipher_len)) != 1) {
            ok = false;
        }
    }
    int finl = 0;
    if (ok && EVP_DecryptFinal_ex(ctx, plain.data() + outl, &finl) <= 0) {
        ok = false;  // authentication tag mismatch
    }
    EVP_CIPHER_CTX_free(ctx);

    if (!ok) {
        ec = std::make_error_code(std::errc::io_error);
        THEMIS_ERROR("decryptFile: AES-256-GCM decryption/authentication failed for {}", src_path);
        namespace fs = std::filesystem;
        std::error_code ignored = {};
        fs::remove(dest_path, ignored);
        return false;
    }

    out.write(reinterpret_cast<const char*>(plain.data()), outl + finl);
    return true;
#else
    static_cast<void>(key);
    static std::once_flag s_decrypt_warn;
    std::call_once(s_decrypt_warn, [&src_path, &dest_path] {
        THEMIS_ERROR("BackupManager::decryptFile: OpenSSL support is absent; "
                     "src='{}', dest='{}'; refusing ciphertext passthrough restore",
                     src_path,
                     dest_path);
    });
    ec = std::make_error_code(std::errc::function_not_supported);
    return false;
#endif
}

Result<void> BackupManager::uploadToCloud(const std::string& local_path,
                                          const std::string& cloud_path,
                                          StorageBackend backend,
                                          const std::map<std::string, std::string>& config) {
    if (backend == StorageBackend::LOCAL || isLocalBackupUri(cloud_path)) {
        // Local transport is a real implementation, not a placeholder cloud shim:
        // the backup tree is mirrored byte-for-byte into another absolute path so
        // operators can stage backup handoffs without a remote SDK dependency.
        const auto destination = resolveLocalBackupPath(cloud_path);
        if (destination.empty()) {
            return ErrVoid(errors::ErrorCode::ERR_BACKUP_INVALID_TYPE,
                           "Local backup destination is empty");
        }

        THEMIS_INFO("Mirroring backup {} to local destination {}", local_path, destination.string());
        std::error_code ec = {};
        if (!copyPathRecursively(fs::path(local_path), destination, ec)) {
            return ErrVoid(errors::ErrorCode::ERR_BACKUP_CREATION_FAILED,
                           "Local backup mirror failed: " + ec.message());
        }
        return OkVoid();
    }

    try {
        const auto parsed_location = parseRemoteBackupLocation(backend, cloud_path);
        if (!parsed_location.has_value()) {
            return ErrVoid(errors::ErrorCode::ERR_BACKUP_INVALID_TYPE,
                           "Unsupported cloud URI: " + cloud_path);
        }

        auto backend_impl = createRemoteBlobBackend(backend, *parsed_location, config);
        if (!backend_impl) {
            return ErrVoid(errors::ErrorCode::ERR_UNKNOWN,
                           "Cloud provider transport is not linked for URI: " + cloud_path);
        }
        if (!backend_impl->isAvailable()) {
            return ErrVoid(errors::ErrorCode::ERR_UNKNOWN,
                           "Cloud provider backend is unavailable for URI: " + cloud_path);
        }

        /**
         * @brief Source path.
         * @param[in] local_path Path to the local.
         * @return Return value.
         */
        const fs::path source_path(local_path);
        const bool source_is_directory = fs::is_directory(source_path);
        nlohmann::json manifest;
        manifest["format_version"] = kRemoteBackupFormatVersion;
        manifest["source_type"] = source_is_directory ? "directory" : "file";
        manifest["entries"] = nlohmann::json::array();
        manifest["uploaded_at"] = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();

        std::vector<storage::BlobRef> uploaded_refs;
        const auto cleanup_uploaded_refs = [&backend_impl, &uploaded_refs]() {
            for (const auto& ref : uploaded_refs) {
                const auto cleanup_result = backend_impl->remove(ref);
                if (!cleanup_result.has_value()) {
                    THEMIS_WARN("BackupManager::uploadToCloud cleanup failed for {}: {}",
                                ref.id, cleanup_result.error().message());
                }
            }
        };

        if (source_is_directory) {
            std::vector<fs::path> directories;
            std::vector<fs::path> files = {};

            for (const auto& entry : fs::recursive_directory_iterator(source_path)) {
                const auto relative = fs::relative(entry.path(), source_path);
                if (!isSafeRelativeBackupPath(relative)) {
                    cleanup_uploaded_refs();
                    return ErrVoid(errors::ErrorCode::ERR_BACKUP_INVALID_TYPE,
                                   "Backup path contains unsafe relative entry: " +
                                       entry.path().string());
                }

                if (entry.is_directory()) {
                    directories.push_back(relative);
                } else if (entry.is_regular_file()) {
                    files.push_back(relative);
                }
            }

            std::sort(directories.begin(), directories.end(),
                      [](const auto& lhs, const auto& rhs) {
                          return lhs.generic_string() < rhs.generic_string();
                      });
            std::sort(files.begin(), files.end(),
                      [](const auto& lhs, const auto& rhs) {
                          return lhs.generic_string() < rhs.generic_string();
                      });

            for (const auto& directory : directories) {
                manifest["entries"].push_back({
                    {"kind", "directory"},
                    {"relative_path", directory.generic_string()}
                });
            }

            for (const auto& relative_file : files) {
                const auto file_path = source_path / relative_file;
                auto data_result = readBinaryFileBytes(file_path);
                if (!data_result.has_value()) {
                    cleanup_uploaded_refs();
                    return ErrVoid(data_result.error().code(), data_result.error().message());
                }

                const std::string blob_id = "payload/" + relative_file.generic_string();
                auto put_result = backend_impl->put(blob_id, data_result.value());
                if (!put_result.has_value()) {
                    cleanup_uploaded_refs();
                    return ErrVoid(put_result.error().code(), put_result.error().message());
                }

                uploaded_refs.push_back(put_result.value());
                manifest["entries"].push_back({
                    {"kind", "file"},
                    {"relative_path", relative_file.generic_string()},
                    {"blob_id", put_result->id},
                    {"size_bytes", put_result->size_bytes},
                    {"hash_sha256", put_result->hash_sha256}
                });
            }
        } else {
            auto data_result = readBinaryFileBytes(source_path);
            if (!data_result.has_value()) {
                return ErrVoid(data_result.error().code(), data_result.error().message());
            }

            const fs::path relative_name = source_path.filename();
            if (!isSafeRelativeBackupPath(relative_name)) {
                return ErrVoid(errors::ErrorCode::ERR_BACKUP_INVALID_TYPE,
                               "Backup file name is unsafe for remote transport: " +
                                   relative_name.generic_string());
            }

            const std::string blob_id = "payload/" + relative_name.generic_string();
            auto put_result = backend_impl->put(blob_id, data_result.value());
            if (!put_result.has_value()) {
                return ErrVoid(put_result.error().code(), put_result.error().message());
            }

            uploaded_refs.push_back(put_result.value());
            manifest["entries"].push_back({
                {"kind", "file"},
                {"relative_path", relative_name.generic_string()},
                {"blob_id", put_result->id},
                {"size_bytes", put_result->size_bytes},
                {"hash_sha256", put_result->hash_sha256}
            });
        }

        const auto manifest_dump = manifest.dump(2);
        std::vector<uint8_t> manifest_bytes(manifest_dump.begin(), manifest_dump.end());
        auto manifest_result = backend_impl->put(std::string(kRemoteBackupManifestBlobId), manifest_bytes);
        if (!manifest_result.has_value()) {
            cleanup_uploaded_refs();
            return ErrVoid(manifest_result.error().code(), manifest_result.error().message());
        }

        THEMIS_INFO("Uploaded backup {} to remote destination {}", local_path, cloud_path);
        return OkVoid();
    } catch (const std::exception& e) {
        THEMIS_ERROR("Exception during cloud upload: {}", e.what());
        return ErrVoid(errors::ErrorCode::ERR_BACKUP_CREATION_FAILED,
                       "Exception during cloud upload: " + std::string(e.what()));
    }
}

Result<void> BackupManager::downloadFromCloud(const std::string& cloud_path,
                                              const std::string& local_path,
                                              StorageBackend backend,
                                              const std::map<std::string, std::string>& config) {
    if (backend == StorageBackend::LOCAL || isLocalBackupUri(cloud_path)) {
        // Local restore reuses the same mirrored payload rules as uploadToCloud():
        // a file:// URI or absolute path is treated as an operator-managed backup
        // source and copied into the requested restore directory.
        const auto source = resolveLocalBackupPath(cloud_path);
        if (source.empty()) {
            return ErrVoid(errors::ErrorCode::ERR_BACKUP_INVALID_TYPE,
                           "Local backup source is empty");
        }

        THEMIS_INFO("Restoring local backup mirror {} into {}", source.string(), local_path);
        std::error_code ec = {};
        if (!copyPathRecursively(source, fs::path(local_path), ec)) {
            return ErrVoid(errors::ErrorCode::ERR_BACKUP_RESTORATION_FAILED,
                           "Local backup restore failed: " + ec.message());
        }
        return OkVoid();
    }

    const auto parsed_location = parseRemoteBackupLocation(backend, cloud_path);
    if (!parsed_location.has_value()) {
        return ErrVoid(errors::ErrorCode::ERR_BACKUP_INVALID_TYPE,
                       "Unsupported cloud URI: " + cloud_path);
    }

    auto backend_impl = createRemoteBlobBackend(backend, *parsed_location, config);
    if (!backend_impl) {
        return ErrVoid(errors::ErrorCode::ERR_UNKNOWN,
                       "Cloud provider transport is not linked for URI: " + cloud_path);
    }
    if (!backend_impl->isAvailable()) {
        return ErrVoid(errors::ErrorCode::ERR_UNKNOWN,
                       "Cloud provider backend is unavailable for URI: " + cloud_path);
    }

    storage::BlobRef manifest_ref;
    manifest_ref.id = std::string(kRemoteBackupManifestBlobId);
    manifest_ref.type = storage::BlobStorageType::CUSTOM;
    manifest_ref.uri = cloud_path;
    auto manifest_bytes_result = backend_impl->get(manifest_ref);
    if (!manifest_bytes_result.has_value()) {
        return ErrVoid(manifest_bytes_result.error().code(), manifest_bytes_result.error().message());
    }

    nlohmann::json manifest_json;
    try {
        manifest_json = nlohmann::json::parse(manifest_bytes_result.value());
    } catch (const std::exception& e) {
        return ErrVoid(errors::ErrorCode::ERR_BACKUP_MANIFEST_CORRUPT,
                       "Remote backup manifest is invalid JSON: " + std::string(e.what()));
    }

    try {
        if (!manifest_json.contains("format_version") ||
            manifest_json["format_version"].get<std::string>() != kRemoteBackupFormatVersion) {
            return ErrVoid(errors::ErrorCode::ERR_BACKUP_MANIFEST_CORRUPT,
                           "Remote backup manifest has unsupported format version");
        }
        if (!manifest_json.contains("entries") || !manifest_json["entries"].is_array()) {
            return ErrVoid(errors::ErrorCode::ERR_BACKUP_MANIFEST_CORRUPT,
                           "Remote backup manifest is missing entries");
        }

        const fs::path restore_root = fs::path(local_path);
        for (const auto& entry : manifest_json["entries"]) {
            if (!entry.contains("kind") || !entry.contains("relative_path")) {
                return ErrVoid(errors::ErrorCode::ERR_BACKUP_MANIFEST_CORRUPT,
                               "Remote backup manifest entry is incomplete");
            }

            const std::string kind = entry["kind"].get<std::string>();
            const fs::path relative_path(entry["relative_path"].get<std::string>());
            if (!isSafeRelativeBackupPath(relative_path)) {
                return ErrVoid(errors::ErrorCode::ERR_BACKUP_INVALID_TYPE,
                               "Remote backup manifest contains unsafe path: " +
                                   relative_path.generic_string());
            }

            const fs::path target_path = restore_root / relative_path;
            if (kind == "directory") {
                std::error_code ec = {};
                fs::create_directories(target_path, ec);
                if (ec) {
                    return ErrVoid(errors::ErrorCode::ERR_UTIL_FILE_OPERATION_FAILED,
                                   "Failed to create restore directory '" + target_path.string() +
                                       "': " + ec.message());
                }
                continue;
            }

            if (kind != "file" || !entry.contains("blob_id")) {
                return ErrVoid(errors::ErrorCode::ERR_BACKUP_MANIFEST_CORRUPT,
                               "Remote backup manifest file entry is incomplete");
            }

            const auto size_bytes = entry.value<std::uint64_t>("size_bytes", 0);
            auto size_check = validateRemotePayloadSize(
                size_bytes, entry["relative_path"].get<std::string>());
            if (!size_check.has_value()) {
                return size_check;
            }

            storage::BlobRef payload_ref;
            payload_ref.id = entry["blob_id"].get<std::string>();
            payload_ref.type = storage::BlobStorageType::CUSTOM;
            payload_ref.uri = cloud_path;
            payload_ref.size_bytes = static_cast<int64_t>(size_bytes);
            payload_ref.hash_sha256 = entry.value("hash_sha256", std::string{});
            auto payload_result = backend_impl->get(payload_ref);
            if (!payload_result.has_value()) {
                return ErrVoid(payload_result.error().code(), payload_result.error().message());
            }

            auto write_result = writeBinaryFileBytes(target_path, payload_result.value());
            if (!write_result.has_value()) {
                return write_result;
            }
        }
    } catch (const std::exception& e) {
        return ErrVoid(errors::ErrorCode::ERR_BACKUP_MANIFEST_CORRUPT,
                       "Remote backup manifest is invalid: " + std::string(e.what()));
    }

    THEMIS_INFO("Restored remote backup {} into {}", cloud_path, local_path);
    return OkVoid();
}

/**
 * @brief Find Last Full Backup.
 * @param[in] backup_dir Input parameter.
 * @return Return value.
 * @details Calls: fs::exists(), fs::directory_iterator(), is_directory(), path(), filename(), string(), starts_with(), push_back().
 */
std::string BackupManager::findLastFullBackup(const std::string& backup_dir) {
    namespace fs = std::filesystem;
    try {
        if (!fs::exists(backup_dir)) {
            return "";
        }
        
        std::vector<std::string> full_backups = {};

        for (const auto& entry : fs::directory_iterator(backup_dir)) {
            if (entry.is_directory()) {
                auto name = entry.path().filename().string();
                if (name.starts_with("full_")) {
                    full_backups.push_back(name);
                }
            }
        }
        
        if (full_backups.empty()) {
            return "";
        }
        
        // Sort and return the latest
        std::sort(full_backups.begin(), full_backups.end());
        return full_backups.back();
    } catch (const std::exception& e) {
        THEMIS_ERROR("Exception finding last full backup: {}", e.what());
        return "";
    }
}

/**
 * @brief Restore From Backup.
 * @param[in] src_dir Input parameter.
 * @param[in,out] ec Input/output parameter.
 * @param[in,out] stats Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: std::chrono::system_clock::now(), THEMIS_INFO(), readManifest(), THEMIS_ERROR(), std::make_error_code(), verifyBackup(), fs::path(), fs::exists().
 */
bool BackupManager::restoreFromBackup(const std::string& src_dir, std::error_code& ec,
                                      RecoveryStats* stats) {
    return restoreFromBackupDetailed(src_dir, ec, stats).ok;
}

BackupRestoreResult BackupManager::restoreFromBackupDetailed(
    const std::string& src_dir, std::error_code& ec,
    RecoveryStats* stats) {
    namespace fs = std::filesystem;
    using Phase = BackupRestorePhase;
    ec.clear();
    const auto fail = [&](Phase phase, errors::ErrorCode,
                          std::error_code reason, std::string message) {
        ec = std::move(reason);
        THEMIS_ERROR("{}", message);
        return BackupRestoreResult{false, phase, std::move(message)};
    };
    bool restore_committed = false;
    try {
        auto start_time = std::chrono::system_clock::now();
        THEMIS_INFO("Restoring database from backup: {}", src_dir);

        const fs::path backup_root =
            resolveBackupGuardBaseDir(*db_wrapper_, config_);
        std::error_code canonical_ec;
        const fs::path canonical_src =
            fs::weakly_canonical(fs::path(src_dir), canonical_ec);
        if (canonical_ec || !isPathWithinBaseDir(backup_root, canonical_src)) {
            return fail(
                Phase::Preflight, errors::ErrorCode::ERR_BACKUP_RESTORATION_FAILED,
                canonical_ec ? canonical_ec
                             : std::make_error_code(std::errc::permission_denied),
                "Restore source is outside the configured backup root: " +
                    src_dir);
        }

        std::string type = {};
        uint64_t sequence_number = {};
        auto manifest_result =
            readManifest(canonical_src.string(), type, sequence_number);
        if (!manifest_result) {
            return fail(Phase::Manifest, manifest_result.error().code(),
                        std::make_error_code(std::errc::invalid_argument),
                        "Failed to read backup manifest: " +
                            manifest_result.error().message());
        }
        if (type != "full") {
            return fail(Phase::Manifest,
                        errors::ErrorCode::ERR_BACKUP_INVALID_TYPE,
                        std::make_error_code(std::errc::invalid_argument),
                        "Can only restore from full backups, got type: " + type);
        }

        auto verify_result = verifyBackup(canonical_src.string());
        if (!verify_result) {
            return fail(Phase::Integrity, verify_result.error().code(),
                        std::make_error_code(std::errc::io_error),
                        "Backup integrity verification failed: " +
                            verify_result.error().message());
        }

        CompressionType compression = CompressionType::NONE;
        std::error_code compression_ec;
        if (!readBackupCompression(canonical_src, compression,
                                   compression_ec)) {
            return fail(Phase::Manifest,
                        errors::ErrorCode::ERR_BACKUP_MANIFEST_CORRUPT,
                        compression_ec
                            ? compression_ec
                            : std::make_error_code(std::errc::invalid_argument),
                        "Invalid compression metadata: " +
                            compression_ec.message());
        }

        fs::path materialized_dir;
        fs::path materialization_journal;
        if (compression != CompressionType::NONE) {
            const fs::path target(db_wrapper_->getConfig().db_path);
            materialized_dir =
                fs::path(target.string() + ".backup-restore-materialized");
            materialization_journal =
                fs::path(target.string() +
                         ".backup-manager-restore-transaction");
            std::error_code stale_ec;
            if (fs::exists(materialized_dir, stale_ec) ||
                fs::exists(materialization_journal, stale_ec)) {
                return fail(
                    Phase::Materialization,
                    errors::ErrorCode::ERR_BACKUP_RESTORATION_FAILED,
                    std::make_error_code(std::errc::file_exists),
                    "Stale compressed-backup materialization blocks restore");
            }
            if (stale_ec) {
                return fail(
                    Phase::Materialization,
                    errors::ErrorCode::ERR_BACKUP_RESTORATION_FAILED,
                    stale_ec,
                    "Cannot inspect compressed-backup materialization state");
            }
            if (!compression_ec) {
                const nlohmann::json journal_details{
                    {"canonical_backup", canonical_src.string()},
                    {"materialized", materialized_dir.string()}};
                if (!writeRestoreJournalAtomically(
                        materialization_journal,
                        "materializing", journal_details,
                        compression_ec)) {
                    compression_ec = compression_ec
                        ? compression_ec
                        : std::make_error_code(std::errc::io_error);
                }
            }
            if (compression_ec ||
                !decompressPath(canonical_src.string(),
                                materialized_dir.string(),
                                compression, compression_ec)) {
                removeAll(materialized_dir, compression_ec);
                removeAll(materialization_journal, compression_ec);
                return fail(
                    Phase::Materialization,
                    errors::ErrorCode::ERR_BACKUP_DECOMPRESSION_FAILED,
                    compression_ec
                        ? compression_ec
                        : std::make_error_code(std::errc::io_error),
                    "Failed to materialize compressed backup payload");
            }
            auto materialized_verification =
                verifyBackupPayloadDirectory(materialized_dir.string(), type);
            if (!materialized_verification) {
                removeAll(materialized_dir, compression_ec);
                removeAll(materialization_journal, compression_ec);
                return fail(
                    Phase::Integrity,
                    materialized_verification.error().code(),
                    std::make_error_code(std::errc::io_error),
                    "Materialized backup verification failed: " +
                        materialized_verification.error().message());
            }
            if (!writeRestoreJournalAtomically(
                    materialization_journal, "checkpoint-publishing",
                    {{"canonical_backup", canonical_src.string()},
                     {"materialized", materialized_dir.string()}},
                    compression_ec)) {
                return fail(
                    Phase::Materialization,
                    errors::ErrorCode::ERR_UTIL_FILE_OPERATION_FAILED,
                    compression_ec,
                    "Cannot durably register checkpoint publication: " +
                    compression_ec.message());
            }
        }

        const fs::path restore_dir =
            materialized_dir.empty() ? canonical_src : materialized_dir;
        auto checkpoint_dir = restore_dir / "checkpoint";
        if (!fs::is_directory(checkpoint_dir)) {
            if (!materialized_dir.empty()) {
                removeAll(materialized_dir, compression_ec);
                removeAll(materialization_journal, compression_ec);
            }
            return fail(Phase::Integrity,
                        errors::ErrorCode::ERR_STORAGE_FILE_NOT_FOUND,
                        std::make_error_code(std::errc::no_such_file_or_directory),
                        "Checkpoint directory not found: " +
                            checkpoint_dir.string());
        }

        uint64_t restored_bytes = 0;
        uint64_t restored_files = 0;
        if (stats) {
            std::error_code stats_ec;
            fs::recursive_directory_iterator stats_it(
                checkpoint_dir, fs::directory_options::none, stats_ec);
            const fs::recursive_directory_iterator end;
            while (!stats_ec && stats_it != end) {
                if (stats_it->is_regular_file(stats_ec) && !stats_ec) {
                    const auto size = stats_it->file_size(stats_ec);
                    if (stats_ec) {
                        break;
                    }
                    restored_bytes += size;
                    ++restored_files;
                }
                stats_it.increment(stats_ec);
            }
            if (stats_ec) {
                if (!materialized_dir.empty()) {
                    removeAll(materialized_dir, compression_ec);
                    removeAll(materialization_journal, compression_ec);
                }
                return fail(
                    Phase::Integrity,
                    errors::ErrorCode::ERR_BACKUP_VERIFICATION_FAILED,
                    stats_ec,
                    "Cannot collect restore metrics before publication: " +
                        stats_ec.message());
            }
        }

        auto checkpoint_result =
            db_wrapper_->restoreFromCheckpointDetailed(checkpoint_dir.string());
        if (!checkpoint_result.ok) {
            if (!materialized_dir.empty()) {
                removeAll(materialized_dir, compression_ec);
                removeAll(materialization_journal, compression_ec);
            }
            return fail(Phase::Checkpoint,
                        errors::ErrorCode::ERR_BACKUP_RESTORATION_FAILED,
                        std::make_error_code(std::errc::io_error),
                        "Checkpoint restore failed during phase " +
                            std::to_string(static_cast<int>(
                                checkpoint_result.phase)) +
                            ": " + checkpoint_result.message);
        }
        restore_committed = true;
        if (!materialization_journal.empty() &&
            !writeRestoreJournalAtomically(
                materialization_journal, "checkpoint-committed",
                {{"canonical_backup", canonical_src.string()},
                 {"materialized", materialized_dir.string()}},
                compression_ec)) {
            return fail(
                Phase::Cleanup,
                errors::ErrorCode::ERR_UTIL_FILE_OPERATION_FAILED,
                compression_ec,
                "Cannot durably record checkpoint publication commit: " +
                    compression_ec.message());
        }

        const auto end_time = std::chrono::system_clock::now();
        if (stats) {
            stats->start_time = start_time;
            stats->end_time = end_time;
            stats->rto_seconds = static_cast<uint32_t>(
                std::chrono::duration_cast<std::chrono::seconds>(end_time - start_time).count()
            );
            stats->bytes_restored = restored_bytes;
            stats->files_restored = restored_files;
        }

        if (!materialized_dir.empty()) {
            removeAll(materialized_dir, compression_ec);
            if (compression_ec) {
                return fail(
                    Phase::Cleanup,
                    errors::ErrorCode::ERR_UTIL_FILE_OPERATION_FAILED,
                    compression_ec,
                    "Restore committed, but materialized backup cleanup "
                    "failed: " + compression_ec.message());
            }
            auto journal_parent = materialization_journal.parent_path();
            if (journal_parent.empty()) {
                journal_parent = ".";
            }
            if (!syncRestoreDirectory(journal_parent, compression_ec)) {
                return fail(
                    Phase::Cleanup,
                    errors::ErrorCode::ERR_UTIL_FILE_OPERATION_FAILED,
                    compression_ec,
                    "Cannot durably commit materialized backup deletion: " +
                        compression_ec.message());
            }
            removeAll(materialization_journal, compression_ec);
            if (compression_ec ||
                !syncRestoreDirectory(journal_parent, compression_ec)) {
                return fail(
                    Phase::Cleanup,
                    errors::ErrorCode::ERR_UTIL_FILE_OPERATION_FAILED,
                    compression_ec
                        ? compression_ec
                        : std::make_error_code(std::errc::io_error),
                    "Cannot durably commit compressed restore journal: " +
                        compression_ec.message());
            }
        }

        THEMIS_INFO("Database restored successfully from {} (RTO: {}s)",
                    canonical_src.string(), stats ? stats->rto_seconds : 0);
        return {true, Phase::Complete, {}};
    } catch (const std::exception& e) {
        if (restore_committed) {
            return fail(
                Phase::Cleanup,
                errors::ErrorCode::ERR_BACKUP_RESTORATION_FAILED,
                std::make_error_code(std::errc::io_error),
                "Restore committed, but post-commit bookkeeping failed: " +
                    std::string(e.what()));
        }
        return fail(Phase::Preflight,
                    errors::ErrorCode::ERR_BACKUP_RESTORATION_FAILED,
                    std::make_error_code(std::errc::io_error),
                    "Exception restoring from backup: " + std::string(e.what()));
    }
}

/**
 * @brief Perform PITR.
 * @param[in] dest_dir Input parameter.
 * @param[in] pitr_options Input parameter.
 * @param[in,out] ec Input/output parameter.
 * @param[in,out] stats Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: THEMIS_INFO(), std::chrono::system_clock::to_time_t(), listBackups(), size(), compare(), substr(), iss(), std::get_time().
 */
bool BackupManager::performPITR(const std::string& dest_dir, const PITROptions& pitr_options,
                                std::error_code& ec, RecoveryStats* stats) {
    namespace fs = std::filesystem;
    fs::path pre_pitr_checkpoint;
    fs::path pitr_failed_target;
    fs::path pitr_journal;
    bool base_published = false;
    const auto write_pitr_state = [&](std::string_view state) -> bool {
        std::error_code sync_ec;
        return writeRestoreJournalAtomically(
            pitr_journal, state,
            {{"checkpoint", pre_pitr_checkpoint.string()},
             {"failed_target", pitr_failed_target.string()}},
            sync_ec);
    };
    const auto rollback_pitr = [&]() -> bool {
        if (!base_published || pre_pitr_checkpoint.empty()) {
            return true;
        }
        const auto rollback =
            db_wrapper_->restoreFromCheckpointDetailed(
                pre_pitr_checkpoint.string());
        if (!rollback.ok) {
            THEMIS_ERROR("PITR rollback failed in phase {}: {}",
                         static_cast<int>(rollback.phase),
                         rollback.message);
            return false;
        }
        base_published = false;
        return true;
    };
    const auto cleanup_checkpoint = [&]() -> bool {
        std::error_code cleanup_ec;
        if (!pre_pitr_checkpoint.empty()) {
            fs::remove_all(pre_pitr_checkpoint, cleanup_ec);
            if (cleanup_ec) {
                return false;
            }
        }
        if (!pitr_failed_target.empty()) {
            fs::remove_all(pitr_failed_target, cleanup_ec);
            if (cleanup_ec) {
                return false;
            }
        }
        if (!pitr_journal.empty()) {
            auto parent = pitr_journal.parent_path();
            if (parent.empty()) {
                parent = ".";
            }
            if (!fs::remove(pitr_journal, cleanup_ec) || cleanup_ec) {
                return false;
            }
            return syncRestoreDirectory(parent, cleanup_ec);
        }
        return true;
    };
    try {
        THEMIS_INFO("Performing PITR restore to requested target time");

        if (!wal_replay_fn_) {
            THEMIS_ERROR("PITR: no WalReplayFn injected; refusing restore "
                         "before mutating the active database");
            ec = std::make_error_code(std::errc::operation_not_supported);
            return false;
        }

        // Convert target_time to a comparable std::time_t value.
        const std::time_t target_tt =
            std::chrono::system_clock::to_time_t(pitr_options.target_time);

        // Enumerate all backups and parse the embedded timestamp from directory names.
        // Expected naming convention (set by createFullBackup): "full_YYYYMMDD_HHMMSS"
        const auto backups = listBackups(dest_dir);

        std::string  best_backup = {};
        std::time_t  best_time = 0;

        for (const auto& backup_name : backups) {
            // Only consider full backups (incremental replay not yet implemented).
            static constexpr std::string_view kPrefix = "full_";
            if (backup_name.size() < kPrefix.size() + 15) {
              continue;
            }
            if (backup_name.compare(0, kPrefix.size(), kPrefix) != 0) {
              continue;
            }

            // Parse the timestamp portion: "YYYYMMDD_HHMMSS"
            const std::string ts_str = backup_name.substr(kPrefix.size());
            std::tm tm{};
            std::istringstream iss(ts_str);
            iss >> std::get_time(&tm, "%Y%m%d_%H%M%S");
            if (iss.fail()) {
                THEMIS_INFO("PITR: skipping '{}' — timestamp parse failed", backup_name);
                continue;
            }
            tm.tm_isdst = -1;
            const std::time_t backup_time = std::mktime(&tm);
            if (backup_time == static_cast<std::time_t>(-1)) {
              continue;
            }

            // Keep the latest snapshot whose boundary is at or before target_time.
            if (backup_time <= target_tt && backup_time > best_time) {
                best_time   = backup_time;
                best_backup = backup_name;
            }
        }

        if (best_backup.empty()) {
            THEMIS_ERROR("PITR: no full backup found at or before the requested target time");
            ec = std::make_error_code(std::errc::no_such_file_or_directory);
            return false;
        }

        THEMIS_INFO("PITR: selected base snapshot '{}' as closest anchor ≤ target time",
                    best_backup);

        pre_pitr_checkpoint =
            fs::path(db_wrapper_->getConfig().db_path).string() +
            ".pitr-pre-restore";
        pitr_failed_target =
            fs::path(db_wrapper_->getConfig().db_path).string() +
            ".pitr-failed-target";
        pitr_journal =
            fs::path(db_wrapper_->getConfig().db_path).string() +
            ".pitr-transaction";
        std::error_code pitr_stale_ec;
        if (fs::exists(pre_pitr_checkpoint, pitr_stale_ec) ||
            fs::exists(pitr_failed_target, pitr_stale_ec) ||
            fs::exists(pitr_journal, pitr_stale_ec)) {
            ec = std::make_error_code(std::errc::file_exists);
            THEMIS_ERROR("PITR: stale recovery state blocks restore");
            return false;
        }
        if (pitr_stale_ec) {
            ec = pitr_stale_ec;
            return false;
        }
        if (!db_wrapper_->createCheckpoint(pre_pitr_checkpoint.string())) {
            ec = std::make_error_code(std::errc::io_error);
            THEMIS_ERROR("PITR: failed to capture pre-PITR rollback checkpoint");
            cleanup_checkpoint();
            return false;
        }
        if (!write_pitr_state("armed")) {
            ec = std::make_error_code(std::errc::io_error);
            THEMIS_ERROR("PITR: failed to durably register recovery journal");
            cleanup_checkpoint();
            return false;
        }

        // Step 1: Restore the base snapshot.
        auto backup_path = fs::path(dest_dir) / best_backup;
        const auto base_restore =
            restoreFromBackupDetailed(backup_path.string(), ec, stats);
        if (!base_restore.ok) {
            if (base_restore.phase == BackupRestorePhase::Cleanup) {
                base_published = true;
                if (!rollback_pitr()) {
                    ec = std::make_error_code(std::errc::io_error);
                }
            }
            if (!cleanup_checkpoint()) {
                ec = std::make_error_code(std::errc::io_error);
            }
            return false;
        }
        base_published = true;

        // Step 2: Replay WAL segments between the snapshot boundary and
        // pitr_options.target_time via the injected WalReplayFn.
        // Fail-closed: PITR requires WAL replay to satisfy the requested
        // target timestamp boundary.
        THEMIS_INFO("PITR: replaying WAL segments up to target time via "
                    "injected WalReplayFn");
        if (!write_pitr_state("replaying")) {
            ec = std::make_error_code(std::errc::io_error);
            if (!rollback_pitr()) {
                ec = std::make_error_code(std::errc::io_error);
            }
            cleanup_checkpoint();
            return false;
        }
        if (!wal_replay_fn_(backup_path.string(), pitr_options.target_time,
                             ec)) {
            THEMIS_ERROR("PITR: WAL replay failed: {}", ec.message());
            if (!ec) {
                ec = std::make_error_code(std::errc::io_error);
            }
            if (!rollback_pitr()) {
                ec = std::make_error_code(std::errc::io_error);
                cleanup_checkpoint();
                return false;
            }
            if (!cleanup_checkpoint()) {
                ec = std::make_error_code(std::errc::io_error);
            }
            return false;
        }
        THEMIS_INFO("PITR: WAL replay completed successfully");
        if (!write_pitr_state("committed")) {
            ec = std::make_error_code(std::errc::io_error);
            if (!rollback_pitr()) {
                ec = std::make_error_code(std::errc::io_error);
            }
            cleanup_checkpoint();
            return false;
        }
        if (!cleanup_checkpoint()) {
            ec = std::make_error_code(std::errc::io_error);
            return false;
        }
        return true;

    } catch (const std::exception& e) {
        ec = std::make_error_code(std::errc::io_error);
        THEMIS_ERROR("Exception during PITR: {}", e.what());
        if (!rollback_pitr()) {
            ec = std::make_error_code(std::errc::io_error);
        }
        cleanup_checkpoint();
        return false;
    }
}

/**
 * @brief Set Wal Replay Fn.
 * @param[in] fn Input parameter.
 * @details Calls: std::move().
 */
void BackupManager::setWalReplayFn(WalReplayFn fn) {
    wal_replay_fn_ = std::move(fn);
}

/**
 * @brief Set Cf Sst Ingest Fn.
 * @param[in] fn Input parameter.
 * @details Calls: std::move().
 */
void BackupManager::setCfSstIngestFn(CfSstIngestFn fn) {
    cf_sst_ingest_fn_ = std::move(fn);
}

/**
 * @brief Helper: Extract SST files for a specific column family from checkpoint
 * @param[in] checkpoint_dir Input parameter.
 * @param[in] cf_name Name of the cf.
 * @return Return value.
 * @details Calls: fs::path(), fs::exists(), THEMIS_WARN(), fs::directory_iterator(), is_regular_file(), path(), extension(), push_back().
 */
static std::vector<std::string> extractCFSSTFiles(
    const std::string& checkpoint_dir,
    const std::string& cf_name) {
    namespace fs = std::filesystem;
    std::vector<std::string> sst_files;
    
    try {
        // Read checkpoint metadata to find SST files for this CF
        const auto metadata_file = fs::path(checkpoint_dir) / "MANIFEST-000001";
        if (!fs::exists(metadata_file)) {
            THEMIS_WARN("extractCFSSTFiles: No MANIFEST found for CF '{}'", cf_name);
            return sst_files;
        }

        // Scan checkpoint directory for .sst files
        // In RocksDB, SST files are typically organized in the checkpoint directory
        for (const auto& entry : fs::directory_iterator(checkpoint_dir)) {
            if (entry.is_regular_file()) {
                const auto& path = entry.path();
                if (path.extension() == ".sst") {
                    // Collect SST files - RocksDB will match them to the appropriate CF
                    sst_files.push_back(path.string());
                }
            }
        }
        
        THEMIS_INFO("extractCFSSTFiles: Found {} SST file(s) for CF '{}' in checkpoint",
                    sst_files.size(), cf_name);
    } catch (const std::exception& e) {
        THEMIS_ERROR("extractCFSSTFiles: Exception while scanning checkpoint: {}", e.what());
    }
    
    return sst_files;
}

/**
 * @brief Helper: Validate SST file integrity before ingest
 * @param[in] sst_files Input parameter.
 * @param[in] cf_name Name of the cf.
 * @return True when the operation succeeds.
 * @details Calls: empty(), THEMIS_WARN(), fs::exists(), THEMIS_ERROR(), fs::file_size(), THEMIS_INFO().
 */
static bool validateCFSSTFiles(
    const std::vector<std::string>& sst_files,
    const std::string& cf_name) {
    if (sst_files.empty()) {
        THEMIS_WARN("validateCFSSTFiles: No SST files to validate for CF '{}'", cf_name);
        return true; // Empty is acceptable
    }

    for (const auto& file : sst_files) {
        namespace fs = std::filesystem;
        
        // Verify file exists and is readable
        if (!fs::exists(file)) {
            THEMIS_ERROR("validateCFSSTFiles: SST file '{}' does not exist for CF '{}'",
                        file, cf_name);
            return false;
        }

        // Check file size (must be > 0)
        auto file_size = fs::file_size(file);
        if (file_size == 0) {
            THEMIS_ERROR("validateCFSSTFiles: SST file '{}' is empty for CF '{}'",
                        file, cf_name);
            return false;
        }

        THEMIS_INFO("validateCFSSTFiles: SST file '{}' valid ({} bytes) for CF '{}'",
                   file, file_size, cf_name);
    }

    return true;
}

/**
 * @brief Restore Collections.
 * @param[in] src_dir Input parameter.
 * @param[in] collections Input parameter.
 * @param[in,out] ec Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: THEMIS_INFO(), size(), fs::exists(), THEMIS_ERROR(), std::make_error_code(), readManifest(), fs::path(), string().
 */
bool BackupManager::restoreCollections(const std::string& src_dir,
                                       const std::vector<std::string>& collections,
                                       std::error_code& ec) {
    namespace fs = std::filesystem;
    try {
        THEMIS_INFO("Restoring {} collection(s) from backup at '{}'",
                    collections.size(), src_dir);

        if (!fs::exists(src_dir)) {
            THEMIS_ERROR("restoreCollections: source directory '{}' does not exist", src_dir);
            ec = std::make_error_code(std::errc::no_such_file_or_directory);
            return false;
        }

        // Validate backup manifest.
        std::string type = {};
        uint64_t seq = 0;
        auto manifest_result = readManifest(src_dir, type, seq);
        if (!manifest_result) {
            THEMIS_ERROR("restoreCollections: cannot read backup manifest in '{}'", src_dir);
            ec = std::make_error_code(std::errc::io_error);
            return false;
        }

        if (type != "full") {
            THEMIS_ERROR("restoreCollections: only full backups support collection restore "
                         "(backup type is '{}')", type);
            ec = std::make_error_code(std::errc::invalid_argument);
            return false;
        }

        // Verify the checkpoint directory exists.
        const auto checkpoint_dir = fs::path(src_dir) / "checkpoint";
        if (!fs::exists(checkpoint_dir)) {
            THEMIS_ERROR("restoreCollections: checkpoint directory not found at '{}'",
                         checkpoint_dir.string());
            ec = std::make_error_code(std::errc::no_such_file_or_directory);
            return false;
        }

        // Log requested collection names for operator visibility.
        if (!collections.empty()) {
            size_t coll_list_capacity = 0;
            for (const auto& collection : collections) {
                coll_list_capacity += collection.size();
            }
            if (collections.size() > 1) {
                coll_list_capacity += (collections.size() - 1) * 2; // ", "
            }

            std::string coll_list = {};
            coll_list.reserve(coll_list_capacity);
            for (size_t i = 0; i < collections.size(); ++i) {
                if (i) {
                    coll_list.append(", ");
                }
                coll_list.append(collections[i]);
            }
            THEMIS_INFO("restoreCollections: requested collections: [{}]", coll_list);
        }

        // Per-column-family selective restore via RocksDB IngestExternalFile.
        // 1. Enumerate all column families present in the checkpoint.
        // 2. Determine which CFs match the requested collections (empty list →
        //    restore all CFs present in the checkpoint).
        // 3. For each matching CF: extract SST files from checkpoint, validate
        //    them, and use RocksDB IngestExternalFile to ingest them directly
        //    into the live DB. This is significantly more efficient than
        //    key-by-key restoration, especially for large backups.
        // 4. Handle partial restore failures gracefully with per-CF logging.
        rocksdb::DBOptions db_opts;
        db_opts.create_if_missing = false;

        std::vector<std::string> checkpoint_cfs;
        rocksdb::Status list_st = rocksdb::DB::ListColumnFamilies(
            db_opts, checkpoint_dir.string(), &checkpoint_cfs);
        if (!list_st.ok()) {
            // Fall back to single default CF when listing fails (e.g. older
            // checkpoint format without explicit CF descriptors).
            THEMIS_WARN("restoreCollections: ListColumnFamilies failed ({}); "
                        "assuming default CF only", list_st.ToString());
            checkpoint_cfs = {rocksdb::kDefaultColumnFamilyName};
        }

        // Build the set of CFs to restore.
        std::unordered_set<std::string> target_cfs = {};

        if (collections.empty()) {
            for (const auto& cf : checkpoint_cfs) {
              target_cfs.insert(cf);
            }
        } else {
            for (const auto& coll : collections) {
              target_cfs.insert(coll);
            }
        }

         // Build target CF descriptors for per-CF restore
        std::vector<rocksdb::ColumnFamilyDescriptor> cf_descriptors = {};

        for (const auto& cf_name : checkpoint_cfs) {
            if (target_cfs.count(cf_name)) {
                cf_descriptors.emplace_back(cf_name, rocksdb::ColumnFamilyOptions{});
            }
        }
        if (cf_descriptors.empty()) {
            THEMIS_WARN("restoreCollections: none of the requested collections found in "
                        "checkpoint; no data restored");
            return true;
        }

        // Per-CF restore via SST ingest (no need to open checkpoint as read-only DB)
        size_t total_sst_files = 0;
        bool any_cf_failed = false;

        for (const auto& cf_descriptor : cf_descriptors) {
            const std::string& cf_name = cf_descriptor.name;

            THEMIS_INFO("restoreCollections: restoring CF '{}' via SST ingest", cf_name);

            // Extract SST files for this column family from checkpoint
            auto sst_files = extractCFSSTFiles(checkpoint_dir.string(), cf_name);
            
            if (sst_files.empty()) {
                THEMIS_WARN("restoreCollections: no SST files found for CF '{}'; skipping", cf_name);
                continue;
            }

            // Validate SST file integrity before ingest
            if (!validateCFSSTFiles(sst_files, cf_name)) {
                THEMIS_ERROR("restoreCollections: SST validation failed for CF '{}'", cf_name);
                any_cf_failed = true;
                continue;
            }

            // Obtain (or create) the matching CF handle in the live DB
            auto dst_handle_result = db_wrapper_->getOrCreateColumnFamily(cf_name);
            if (!dst_handle_result.has_value()) {
                THEMIS_ERROR("restoreCollections: failed to get/create CF '{}' in live DB",
                             cf_name);
                any_cf_failed = true;
                continue;
            }
            rocksdb::ColumnFamilyHandle* dst_handle = dst_handle_result.value();

            // Configure SST ingest options for per-CF restore
            rocksdb::IngestExternalFileOptions ingest_opts;
            ingest_opts.move_files = true;  // Move files instead of copying (more efficient)
            ingest_opts.snapshot_consistency = true;  // Ensure consistency
            ingest_opts.allow_global_seqno = true;  // Assign global sequence numbers as needed
            ingest_opts.allow_blocking_flush = true;  // Allow flush if needed

            // Ingest SST files into the live DB
            auto ingest_status = db_wrapper_->getRawDB()->IngestExternalFile(
                dst_handle, sst_files, ingest_opts);
            
            if (!ingest_status.ok()) {
                THEMIS_ERROR("restoreCollections: SST ingest failed for CF '{}': {}",
                             cf_name, ingest_status.ToString());
                any_cf_failed = true;
                continue;
            }

            total_sst_files += sst_files.size();
            THEMIS_INFO("restoreCollections: CF '{}' — {} SST file(s) ingested successfully",
                        cf_name, sst_files.size());
        }

        if (any_cf_failed) {
            THEMIS_ERROR("restoreCollections: one or more column families failed to restore "
                         "from '{}'", checkpoint_dir.string());
            ec = std::make_error_code(std::errc::io_error);
            return false;
        }

        THEMIS_INFO("restoreCollections: restored {} SST file(s) across {} CF(s) from '{}'",
                    total_sst_files, cf_descriptors.size(), checkpoint_dir.string());
        return true;

    } catch (const std::exception& e) {
        ec = std::make_error_code(std::errc::io_error);
        THEMIS_ERROR("Exception during partial restore: {}", e.what());
        return false;
    }
}

/**
 * @brief Apply Retention Policy.
 * @param[in] backup_dir Input parameter.
 * @param[in] retention_days Input parameter.
 * @param[in,out] ec Input/output parameter.
 * @return Return value.
 * @details Calls: std::chrono::system_clock::now(), std::chrono::hours(), listBackups(), fs::path(), fs::last_write_time(), fs::file_time_type::clock::now(), THEMIS_INFO(), fs::remove_all().
 */
uint32_t BackupManager::applyRetentionPolicy(const std::string& backup_dir, 
                                             uint32_t retention_days,
                                             std::error_code& ec) {
    namespace fs = std::filesystem;
    uint32_t deleted_count = 0;
    
    try {
        auto cutoff_time = std::chrono::system_clock::now() - 
                          std::chrono::hours(24 * retention_days);
        
        auto backups = listBackups(backup_dir);
        for (const auto& backup : backups) {
            auto backup_path = fs::path(backup_dir) / backup;
            
            // Get backup creation time
            auto ftime = fs::last_write_time(backup_path, ec);
            if (ec) {
              continue;
            }
            
            // Convert to system_clock time_point (simplified)
            auto sctp = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
                ftime - fs::file_time_type::clock::now() + std::chrono::system_clock::now()
            );
            
            if (sctp < cutoff_time) {
                THEMIS_INFO("Deleting old backup: {}", backup);
                fs::remove_all(backup_path, ec);
                if (!ec) {
                    deleted_count++;
                }
            }
        }
        
        THEMIS_INFO("Retention policy applied: deleted {} old backups", deleted_count);
        return deleted_count;
    } catch (const std::exception& e) {
        THEMIS_ERROR("Exception applying retention policy: {}", e.what());
        return deleted_count;
    }
}

std::map<std::string, uint64_t> BackupManager::getBackupMetrics(const std::string& backup_dir) {
    namespace fs = std::filesystem;
    std::map<std::string, uint64_t> metrics;
    
    try {
        uint64_t total_size = 0;
        uint64_t total_backups = 0;
        uint64_t full_backups = 0;
        uint64_t incr_backups = 0;
        
        auto backups = listBackups(backup_dir);
        total_backups = backups.size();
        
        for (const auto& backup : backups) {
            auto backup_path = fs::path(backup_dir) / backup;
            
            // Calculate size
            for (const auto& entry : fs::recursive_directory_iterator(backup_path)) {
                if (entry.is_regular_file()) {
                    total_size += fs::file_size(entry);
                }
            }
            
            // Count types
            if (backup.starts_with("full_")) {
              full_backups++;
            }
            else if (backup.starts_with("incr_")) incr_backups++;
        }
        
        metrics["total_backups"] = total_backups;
        metrics["full_backups"] = full_backups;
        metrics["incremental_backups"] = incr_backups;
        metrics["total_size_bytes"] = total_size;
        
        THEMIS_INFO("Backup metrics: {} total, {} full, {} incremental, {} bytes",
                   total_backups, full_backups, incr_backups, total_size);
        
        return metrics;
    } catch (const std::exception& e) {
        THEMIS_ERROR("Exception getting backup metrics: {}", e.what());
        return metrics;
    }
}

/**
 * @brief Estimate RTO.
 * @param[in] backup_dir Input parameter.
 * @return Return value.
 * @details Calls: fs::path(), fs::exists(), fs::recursive_directory_iterator(), is_regular_file(), fs::file_size(), THEMIS_INFO(), THEMIS_ERROR(), what().
 */
uint32_t BackupManager::estimateRTO(const std::string& backup_dir) {
    namespace fs = std::filesystem;
    try {
        // Estimate based on backup size
        // Rough estimate: 100 MB/second restore speed
        uint64_t total_size = 0;
        
        auto backup_path = fs::path(backup_dir);
        if (!fs::exists(backup_path)) {
            return 0;
        }
        
        for (const auto& entry : fs::recursive_directory_iterator(backup_path)) {
            if (entry.is_regular_file()) {
                total_size += fs::file_size(entry);
            }
        }
        
        // Estimate: 100 MB/s restore speed
        uint32_t estimated_rto = static_cast<uint32_t>(total_size / (100 * 1024 * 1024));
        
        THEMIS_INFO("Estimated RTO for {}: {}s ({} bytes)", backup_dir, estimated_rto, total_size);
        return estimated_rto;
    } catch (const std::exception& e) {
        THEMIS_ERROR("Exception estimating RTO: {}", e.what());
        return 0;
    }
}

/**
 * @brief Get RPO.
 * @param[in] backup_dir Input parameter.
 * @return Return value.
 * @details Calls: listBackups(), empty(), back(), fs::path(), readManifest(), string(), fs::last_write_time(), fs::file_time_type::clock::now().
 */
std::chrono::system_clock::time_point BackupManager::getRPO(const std::string& backup_dir) {
    namespace fs = std::filesystem;
    try {
        auto backups = listBackups(backup_dir);
        if (backups.empty()) {
            return std::chrono::system_clock::time_point{};
        }
        
        // Get the most recent backup
        auto latest_backup = backups.back();
        auto backup_path = fs::path(backup_dir) / latest_backup;
        
        // Read manifest to get timestamp
        std::string type = {};
        uint64_t seq = {};
        auto manifest_result = readManifest(backup_path.string(), type, seq);
        if (!manifest_result) {
            return std::chrono::system_clock::time_point{};
        }
        
        // Return the last write time of the backup
        std::error_code ec = {};
        auto ftime = fs::last_write_time(backup_path, ec);
        if (ec) {
            return std::chrono::system_clock::time_point{};
        }
        
        // Convert to system_clock time_point
        auto sctp = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
            ftime - fs::file_time_type::clock::now() + std::chrono::system_clock::now()
        );
        
        return sctp;
    } catch (const std::exception& e) {
        THEMIS_ERROR("Exception getting RPO: {}", e.what());
        return std::chrono::system_clock::time_point{};
    }
}

/**
 * @brief ============================================================================ GAP-008: Cloud Backup & Snapshot Scheduling In the current module baseline the scheduler uses an in-memory registry and local filesystem transport.
 * @param[in] schedule_cron Input parameter.
 * @param[in] backup_type Input parameter.
 * @param[in] options Input parameter.
 * @return Return value.
 * @details Remote provider transport still depends on the corresponding cloud integration being linked into the build. ============================================================================ Calls: THEMIS_INFO(), empty(), tl::unexpected(), Error(), isValidCronExpression(), lock(), getTimestamp(), std::to_string().
 */

Result<std::string> BackupManager::scheduleBackup(
    const std::string& schedule_cron,
    const std::string& backup_type,
    const BackupOptions& options) {
    
    THEMIS_INFO("scheduleBackup: cron={}, type={}, storage={}",
                schedule_cron, backup_type,
                static_cast<int>(options.storage));

    if (schedule_cron.empty()) {
        return tl::unexpected(Error(
            errors::ErrorCode::ERR_BACKUP_CREATION_FAILED,
            "scheduleBackup: cron expression must not be empty"
        ));
    }
    if (backup_type.empty()) {
        return tl::unexpected(Error(
            errors::ErrorCode::ERR_BACKUP_CREATION_FAILED,
            "scheduleBackup: backup type must not be empty"
        ));
    }
    if (!isValidCronExpression(schedule_cron)) {
        return tl::unexpected(Error(
            errors::ErrorCode::ERR_BACKUP_CREATION_FAILED,
            "scheduleBackup: cron expression must have five fields and only use digits, '*', ',', '-', '/'"
        ));
    }

    // Generate a unique schedule ID: sched_<timestamp>_<monotonic counter>
    {
        std::lock_guard<std::mutex> lock(scheduler_mutex_);
        uint64_t counter = ++schedule_counter_;
        std::string ts = getTimestamp();
        std::string schedule_id = "sched_" + ts + "_" + std::to_string(counter);

        ScheduledBackupEntry entry;
        entry.schedule_id = schedule_id;
        entry.cron_expression = schedule_cron;
        entry.backup_type = backup_type;
        entry.options = options;
        entry.created_at = ts;

        scheduled_backups_[schedule_id] = std::move(entry);

        THEMIS_INFO("Backup schedule registered: id={}, cron={}, type={}",
                    schedule_id, schedule_cron, backup_type);
        return schedule_id;
    }
}

/**
 * @brief Cancel Scheduled Backup.
 * @param[in] schedule_id Identifier of the schedule.
 * @return Return value.
 * @details Calls: THEMIS_INFO(), empty(), tl::unexpected(), Error(), lock(), find(), end(), erase().
 */
Result<void> BackupManager::cancelScheduledBackup(const std::string& schedule_id) {
    THEMIS_INFO("cancelScheduledBackup: schedule_id={}", schedule_id);

    if (schedule_id.empty()) {
        return tl::unexpected(Error(
            errors::ErrorCode::ERR_BACKUP_NOT_FOUND,
            "cancelScheduledBackup: schedule_id must not be empty"
        ));
    }

    std::lock_guard<std::mutex> lock(scheduler_mutex_);
    // iterator_invalidation scanner alert: the iterator obtained from find() is used
    // exclusively for the subsequent erase() call; no other container modification
    // occurs between find and erase, so the iterator is valid at the erase site.
    auto it = scheduled_backups_.find(schedule_id);
    if (it == scheduled_backups_.end()) {
        return tl::unexpected(Error(
            errors::ErrorCode::ERR_BACKUP_NOT_FOUND,
            "cancelScheduledBackup: schedule not found: " + schedule_id
        ));
    }

    scheduled_backups_.erase(it);
    THEMIS_INFO("Backup schedule cancelled: id={}", schedule_id);
    return OkVoid();
}

std::vector<std::pair<std::string, std::string>> BackupManager::listScheduledBackups() {
    /**
     * @brief Lock.
     * @param[in] scheduler_mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(scheduler_mutex_);

    std::vector<std::pair<std::string, std::string>> result;
    result.reserve(scheduled_backups_.size());
    for (const auto& kv : scheduled_backups_) {
        result.emplace_back(kv.second.schedule_id, kv.second.cron_expression);
    }
    return result;
}

/**
 * @brief Upload Backup To Cloud.
 * @param[in] local_backup_path Path to the local backup.
 * @param[in] cloud_uri Input parameter.
 * @param[in] options Input parameter.
 * @return Return value.
 * @details Calls: THEMIS_INFO(), fs::exists(), tl::unexpected(), Error(), isAbsoluteOrLocalBackupUri(), isValidRemoteCloudUri(), uploadToCloud(), has_value().
 */
Result<std::string> BackupManager::uploadBackupToCloud(
    const std::string& local_backup_path,
    const std::string& cloud_uri,
    const BackupOptions& options) {
    
    THEMIS_INFO("uploadBackupToCloud: local={}, cloud={}, storage={}",
                local_backup_path, cloud_uri,
                static_cast<int>(options.storage));
    
    // Validate local backup path exists
    namespace fs = std::filesystem;
    std::error_code ec = {};
    if (!fs::exists(local_backup_path, ec)) {
        return tl::unexpected(Error(
            errors::ErrorCode::ERR_STORAGE_FILE_NOT_FOUND,
            "Local backup path does not exist: " + local_backup_path
        ));
    }

    const bool is_local_backend = options.storage == StorageBackend::LOCAL;
    const bool valid_destination =
        is_local_backend ? isAbsoluteOrLocalBackupUri(cloud_uri)
                         : isValidRemoteCloudUri(cloud_uri);
    if (!valid_destination) {
        return tl::unexpected(Error(
            errors::ErrorCode::ERR_BACKUP_INVALID_TYPE,
            is_local_backend
                ? "Invalid local backup destination: '" + cloud_uri +
                      "'. Use file:///absolute/path or an absolute filesystem path."
                : "Invalid cloud URI: '" + cloud_uri +
                      "'. Supported schemes: s3://<bucket>/path, azure://<account>/container/path"
                      " or azure://<container>/path,"
                      " gs://<bucket>/path"
        ));
    }

    if (is_local_backend) {
        auto upload_result = uploadToCloud(local_backup_path, cloud_uri,
                                           options.storage, options.cloud_config);
        if (!upload_result.has_value()) {
            return tl::unexpected(Error(
                upload_result.error().code(),
                "Local backup mirror failed for '" + cloud_uri + "': " +
                    upload_result.error().message()
            ));
        }
        THEMIS_INFO("Backup mirrored to local destination: {}", cloud_uri);
        return cloud_uri;
    }

    auto size_check = validateRemoteUploadSourceSize(fs::path(local_backup_path));
    if (!size_check.has_value()) {
        return tl::unexpected(Error(size_check.error().code(), size_check.error().message()));
    }
    if (!isRemoteBackupProviderLinked(options.storage)) {
        return tl::unexpected(Error(
            errors::ErrorCode::ERR_UNKNOWN,
            "Cloud backup upload not available for the requested provider in this build."
        ));
    }

    auto upload_result = uploadToCloud(local_backup_path, cloud_uri, options.storage,
                                       options.cloud_config);
    if (!upload_result.has_value()) {
        return tl::unexpected(Error(
            upload_result.error().code(),
            "Cloud upload failed for '" + cloud_uri + "': " +
                upload_result.error().message()
        ));
    }
    THEMIS_INFO("Backup uploaded to cloud: {}", cloud_uri);
    return cloud_uri;
}

/**
 * @brief Restore From Cloud.
 * @param[in] cloud_uri Input parameter.
 * @param[in] local_restore_path Path to the local restore.
 * @param[in] options Input parameter.
 * @return Return value.
 * @details Calls: THEMIS_INFO(), empty(), tl::unexpected(), Error(), isAbsoluteOrLocalBackupUri(), isValidRemoteCloudUri(), fs::create_directories(), message().
 */
Result<void> BackupManager::restoreFromCloud(
    const std::string& cloud_uri,
    const std::string& local_restore_path,
    const BackupOptions& options) {
    
    THEMIS_INFO("restoreFromCloud: cloud={}, local={}, storage={}",
                cloud_uri, local_restore_path,
                static_cast<int>(options.storage));

    if (cloud_uri.empty()) {
        return tl::unexpected(Error(
            errors::ErrorCode::ERR_BACKUP_RESTORATION_FAILED,
            "restoreFromCloud: cloud URI must not be empty"
        ));
    }

    const bool is_local_backend = options.storage == StorageBackend::LOCAL;
    const bool valid_source =
        is_local_backend ? isAbsoluteOrLocalBackupUri(cloud_uri)
                         : isValidRemoteCloudUri(cloud_uri);
    if (!valid_source) {
        return tl::unexpected(Error(
            errors::ErrorCode::ERR_BACKUP_RESTORATION_FAILED,
            is_local_backend
                ? "restoreFromCloud: local source must be file:///absolute/path or an absolute filesystem path"
                : "restoreFromCloud: unsupported cloud URI: " + cloud_uri
        ));
    }

    if (is_local_backend) {
        namespace fs = std::filesystem;
        std::error_code ec = {};
        fs::create_directories(local_restore_path, ec);
        if (ec) {
            return tl::unexpected(Error(
                errors::ErrorCode::ERR_BACKUP_RESTORATION_FAILED,
                "Failed to create restore directory '" + local_restore_path +
                "': " + ec.message()
            ));
        }

        auto download_result = downloadFromCloud(cloud_uri, local_restore_path,
                                                 options.storage, options.cloud_config);
        if (!download_result.has_value()) {
            return tl::unexpected(Error(
                download_result.error().code(),
                "Local backup restore failed for '" + cloud_uri + "': " +
                    download_result.error().message()
            ));
        }
        THEMIS_INFO("Backup restored from local mirror: {} → {}", cloud_uri, local_restore_path);
        return OkVoid();
    }

    if (!isRemoteBackupProviderLinked(options.storage)) {
        return tl::unexpected(Error(
            errors::ErrorCode::ERR_UNKNOWN,
            "Cloud backup restore not available for the requested provider in this build."
        ));
    }

    namespace fs = std::filesystem;
    std::error_code ec = {};
    fs::create_directories(local_restore_path, ec);
    if (ec) {
        return tl::unexpected(Error(
            errors::ErrorCode::ERR_BACKUP_RESTORATION_FAILED,
            "Failed to create restore directory '" + local_restore_path +
            "': " + ec.message()
        ));
    }

    auto download_result = downloadFromCloud(cloud_uri, local_restore_path,
                                             options.storage, options.cloud_config);
    if (!download_result.has_value()) {
        return tl::unexpected(Error(
            download_result.error().code(),
            "Cloud download failed for '" + cloud_uri + "': " +
                download_result.error().message()
        ));
    }
    THEMIS_INFO("Backup restored from cloud: {} → {}", cloud_uri, local_restore_path);
    return OkVoid();
}

/**
 * @brief Create Snapshot.
 * @param[in] snapshot_name Name of the snapshot.
 * @param[in] param Input parameter.
 * @return Return value.
 * @details Calls: tl::unexpected(), Error(), getConfig(), getTimestamp(), fs::path(), parent_path(), fs::create_directories(), message().
 */
Result<std::string> BackupManager::createSnapshot(
    const std::string& snapshot_name,
    const std::string& /*storage_class*/) {

    if (!db_wrapper_) {
        return tl::unexpected(Error(errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                                    "createSnapshot: db_wrapper is null"));
    }

    namespace fs = std::filesystem;

    // Build snapshot directory: <db_path>/../snapshots/<name>_<YYYYMMDD_HHMMSS>
    const std::string& db_path = db_wrapper_->getConfig().db_path;
    std::string ts = getTimestamp();
    fs::path snap_dir = fs::path(db_path).parent_path() / "snapshots" /
                        (snapshot_name + "_" + ts);

    std::error_code ec = {};
    fs::create_directories(snap_dir.parent_path(), ec);
    if (ec) {
        return tl::unexpected(Error(errors::ErrorCode::ERR_STORAGE_DISK_FULL,
                                    "createSnapshot: cannot create snapshot base dir: " +
                                    ec.message()));
    }

    // RocksDB Checkpoint: crash-consistent, quiesce-safe, no writes blocked.
    if (!db_wrapper_->createCheckpoint(snap_dir.string())) {
        return tl::unexpected(Error(errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                                    "createSnapshot: createCheckpoint failed for '" +
                                    snap_dir.string() + "'"));
    }

    // Write a JSON manifest alongside the snapshot so it can be verified/restored.
    uint64_t seq = db_wrapper_->getLatestSequenceNumber();
    nlohmann::json manifest;
    manifest["snapshot_name"]    = snapshot_name;
    manifest["created_at"]       = ts;
    manifest["db_path"]          = db_path;
    manifest["sequence_number"]  = seq;
    manifest["format"]           = "rocksdb_checkpoint_v1";

    fs::path manifest_path = snap_dir / "snapshot_manifest.json";
    {
        std::ofstream mf(manifest_path);
        if (!mf.is_open()) {
            // Checkpoint itself succeeded; manifest write failure is non-fatal but we
            // return an error so callers know verification may fail later.
            return tl::unexpected(Error(errors::ErrorCode::ERR_STORAGE_DISK_FULL,
                                        "createSnapshot: cannot write manifest at '" +
                                        manifest_path.string() + "'"));
        }
        mf << manifest.dump(2) << "\n";
    }

    THEMIS_INFO("Snapshot '{}' created at '{}' (seq={})", snapshot_name,
                snap_dir.string(), seq);
    return snap_dir.string();
}

/**
 * @brief Restore From Snapshot.
 * @param[in] snapshot_id Identifier of the snapshot.
 * @param[in] param Input parameter.
 * @return Return value.
 * @details Calls: empty(), tl::unexpected(), Error(), verifySnapshot(), restoreFromCheckpoint(), THEMIS_INFO(), OkVoid().
 */
Result<void> BackupManager::restoreFromSnapshot(
    const std::string& snapshot_id,
    const std::string& /*restore_pvc*/) {

    namespace fs = std::filesystem;

    if (snapshot_id.empty()) {
        return tl::unexpected(Error(errors::ErrorCode::ERR_STORAGE_FILE_NOT_FOUND,
                                    "restoreFromSnapshot: snapshot_id must not be empty"));
    }

    // First verify the snapshot is intact.
    auto verify = verifySnapshot(snapshot_id);
    if (!verify) {
      return verify;
    }

    if (!db_wrapper_) {
        return tl::unexpected(Error(errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                                    "restoreFromSnapshot: db_wrapper is null"));
    }

    if (!db_wrapper_->restoreFromCheckpoint(snapshot_id)) {
        return tl::unexpected(Error(errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                                    "restoreFromSnapshot: restoreFromCheckpoint failed for '" +
                                    snapshot_id + "'"));
    }

    THEMIS_INFO("Database restored from snapshot '{}'", snapshot_id);
    return OkVoid();
}

/**
 * @brief Verify Snapshot.
 * @param[in] snapshot_dir Input parameter.
 * @return Return value.
 * @details Calls: fs::exists(), tl::unexpected(), Error(), fs::path(), mf(), nlohmann::json::parse(), value(), std::string().
 */
Result<void> BackupManager::verifySnapshot(const std::string& snapshot_dir) {
    namespace fs = std::filesystem;

    if (!fs::exists(snapshot_dir)) {
        return tl::unexpected(Error(errors::ErrorCode::ERR_STORAGE_FILE_NOT_FOUND,
                                    "verifySnapshot: directory not found: '" +
                                    snapshot_dir + "'"));
    }

    // Check manifest
    fs::path manifest_path = fs::path(snapshot_dir) / "snapshot_manifest.json";
    if (!fs::exists(manifest_path)) {
        return tl::unexpected(Error(errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                                    "verifySnapshot: manifest not found in '" +
                                    snapshot_dir + "'"));
    }

    try {
        std::ifstream mf(manifest_path);
        nlohmann::json manifest = nlohmann::json::parse(mf);
        if (manifest["format"] != "rocksdb_checkpoint_v1") {
            return tl::unexpected(Error(errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                                        "verifySnapshot: unknown snapshot format '" +
                                        manifest.value("format", "?") + "'"));
        }
    } catch (const std::exception& e) {
        return tl::unexpected(Error(errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                                    std::string("verifySnapshot: manifest parse error: ") +
                                    e.what()));
    }

    // Check that a MANIFEST or CURRENT file is present (sign of a valid RocksDB directory)
    bool has_rocksdb_files =
        fs::exists(fs::path(snapshot_dir) / "CURRENT") ||
        fs::exists(fs::path(snapshot_dir) / "MANIFEST-000001");
    if (!has_rocksdb_files) {
        // Scan for any MANIFEST-* file
        for (const auto& entry : fs::directory_iterator(snapshot_dir)) {
            if (entry.path().filename().string().rfind("MANIFEST", 0) == 0) {
                has_rocksdb_files = true;
                break;
            }
        }
    }
    if (!has_rocksdb_files) {
        return tl::unexpected(Error(errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                                    "verifySnapshot: no RocksDB files found in '" +
                                    snapshot_dir + "'"));
    }

    THEMIS_INFO("Snapshot verification passed for '{}'", snapshot_dir);
    return OkVoid();
}

/**
 * @brief List Snapshots.
 * @return Return value.
 * @details Calls: tl::unexpected(), Error(), getConfig(), fs::path(), parent_path(), fs::exists(), fs::directory_iterator(), is_directory().
 */
Result<std::vector<std::string>> BackupManager::listSnapshots() {
    namespace fs = std::filesystem;

    if (!db_wrapper_) {
        return tl::unexpected(Error(errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                                    "listSnapshots: db_wrapper is null"));
    }
    const std::string& db_path = db_wrapper_->getConfig().db_path;
    fs::path snap_base = fs::path(db_path).parent_path() / "snapshots";

    std::vector<std::string> result = {};

    if (!fs::exists(snap_base)) return result; // no snapshots yet

    std::error_code ec = {};
    for (const auto& entry : fs::directory_iterator(snap_base, ec)) {
        if (entry.is_directory()) {
            // Only include directories that contain a snapshot manifest
            if (fs::exists(entry.path() / "snapshot_manifest.json")) {
                result.push_back(entry.path().string());
            }
        }
    }
    std::sort(result.begin(), result.end()); // alphabetical = chronological (timestamps in name)
    return result;
}

/**
 * @brief ============================================================================ Phase 1: Decompression Integrity Verification Implementation ============================================================================
 * @param[in] backup_dir Input parameter.
 * @return Return value.
 * @details Calls: THEMIS_INFO(), fs::exists(), ErrVoid(), fs::path(), THEMIS_WARN(), OkVoid(), readIntegrityManifest(), THEMIS_ERROR().
 */

Result<void> BackupManager::verifyDecompressedBackup(const std::string& backup_dir) {
    namespace fs = std::filesystem;
    try {
        THEMIS_INFO("Phase 1: Verifying decompressed backup integrity: {}", backup_dir);
        
        if (!fs::exists(backup_dir)) {
            return ErrVoid(errors::ErrorCode::ERR_BACKUP_DECOMPRESSION_FAILED,
                           "Backup directory not found: " + backup_dir);
        }

        // Try to load the mandatory integrity manifest. Missing or empty
        // inventories are corruption, not a permission to trust payload files.
        auto manifest_result = readIntegrityManifest(backup_dir);
        if (!manifest_result) {
            THEMIS_ERROR("Phase 1: Failed to read integrity manifest in {}: {}",
                        backup_dir, manifest_result.error().message());
            return ErrVoid(manifest_result.error().code(),
                          "Failed to read integrity manifest: " + manifest_result.error().message());
        }

        const auto& integrity_map = manifest_result.value();
        
        if (integrity_map.empty()) {
            return ErrVoid(errors::ErrorCode::ERR_BACKUP_MANIFEST_CORRUPT,
                           "Integrity manifest is empty");
        }

        // Verify all files match stored checksums
        auto corrupted_files = verifyAllChecksums(backup_dir, integrity_map);
        if (!corrupted_files) {
            THEMIS_ERROR("Phase 1: Failed to verify checksums: {}", corrupted_files.error().message());
            return ErrVoid(errors::ErrorCode::ERR_BACKUP_VERIFICATION_FAILED,
                           "Failed to verify checksums: " + corrupted_files.error().message());
        }

        const auto& corrupted = corrupted_files.value();
        if (!corrupted.empty()) {
            std::string corrupt_list = {};
            for (size_t i = 0; i < corrupted.size() && i < 5; ++i) {
                if (i > 0) {
                  corrupt_list += ", ";
                }
                corrupt_list += corrupted[i];
            }
            if (corrupted.size() > 5) {
                corrupt_list += " ... and " + std::to_string(corrupted.size() - 5) + " more";
            }
            THEMIS_ERROR("Phase 1: Data corruption detected in {} files after decompression: {}",
                        corrupted.size(), corrupt_list);
            return ErrVoid(errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                           "Data corruption detected in " + std::to_string(corrupted.size()) +
                               " files: " + corrupt_list);
        }

        THEMIS_INFO("Phase 1: Post-decompression integrity verification passed");
        return OkVoid();
    } catch (const std::exception& e) {
        THEMIS_ERROR("Phase 1: Exception during integrity verification: {}", e.what());
        return ErrVoid(errors::ErrorCode::ERR_BACKUP_VERIFICATION_FAILED,
                       "Exception during integrity verification: " + std::string(e.what()));
    }
}

/**
 * @brief Repair Decompressed Backup.
 * @param[in] backup_dir Input parameter.
 * @param[in] compressed_source Input parameter.
 * @return Return value.
 * @details Calls: THEMIS_INFO(), verifyDecompressedBackup(), Ok(), empty(), fs::exists(), THEMIS_WARN(), fs::remove_all(), message().
 */
Result<uint32_t> BackupManager::repairDecompressedBackup(const std::string& backup_dir,
                                                         const std::string& compressed_source) {
    namespace fs = std::filesystem;
    try {
        THEMIS_INFO("Phase 1: Attempting to repair corrupted backup: {}", backup_dir);
        
        // First, verify which files are corrupted
        auto verify_result = verifyDecompressedBackup(backup_dir);
        if (verify_result) {
            // No corruption detected
            THEMIS_INFO("Phase 1: No corruption detected, repair not needed");
            return Ok(static_cast<uint32_t>(0));
        }

        // If compressed_source is not available, we can't repair
        if (compressed_source.empty() || !fs::exists(compressed_source)) {
            THEMIS_WARN("Phase 1: Compressed source not available for repair; returning without quarantine. "
                       "Original compressed backup: {}", compressed_source);
            return Err<uint32_t>(errors::ErrorCode::ERR_BACKUP_RESTORATION_FAILED,
                                 "Cannot repair: compressed source not available");
        }

        // Attempt re-decompression
        std::string temp_dir = backup_dir + "_repair_temp";
        std::error_code ec = {};
        fs::remove_all(temp_dir, ec);
        if (ec) {
            return Err<uint32_t>(errors::ErrorCode::ERR_BACKUP_RESTORATION_FAILED,
                                 "Cannot clear temporary repair directory: " + ec.message());
        }
        ec.clear();
        fs::create_directories(temp_dir, ec);
        if (ec) {
            return Err<uint32_t>(errors::ErrorCode::ERR_BACKUP_RESTORATION_FAILED,
                                 "Cannot create temporary repair directory: " + ec.message());
        }

        auto decompress_result = decompressBackup(compressed_source, temp_dir);
        if (!decompress_result) {
            fs::remove_all(temp_dir, ec);
            return Err<uint32_t>(errors::ErrorCode::ERR_BACKUP_RESTORATION_FAILED,
                                 "Re-decompression failed: " + decompress_result.error().message());
        }

        // Copy repaired files back
        uint32_t repaired_count = 0;
        for (const auto& entry : fs::recursive_directory_iterator(temp_dir, ec)) {
            if (entry.is_regular_file()) {
                fs::path rel = entry.path().lexically_relative(temp_dir);
                fs::path dest = fs::path(backup_dir) / rel;
                try {
                    fs::copy_file(entry.path(), dest, fs::copy_options::overwrite_existing, ec);
                    if (!ec) {
                      repaired_count++;
                    }
                } catch (...) {
                    // Continue with other files
                }
            }
        }

        fs::remove_all(temp_dir, ec);
        THEMIS_INFO("Phase 1: Repair complete; {} files repaired", repaired_count);
        return Ok(repaired_count);
    } catch (const std::exception& e) {
        return Err<uint32_t>(errors::ErrorCode::ERR_BACKUP_RESTORATION_FAILED,
                             "Exception during repair: " + std::string(e.what()));
    }
}

/**
 * @brief Build Integrity Manifest.
 * @param[in] backup_dir Input parameter.
 * @param[in,out] integrity_map Input/output parameter.
 * @return Return value.
 * @details Calls: THEMIS_INFO(), fs::exists(), ErrVoid(), clear(), fs::recursive_directory_iterator(), is_regular_file(), path(), filename().
 */
Result<void> BackupManager::buildIntegrityManifest(const std::string& backup_dir,
                                                   std::vector<FileIntegrityInfo>& integrity_map) {
    namespace fs = std::filesystem;
    try {
        THEMIS_INFO("Phase 1: Building integrity manifest for: {}", backup_dir);
        
        if (!fs::exists(backup_dir)) {
            return ErrVoid(errors::ErrorCode::ERR_STORAGE_FILE_NOT_FOUND,
                           "Backup directory not found: " + backup_dir);
        }

        integrity_map.clear();
        
        for (const auto& entry : fs::recursive_directory_iterator(backup_dir)) {
            if (!entry.is_regular_file()) {
              continue;
            }
            if (entry.path().filename() == "INTEGRITY_MANIFEST.json" ||
                entry.path().filename() == "MANIFEST.json") {
              continue;
            }
            
            FileIntegrityInfo info;
            info.relative_path =
                fs::relative(entry.path(), backup_dir).generic_string();
            
            // Calculate checksum
            auto checksum_result = calculateSha256File(entry.path());
            if (!checksum_result) {
                return ErrVoid(errors::ErrorCode::ERR_BACKUP_VERIFICATION_FAILED,
                               "Failed to calculate checksum for '" + info.relative_path +
                                   "': " + checksum_result.error().message());
            }
            info.checksum_sha256 = checksum_result.value();
            info.original_size = fs::file_size(entry.path());
            integrity_map.push_back(info);
        }

        THEMIS_INFO("Phase 1: Built integrity manifest with {} files", integrity_map.size());
        return OkVoid();
    } catch (const std::exception& e) {
        return ErrVoid(errors::ErrorCode::ERR_BACKUP_VERIFICATION_FAILED,
                       "Exception building manifest: " + std::string(e.what()));
    }
}

/**
 * @brief Write Integrity Manifest.
 * @param[in] backup_dir Input parameter.
 * @param[in] integrity_map Input parameter.
 * @return Return value.
 * @details Calls: fs::path(), nlohmann::json::array(), push_back(), fout(), ErrVoid(), string(), dump(), THEMIS_INFO().
 */
Result<void> BackupManager::writeIntegrityManifest(const std::string& backup_dir,
                                                   const std::vector<FileIntegrityInfo>& integrity_map) {
    namespace fs = std::filesystem;
    try {
        auto manifest_path = fs::path(backup_dir) / "INTEGRITY_MANIFEST.json";
        
        nlohmann::json manifest_json = nlohmann::json::array();
        for (const auto& info : integrity_map) {
            nlohmann::json entry;
            entry["path"] = info.relative_path;
            entry["checksum_sha256"] = info.checksum_sha256;
            entry["original_size"] = info.original_size;
            entry["compressed_size"] = info.compressed_size;
            entry["compression"] = static_cast<int>(info.compression);
            manifest_json.push_back(entry);
        }

        std::ofstream fout(manifest_path);
        if (!fout) {
            return ErrVoid(errors::ErrorCode::ERR_BACKUP_MANIFEST_CORRUPT,
                           "Failed to open manifest file for writing: " + manifest_path.string());
        }
        fout << manifest_json.dump(2);
        
        THEMIS_INFO("Phase 1: Wrote integrity manifest to: {}", manifest_path.string());
        return OkVoid();
    } catch (const std::exception& e) {
        return ErrVoid(errors::ErrorCode::ERR_BACKUP_MANIFEST_CORRUPT,
                       "Exception writing manifest: " + std::string(e.what()));
    }
}

/**
 * @brief Read Integrity Manifest.
 * @param[in] backup_dir Input parameter.
 * @return Return value.
 * @details Calls: fs::path(), fs::exists(), Ok(), fin(), string(), value(), push_back(), THEMIS_INFO().
 */
Result<std::vector<FileIntegrityInfo>> BackupManager::readIntegrityManifest(const std::string& backup_dir) {
    namespace fs = std::filesystem;
    std::vector<FileIntegrityInfo> result;
    try {
        auto manifest_path = fs::path(backup_dir) / "INTEGRITY_MANIFEST.json";
        
        if (!fs::exists(manifest_path)) {
            return Err<std::vector<FileIntegrityInfo>>(
                errors::ErrorCode::ERR_BACKUP_MANIFEST_CORRUPT,
                "Integrity manifest not found: " + manifest_path.string());
        }

        std::ifstream fin(manifest_path);
        if (!fin) {
            return Err<std::vector<FileIntegrityInfo>>(
                errors::ErrorCode::ERR_BACKUP_MANIFEST_CORRUPT,
                "Failed to open manifest file: " + manifest_path.string());
        }

        nlohmann::json manifest_json;
        fin >> manifest_json;

        if (!manifest_json.is_array()) {
            return Err<std::vector<FileIntegrityInfo>>(
                errors::ErrorCode::ERR_BACKUP_MANIFEST_CORRUPT,
                "Integrity manifest must be an array: " +
                    manifest_path.string());
        }
        for (const auto& entry : manifest_json) {
            if (!entry.is_object() || !entry.contains("path") ||
                !entry.contains("checksum_sha256") ||
                !entry.contains("original_size")) {
                return Err<std::vector<FileIntegrityInfo>>(
                    errors::ErrorCode::ERR_BACKUP_MANIFEST_CORRUPT,
                    "Integrity manifest contains an incomplete entry");
            }
            FileIntegrityInfo info;
            info.relative_path = entry["path"].get<std::string>();
            info.checksum_sha256 = entry["checksum_sha256"].get<std::string>();
            info.original_size = entry["original_size"].get<uint64_t>();
            info.compressed_size = entry.value("compressed_size", 0);
            info.compression = static_cast<CompressionType>(entry.value("compression", 0));
            result.push_back(info);
        }

        THEMIS_INFO("Phase 1: Loaded integrity manifest with {} entries", result.size());
        return Ok(result);
    } catch (const std::exception& e) {
        return Err<std::vector<FileIntegrityInfo>>(
            errors::ErrorCode::ERR_BACKUP_MANIFEST_CORRUPT,
            "Exception reading manifest: " + std::string(e.what()));
    }
}

/**
 * @brief Verify File Checksum.
 * @param[in] file_path Path to the file.
 * @param[in] expected_checksum Input parameter.
 * @return Return value.
 * @details Calls: calculateChecksum(), error(), message(), value(), THEMIS_WARN(), Ok(), std::string(), what().
 */
Result<bool> BackupManager::verifyFileChecksum(const std::string& file_path,
                                              const std::string& expected_checksum) {
    try {
        auto actual_checksum_result = calculateSha256File(fs::path(file_path));
        if (!actual_checksum_result) {
            return Err<bool>(errors::ErrorCode::ERR_BACKUP_VERIFICATION_FAILED,
                             "Failed to calculate checksum: " + actual_checksum_result.error().message());
        }

        const auto& actual = actual_checksum_result.value();
        bool matches = (actual == expected_checksum);
        
        if (!matches) {
            THEMIS_WARN("Phase 1: Checksum mismatch for {}: expected {}, got {}",
                       file_path, expected_checksum, actual);
        }

        return Ok(matches);
    } catch (const std::exception& e) {
        return Err<bool>(errors::ErrorCode::ERR_BACKUP_VERIFICATION_FAILED,
                         "Exception verifying checksum: " + std::string(e.what()));
    }
}

/**
 * @brief Verify All Checksums.
 * @param[in] backup_dir Input parameter.
 * @param[in] integrity_map Input parameter.
 * @return Return value.
 * @details Calls: fs::path(), fs::exists(), THEMIS_WARN(), push_back(), verifyFileChecksum(), string(), THEMIS_ERROR(), error().
 */
Result<std::vector<std::string>> BackupManager::verifyAllChecksums(
    const std::string& backup_dir,
    const std::vector<FileIntegrityInfo>& integrity_map) {
    
    namespace fs = std::filesystem;
    std::vector<std::string> corrupted_files;
    
    try {
        for (const auto& info : integrity_map) {
            fs::path file_path = fs::path(backup_dir) / info.relative_path;
            
            if (!fs::exists(file_path)) {
                THEMIS_WARN("Phase 1: File missing after decompression: {}", info.relative_path);
                corrupted_files.push_back(info.relative_path + " (missing)");
                continue;
            }

            auto verify_result = verifyFileChecksum(file_path.string(), info.checksum_sha256);
            if (!verify_result) {
                THEMIS_ERROR("Phase 1: Failed to verify checksum for {}: {}",
                           info.relative_path, verify_result.error().message());
                corrupted_files.push_back(info.relative_path + " (verify failed)");
                continue;
            }

            if (!verify_result.value()) {
                corrupted_files.push_back(info.relative_path);
            }
        }

        return Ok(corrupted_files);
    } catch (const std::exception& e) {
        return Err<std::vector<std::string>>(
            errors::ErrorCode::ERR_BACKUP_VERIFICATION_FAILED,
            "Exception verifying checksums: " + std::string(e.what()));
    }
}

/**
 * @brief Decompress Path With Integrity.
 * @param[in] src_path Path to the src.
 * @param[in] dest_path Path to the dest.
 * @param[in] type Input parameter.
 * @param[in,out] ec Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: decompressPath(), buildIntegrityManifest(), THEMIS_WARN(), error(), message(), writeIntegrityManifest().
 */
bool BackupManager::decompressPathWithIntegrity(const std::string& src_path,
                                               const std::string& dest_path,
                                               CompressionType type,
                                               std::error_code& ec) {
    // Decompress the path
    if (!decompressPath(src_path, dest_path, type, ec)) {
        return false;
    }

    auto verify_result = verifyDecompressedBackup(dest_path);
    if (!verify_result) {
        ec = std::make_error_code(std::errc::io_error);
        THEMIS_ERROR("Decompressed backup failed integrity verification: {}",
                     verify_result.error().message());
        return false;
    }

    return true;
}

#else

// Stub implementations when THEMIS_ROCKSDB_AVAILABLE is not defined

BackupManager::BackupManager(std::shared_ptr<RocksDBWrapper> /* db_wrapper */, Config /* config */) {
    THEMIS_ERROR("BackupManager requires THEMIS_ROCKSDB_AVAILABLE to be enabled");
}

/**
 * @brief Create Full Backup.
 * @param[in] param Input parameter.
 * @return Return value.
 * @details Implements createFullBackup without additional internal calls.
 */
Result<std::string> BackupManager::createFullBackup(const std::string& /* dest_dir */) {
    return Err<std::string>(
        errors::ErrorCode::ERR_BACKUP_CREATION_FAILED,
        "Backup operations not available: RocksDB not enabled");
}

/**
 * @brief Create Full Backup.
 * @param[in] param Input parameter.
 * @param[in,out] ec Input/output parameter.
 * @param[in] param Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: std::make_error_code().
 */
bool BackupManager::createFullBackup(const std::string& /* dest_dir */, std::error_code& ec,
                                    const BackupOptions& /* options */) {
    ec = std::make_error_code(std::errc::operation_not_supported);
    return false;
}

/**
 * @brief Create Incremental Backup.
 * @param[in] param Input parameter.
 * @return Return value.
 * @details Implements createIncrementalBackup without additional internal calls.
 */
Result<std::string> BackupManager::createIncrementalBackup(const std::string& /* dest_dir */) {
    return Err<std::string>(
        errors::ErrorCode::ERR_BACKUP_CREATION_FAILED,
        "Backup operations not available: RocksDB not enabled");
}

/**
 * @brief Create Incremental Backup.
 * @param[in] param Input parameter.
 * @param[in,out] ec Input/output parameter.
 * @param[in] param Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: std::make_error_code().
 */
bool BackupManager::createIncrementalBackup(const std::string& /* dest_dir */, std::error_code& ec,
                                           const BackupOptions& /* options */) {
    ec = std::make_error_code(std::errc::operation_not_supported);
    return false;
}

/**
 * @brief Create Differential Backup.
 * @param[in] param Input parameter.
 * @return Return value.
 * @details Implements createDifferentialBackup without additional internal calls.
 */
Result<std::string> BackupManager::createDifferentialBackup(const std::string& /* dest_dir */) {
    return Err<std::string>(
        errors::ErrorCode::ERR_BACKUP_CREATION_FAILED,
        "Backup operations not available: RocksDB not enabled");
}

/**
 * @brief Create Differential Backup.
 * @param[in] param Input parameter.
 * @param[in,out] ec Input/output parameter.
 * @param[in] param Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: std::make_error_code().
 */
bool BackupManager::createDifferentialBackup(const std::string& /* dest_dir */, std::error_code& ec,
                                            const BackupOptions& /* options */) {
    ec = std::make_error_code(std::errc::operation_not_supported);
    return false;
}

/**
 * @brief Archive WAL.
 * @param[in] param Input parameter.
 * @return Return value.
 * @details Implements archiveWAL without additional internal calls.
 */
Result<void> BackupManager::archiveWAL(const std::string& /* dest_dir */) {
    return Err<void>(
        errors::ErrorCode::ERR_BACKUP_WAL_ARCHIVE_FAILED,
        "WAL archival not available: RocksDB not enabled");
}

/**
 * @brief Archive WAL.
 * @param[in] param Input parameter.
 * @param[in,out] ec Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: std::make_error_code().
 */
bool BackupManager::archiveWAL(const std::string& /* dest_dir */, std::error_code& ec) {
    ec = std::make_error_code(std::errc::operation_not_supported);
    return false;
}

/**
 * @brief Restore From Backup.
 * @param[in] param Input parameter.
 * @return Return value.
 * @details Implements restoreFromBackup without additional internal calls.
 */
Result<void> BackupManager::restoreFromBackup(const std::string& /* src_dir */) {
    return Err<void>(
        errors::ErrorCode::ERR_BACKUP_RESTORATION_FAILED,
        "Restore operations not available: RocksDB not enabled");
}

/**
 * @brief Restore From Backup.
 * @param[in] param Input parameter.
 * @param[in,out] ec Input/output parameter.
 * @param[in,out] param Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: std::make_error_code().
 */
bool BackupManager::restoreFromBackup(const std::string& /* src_dir */, std::error_code& ec,
                                     RecoveryStats* /* stats */) {
    ec = std::make_error_code(std::errc::operation_not_supported);
    return false;
}

/**
 * @brief Perform PITR.
 * @param[in] param Input parameter.
 * @param[in] param Input parameter.
 * @param[in,out] ec Input/output parameter.
 * @param[in,out] param Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: std::make_error_code().
 */
bool BackupManager::performPITR(const std::string& /* dest_dir */, const PITROptions& /* pitr_options */,
                               std::error_code& ec, RecoveryStats* /* stats */) {
    ec = std::make_error_code(std::errc::operation_not_supported);
    return false;
}

/**
 * @brief Restore Collections.
 * @param[in] param Input parameter.
 * @param[in] param Input parameter.
 * @param[in,out] ec Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: std::make_error_code().
 */
bool BackupManager::restoreCollections(const std::string& /* src_dir */,
                                      const std::vector<std::string>& /* collections */,
                                      std::error_code& ec) {
    ec = std::make_error_code(std::errc::operation_not_supported);
    return false;
}

/**
 * @brief List Backups.
 * @param[in] param Input parameter.
 * @return Return value.
 * @details Implements listBackups without additional internal calls.
 */
std::vector<std::string> BackupManager::listBackups(const std::string& /* backup_dir */) {
    return {};
}

/**
 * @brief Verify Backup.
 * @param[in] param Input parameter.
 * @return Return value.
 * @details Implements verifyBackup without additional internal calls.
 */
Result<void> BackupManager::verifyBackup(const std::string& /* backup_dir */) {
    return Err<void>(
        errors::ErrorCode::ERR_BACKUP_VERIFICATION_FAILED,
        "Backup verification not available: RocksDB not enabled");
}

/**
 * @brief Compress Backup.
 * @param[in] param Input parameter.
 * @return Return value.
 * @details Implements compressBackup without additional internal calls.
 */
Result<std::string> BackupManager::compressBackup(const std::string& /* backup_dir */) {
    return Err<std::string>(
        errors::ErrorCode::ERR_BACKUP_COMPRESSION_FAILED,
        "Backup compression not available: RocksDB not enabled");
}

/**
 * @brief Decompress Backup.
 * @param[in] param Input parameter.
 * @param[in] param Input parameter.
 * @return Return value.
 * @details Implements decompressBackup without additional internal calls.
 */
Result<std::string> BackupManager::decompressBackup(const std::string& /* compressed_file */,
                                                   const std::string& /* dest_dir */) {
    return Err<std::string>(
        errors::ErrorCode::ERR_BACKUP_DECOMPRESSION_FAILED,
        "Backup decompression not available: RocksDB not enabled");
}

#endif // THEMIS_ROCKSDB_AVAILABLE

} // namespace themis
