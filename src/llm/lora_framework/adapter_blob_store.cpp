/**
 * @file adapter_blob_store.cpp
 * @brief Durable file-backed adapter CAS with bounded streaming I/O.
 */

#include "llm/lora_framework/adapter_blob_store.h"

#include <nlohmann/json.hpp>
#include <openssl/evp.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <fstream>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

namespace themis::llm::lora {
namespace {

constexpr std::size_t kIoBufferBytes = 64U * 1024U;
constexpr std::size_t kMaxPublicationGrants = 4096U;
constexpr std::size_t kMaxGrantDigests = 256U;
constexpr std::size_t kMaxGrantRecordBytes = 20U * 1024U;
constexpr std::size_t kMaxVersionReferences = 65536U;
constexpr std::size_t kMaxVersionReferenceDigests = 65536U;
constexpr std::uint64_t kMaxGrantTimestamp = 253402300799ULL;
constexpr std::string_view kGrantRecordHeader =
    "themisdb.lora.publication-grant.v1\n";
constexpr std::string_view kVersionReferenceHeader =
    "themisdb.lora.version-reference.v1\n";
constexpr std::string_view kReceiveProgressHeader =
    "themisdb.lora.receive-progress.v1\n";
using Digest = AdapterMerkle::Digest;
using Grant = AdapterBlobStore::PublicationGrant;
using VersionReference = AdapterBlobStore::VersionReference;
using ReceiveMetadata = AdapterBlobStore::ReceiveMetadata;
using Json = nlohmann::json;

struct DurableVersionReference final {
    VersionReference reference;
    std::optional<std::uint64_t> eligible_after_unix_s;
};

class BlobIntegrityError final : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

[[nodiscard]] bool isLowerHexDigest(const std::string_view digest) noexcept {
    return digest.size() == 64U &&
        std::all_of(digest.begin(), digest.end(), [](const char byte) {
            return (byte >= '0' && byte <= '9') ||
                   (byte >= 'a' && byte <= 'f');
        });
}

void validateDigest(const std::string_view digest) {
    if (!isLowerHexDigest(digest)) {
        throw std::invalid_argument(
            "adapter blob digest must be 64 lowercase hexadecimal characters");
    }
}

void validateExtension(const std::string_view extension) {
    const auto isAlphanumeric = [](const char byte) {
        return (byte >= 'a' && byte <= 'z') ||
               (byte >= '0' && byte <= '9');
    };
    if (extension.empty() || extension.size() > 16U ||
        !isAlphanumeric(extension.front()) ||
        !std::all_of(extension.begin(), extension.end(), [&](const char byte) {
            return isAlphanumeric(byte) || byte == '_' || byte == '-';
        })) {
        throw std::invalid_argument(
            "adapter blob extension must be 1-16 safe lowercase ASCII characters");
    }
}

[[nodiscard]] bool isSafeIdentifier(const std::string_view value) noexcept {
    if (value.empty() || value.size() > 128U) {
        return false;
    }
    const auto isAlphanumeric = [](const unsigned char byte) noexcept {
        return (byte >= 'A' && byte <= 'Z') ||
               (byte >= 'a' && byte <= 'z') ||
               (byte >= '0' && byte <= '9');
    };
    if (!isAlphanumeric(static_cast<unsigned char>(value.front()))) {
        return false;
    }
    return std::all_of(value.begin() + 1, value.end(), [&](const char character) {
        const auto byte = static_cast<unsigned char>(character);
        return isAlphanumeric(byte) || byte == '_' || byte == '-' ||
               byte == '.' || byte == ':';
    });
}

[[nodiscard]] bool isUuidV4(const std::string_view value) noexcept {
    if (value.size() != 36U) {
        return false;
    }
    for (std::size_t index = 0; index < value.size(); ++index) {
        if (index == 8U || index == 13U || index == 18U || index == 23U) {
            if (value[index] != '-') {
                return false;
            }
            continue;
        }
        const auto byte = value[index];
        if (!((byte >= '0' && byte <= '9') ||
              (byte >= 'a' && byte <= 'f'))) {
            return false;
        }
    }
    return value[14] == '4' &&
        (value[19] == '8' || value[19] == '9' ||
         value[19] == 'a' || value[19] == 'b');
}

void validatePublicationGrant(const Grant& grant) {
    if (!isSafeIdentifier(grant.shard_id)) {
        throw std::invalid_argument(
            "publication grant shard_id is not a safe identifier");
    }
    if (!isUuidV4(grant.request_id)) {
        throw std::invalid_argument(
            "publication grant request_id must be a lowercase UUIDv4");
    }
    if (grant.digests.empty() || grant.digests.size() > kMaxGrantDigests) {
        throw std::invalid_argument(
            "publication grant must contain 1-256 digests");
    }
    std::string_view previous;
    for (const auto& digest : grant.digests) {
        validateDigest(digest);
        if (!previous.empty() && previous >= digest) {
            throw std::invalid_argument(
                "publication grant digests must be sorted and unique");
        }
        previous = digest;
    }
    if (grant.created_at_unix_s > kMaxGrantTimestamp) {
        throw std::invalid_argument(
            "publication grant timestamp exceeds year 9999");
    }
}

void validateVersionReference(const VersionReference& reference) {
    if (!isSafeIdentifier(reference.shard_id) ||
        !isSafeIdentifier(reference.adapter_id) || reference.version == 0U) {
        throw std::invalid_argument(
            "adapter version reference has an invalid identity");
    }
    if (reference.digests.empty() ||
        reference.digests.size() > kMaxGrantDigests) {
        throw std::invalid_argument(
            "adapter version reference must contain 1-256 digests");
    }
    std::string_view previous;
    for (const auto& digest : reference.digests) {
        validateDigest(digest);
        if (!previous.empty() && previous >= digest) {
            throw std::invalid_argument(
                "adapter version reference digests must be sorted and unique");
        }
        previous = digest;
    }
}

[[nodiscard]] bool sameVersionReference(
    const VersionReference& left,
    const VersionReference& right) noexcept {
    return left.shard_id == right.shard_id &&
        left.adapter_id == right.adapter_id &&
        left.version == right.version &&
        left.digests == right.digests;
}

[[nodiscard]] std::string versionReferenceIdentity(
    const VersionReference& reference) {
    return reference.shard_id + '\0' + reference.adapter_id + '\0' +
        std::to_string(reference.version);
}

[[nodiscard]] std::string versionReferenceFilename(
    const VersionReference& reference) {
    const auto identity = versionReferenceIdentity(reference);
    const auto bytes =
        std::as_bytes(std::span(identity.data(), identity.size()));
    return AdapterMerkle::toHex(AdapterMerkle::sha256(bytes)) + ".ref";
}

[[nodiscard]] Json versionReferencePayload(
    const DurableVersionReference& record) {
    Json payload = Json::object();
    payload["adapter_id"] = record.reference.adapter_id;
    payload["digests"] = record.reference.digests;
    payload["eligible_after_unix_s"] =
        record.eligible_after_unix_s
        ? Json(*record.eligible_after_unix_s)
        : Json(nullptr);
    payload["shard_id"] = record.reference.shard_id;
    payload["version"] = record.reference.version;
    return payload;
}

[[nodiscard]] std::string serializeVersionReference(
    const DurableVersionReference& record) {
    const auto payload = versionReferencePayload(record).dump();
    const auto payload_bytes =
        std::as_bytes(std::span(payload.data(), payload.size()));
    return std::string(kVersionReferenceHeader) + payload + "\n" +
        AdapterMerkle::toHex(AdapterMerkle::sha256(payload_bytes)) + "\n";
}

[[nodiscard]] DurableVersionReference deserializeVersionReference(
    const std::string_view encoded,
    const std::string_view expected_filename) {
    const auto invalidRecord = []() -> std::runtime_error {
        return std::runtime_error(
            "invalid durable adapter version-reference record");
    };
    if (encoded.size() > kMaxGrantRecordBytes ||
        !encoded.starts_with(kVersionReferenceHeader)) {
        throw invalidRecord();
    }
    const auto payload_begin = kVersionReferenceHeader.size();
    const auto payload_end = encoded.find('\n', payload_begin);
    const auto checksum_end = payload_end == std::string_view::npos
        ? std::string_view::npos
        : encoded.find('\n', payload_end + 1U);
    if (payload_end == std::string_view::npos ||
        checksum_end != encoded.size() - 1U ||
        encoded.find('\n', checksum_end + 1U) != std::string_view::npos) {
        throw invalidRecord();
    }
    const auto payload = encoded.substr(
        payload_begin, payload_end - payload_begin);
    const auto checksum = encoded.substr(
        payload_end + 1U, checksum_end - payload_end - 1U);
    if (!isLowerHexDigest(checksum) ||
        AdapterMerkle::toHex(AdapterMerkle::sha256(
            std::as_bytes(std::span(payload.data(), payload.size())))) !=
            checksum) {
        throw std::runtime_error(
            "adapter version-reference checksum mismatch");
    }

    try {
        const auto json = Json::parse(payload.begin(), payload.end());
        if (!json.is_object() || json.size() != 5U ||
            !json.contains("adapter_id") || !json["adapter_id"].is_string() ||
            !json.contains("digests") || !json["digests"].is_array() ||
            !json.contains("eligible_after_unix_s") ||
            !json.contains("shard_id") || !json["shard_id"].is_string() ||
            !json.contains("version") ||
            !json["version"].is_number_unsigned()) {
            throw invalidRecord();
        }
        DurableVersionReference record;
        record.reference.adapter_id =
            json["adapter_id"].get<std::string>();
        record.reference.shard_id = json["shard_id"].get<std::string>();
        record.reference.version = json["version"].get<std::uint64_t>();
        for (const auto& digest : json["digests"]) {
            if (!digest.is_string()) {
                throw invalidRecord();
            }
            record.reference.digests.push_back(digest.get<std::string>());
        }
        if (!json["eligible_after_unix_s"].is_null()) {
            if (!json["eligible_after_unix_s"].is_number_unsigned()) {
                throw invalidRecord();
            }
            record.eligible_after_unix_s =
                json["eligible_after_unix_s"].get<std::uint64_t>();
            if (*record.eligible_after_unix_s > kMaxGrantTimestamp) {
                throw invalidRecord();
            }
        }
        validateVersionReference(record.reference);
        const auto canonical_payload = versionReferencePayload(record).dump();
        if (versionReferenceFilename(record.reference) != expected_filename ||
            std::string_view(canonical_payload) != payload) {
            throw invalidRecord();
        }
        return record;
    } catch (const nlohmann::json::exception&) {
        throw invalidRecord();
    } catch (const std::invalid_argument&) {
        throw invalidRecord();
    }
}

[[nodiscard]] DurableVersionReference readVersionReferenceRecord(
    const std::filesystem::path& path,
    const std::string_view expected_filename) {
    const auto status = std::filesystem::symlink_status(path);
    if (std::filesystem::is_symlink(status) ||
        !std::filesystem::is_regular_file(status)) {
        throw std::runtime_error(
            "adapter version-reference path is not a regular file");
    }
    const auto size = std::filesystem::file_size(path);
    if (size == 0U || size > kMaxGrantRecordBytes) {
        throw std::runtime_error(
            "adapter version-reference record has invalid size");
    }
    std::ifstream input(path, std::ios::binary);
    if (!input.is_open()) {
        throw std::runtime_error(
            "unable to read adapter version-reference record");
    }
    std::string encoded(static_cast<std::size_t>(size), '\0');
    input.read(encoded.data(), static_cast<std::streamsize>(encoded.size()));
    if (input.gcount() != static_cast<std::streamsize>(encoded.size()) ||
        input.peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error(
            "adapter version-reference record changed while reading");
    }
    return deserializeVersionReference(encoded, expected_filename);
}

[[nodiscard]] bool sameGrant(const Grant& left, const Grant& right) noexcept {
    return left.shard_id == right.shard_id &&
        left.digests == right.digests &&
        left.request_id == right.request_id &&
        left.created_at_unix_s == right.created_at_unix_s;
}

[[nodiscard]] Json grantPayload(const Grant& grant) {
    Json payload = Json::object();
    payload["created_at_unix_s"] = grant.created_at_unix_s;
    payload["digests"] = grant.digests;
    payload["request_id"] = grant.request_id;
    payload["shard_id"] = grant.shard_id;
    return payload;
}

[[nodiscard]] std::string serializeGrant(const Grant& grant) {
    const auto payload = grantPayload(grant).dump();
    const auto payload_bytes =
        std::as_bytes(std::span(payload.data(), payload.size()));
    return std::string(kGrantRecordHeader) + payload + "\n" +
        AdapterMerkle::toHex(AdapterMerkle::sha256(payload_bytes)) + "\n";
}

[[nodiscard]] Grant deserializeGrant(
    const std::string_view record,
    const std::string_view expected_request_id) {
    const auto invalidRecord = []() -> std::runtime_error {
        return std::runtime_error("invalid durable publication-grant record");
    };
    if (record.size() > kMaxGrantRecordBytes ||
        !record.starts_with(kGrantRecordHeader)) {
        throw invalidRecord();
    }
    const auto payload_begin = kGrantRecordHeader.size();
    const auto payload_end = record.find('\n', payload_begin);
    if (payload_end == std::string_view::npos) {
        throw invalidRecord();
    }
    const auto checksum_end = record.find('\n', payload_end + 1U);
    if (checksum_end != record.size() - 1U ||
        record.find('\n', checksum_end + 1U) != std::string_view::npos) {
        throw invalidRecord();
    }
    const auto payload = record.substr(
        payload_begin, payload_end - payload_begin);
    const auto checksum = record.substr(
        payload_end + 1U, checksum_end - payload_end - 1U);
    if (!isLowerHexDigest(checksum)) {
        throw invalidRecord();
    }
    const auto payload_bytes =
        std::as_bytes(std::span(payload.data(), payload.size()));
    if (AdapterMerkle::toHex(AdapterMerkle::sha256(payload_bytes)) != checksum) {
        throw std::runtime_error("publication-grant checksum mismatch");
    }

    try {
        const auto json = Json::parse(payload.begin(), payload.end());
        if (!json.is_object() || json.size() != 4U ||
            !json.contains("created_at_unix_s") ||
            !json["created_at_unix_s"].is_number_unsigned() ||
            !json.contains("digests") || !json["digests"].is_array() ||
            !json.contains("request_id") || !json["request_id"].is_string() ||
            !json.contains("shard_id") || !json["shard_id"].is_string()) {
            throw invalidRecord();
        }
        Grant grant;
        grant.created_at_unix_s =
            json["created_at_unix_s"].get<std::uint64_t>();
        grant.request_id = json["request_id"].get<std::string>();
        grant.shard_id = json["shard_id"].get<std::string>();
        for (const auto& digest : json["digests"]) {
            if (!digest.is_string()) {
                throw invalidRecord();
            }
            grant.digests.push_back(digest.get<std::string>());
        }
        validatePublicationGrant(grant);
        const auto canonical_payload = grantPayload(grant).dump();
        if (grant.request_id != expected_request_id ||
            std::string_view(canonical_payload) != payload) {
            throw invalidRecord();
        }
        return grant;
    } catch (const nlohmann::json::exception&) {
        throw invalidRecord();
    } catch (const std::invalid_argument&) {
        throw invalidRecord();
    }
}

[[nodiscard]] Grant readGrantRecord(
    const std::filesystem::path& path,
    const std::string_view expected_request_id) {
    const auto status = std::filesystem::symlink_status(path);
    if (std::filesystem::is_symlink(status) ||
        !std::filesystem::is_regular_file(status)) {
        throw std::runtime_error(
            "durable publication-grant path is not a regular file");
    }
    const auto size = std::filesystem::file_size(path);
    if (size == 0U || size > kMaxGrantRecordBytes) {
        throw std::runtime_error(
            "durable publication-grant record has invalid size");
    }
    std::ifstream input(path, std::ios::binary);
    if (!input.is_open()) {
        throw std::runtime_error(
            "unable to read durable publication-grant record");
    }
    std::string record(static_cast<std::size_t>(size), '\0');
    input.read(record.data(), static_cast<std::streamsize>(record.size()));
    if (input.gcount() != static_cast<std::streamsize>(record.size()) ||
        input.peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error(
            "durable publication-grant record changed while reading");
    }
    return deserializeGrant(record, expected_request_id);
}

[[nodiscard]] std::filesystem::path grantPath(
    const std::filesystem::path& root,
    const std::string_view request_id) {
    return root / "publication_grants" /
        (std::string(request_id) + ".grant");
}

[[nodiscard]] std::filesystem::path versionReferencesDirectory(
    const std::filesystem::path& root) {
    return root / "version_references";
}

[[nodiscard]] std::filesystem::path versionReferencePath(
    const std::filesystem::path& root,
    const VersionReference& reference) {
    return versionReferencesDirectory(root) /
        versionReferenceFilename(reference);
}

[[nodiscard]] std::runtime_error ioError(
    const char* operation,
#ifdef _WIN32
    const DWORD error = GetLastError()
#else
    const int error = errno
#endif
) {
    return std::runtime_error(
        std::string(operation) + " failed: " +
        std::system_category().message(static_cast<int>(error)));
}

class DigestContext final {
public:
    DigestContext()
        : context_(EVP_MD_CTX_new(), &EVP_MD_CTX_free) {
        if (!context_ ||
            EVP_DigestInit_ex(context_.get(), EVP_sha256(), nullptr) != 1) {
            throw std::runtime_error("OpenSSL SHA-256 initialization failed");
        }
    }

    void update(const std::span<const std::byte> bytes) {
        if (!bytes.empty() &&
            EVP_DigestUpdate(context_.get(), bytes.data(), bytes.size()) != 1) {
            throw std::runtime_error("OpenSSL SHA-256 update failed");
        }
    }

    [[nodiscard]] Digest finish() {
        Digest digest{};
        unsigned int length = 0;
        if (EVP_DigestFinal_ex(
                context_.get(),
                reinterpret_cast<unsigned char*>(digest.data()),
                &length) != 1 ||
            length != digest.size()) {
            throw std::runtime_error("OpenSSL SHA-256 finalization failed");
        }
        return digest;
    }

private:
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context_;
};

class InputFile final {
public:
    explicit InputFile(const std::filesystem::path& path) {
#ifdef _WIN32
        handle_ = CreateFileW(
            path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
            OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (handle_ == INVALID_HANDLE_VALUE) {
            throw ioError("opening adapter input file");
        }
#else
        descriptor_ = ::open(path.c_str(), O_RDONLY
#ifdef O_CLOEXEC
                             | O_CLOEXEC
#endif
        );
        if (descriptor_ < 0) {
            throw ioError("opening adapter input file");
        }
        struct stat info {};
        if (::fstat(descriptor_, &info) != 0) {
            const auto saved_error = errno;
            ::close(descriptor_);
            descriptor_ = -1;
            throw ioError("validating adapter input file", saved_error);
        }
        if (!S_ISREG(info.st_mode)) {
            ::close(descriptor_);
            descriptor_ = -1;
            throw ioError("validating adapter input file", EINVAL);
        }
#endif
    }

    ~InputFile() {
#ifdef _WIN32
        if (handle_ != INVALID_HANDLE_VALUE) {
            CloseHandle(handle_);
        }
#else
        if (descriptor_ >= 0) {
            ::close(descriptor_);
        }
#endif
    }

    InputFile(const InputFile&) = delete;
    InputFile& operator=(const InputFile&) = delete;

    [[nodiscard]] std::size_t read(const std::span<std::byte> buffer) {
#ifdef _WIN32
        DWORD bytes_read = 0;
        const auto request = static_cast<DWORD>(
            std::min<std::size_t>(buffer.size(), MAXDWORD));
        if (!ReadFile(handle_, buffer.data(), request, &bytes_read, nullptr)) {
            throw ioError("reading adapter input file");
        }
        return static_cast<std::size_t>(bytes_read);
#else
        while (true) {
            const auto result = ::read(descriptor_, buffer.data(), buffer.size());
            if (result >= 0) {
                return static_cast<std::size_t>(result);
            }
            if (errno != EINTR) {
                throw ioError("reading adapter input file");
            }
        }
#endif
    }

    void readExact(std::span<std::byte> buffer) {
        std::size_t offset = 0;
        while (offset < buffer.size()) {
            const auto count = read(buffer.subspan(offset));
            if (count == 0) {
                throw std::runtime_error("unexpected end of adapter blob");
            }
            offset += count;
        }
    }

    void seek(const std::uint64_t offset) {
#ifdef _WIN32
        LARGE_INTEGER position{};
        position.QuadPart = static_cast<LONGLONG>(offset);
        if (!SetFilePointerEx(handle_, position, nullptr, FILE_BEGIN)) {
            throw ioError("seeking adapter input file");
        }
#else
        if (offset > static_cast<std::uint64_t>(
                         std::numeric_limits<off_t>::max()) ||
            ::lseek(descriptor_, static_cast<off_t>(offset), SEEK_SET) < 0) {
            throw ioError("seeking adapter input file");
        }
#endif
    }

    void close() {
#ifdef _WIN32
        if (handle_ == INVALID_HANDLE_VALUE) {
            return;
        }
        const auto handle = handle_;
        handle_ = INVALID_HANDLE_VALUE;
        if (!CloseHandle(handle)) {
            throw ioError("closing adapter input file");
        }
#else
        if (descriptor_ < 0) {
            return;
        }
        const auto descriptor = descriptor_;
        descriptor_ = -1;
        if (::close(descriptor) != 0) {
            throw ioError("closing adapter input file");
        }
#endif
    }

    [[nodiscard]] std::uint64_t size() const {
#ifdef _WIN32
        LARGE_INTEGER value{};
        if (!GetFileSizeEx(handle_, &value) || value.QuadPart < 0) {
            throw ioError("getting adapter file size");
        }
        return static_cast<std::uint64_t>(value.QuadPart);
#else
        struct stat info {};
        if (::fstat(descriptor_, &info) != 0 || info.st_size < 0) {
            throw ioError("getting adapter file size");
        }
        return static_cast<std::uint64_t>(info.st_size);
#endif
    }

private:
#ifdef _WIN32
    HANDLE handle_{INVALID_HANDLE_VALUE};
#else
    int descriptor_{-1};
#endif
};

class StagingFile final {
public:
    explicit StagingFile(const std::filesystem::path& path) : path_(path) {
#ifdef _WIN32
        handle_ = CreateFileW(
            path_.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
            CREATE_NEW, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH,
            nullptr);
        if (handle_ == INVALID_HANDLE_VALUE) {
            throw ioError("creating adapter staging file");
        }
#else
        descriptor_ = ::open(
            path_.c_str(), O_WRONLY | O_CREAT | O_EXCL
#ifdef O_CLOEXEC
                | O_CLOEXEC
#endif
            , S_IRUSR | S_IWUSR);
        if (descriptor_ < 0) {
            throw ioError("creating adapter staging file");
        }
#endif
    }

    ~StagingFile() {
        closeNoThrow();
        if (remove_on_destroy_) {
            std::error_code ignored;
            std::filesystem::remove(path_, ignored);
        }
    }

    StagingFile(const StagingFile&) = delete;
    StagingFile& operator=(const StagingFile&) = delete;

    void writeAll(const std::span<const std::byte> bytes) {
        std::size_t offset = 0;
        while (offset < bytes.size()) {
#ifdef _WIN32
            DWORD written = 0;
            const auto request = static_cast<DWORD>(
                std::min<std::size_t>(bytes.size() - offset, MAXDWORD));
            if (!WriteFile(
                    handle_, bytes.data() + offset, request, &written, nullptr) ||
                written == 0) {
                throw ioError("writing adapter staging file");
            }
            offset += static_cast<std::size_t>(written);
#else
            const auto written =
                ::write(descriptor_, bytes.data() + offset, bytes.size() - offset);
            if (written > 0) {
                offset += static_cast<std::size_t>(written);
            } else if (written < 0 && errno == EINTR) {
                continue;
            } else {
                throw ioError("writing adapter staging file");
            }
#endif
        }
    }

    void flushAndClose() {
#ifdef _WIN32
        if (!FlushFileBuffers(handle_)) {
            throw ioError("flushing adapter staging file");
        }
        if (!CloseHandle(handle_)) {
            handle_ = INVALID_HANDLE_VALUE;
            throw ioError("closing adapter staging file");
        }
        handle_ = INVALID_HANDLE_VALUE;
#else
        while (::fsync(descriptor_) != 0) {
            if (errno != EINTR) {
                throw ioError("flushing adapter staging file");
            }
        }
        if (::close(descriptor_) != 0) {
            descriptor_ = -1;
            throw ioError("closing adapter staging file");
        }
        descriptor_ = -1;
#endif
    }

    [[nodiscard]] const std::filesystem::path& path() const noexcept {
        return path_;
    }

    void retain() noexcept {
        remove_on_destroy_ = false;
    }

    void removeStaging() {
        std::error_code error;
        std::filesystem::remove(path_, error);
        if (error) {
            throw std::system_error(
                error, "removing adapter staging file");
        }
    }

private:
    void closeNoThrow() noexcept {
#ifdef _WIN32
        if (handle_ != INVALID_HANDLE_VALUE) {
            CloseHandle(handle_);
            handle_ = INVALID_HANDLE_VALUE;
        }
#else
        if (descriptor_ >= 0) {
            ::close(descriptor_);
            descriptor_ = -1;
        }
#endif
    }

    std::filesystem::path path_;
    bool remove_on_destroy_{true};
#ifdef _WIN32
    HANDLE handle_{INVALID_HANDLE_VALUE};
#else
    int descriptor_{-1};
#endif
};

void syncDirectory(const std::filesystem::path& path) {
#ifdef _WIN32
    HANDLE directory = CreateFileW(
        path.c_str(), GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (directory == INVALID_HANDLE_VALUE) {
        throw ioError("opening directory for durability flush");
    }
    const auto flushed = FlushFileBuffers(directory);
    const auto error = flushed ? ERROR_SUCCESS : GetLastError();
    CloseHandle(directory);
    if (!flushed) {
        throw ioError("flushing directory metadata", error);
    }
#else
    int flags = O_RDONLY;
#ifdef O_DIRECTORY
    flags |= O_DIRECTORY;
#endif
#ifdef O_CLOEXEC
    flags |= O_CLOEXEC;
#endif
    const int descriptor = ::open(path.c_str(), flags);
    if (descriptor < 0) {
        throw ioError("opening directory for durability flush");
    }
    int result = 0;
    do {
        result = ::fsync(descriptor);
    } while (result != 0 && errno == EINTR);
    const auto saved_error = errno;
    ::close(descriptor);
    if (result != 0) {
        throw ioError("flushing directory metadata", saved_error);
    }
#endif
}

void ensureDurableDirectory(const std::filesystem::path& directory) {
    std::vector<std::filesystem::path> missing;
    auto current = directory;
    while (!current.empty()) {
        const auto status = std::filesystem::symlink_status(current);
        if (std::filesystem::exists(status)) {
            if (!std::filesystem::is_directory(status)) {
                throw std::runtime_error(
                    "adapter CAS path contains a non-directory or symlink");
            }
            break;
        }
        missing.push_back(current);
        const auto parent = current.parent_path();
        if (parent == current) {
            break;
        }
        current = parent;
    }

    for (auto item = missing.rbegin(); item != missing.rend(); ++item) {
        // Another writer may create the same digest-prefix directory first.
        if (!std::filesystem::create_directory(*item)) {
            const auto status = std::filesystem::symlink_status(*item);
            if (std::filesystem::is_symlink(status) ||
                !std::filesystem::is_directory(status)) {
                throw std::runtime_error(
                    "adapter CAS directory creation raced with an invalid entry");
            }
        }
        const auto parent = item->parent_path();
        if (!parent.empty()) {
            syncDirectory(parent);
        }
        syncDirectory(*item);
    }
    if (missing.empty()) {
        syncDirectory(directory);
    }
}

[[nodiscard]] std::uint64_t scanStoredBytes(
    const std::filesystem::path& directory) {
    std::uint64_t total = 0;
    for (std::filesystem::recursive_directory_iterator item(directory), end;
         item != end; ++item) {
        const auto status = item->symlink_status();
        if (std::filesystem::is_symlink(status)) {
            throw std::runtime_error("symlinks are not allowed in adapter CAS");
        }
        if (!std::filesystem::is_regular_file(status)) {
            if (!std::filesystem::is_directory(status)) {
                throw std::runtime_error(
                    "unexpected non-file entry in adapter CAS");
            }
            continue;
        }
        const auto size = item->file_size();
        if (size > std::numeric_limits<std::uint64_t>::max() - total) {
            throw std::length_error("adapter CAS byte count overflow");
        }
        total += size;
    }
    return total;
}

[[nodiscard]] std::filesystem::path makeStagingPath(
    const std::filesystem::path& staging_directory,
    const std::string_view digest) {
    static std::atomic<std::uint64_t> sequence{0};
#ifdef _WIN32
    const auto process_id = static_cast<std::uint64_t>(GetCurrentProcessId());
#else
    const auto process_id = static_cast<std::uint64_t>(::getpid());
#endif
    const auto thread_id = std::hash<std::thread::id>{}(std::this_thread::get_id());
    const auto serial = sequence.fetch_add(1, std::memory_order_relaxed);
    return staging_directory /
        (std::string(digest) + "-" + std::to_string(process_id) + "-" +
         std::to_string(thread_id) + "-" + std::to_string(serial) + ".part");
}

struct ReceiveProgress final {
    ReceiveMetadata metadata;
    std::uint64_t next_index{0};
};

[[nodiscard]] std::filesystem::path receivePartPath(
    const std::filesystem::path& root,
    const std::string_view digest) {
    return root / "staging" / (std::string(digest) + ".part");
}

[[nodiscard]] std::filesystem::path receiveProgressPath(
    const std::filesystem::path& root,
    const std::string_view digest) {
    return root / "staging" / (std::string(digest) + ".progress");
}

[[nodiscard]] Json receivePayload(const ReceiveProgress& progress) {
    Json payload = Json::object();
    payload["chunk_count"] = progress.metadata.chunk_count;
    payload["extension"] = progress.metadata.extension;
    payload["merkle_root"] =
        AdapterMerkle::toHex(progress.metadata.merkle_root);
    payload["next_index"] = progress.next_index;
    payload["sha256"] = progress.metadata.sha256;
    payload["size_bytes"] = progress.metadata.size_bytes;
    return payload;
}

[[nodiscard]] std::string serializeReceiveProgress(
    const ReceiveProgress& progress) {
    const auto payload = receivePayload(progress).dump();
    const auto payload_bytes =
        std::as_bytes(std::span(payload.data(), payload.size()));
    return std::string(kReceiveProgressHeader) + payload + "\n" +
        AdapterMerkle::toHex(AdapterMerkle::sha256(payload_bytes)) + "\n";
}

[[nodiscard]] std::uint64_t expectedChunkCount(const std::uint64_t size) {
    return ((size - 1U) / AdapterMerkle::kChunkBytes) + 1U;
}

void validateReceiveMetadata(const ReceiveMetadata& metadata,
                             const std::uint64_t max_blob_bytes) {
    validateDigest(metadata.sha256);
    validateExtension(metadata.extension);
    if (metadata.size_bytes == 0U || metadata.size_bytes > max_blob_bytes ||
        metadata.chunk_count != expectedChunkCount(metadata.size_bytes)) {
        throw std::invalid_argument(
            "adapter receive size and chunk count are inconsistent");
    }
}

[[nodiscard]] std::size_t receiveChunkSize(
    const ReceiveMetadata& metadata,
    const std::uint64_t chunk_index) {
    if (chunk_index >= metadata.chunk_count) {
        throw std::invalid_argument(
            "adapter receive chunk index is outside the transfer");
    }
    const auto offset = chunk_index * AdapterMerkle::kChunkBytes;
    return static_cast<std::size_t>(std::min<std::uint64_t>(
        AdapterMerkle::kChunkBytes, metadata.size_bytes - offset));
}

[[nodiscard]] bool sameReceiveMetadata(
    const ReceiveMetadata& left,
    const ReceiveMetadata& right) noexcept {
    return left.sha256 == right.sha256 &&
        left.extension == right.extension &&
        left.size_bytes == right.size_bytes &&
        left.chunk_count == right.chunk_count &&
        left.merkle_root == right.merkle_root;
}

[[nodiscard]] ReceiveProgress readReceiveProgress(
    const std::filesystem::path& path) {
    const auto status = std::filesystem::symlink_status(path);
    if (std::filesystem::is_symlink(status) ||
        !std::filesystem::is_regular_file(status)) {
        throw std::runtime_error(
            "adapter receive progress is not a regular file");
    }
    const auto file_size = std::filesystem::file_size(path);
    if (file_size == 0U || file_size > 4096U) {
        throw std::runtime_error("adapter receive progress has invalid size");
    }
    std::ifstream input(path, std::ios::binary);
    if (!input.is_open()) {
        throw std::runtime_error("unable to read adapter receive progress");
    }
    std::string record(static_cast<std::size_t>(file_size), '\0');
    input.read(record.data(), static_cast<std::streamsize>(record.size()));
    if (input.gcount() != static_cast<std::streamsize>(record.size()) ||
        input.peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("adapter receive progress changed while reading");
    }
    if (!record.starts_with(kReceiveProgressHeader)) {
        throw std::runtime_error("invalid adapter receive progress header");
    }
    const auto payload_begin = kReceiveProgressHeader.size();
    const auto payload_end = record.find('\n', payload_begin);
    const auto checksum_end = payload_end == std::string::npos
        ? std::string::npos
        : record.find('\n', payload_end + 1U);
    if (payload_end == std::string::npos ||
        checksum_end != record.size() - 1U) {
        throw std::runtime_error("invalid adapter receive progress framing");
    }
    const auto payload = std::string_view(record).substr(
        payload_begin, payload_end - payload_begin);
    const auto checksum = std::string_view(record).substr(
        payload_end + 1U, checksum_end - payload_end - 1U);
    if (!isLowerHexDigest(checksum) ||
        AdapterMerkle::toHex(AdapterMerkle::sha256(
            std::as_bytes(std::span(payload.data(), payload.size())))) != checksum) {
        throw std::runtime_error("adapter receive progress checksum mismatch");
    }

    try {
        const auto json = Json::parse(payload.begin(), payload.end());
        if (!json.is_object() || json.size() != 6U ||
            !json.contains("chunk_count") ||
            !json["chunk_count"].is_number_unsigned() ||
            !json.contains("extension") || !json["extension"].is_string() ||
            !json.contains("merkle_root") ||
            !json["merkle_root"].is_string() ||
            !json.contains("next_index") ||
            !json["next_index"].is_number_unsigned() ||
            !json.contains("sha256") || !json["sha256"].is_string() ||
            !json.contains("size_bytes") ||
            !json["size_bytes"].is_number_unsigned()) {
            throw std::runtime_error("invalid adapter receive progress payload");
        }
        ReceiveProgress progress;
        progress.metadata.sha256 = json["sha256"].get<std::string>();
        progress.metadata.extension = json["extension"].get<std::string>();
        progress.metadata.size_bytes = json["size_bytes"].get<std::uint64_t>();
        progress.metadata.chunk_count =
            json["chunk_count"].get<std::uint64_t>();
        const auto root_hex = json["merkle_root"].get<std::string>();
        if (!isLowerHexDigest(root_hex)) {
            throw std::runtime_error("invalid adapter receive Merkle root");
        }
        for (std::size_t index = 0; index < progress.metadata.merkle_root.size();
             ++index) {
            const auto nibble = [](const char byte) -> unsigned int {
                return byte <= '9' ? static_cast<unsigned int>(byte - '0')
                                   : static_cast<unsigned int>(byte - 'a' + 10);
            };
            progress.metadata.merkle_root[index] = static_cast<std::byte>(
                (nibble(root_hex[index * 2U]) << 4U) |
                nibble(root_hex[index * 2U + 1U]));
        }
        progress.next_index = json["next_index"].get<std::uint64_t>();
        validateReceiveMetadata(
            progress.metadata, std::numeric_limits<std::uint64_t>::max());
        const auto canonical_payload = receivePayload(progress).dump();
        if (progress.next_index > progress.metadata.chunk_count ||
            std::string_view(canonical_payload) != payload) {
            throw std::runtime_error("non-canonical adapter receive progress");
        }
        return progress;
    } catch (const nlohmann::json::exception&) {
        throw std::runtime_error("invalid adapter receive progress payload");
    } catch (const std::invalid_argument&) {
        throw std::runtime_error("invalid adapter receive progress metadata");
    }
}

void syncFile(const std::filesystem::path& path) {
#ifdef _WIN32
    HANDLE file = CreateFileW(
        path.c_str(), GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_WRITE_THROUGH, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        throw ioError("opening adapter file for durability flush");
    }
    const auto flushed = FlushFileBuffers(file);
    const auto error = flushed ? ERROR_SUCCESS : GetLastError();
    CloseHandle(file);
    if (!flushed) {
        throw ioError("flushing adapter file", error);
    }
#else
    const int descriptor = ::open(path.c_str(), O_RDWR
#ifdef O_CLOEXEC
                                  | O_CLOEXEC
#endif
    );
    if (descriptor < 0) {
        throw ioError("opening adapter file for durability flush");
    }
    int result = 0;
    do {
        result = ::fsync(descriptor);
    } while (result != 0 && errno == EINTR);
    const auto saved_error = errno;
    ::close(descriptor);
    if (result != 0) {
        throw ioError("flushing adapter file", saved_error);
    }
#endif
}

void replaceDurably(
    const std::filesystem::path& source,
    const std::filesystem::path& destination) {
#ifdef _WIN32
    if (!MoveFileExW(
            source.c_str(), destination.c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        throw ioError("atomically replacing adapter receive progress");
    }
#else
    if (::rename(source.c_str(), destination.c_str()) != 0) {
        throw ioError("atomically replacing adapter receive progress");
    }
#endif
    syncDirectory(destination.parent_path());
}

void persistReceiveProgress(
    const std::filesystem::path& root,
    const ReceiveProgress& progress) {
    const auto path = receiveProgressPath(root, progress.metadata.sha256);
    const auto temporary_path = makeStagingPath(
        root / "staging", progress.metadata.sha256);
    StagingFile temporary(temporary_path);
    const auto record = serializeReceiveProgress(progress);
    temporary.writeAll(std::as_bytes(std::span(record.data(), record.size())));
    temporary.flushAndClose();
    replaceDurably(temporary.path(), path);
    temporary.removeStaging();
}

void verifyRegularReceivePart(const std::filesystem::path& path) {
    const auto status = std::filesystem::symlink_status(path);
    if (std::filesystem::is_symlink(status) ||
        !std::filesystem::is_regular_file(status)) {
        throw std::runtime_error("adapter receive part is not a regular file");
    }
}

void truncateDurably(
    const std::filesystem::path& path,
    const std::uint64_t size) {
    std::filesystem::resize_file(path, size);
    syncFile(path);
}

[[nodiscard]] bool equalsAt(
    const std::filesystem::path& path,
    const std::uint64_t offset,
    const std::span<const std::byte> bytes) {
    std::array<std::byte, kIoBufferBytes> buffer{};
    std::ifstream input(path, std::ios::binary);
    if (!input.is_open() ||
        offset > static_cast<std::uint64_t>(
                     std::numeric_limits<std::streamoff>::max())) {
        throw std::runtime_error("unable to open or seek adapter receive part");
    }
    input.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    if (!input.good()) {
        throw std::runtime_error("unable to seek adapter receive part");
    }
    std::size_t compared = 0;
    while (compared < bytes.size()) {
        const auto count = std::min(buffer.size(), bytes.size() - compared);
        input.read(
            reinterpret_cast<char*>(buffer.data()),
            static_cast<std::streamsize>(count));
        if (input.gcount() != static_cast<std::streamsize>(count) ||
            !std::equal(
                buffer.begin(), buffer.begin() +
                    static_cast<std::ptrdiff_t>(count),
                bytes.begin() + static_cast<std::ptrdiff_t>(compared))) {
            return false;
        }
        compared += count;
    }
    return true;
}

void writeAtDurably(
    const std::filesystem::path& path,
    const std::uint64_t offset,
    const std::span<const std::byte> bytes) {
    if (offset > static_cast<std::uint64_t>(
                     std::numeric_limits<std::streamoff>::max()) ||
        bytes.size() > static_cast<std::size_t>(
                           std::numeric_limits<std::streamsize>::max())) {
        throw std::length_error("adapter receive write offset is too large");
    }
    std::fstream output(path, std::ios::binary | std::ios::in | std::ios::out);
    if (!output.is_open()) {
        throw std::runtime_error("unable to open adapter receive part for writing");
    }
    output.seekp(static_cast<std::streamoff>(offset), std::ios::beg);
    output.write(
        reinterpret_cast<const char*>(bytes.data()),
        static_cast<std::streamsize>(bytes.size()));
    output.flush();
    if (!output.good()) {
        throw std::runtime_error("unable to write adapter receive part");
    }
    output.close();
    if (output.fail()) {
        throw std::runtime_error("unable to close adapter receive part");
    }
    syncFile(path);
}

[[nodiscard]] bool publishNoReplace(
    const std::filesystem::path& staged,
    const std::filesystem::path& destination) {
#ifdef _WIN32
    if (MoveFileExW(staged.c_str(), destination.c_str(), MOVEFILE_WRITE_THROUGH)) {
        return true;
    }
    const auto error = GetLastError();
    if (error == ERROR_FILE_EXISTS || error == ERROR_ALREADY_EXISTS) {
        return false;
    }
    throw ioError("atomically placing adapter blob", error);
#else
    if (::link(staged.c_str(), destination.c_str()) == 0) {
        // The staging RAII guard retries removal. The final name is already
        // atomically visible and must be quota-accounted even if cleanup fails.
        (void)::unlink(staged.c_str());
        return true;
    }
    if (errno == EEXIST) {
        return false;
    }
    throw ioError("atomically placing adapter blob");
#endif
}

void persistVersionReference(
    const std::filesystem::path& root,
    const DurableVersionReference& record) {
    const auto directory = versionReferencesDirectory(root);
    const auto destination = versionReferencePath(root, record.reference);
    const auto temporary_path = makeStagingPath(
        root / "staging", versionReferenceFilename(record.reference));
    StagingFile temporary(temporary_path);
    const auto encoded = serializeVersionReference(record);
    temporary.writeAll(std::as_bytes(std::span(encoded.data(), encoded.size())));
    temporary.flushAndClose();
    replaceDurably(temporary.path(), destination);
    temporary.removeStaging();
    syncDirectory(directory);
    syncDirectory(root / "staging");
}

[[nodiscard]] std::uint64_t hashFileAndSize(
    const std::filesystem::path& path,
    Digest& digest);

struct StoredBlobFile final {
    std::filesystem::path path;
    std::uint64_t size_bytes{0};
};

[[nodiscard]] std::optional<StoredBlobFile> findVerifiedBlobFile(
    const std::filesystem::path& root,
    const std::string_view digest,
    const std::uint64_t max_blob_bytes) {
    const auto directory = root / "sha256" / std::string(digest.substr(0, 2));
    const auto directory_status = std::filesystem::symlink_status(directory);
    if (!std::filesystem::exists(directory_status)) {
        return std::nullopt;
    }
    if (std::filesystem::is_symlink(directory_status) ||
        !std::filesystem::is_directory(directory_status)) {
        throw std::runtime_error(
            "adapter CAS digest prefix is not a safe directory");
    }

    const auto filename_prefix = std::string(digest) + ".";
    for (std::filesystem::directory_iterator item(directory), end;
         item != end; ++item) {
        const auto status = item->symlink_status();
        if (std::filesystem::is_symlink(status)) {
            throw std::runtime_error("symlinks are not allowed in adapter CAS");
        }
        const auto filename = item->path().filename().string();
        if (!filename.starts_with(filename_prefix)) {
            continue;
        }
        const auto extension = std::string_view(filename).substr(
            filename_prefix.size());
        try {
            validateExtension(extension);
        } catch (const std::invalid_argument&) {
            continue;
        }
        if (!std::filesystem::is_regular_file(status)) {
            throw std::runtime_error(
                "content-addressed adapter blob is not a regular file");
        }
        Digest actual_digest{};
        const auto size = hashFileAndSize(item->path(), actual_digest);
        if (size == 0U || size > max_blob_bytes ||
            AdapterMerkle::toHex(actual_digest) != digest) {
            throw std::runtime_error(
                "content-addressed adapter blob failed size or digest verification");
        }
        return StoredBlobFile{item->path(), size};
    }
    return std::nullopt;
}

[[nodiscard]] std::uint64_t hashFileAndSize(
    const std::filesystem::path& path,
    Digest& digest) {
    InputFile input(path);
    DigestContext hash;
    std::array<std::byte, kIoBufferBytes> buffer{};
    std::uint64_t total = 0;
    while (true) {
        const auto count = input.read(buffer);
        if (count == 0) {
            break;
        }
        if (count > std::numeric_limits<std::uint64_t>::max() - total) {
            throw std::length_error("adapter file size overflow");
        }
        total += count;
        hash.update(std::span(buffer.data(), count));
    }
    digest = hash.finish();
    return total;
}

[[nodiscard]] bool isExistingBlobEquivalent(
    const std::filesystem::path& path,
    const std::string_view expected_digest,
    const std::uint64_t expected_size) {
    const auto status = std::filesystem::symlink_status(path);
    if (!std::filesystem::exists(status)) {
        return false;
    }
    if (std::filesystem::is_symlink(status) ||
        !std::filesystem::is_regular_file(status)) {
        throw std::runtime_error(
            "existing content-addressed adapter path is not a regular file");
    }
    Digest stored_digest{};
    const auto stored_size = hashFileAndSize(path, stored_digest);
    if (stored_size != expected_size ||
        AdapterMerkle::toHex(stored_digest) != expected_digest) {
        throw std::runtime_error(
            "existing content-addressed adapter blob is corrupt or mismatched");
    }
    return true;
}

}  // namespace

AdapterBlobStore::AdapterBlobStore(
    std::filesystem::path root)
    : AdapterBlobStore(std::move(root), Limits{}) {}

AdapterBlobStore::AdapterBlobStore(
    std::filesystem::path root,
    const Limits limits)
    : limits_(limits) {
    if (root.empty() || limits_.max_blob_bytes == 0 ||
        limits_.max_store_bytes == 0) {
        throw std::invalid_argument(
            "adapter CAS root and size limits must be non-empty and positive");
    }
    root_ = std::filesystem::weakly_canonical(
        std::filesystem::absolute(std::move(root)));
    ensureDurableDirectory(root_);
    ensureDurableDirectory(root_ / "sha256");
    ensureDurableDirectory(root_ / "staging");
    const auto grants_directory = root_ / "publication_grants";
    ensureDurableDirectory(grants_directory);
    const auto references_directory = versionReferencesDirectory(root_);
    ensureDurableDirectory(references_directory);
    used_bytes_ = scanStoredBytes(root_ / "sha256");

    std::size_t grant_count = 0;
    for (std::filesystem::directory_iterator item(grants_directory), end;
         item != end; ++item) {
        const auto status = item->symlink_status();
        if (std::filesystem::is_symlink(status) ||
            !std::filesystem::is_regular_file(status)) {
            throw std::runtime_error(
                "unexpected entry in durable publication-grant directory");
        }
        const auto filename = item->path().filename().string();
        constexpr std::string_view suffix = ".grant";
        if (!filename.ends_with(suffix) ||
            filename.size() <= suffix.size()) {
            throw std::runtime_error(
                "unexpected file in durable publication-grant directory");
        }
        const auto request_id = std::string_view(filename).substr(
            0, filename.size() - suffix.size());
        if (!isUuidV4(request_id) || ++grant_count > kMaxPublicationGrants) {
            throw std::runtime_error(
                "invalid or excessive durable publication-grant records");
        }
        auto grant = readGrantRecord(item->path(), request_id);
        for (const auto& digest : grant.digests) {
            if (!hasVerifiedBlob(digest)) {
                throw std::runtime_error(
                    "durable publication grant refers to missing CAS content");
            }
        }
        grants_.emplace(grant.request_id, std::move(grant));
    }

    std::size_t reference_count = 0;
    for (std::filesystem::directory_iterator item(references_directory), end;
         item != end; ++item) {
        const auto status = item->symlink_status();
        if (std::filesystem::is_symlink(status) ||
            !std::filesystem::is_regular_file(status)) {
            throw std::runtime_error(
                "unexpected entry in adapter version-reference directory");
        }
        const auto filename = item->path().filename().string();
        if (filename.size() != 68U || !filename.ends_with(".ref") ||
            !isLowerHexDigest(std::string_view(filename).substr(0, 64U)) ||
            ++reference_count > kMaxVersionReferences) {
            throw std::runtime_error(
                "invalid or excessive adapter version-reference records");
        }
        auto record = readVersionReferenceRecord(item->path(), filename);
        if (!record.eligible_after_unix_s) {
            for (const auto& digest : record.reference.digests) {
                if (!hasVerifiedBlob(digest)) {
                    throw std::runtime_error(
                        "active adapter version reference points to missing "
                        "CAS content");
                }
            }
        }
        const auto identity = versionReferenceIdentity(record.reference);
        if (record.reference.digests.size() >
            kMaxVersionReferenceDigests - reference_digest_count_) {
            throw std::runtime_error(
                "adapter version-reference digest limit exceeded");
        }
        if (!references_.emplace(
                identity,
                StoredVersionReference{
                    std::move(record.reference),
                    record.eligible_after_unix_s}).second) {
            throw std::runtime_error(
                "duplicate durable adapter version-reference identity");
        }
        reference_digest_count_ +=
            references_.at(identity).reference.digests.size();
    }
}

std::filesystem::path AdapterBlobStore::blobPath(
    const std::string_view digest,
    const std::string_view extension) const {
    return root_ / "sha256" / std::string(digest.substr(0, 2)) /
        (std::string(digest) + "." + std::string(extension));
}

std::optional<std::filesystem::path> AdapterBlobStore::verifiedBlobPath(
    std::string_view digest,
    std::string_view extension) const {
    if (!inspectBlob(digest, extension)) {
        return std::nullopt;
    }
    return blobPath(digest, extension);
}

bool AdapterBlobStore::hasVerifiedBlob(const std::string_view digest) const {
    validateDigest(digest);
    const auto prefix_directory =
        root_ / "sha256" / std::string(digest.substr(0, 2));
    const auto directory_status =
        std::filesystem::symlink_status(prefix_directory);
    if (!std::filesystem::exists(directory_status)) {
        return false;
    }
    if (std::filesystem::is_symlink(directory_status) ||
        !std::filesystem::is_directory(directory_status)) {
        throw std::runtime_error(
            "adapter CAS digest prefix is not a safe directory");
    }

    const auto filename_prefix = std::string(digest) + ".";
    bool found = false;
    for (std::filesystem::directory_iterator item(prefix_directory), end;
         item != end; ++item) {
        const auto status = item->symlink_status();
        if (std::filesystem::is_symlink(status)) {
            throw std::runtime_error(
                "symlinks are not allowed in adapter CAS");
        }
        const auto filename = item->path().filename().string();
        if (!filename.starts_with(filename_prefix)) {
            continue;
        }
        if (!std::filesystem::is_regular_file(status)) {
            throw std::runtime_error(
                "content-addressed adapter blob is not a regular file");
        }
        const auto extension = std::string_view(filename).substr(
            filename_prefix.size());
        try {
            validateExtension(extension);
        } catch (const std::invalid_argument&) {
            continue;
        }
        Digest actual_digest{};
        const auto blob_size = hashFileAndSize(item->path(), actual_digest);
        if (blob_size == 0U || blob_size > limits_.max_blob_bytes ||
            AdapterMerkle::toHex(actual_digest) != digest) {
            throw std::runtime_error(
                "content-addressed adapter blob failed size or digest verification");
        }
        found = true;
    }
    return found;
}

std::optional<AdapterBlobStore::Blob> AdapterBlobStore::inspectBlob(
    const std::string_view digest,
    const std::string_view extension) const {
    validateDigest(digest);
    validateExtension(extension);

    const auto path = blobPath(digest, extension);
    std::error_code error;
    const auto require_directory = [&error](
                                       const std::filesystem::path& directory) {
        error.clear();
        const auto directory_status =
            std::filesystem::symlink_status(directory, error);
        if (error == std::errc::no_such_file_or_directory ||
            directory_status.type() ==
                std::filesystem::file_type::not_found) {
            return false;
        }
        if (error) {
            throw std::filesystem::filesystem_error(
                "could not inspect adapter CAS directory", directory, error);
        }
        if (std::filesystem::is_symlink(directory_status) ||
            !std::filesystem::is_directory(directory_status)) {
            throw std::runtime_error(
                "adapter CAS digest prefix is not a safe directory");
        }
        return true;
    };
    if (!require_directory(root_ / "sha256") ||
        !require_directory(path.parent_path())) {
        return std::nullopt;
    }

    const auto status = std::filesystem::symlink_status(path, error);
    if (error == std::errc::no_such_file_or_directory ||
        status.type() == std::filesystem::file_type::not_found) {
        return std::nullopt;
    }
    if (error) {
        throw std::filesystem::filesystem_error(
            "could not inspect adapter CAS blob", path, error);
    }
    if (std::filesystem::is_symlink(status) ||
        !std::filesystem::is_regular_file(status)) {
        throw std::runtime_error(
            "adapter CAS blob is not a safe regular file");
    }

    const auto size = std::filesystem::file_size(path, error);
    if (error) {
        throw std::filesystem::filesystem_error(
            "could not read adapter CAS blob size", path, error);
    }
    const auto verified = fetchChunkToSink(
        digest, extension, 0U,
        [](const std::span<const std::byte>) {});
    return Blob{
        std::string(digest),
        size,
        verified.chunk_count,
        verified.merkle_root};
}

std::shared_ptr<std::mutex> AdapterBlobStore::digestMutex(
    const std::string_view digest) const {
    std::lock_guard lock(digest_locks_mutex_);
    for (auto item = digest_locks_.begin(); item != digest_locks_.end();) {
        if (item->second.expired()) {
            item = digest_locks_.erase(item);
        } else {
            ++item;
        }
    }
    auto& weak_lock = digest_locks_[std::string(digest)];
    auto shared_lock = weak_lock.lock();
    if (!shared_lock) {
        shared_lock = std::make_shared<std::mutex>();
        weak_lock = shared_lock;
    }
    return shared_lock;
}

AdapterBlobStore::Blob AdapterBlobStore::putStream(
    const std::string_view expected_sha256,
    const std::string_view extension,
    const std::uint64_t expected_size,
    const BlobStreamProducer& producer) {
    validateDigest(expected_sha256);
    validateExtension(extension);
    if (!producer) {
        throw std::invalid_argument("blob stream producer must be callable");
    }
    if (expected_size == 0) {
        throw std::invalid_argument("blob stream size must be positive");
    }
    if (expected_size > limits_.max_blob_bytes) {
        throw std::length_error(
            "blob stream exceeds the configured per-blob limit");
    }

    ensureDurableDirectory(root_ / "staging");
    const auto staged_path =
        makeStagingPath(root_ / "staging", expected_sha256);
    StagingFile staged(staged_path);
    std::uint64_t emitted_size = 0;
    const BlobStreamSink sink = [&staged, expected_size, &emitted_size](
                                    const std::span<const char> bytes) {
        const auto byte_count = static_cast<std::uint64_t>(bytes.size());
        if (emitted_size > expected_size ||
            byte_count > expected_size - emitted_size) {
            throw std::length_error(
                "blob stream emitted more bytes than declared");
        }
        staged.writeAll(std::as_bytes(bytes));
        emitted_size += byte_count;
    };

    producer(sink);
    if (emitted_size != expected_size) {
        throw std::runtime_error(
            "blob stream ended before the declared byte count");
    }
    staged.flushAndClose();
    return putFile(staged_path, expected_sha256, extension);
}

AdapterBlobStore::Blob AdapterBlobStore::putFile(
    const std::filesystem::path& source_file,
    const std::string_view expected_sha256,
    const std::string_view extension) {
    validateDigest(expected_sha256);
    validateExtension(extension);
    const auto per_digest_lock = digestMutex(expected_sha256);
    std::lock_guard digest_guard(*per_digest_lock);

    const auto destination = blobPath(expected_sha256, extension);
    const auto destination_directory = destination.parent_path();
    ensureDurableDirectory(destination_directory);
    const auto staged_path =
        makeStagingPath(root_ / "staging", expected_sha256);
    StagingFile staged(staged_path);
    InputFile input(source_file);
    DigestContext content_hash;
    AdapterMerkle merkle;
    std::vector<std::byte> merkle_chunk;
    merkle_chunk.reserve(AdapterMerkle::kChunkBytes);
    std::array<std::byte, kIoBufferBytes> buffer{};
    std::uint64_t total_bytes = 0;

    while (true) {
        const auto count = input.read(buffer);
        if (count == 0) {
            break;
        }
        if (count > limits_.max_blob_bytes -
                        std::min(total_bytes, limits_.max_blob_bytes)) {
            throw std::length_error("adapter blob exceeds configured size cap");
        }
        total_bytes += count;
        const auto bytes = std::span(buffer.data(), count);
        content_hash.update(bytes);
        staged.writeAll(bytes);

        std::size_t offset = 0;
        while (offset < count) {
            const auto chunk_space =
                AdapterMerkle::kChunkBytes - merkle_chunk.size();
            const auto piece_size = std::min(chunk_space, count - offset);
            merkle_chunk.insert(
                merkle_chunk.end(),
                buffer.begin() + static_cast<std::ptrdiff_t>(offset),
                buffer.begin() + static_cast<std::ptrdiff_t>(offset + piece_size));
            offset += piece_size;
            if (merkle_chunk.size() == AdapterMerkle::kChunkBytes) {
                merkle.append(merkle_chunk);
                merkle_chunk.clear();
            }
        }
    }
    if (total_bytes == 0) {
        throw std::invalid_argument("empty adapter blobs are not supported");
    }
    if (!merkle_chunk.empty()) {
        merkle.append(merkle_chunk);
    }

    const auto content_digest = content_hash.finish();
    if (AdapterMerkle::toHex(content_digest) != expected_sha256) {
        throw std::runtime_error("adapter file does not match expected SHA-256");
    }
    auto merkle_result = merkle.finish();
    staged.flushAndClose();

    std::lock_guard quota_guard(quota_mutex_);
    if (isExistingBlobEquivalent(
            destination, expected_sha256, total_bytes)) {
        syncDirectory(destination_directory);
        return Blob{
            std::string(expected_sha256),
            total_bytes,
            merkle_result.leaf_count,
            merkle_result.root};
    }
    if (total_bytes > limits_.max_store_bytes -
                          std::min(used_bytes_, limits_.max_store_bytes)) {
        throw std::length_error("adapter CAS quota would be exceeded");
    }

    if (!publishNoReplace(staged.path(), destination)) {
        if (!isExistingBlobEquivalent(
                destination, expected_sha256, total_bytes)) {
            throw std::runtime_error(
                "adapter blob destination appeared without a regular file");
        }
        syncDirectory(destination_directory);
        return Blob{
            std::string(expected_sha256),
            total_bytes,
            merkle_result.leaf_count,
            merkle_result.root};
    }

    used_bytes_ += total_bytes;
    staged.removeStaging();
    syncDirectory(destination_directory);
    syncDirectory(root_ / "staging");
    return Blob{
        std::string(expected_sha256),
        total_bytes,
        merkle_result.leaf_count,
        merkle_result.root};
}

AdapterBlobStore::FetchedChunk AdapterBlobStore::fetchChunkToSink(
    const std::string_view sha256,
    const std::string_view extension,
    const std::uint64_t chunk_index,
    const ChunkSink& sink) const {
    validateDigest(sha256);
    validateExtension(extension);
    if (!sink) {
        throw std::invalid_argument("adapter chunk sink must be callable");
    }

    const auto per_digest_lock = digestMutex(sha256);
    std::unique_lock digest_guard(*per_digest_lock);
    const auto path = blobPath(sha256, extension);
    InputFile input(path);
    const auto file_size = input.size();
    if (file_size == 0 || file_size > limits_.max_blob_bytes) {
        throw std::runtime_error("stored adapter blob has invalid size");
    }
    const auto chunk_count =
        ((file_size - 1U) / AdapterMerkle::kChunkBytes) + 1U;
    if (chunk_index >= chunk_count) {
        throw std::invalid_argument("adapter chunk index is outside the blob");
    }

    DigestContext content_hash;
    AdapterMerkle merkle(chunk_index);
    std::vector<std::byte> merkle_chunk;
    merkle_chunk.reserve(AdapterMerkle::kChunkBytes);
    std::array<std::byte, kIoBufferBytes> buffer{};
    std::uint64_t remaining = file_size;
    while (remaining > 0) {
        const auto request = static_cast<std::size_t>(
            std::min<std::uint64_t>(remaining, buffer.size()));
        auto bytes = std::span(buffer.data(), request);
        input.readExact(bytes);
        content_hash.update(bytes);
        std::size_t offset = 0;
        while (offset < request) {
            const auto chunk_space =
                AdapterMerkle::kChunkBytes - merkle_chunk.size();
            const auto piece_size = std::min(chunk_space, request - offset);
            merkle_chunk.insert(
                merkle_chunk.end(),
                buffer.begin() + static_cast<std::ptrdiff_t>(offset),
                buffer.begin() + static_cast<std::ptrdiff_t>(offset + piece_size));
            offset += piece_size;
            if (merkle_chunk.size() == AdapterMerkle::kChunkBytes) {
                merkle.append(merkle_chunk);
                merkle_chunk.clear();
            }
        }
        remaining -= request;
    }
    std::byte extra{};
    if (input.read(std::span(&extra, 1U)) != 0) {
        throw std::runtime_error("stored adapter blob changed during verification");
    }
    if (!merkle_chunk.empty()) {
        merkle.append(merkle_chunk);
    }
    const auto actual_digest = content_hash.finish();
    if (AdapterMerkle::toHex(actual_digest) != sha256) {
        throw std::runtime_error("stored adapter blob SHA-256 verification failed");
    }
    auto merkle_result = merkle.finish();

    const auto chunk_offset = chunk_index * AdapterMerkle::kChunkBytes;
    const auto chunk_size = static_cast<std::size_t>(
        std::min<std::uint64_t>(
            AdapterMerkle::kChunkBytes, file_size - chunk_offset));
    std::vector<std::byte> requested_chunk(chunk_size);
    input.seek(chunk_offset);
    input.readExact(requested_chunk);
    const auto chunk_digest = AdapterMerkle::sha256(requested_chunk);
    const auto proof = *merkle_result.proof;
    if (!AdapterMerkle::verifyChunk(
            chunk_index, chunk_count, requested_chunk, proof,
            merkle_result.root)) {
        throw std::runtime_error("stored adapter Merkle proof verification failed");
    }
    input.close();
    digest_guard.unlock();
    sink(requested_chunk);
    return FetchedChunk{
        chunk_index,
        chunk_count,
        chunk_digest,
        merkle_result.root,
        proof};
}

void AdapterBlobStore::fetchRangeToSink(
    const ReceiveMetadata& metadata,
    const std::uint64_t first,
    const std::uint64_t count,
    const RangeReadControl& control,
    const RangeChunkSink& sink) const {
    validateReceiveMetadata(metadata, limits_.max_blob_bytes);
    if (!sink || count == 0U || count > AdapterMerkle::kMaxProofRange ||
        first >= metadata.chunk_count || count > metadata.chunk_count - first) {
        throw std::invalid_argument("invalid adapter chunk range or sink");
    }
    if (metadata.chunk_count > AdapterMerkle::kMaxProofLeaves) {
        throw std::length_error("adapter range proof leaf limit exceeded");
    }

    const auto checkpoint = [&control] {
        if (control.cancellation.stop_requested()) {
            throw std::system_error(
                std::make_error_code(std::errc::operation_canceled),
                "adapter range read cancelled");
        }
        if (std::chrono::steady_clock::now() >= control.deadline) {
            throw std::system_error(
                std::make_error_code(std::errc::timed_out),
                "adapter range read deadline expired");
        }
    };
    checkpoint();
    const auto per_digest_lock = digestMutex(metadata.sha256);
    std::unique_lock digest_guard(*per_digest_lock);
    checkpoint();
    InputFile input(blobPath(metadata.sha256, metadata.extension));
    if (input.size() != metadata.size_bytes) {
        throw std::runtime_error("stored adapter blob size mismatch");
    }

    DigestContext content_hash;
    std::vector<Digest> leaves;
    leaves.reserve(static_cast<std::size_t>(metadata.chunk_count));
    std::vector<std::byte> chunk(AdapterMerkle::kChunkBytes);
    std::uint64_t remaining = metadata.size_bytes;
    while (remaining > 0U) {
        checkpoint();
        const auto size = static_cast<std::size_t>(
            std::min<std::uint64_t>(remaining, chunk.size()));
        auto bytes = std::span(chunk.data(), size);
        input.readExact(bytes);
        content_hash.update(bytes);
        leaves.push_back(AdapterMerkle::hashChunk(bytes));
        remaining -= size;
    }
    std::byte extra{};
    if (input.read(std::span(&extra, 1U)) != 0U ||
        AdapterMerkle::toHex(content_hash.finish()) != metadata.sha256) {
        throw std::runtime_error("stored adapter blob SHA-256 verification failed");
    }
    auto range = AdapterMerkle::buildRangeProofs(std::move(leaves), first, count);
    checkpoint();
    if (range.root != metadata.merkle_root) {
        throw std::runtime_error("stored adapter blob Merkle root mismatch");
    }

    // The descriptor remains open; callbacks must not run under store locks.
    digest_guard.unlock();
    for (std::uint64_t i = 0; i < count; ++i) {
        checkpoint();
        const auto index = first + i;
        const auto offset = index * AdapterMerkle::kChunkBytes;
        const auto size = static_cast<std::size_t>(
            std::min<std::uint64_t>(
                AdapterMerkle::kChunkBytes, metadata.size_bytes - offset));
        auto bytes = std::span(chunk.data(), size);
        input.seek(offset);
        input.readExact(bytes);
        const auto& proof = range.proofs[static_cast<std::size_t>(i)];
        if (!AdapterMerkle::verifyChunk(
                index, metadata.chunk_count, bytes, proof, range.root)) {
            throw std::runtime_error("stored adapter chunk changed during range read");
        }
        FetchedChunk fetched{
            index, metadata.chunk_count, AdapterMerkle::sha256(bytes),
            range.root, proof};
        checkpoint();
        sink(bytes, fetched);
        checkpoint();
    }
    input.close();
}

std::uint64_t AdapterBlobStore::nextReceiveChunk(
    const ReceiveMetadata& metadata) {
    validateReceiveMetadata(metadata, limits_.max_blob_bytes);
    const auto per_digest_lock = digestMutex(metadata.sha256);
    std::lock_guard digest_guard(*per_digest_lock);

    const auto progress_path = receiveProgressPath(root_, metadata.sha256);
    const auto part_path = receivePartPath(root_, metadata.sha256);
    const auto progress_status = std::filesystem::symlink_status(progress_path);
    const auto part_status = std::filesystem::symlink_status(part_path);
    const bool has_progress = std::filesystem::exists(progress_status);
    const bool has_part = std::filesystem::exists(part_status);

    ReceiveProgress progress{metadata, 0U};
    if (has_progress) {
        progress = readReceiveProgress(progress_path);
        if (!sameReceiveMetadata(progress.metadata, metadata)) {
            throw std::runtime_error(
                "adapter receive metadata conflicts with durable progress");
        }
    } else if (has_part) {
        verifyRegularReceivePart(part_path);
        if (std::filesystem::file_size(part_path) != 0U) {
            throw std::runtime_error(
                "adapter receive part exists without durable progress");
        }
    }

    if (has_part) {
        verifyRegularReceivePart(part_path);
    } else if (progress.next_index != 0U) {
        throw std::runtime_error(
            "adapter receive part is missing committed bytes");
    } else {
        StagingFile create(part_path);
        create.flushAndClose();
        create.retain();
        syncDirectory(part_path.parent_path());
    }

    const auto committed_size = progress.next_index == metadata.chunk_count
        ? metadata.size_bytes
        : progress.next_index * AdapterMerkle::kChunkBytes;
    const auto actual_size = std::filesystem::file_size(part_path);
    if (actual_size < committed_size) {
        throw std::runtime_error(
            "adapter receive part is shorter than durable progress");
    }
    if (actual_size > committed_size) {
        const auto maximum_uncommitted = progress.next_index < metadata.chunk_count
            ? receiveChunkSize(metadata, progress.next_index)
            : 0U;
        if (actual_size - committed_size > maximum_uncommitted) {
            throw std::runtime_error(
                "adapter receive part has excessive uncommitted bytes");
        }
        truncateDurably(part_path, committed_size);
    }

    if (!has_progress) {
        persistReceiveProgress(root_, progress);
    }
    return progress.next_index;
}

void AdapterBlobStore::receiveChunk(
    const ReceiveMetadata& metadata,
    const std::uint64_t chunk_index,
    const std::span<const std::byte> chunk,
    const AdapterMerkle::Proof& proof) {
    validateReceiveMetadata(metadata, limits_.max_blob_bytes);
    const auto expected_size = receiveChunkSize(metadata, chunk_index);
    if (chunk.size() != expected_size ||
        !AdapterMerkle::verifyChunk(
            chunk_index, metadata.chunk_count, chunk, proof,
            metadata.merkle_root)) {
        throw std::invalid_argument(
            "adapter receive chunk geometry or Merkle proof is invalid");
    }

    const auto per_digest_lock = digestMutex(metadata.sha256);
    std::lock_guard digest_guard(*per_digest_lock);
    const auto progress_path = receiveProgressPath(root_, metadata.sha256);
    const auto part_path = receivePartPath(root_, metadata.sha256);
    auto progress = readReceiveProgress(progress_path);
    if (!sameReceiveMetadata(progress.metadata, metadata)) {
        throw std::runtime_error(
            "adapter receive metadata conflicts with durable progress");
    }
    const bool is_last_chunk_retry =
        progress.next_index > 0U &&
        chunk_index == progress.next_index - 1U;
    if (chunk_index != progress.next_index && !is_last_chunk_retry) {
        throw std::invalid_argument(
            "adapter receive chunks must be submitted sequentially");
    }
    verifyRegularReceivePart(part_path);

    const auto committed_size = progress.next_index == metadata.chunk_count
        ? metadata.size_bytes
        : progress.next_index * AdapterMerkle::kChunkBytes;
    auto actual_size = std::filesystem::file_size(part_path);
    if (actual_size < committed_size) {
        throw std::runtime_error(
            "adapter receive part is shorter than durable progress");
    }
    if (actual_size > committed_size) {
        const auto maximum_uncommitted = progress.next_index < metadata.chunk_count
            ? receiveChunkSize(metadata, progress.next_index)
            : 0U;
        if (actual_size - committed_size > maximum_uncommitted) {
            throw std::runtime_error(
                "adapter receive part has excessive uncommitted bytes");
        }
        truncateDurably(part_path, committed_size);
        actual_size = committed_size;
    }

    if (is_last_chunk_retry) {
        const auto duplicate_offset =
            chunk_index * AdapterMerkle::kChunkBytes;
        if (!equalsAt(part_path, duplicate_offset, chunk)) {
            throw std::runtime_error(
                "adapter receive retransmission differs from committed bytes");
        }
        return;
    }
    if (progress.next_index >= metadata.chunk_count) {
        throw std::invalid_argument(
            "adapter receive chunks must be submitted sequentially");
    }

    writeAtDurably(part_path, committed_size, chunk);
    progress.next_index += 1U;
    persistReceiveProgress(root_, progress);
}

AdapterBlobStore::Blob AdapterBlobStore::finalizeReceive(
    const ReceiveMetadata& metadata) {
    validateReceiveMetadata(metadata, limits_.max_blob_bytes);
    const auto per_digest_lock = digestMutex(metadata.sha256);
    std::lock_guard digest_guard(*per_digest_lock);

    const auto progress_path = receiveProgressPath(root_, metadata.sha256);
    const auto part_path = receivePartPath(root_, metadata.sha256);
    const auto destination = blobPath(metadata.sha256, metadata.extension);
    const auto destination_directory = destination.parent_path();
    ensureDurableDirectory(destination_directory);
    const auto verify_complete = [&](const std::filesystem::path& path) {
        InputFile input(path);
        const auto actual_size = input.size();
        if (actual_size != metadata.size_bytes) {
            throw BlobIntegrityError(
                "adapter receive size verification failed");
        }
        DigestContext content_hash;
        AdapterMerkle merkle;
        std::vector<std::byte> merkle_chunk;
        merkle_chunk.reserve(AdapterMerkle::kChunkBytes);
        std::array<std::byte, kIoBufferBytes> buffer{};
        std::uint64_t remaining = actual_size;
        while (remaining > 0U) {
            const auto request = static_cast<std::size_t>(
                std::min<std::uint64_t>(remaining, buffer.size()));
            const auto bytes = std::span(buffer.data(), request);
            input.readExact(bytes);
            content_hash.update(bytes);
            std::size_t offset = 0;
            while (offset < request) {
                const auto space =
                    AdapterMerkle::kChunkBytes - merkle_chunk.size();
                const auto piece = std::min(space, request - offset);
                merkle_chunk.insert(
                    merkle_chunk.end(),
                    buffer.begin() + static_cast<std::ptrdiff_t>(offset),
                    buffer.begin() +
                        static_cast<std::ptrdiff_t>(offset + piece));
                offset += piece;
                if (merkle_chunk.size() == AdapterMerkle::kChunkBytes) {
                    merkle.append(merkle_chunk);
                    merkle_chunk.clear();
                }
            }
            remaining -= request;
        }
        if (!merkle_chunk.empty()) {
            merkle.append(merkle_chunk);
        }
        std::byte extra{};
        if (input.read(std::span(&extra, 1U)) != 0U) {
            throw BlobIntegrityError(
                "adapter receive file changed during verification");
        }
        if (AdapterMerkle::toHex(content_hash.finish()) != metadata.sha256) {
            throw BlobIntegrityError(
                "adapter receive SHA-256 verification failed");
        }
        const auto tree = merkle.finish();
        if (tree.leaf_count != metadata.chunk_count ||
            tree.root != metadata.merkle_root) {
            throw BlobIntegrityError(
                "adapter receive Merkle root verification failed");
        }
        return Blob{
            metadata.sha256, actual_size, tree.leaf_count, tree.root};
    };

    const auto progress_status = std::filesystem::symlink_status(progress_path);
    if (!std::filesystem::exists(progress_status)) {
        return verify_complete(destination);
    }
    auto progress = readReceiveProgress(progress_path);
    if (!sameReceiveMetadata(progress.metadata, metadata)) {
        throw std::runtime_error(
            "adapter receive metadata conflicts with durable progress");
    }
    if (progress.next_index != metadata.chunk_count) {
        throw std::runtime_error("adapter receive is incomplete");
    }

    if (!std::filesystem::exists(std::filesystem::symlink_status(part_path))) {
        const auto blob = verify_complete(destination);
        std::error_code remove_error;
        std::filesystem::remove(progress_path, remove_error);
        if (remove_error) {
            throw std::system_error(
                remove_error, "removing finalized adapter receive progress");
        }
        syncDirectory(root_ / "staging");
        return blob;
    }
    verifyRegularReceivePart(part_path);
    Blob staged_blob;
    try {
        staged_blob = verify_complete(part_path);
    } catch (const BlobIntegrityError&) {
        std::error_code part_error;
        std::filesystem::remove(part_path, part_error);
        if (part_error) {
            throw std::system_error(
                part_error, "discarding invalid adapter receive part");
        }
        std::error_code progress_error;
        std::filesystem::remove(progress_path, progress_error);
        if (progress_error) {
            throw std::system_error(
                progress_error, "discarding invalid adapter receive progress");
        }
        syncDirectory(root_ / "staging");
        throw;
    }

    std::lock_guard quota_guard(quota_mutex_);
    if (isExistingBlobEquivalent(
            destination, metadata.sha256, metadata.size_bytes)) {
        const auto existing_blob = verify_complete(destination);
        std::error_code part_error;
        std::filesystem::remove(part_path, part_error);
        if (part_error) {
            throw std::system_error(part_error, "removing finalized adapter part");
        }
        std::error_code progress_error;
        std::filesystem::remove(progress_path, progress_error);
        if (progress_error) {
            throw std::system_error(
                progress_error, "removing finalized adapter progress");
        }
        syncDirectory(root_ / "staging");
        return existing_blob;
    }
    if (metadata.size_bytes > limits_.max_store_bytes -
                                  std::min(used_bytes_, limits_.max_store_bytes)) {
        throw std::length_error("adapter CAS quota would be exceeded");
    }
    if (!publishNoReplace(part_path, destination)) {
        if (!isExistingBlobEquivalent(
                destination, metadata.sha256, metadata.size_bytes)) {
            throw std::runtime_error(
                "adapter blob destination appeared without equivalent content");
        }
        const auto existing_blob = verify_complete(destination);
        std::error_code part_error;
        std::filesystem::remove(part_path, part_error);
        if (part_error) {
            throw std::system_error(part_error, "removing finalized adapter part");
        }
        std::error_code progress_error;
        std::filesystem::remove(progress_path, progress_error);
        if (progress_error) {
            throw std::system_error(
                progress_error, "removing finalized adapter progress");
        }
        syncDirectory(root_ / "staging");
        return existing_blob;
    }
    used_bytes_ += metadata.size_bytes;
    syncDirectory(destination_directory);
    std::error_code part_error;
    std::filesystem::remove(part_path, part_error);
    if (part_error) {
        throw std::system_error(part_error, "removing finalized adapter part");
    }
    syncDirectory(root_ / "staging");
    std::error_code progress_error;
    std::filesystem::remove(progress_path, progress_error);
    if (progress_error) {
        throw std::system_error(
            progress_error, "removing finalized adapter progress");
    }
    syncDirectory(root_ / "staging");
    return staged_blob;
}

bool AdapterBlobStore::createPublicationGrant(
    const PublicationGrant& grant) {
    validatePublicationGrant(grant);

    std::vector<std::shared_ptr<std::mutex>> digest_mutexes;
    digest_mutexes.reserve(grant.digests.size());
    for (const auto& digest : grant.digests) {
        digest_mutexes.push_back(digestMutex(digest));
    }
    std::vector<std::unique_lock<std::mutex>> digest_guards;
    digest_guards.reserve(digest_mutexes.size());
    for (const auto& digest_lock : digest_mutexes) {
        digest_guards.emplace_back(*digest_lock);
    }

    std::lock_guard grants_guard(grants_mutex_);
    const auto existing = grants_.find(grant.request_id);
    if (existing != grants_.end()) {
        if (!sameGrant(existing->second, grant)) {
            throw std::invalid_argument(
                "publication grant request_id conflicts with an existing grant");
        }
        for (const auto& digest : grant.digests) {
            if (!hasVerifiedBlob(digest)) {
                throw std::runtime_error(
                    "existing publication grant refers to missing CAS content");
            }
        }
        return false;
    }

    const auto destination = grantPath(root_, grant.request_id);
    const auto destination_status = std::filesystem::symlink_status(destination);
    if (std::filesystem::exists(destination_status)) {
        const auto stored = readGrantRecord(destination, grant.request_id);
        for (const auto& digest : stored.digests) {
            if (!hasVerifiedBlob(digest)) {
                throw std::runtime_error(
                    "existing publication grant refers to missing CAS content");
            }
        }
        if (!sameGrant(stored, grant)) {
            throw std::invalid_argument(
                "publication grant request_id conflicts with an existing record");
        }
        syncDirectory(destination.parent_path());
        grants_.emplace(stored.request_id, stored);
        return false;
    }
    for (const auto& digest : grant.digests) {
        if (!hasVerifiedBlob(digest)) {
            throw std::runtime_error(
                "publication grant requires verified content already in the CAS");
        }
    }
    if (grants_.size() >= kMaxPublicationGrants) {
        throw std::length_error(
            "publication grant record limit has been reached");
    }

    const auto serialized = serializeGrant(grant);
    if (serialized.size() > kMaxGrantRecordBytes) {
        throw std::length_error(
            "publication grant exceeds its durable record size limit");
    }
    const auto staged_path =
        makeStagingPath(root_ / "staging", grant.request_id);
    StagingFile staged(staged_path);
    staged.writeAll(std::as_bytes(
        std::span(serialized.data(), serialized.size())));
    staged.flushAndClose();

    if (!publishNoReplace(staged.path(), destination)) {
        const auto stored = readGrantRecord(destination, grant.request_id);
        if (!sameGrant(stored, grant)) {
            throw std::invalid_argument(
                "publication grant request_id conflicts with an existing record");
        }
        syncDirectory(destination.parent_path());
        grants_.emplace(stored.request_id, stored);
        return false;
    }
    staged.removeStaging();
    syncDirectory(destination.parent_path());
    syncDirectory(root_ / "staging");
    grants_.emplace(grant.request_id, grant);
    return true;
}

bool AdapterBlobStore::releasePublicationGrant(
    const std::string_view request_id) {
    if (!isUuidV4(request_id)) {
        throw std::invalid_argument(
            "publication grant request_id must be a lowercase UUIDv4");
    }
    std::lock_guard grants_guard(grants_mutex_);
    auto existing = grants_.find(std::string(request_id));
    const auto path = grantPath(root_, request_id);
    if (existing == grants_.end()) {
        const auto status = std::filesystem::symlink_status(path);
        if (!std::filesystem::exists(status)) {
            return false;
        }
        auto stored = readGrantRecord(path, request_id);
        for (const auto& digest : stored.digests) {
            if (!hasVerifiedBlob(digest)) {
                throw std::runtime_error(
                    "publication grant refers to missing CAS content");
            }
        }
        existing = grants_.emplace(stored.request_id, std::move(stored)).first;
    }

    std::error_code error;
    (void)std::filesystem::remove(path, error);
    if (error) {
        throw std::system_error(
            error, "removing durable publication-grant record");
    }
    syncDirectory(path.parent_path());
    grants_.erase(existing);
    return true;
}

std::vector<AdapterBlobStore::PublicationGrant>
AdapterBlobStore::publicationGrants() const {
    std::lock_guard grants_guard(grants_mutex_);
    std::vector<PublicationGrant> result;
    result.reserve(grants_.size());
    for (const auto& [request_id, grant] : grants_) {
        (void)request_id;
        result.push_back(grant);
    }
    std::sort(
        result.begin(), result.end(),
        [](const PublicationGrant& left, const PublicationGrant& right) {
            return left.request_id < right.request_id;
        });
    return result;
}

bool AdapterBlobStore::retainVersionReference(
    const VersionReference& reference) {
    validateVersionReference(reference);
    const auto identity = versionReferenceIdentity(reference);
    std::lock_guard references_guard(references_mutex_);

    const auto existing = references_.find(identity);
    if (existing != references_.end()) {
        if (!sameVersionReference(existing->second.reference, reference) ||
            existing->second.eligible_after_unix_s) {
            throw std::invalid_argument(
                "adapter version reference conflicts with existing retention "
                "state");
        }
        for (const auto& digest : reference.digests) {
            if (!hasVerifiedBlob(digest)) {
                throw std::runtime_error(
                    "active adapter version reference points to missing CAS "
                    "content");
            }
        }
        return false;
    }
    if (references_.size() >= kMaxVersionReferences) {
        throw std::length_error(
            "adapter version-reference record limit has been reached");
    }
    if (reference.digests.size() >
        kMaxVersionReferenceDigests - reference_digest_count_) {
        throw std::length_error(
            "adapter version-reference digest limit has been reached");
    }

    std::vector<std::shared_ptr<std::mutex>> digest_mutexes;
    digest_mutexes.reserve(reference.digests.size());
    for (const auto& digest : reference.digests) {
        digest_mutexes.push_back(digestMutex(digest));
    }
    std::vector<std::unique_lock<std::mutex>> digest_guards;
    digest_guards.reserve(digest_mutexes.size());
    for (const auto& digest_lock : digest_mutexes) {
        digest_guards.emplace_back(*digest_lock);
    }
    for (const auto& digest : reference.digests) {
        if (!hasVerifiedBlob(digest)) {
            throw std::runtime_error(
                "adapter version reference requires verified CAS content");
        }
    }

    const DurableVersionReference record{reference, std::nullopt};
    persistVersionReference(root_, record);
    references_.emplace(
        identity,
        StoredVersionReference{reference, std::nullopt});
    reference_digest_count_ += reference.digests.size();
    return true;
}

bool AdapterBlobStore::markVersionPurged(
    const VersionReference& reference,
    const std::uint64_t eligible_after_unix_s) {
    validateVersionReference(reference);
    if (eligible_after_unix_s > kMaxGrantTimestamp) {
        throw std::invalid_argument(
            "adapter version purge deadline exceeds year 9999");
    }
    std::lock_guard references_guard(references_mutex_);
    const auto identity = versionReferenceIdentity(reference);
    const auto existing = references_.find(identity);
    if (existing == references_.end() ||
        !sameVersionReference(existing->second.reference, reference)) {
        throw std::runtime_error(
            "adapter version purge does not match a retained reference");
    }
    if (existing->second.eligible_after_unix_s) {
        if (*existing->second.eligible_after_unix_s != eligible_after_unix_s) {
            throw std::invalid_argument(
                "adapter version purge deadline conflicts with existing state");
        }
        return false;
    }

    const DurableVersionReference record{
        existing->second.reference, eligible_after_unix_s};
    persistVersionReference(root_, record);
    existing->second.eligible_after_unix_s = eligible_after_unix_s;
    return true;
}

AdapterBlobStore::GarbageCollectionResult AdapterBlobStore::collectGarbage(
    const std::uint64_t now_unix_s) {
    if (now_unix_s > kMaxGrantTimestamp) {
        throw std::invalid_argument(
            "adapter garbage-collection time exceeds year 9999");
    }

    std::lock_guard references_guard(references_mutex_);
    std::set<std::string> candidates;
    for (const auto& [identity, record] : references_) {
        (void)identity;
        if (record.eligible_after_unix_s &&
            *record.eligible_after_unix_s <= now_unix_s) {
            candidates.insert(
                record.reference.digests.begin(),
                record.reference.digests.end());
        }
    }
    if (candidates.empty()) {
        return {};
    }

    std::vector<std::shared_ptr<std::mutex>> digest_mutexes;
    digest_mutexes.reserve(candidates.size());
    for (const auto& digest : candidates) {
        digest_mutexes.push_back(digestMutex(digest));
    }
    std::vector<std::unique_lock<std::mutex>> digest_guards;
    digest_guards.reserve(digest_mutexes.size());
    for (const auto& digest_lock : digest_mutexes) {
        digest_guards.emplace_back(*digest_lock);
    }

    std::lock_guard grants_guard(grants_mutex_);
    std::set<std::string> retained;
    for (const auto& [identity, record] : references_) {
        (void)identity;
        if (!record.eligible_after_unix_s ||
            *record.eligible_after_unix_s > now_unix_s) {
            retained.insert(
                record.reference.digests.begin(),
                record.reference.digests.end());
        }
    }
    for (const auto& [request_id, grant] : grants_) {
        (void)request_id;
        retained.insert(grant.digests.begin(), grant.digests.end());
    }

    std::lock_guard quota_guard(quota_mutex_);
    GarbageCollectionResult result;
    std::set<std::filesystem::path> changed_directories;
    for (const auto& digest : candidates) {
        if (retained.contains(digest)) {
            continue;
        }
        while (const auto file =
                   findVerifiedBlobFile(root_, digest, limits_.max_blob_bytes)) {
            if (file->size_bytes > used_bytes_) {
                throw std::runtime_error(
                    "adapter CAS byte accounting is inconsistent during GC");
            }
            std::error_code error;
            const bool removed = std::filesystem::remove(file->path, error);
            if (error) {
                throw std::system_error(
                    error, "removing expired adapter CAS blob");
            }
            if (!removed) {
                throw std::runtime_error(
                    "adapter CAS blob changed during garbage collection");
            }
            used_bytes_ -= file->size_bytes;
            ++result.removed_blob_files;
            result.removed_bytes += file->size_bytes;
            changed_directories.insert(file->path.parent_path());
        }
    }
    for (const auto& directory : changed_directories) {
        syncDirectory(directory);
    }

    for (auto item = references_.begin(); item != references_.end();) {
        const auto& record = item->second;
        if (!record.eligible_after_unix_s ||
            *record.eligible_after_unix_s > now_unix_s) {
            ++item;
            continue;
        }
        const bool still_retained = std::any_of(
            record.reference.digests.begin(),
            record.reference.digests.end(),
            [&retained](const std::string& digest) {
                return retained.contains(digest);
            });
        if (still_retained) {
            ++item;
            continue;
        }
        const auto path = versionReferencePath(root_, record.reference);
        std::error_code error;
        (void)std::filesystem::remove(path, error);
        if (error) {
            throw std::system_error(
                error, "removing expired adapter version reference");
        }
        syncDirectory(versionReferencesDirectory(root_));
        if (record.reference.digests.size() > reference_digest_count_) {
            throw std::runtime_error(
                "adapter version-reference digest accounting is inconsistent");
        }
        reference_digest_count_ -= record.reference.digests.size();
        item = references_.erase(item);
        ++result.removed_version_references;
    }
    return result;
}

std::uint64_t AdapterBlobStore::usedBytes() const {
    std::lock_guard lock(quota_mutex_);
    return used_bytes_;
}

}  // namespace themis::llm::lora
