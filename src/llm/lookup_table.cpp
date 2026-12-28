/**
 * @file lookup_table.cpp
 * @brief Immutable mmap lookup-table persistence and exact bounded probing.
 */

#include "llm/lookup_table.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <limits>
#include <new>
#include <numeric>
#include <span>
#include <stdexcept>
#include <system_error>
#include <string_view>

#include <openssl/evp.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace themis {
namespace llm {
namespace {

constexpr std::array<std::byte, 8> kMagic{
    std::byte{'T'}, std::byte{'L'}, std::byte{'K'}, std::byte{'U'},
    std::byte{'P'}, std::byte{'0'}, std::byte{'0'}, std::byte{'1'}};
constexpr uint32_t kVersion = 1;
constexpr size_t kHeaderBytes = 176;
constexpr size_t kRecordHeaderBytes = 16;

size_t checkedAdd(size_t a, size_t b, bool& ok) noexcept {
    if (b > (std::numeric_limits<size_t>::max)() - a) {
        ok = false;
        return 0;
    }
    return a + b;
}

uint32_t readU32(const std::byte* data, size_t offset) noexcept {
    uint32_t value = 0;
    for (size_t i = 0; i < 4; ++i) {
        value |= static_cast<uint32_t>(std::to_integer<unsigned char>(
                     data[offset + i])) << (8 * i);
    }
    return value;
}

uint64_t readU64(const std::byte* data, size_t offset) noexcept {
    uint64_t value = 0;
    for (size_t i = 0; i < 8; ++i) {
        value |= static_cast<uint64_t>(std::to_integer<unsigned char>(
                     data[offset + i])) << (8 * i);
    }
    return value;
}

int32_t readI32(const std::byte* data, size_t offset) noexcept {
    return static_cast<int32_t>(readU32(data, offset));
}

void writeU32(std::byte* data, size_t offset, uint32_t value) noexcept {
    for (size_t i = 0; i < 4; ++i) {
        data[offset + i] = std::byte((value >> (8 * i)) & 0xffu);
    }
}

void writeU64(std::byte* data, size_t offset, uint64_t value) noexcept {
    for (size_t i = 0; i < 8; ++i) {
        data[offset + i] = std::byte((value >> (8 * i)) & 0xffu);
    }
}

std::array<std::byte, 32> sha256(std::span<const std::byte> bytes) {
    std::array<std::byte, 32> digest{};
    unsigned int digest_size = 0;
    EVP_MD_CTX* raw = EVP_MD_CTX_new();
    if (raw == nullptr) {
        throw std::runtime_error("EVP_MD_CTX allocation failed");
    }
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context(
        raw, EVP_MD_CTX_free);
    if (EVP_DigestInit_ex(context.get(), EVP_sha256(), nullptr) != 1 ||
        (!bytes.empty() &&
         EVP_DigestUpdate(context.get(), bytes.data(), bytes.size()) != 1) ||
        EVP_DigestFinal_ex(
            context.get(),
            reinterpret_cast<unsigned char*>(digest.data()), &digest_size) != 1 ||
        digest_size != digest.size()) {
        throw std::runtime_error("SHA-256 calculation failed");
    }
    return digest;
}

std::array<std::byte, 32> stringDigest(std::string_view value) {
    return sha256(std::span(
        reinterpret_cast<const std::byte*>(value.data()), value.size()));
}

std::array<std::byte, 32> tableDigest(
    std::span<const std::byte> bytes) {
    std::array<std::byte, 32> digest{};
    static const std::array<std::byte, 32> zeroes{};
    unsigned int digest_size = 0;
    EVP_MD_CTX* raw = EVP_MD_CTX_new();
    if (raw == nullptr) {
        throw std::runtime_error("EVP_MD_CTX allocation failed");
    }
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context(
        raw, EVP_MD_CTX_free);
    if (bytes.size() < kHeaderBytes ||
        EVP_DigestInit_ex(context.get(), EVP_sha256(), nullptr) != 1 ||
        EVP_DigestUpdate(context.get(), bytes.data(), 144) != 1 ||
        EVP_DigestUpdate(context.get(), zeroes.data(), zeroes.size()) != 1 ||
        EVP_DigestUpdate(
            context.get(), bytes.data() + kHeaderBytes,
            bytes.size() - kHeaderBytes) != 1 ||
        EVP_DigestFinal_ex(
            context.get(),
            reinterpret_cast<unsigned char*>(digest.data()), &digest_size) != 1 ||
        digest_size != digest.size()) {
        throw std::runtime_error("lookup table SHA-256 calculation failed");
    }
    return digest;
}

std::string hexDigest(std::span<const std::byte, 32> bytes) {
    static constexpr char hex[] = "0123456789abcdef";
    std::string result(64, '0');
    for (size_t i = 0; i < bytes.size(); ++i) {
        const auto byte = std::to_integer<unsigned char>(bytes[i]);
        result[i * 2] = hex[byte >> 4];
        result[i * 2 + 1] = hex[byte & 0x0f];
    }
    return result;
}

bool equalDigest(const std::byte* data, size_t offset,
                 const std::array<std::byte, 32>& digest) noexcept {
    return std::memcmp(data + offset, digest.data(), digest.size()) == 0;
}

bool recordLess(const LookupTableEntry* lhs, const LookupTableEntry* rhs) {
    return std::lexicographical_compare(
        lhs->ngram.begin(), lhs->ngram.end(),
        rhs->ngram.begin(), rhs->ngram.end());
}

bool validLimits(const LookupTable::Limits& limits) noexcept {
    return limits.max_file_bytes >= kHeaderBytes &&
           limits.max_entries != 0 &&
           limits.max_ngram_tokens != 0 &&
           limits.max_continuation_tokens != 0;
}

#ifdef _WIN32
std::error_code lastWindowsError() noexcept {
    return std::error_code(
        static_cast<int>(GetLastError()), std::system_category());
}

class FileHandle {
public:
    explicit FileHandle(HANDLE handle = INVALID_HANDLE_VALUE) noexcept
        : handle_(handle) {}
    ~FileHandle() {
        if (handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_);
    }
    FileHandle(const FileHandle&) = delete;
    FileHandle& operator=(const FileHandle&) = delete;
    FileHandle(FileHandle&& other) noexcept : handle_(other.handle_) {
        other.handle_ = INVALID_HANDLE_VALUE;
    }
    FileHandle& operator=(FileHandle&& other) noexcept {
        if (this != &other) {
            if (handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_);
            handle_ = other.handle_;
            other.handle_ = INVALID_HANDLE_VALUE;
        }
        return *this;
    }
    HANDLE get() const noexcept { return handle_; }
    explicit operator bool() const noexcept {
        return handle_ != INVALID_HANDLE_VALUE;
    }
    HANDLE release() noexcept {
        const auto result = handle_;
        handle_ = INVALID_HANDLE_VALUE;
        return result;
    }
private:
    HANDLE handle_;
};
#endif

class MappedFile {
public:
    MappedFile() = default;
    ~MappedFile() { reset(); }
    MappedFile(const MappedFile&) = delete;
    MappedFile& operator=(const MappedFile&) = delete;

    MappedFile(MappedFile&& other) noexcept { moveFrom(other); }
    MappedFile& operator=(MappedFile&& other) noexcept {
        if (this != &other) {
            reset();
            moveFrom(other);
        }
        return *this;
    }

    static bool open(const std::filesystem::path& path,
                     MappedFile& mapping) {
#ifdef _WIN32
        FileHandle file(CreateFileW(
            path.c_str(), GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!file) return false;
        LARGE_INTEGER size{};
        if (!GetFileSizeEx(file.get(), &size) || size.QuadPart <= 0 ||
            static_cast<uint64_t>(size.QuadPart) >
                (std::numeric_limits<size_t>::max)()) {
            return false;
        }
        FileHandle view_handle(CreateFileMappingW(
            file.get(), nullptr, PAGE_READONLY, 0, 0, nullptr));
        if (!view_handle) return false;
        void* view = MapViewOfFile(view_handle.get(), FILE_MAP_READ, 0, 0, 0);
        if (!view) return false;
        mapping.data_ = static_cast<const std::byte*>(view);
        mapping.size_ = static_cast<size_t>(size.QuadPart);
        mapping.file_ = file.get();
        mapping.mapping_ = view_handle.get();
        (void)file.release();
        (void)view_handle.release();
#else
        const int fd = ::open(path.c_str(), O_RDONLY
#ifdef O_CLOEXEC
                              | O_CLOEXEC
#endif
        );
        if (fd < 0) return false;
        struct stat info {};
        if (::fstat(fd, &info) != 0 || info.st_size <= 0 ||
            static_cast<uint64_t>(info.st_size) >
                (std::numeric_limits<size_t>::max)()) {
            ::close(fd);
            return false;
        }
        void* view = ::mmap(
            nullptr, static_cast<size_t>(info.st_size),
            PROT_READ, MAP_SHARED, fd, 0);
        if (view == MAP_FAILED) {
            ::close(fd);
            return false;
        }
        mapping.data_ = static_cast<const std::byte*>(view);
        mapping.size_ = static_cast<size_t>(info.st_size);
        mapping.fd_ = fd;
#endif
        return true;
    }

    const std::byte* data() const noexcept { return data_; }
    size_t size() const noexcept { return size_; }

private:
    void reset() noexcept {
#ifdef _WIN32
        if (data_ != nullptr) UnmapViewOfFile(data_);
        if (mapping_ != INVALID_HANDLE_VALUE) CloseHandle(mapping_);
        if (file_ != INVALID_HANDLE_VALUE) CloseHandle(file_);
        mapping_ = file_ = INVALID_HANDLE_VALUE;
#else
        if (data_ != nullptr && size_ != 0) ::munmap(
            const_cast<std::byte*>(data_), size_);
        if (fd_ >= 0) ::close(fd_);
        fd_ = -1;
#endif
        data_ = nullptr;
        size_ = 0;
    }

    void moveFrom(MappedFile& other) noexcept {
        data_ = other.data_;
        size_ = other.size_;
#ifdef _WIN32
        mapping_ = other.mapping_;
        file_ = other.file_;
        other.mapping_ = other.file_ = INVALID_HANDLE_VALUE;
#else
        fd_ = other.fd_;
        other.fd_ = -1;
#endif
        other.data_ = nullptr;
        other.size_ = 0;
    }

    const std::byte* data_ = nullptr;
    size_t size_ = 0;
#ifdef _WIN32
    HANDLE mapping_ = INVALID_HANDLE_VALUE;
    HANDLE file_ = INVALID_HANDLE_VALUE;
#else
    int fd_ = -1;
#endif
};

LookupTableStatus validateTable(
    const std::byte* data, size_t size, const LookupScope& scope,
    const LookupTable::Limits& limits, LookupTableMetadata& metadata) {
    if (!scope.valid() || !validLimits(limits)) {
        return LookupTableStatus::CAPABILITY_UNAVAILABLE;
    }
    if (size < kHeaderBytes || size > limits.max_file_bytes ||
        !std::equal(kMagic.begin(), kMagic.end(), data)) {
        return size < kHeaderBytes || !std::equal(kMagic.begin(), kMagic.end(), data)
            ? LookupTableStatus::CORRUPT
            : LookupTableStatus::BOUNDS_EXCEEDED;
    }
    if (readU32(data, 8) != kVersion ||
        readU32(data, 12) != kHeaderBytes ||
        readU64(data, 32) != size) {
        return LookupTableStatus::CORRUPT;
    }
    const uint64_t entries = readU64(data, 16);
    const uint64_t payload = readU64(data, 24);
    if (entries > limits.max_entries ||
        payload > size ||
        payload != size - kHeaderBytes) {
        return entries > limits.max_entries
            ? LookupTableStatus::BOUNDS_EXCEEDED
            : LookupTableStatus::CORRUPT;
    }
    const auto tenant = stringDigest(scope.tenant_id);
    const auto model = stringDigest(scope.model_id);
    const auto tokenizer = stringDigest(scope.tokenizer_id);
    if (!equalDigest(data, 48, tenant) ||
        !equalDigest(data, 80, model) ||
        !equalDigest(data, 112, tokenizer)) {
        return LookupTableStatus::CAPABILITY_UNAVAILABLE;
    }

    const auto expected = tableDigest(
        std::span<const std::byte>(data, size));
    if (!equalDigest(data, 144, expected)) {
        return LookupTableStatus::CORRUPT;
    }

    size_t offset = kHeaderBytes;
    size_t previous_key_offset = 0;
    size_t previous_key_count = 0;
    for (uint64_t i = 0; i < entries; ++i) {
        if (size - offset < kRecordHeaderBytes) {
            return LookupTableStatus::CORRUPT;
        }
        const auto key_count = readU32(data, offset);
        const auto value_count = readU32(data, offset + 4);
        const auto record_bytes = readU32(data, offset + 12);
        bool arithmetic_ok = true;
        const size_t token_count = checkedAdd(
            key_count, value_count, arithmetic_ok);
        const size_t expected_bytes = checkedAdd(
            kRecordHeaderBytes,
            checkedAdd(token_count, token_count,
                       arithmetic_ok) * 2, arithmetic_ok);
        if (!arithmetic_ok ||
            key_count == 0 || key_count > limits.max_ngram_tokens ||
            value_count == 0 ||
            value_count > limits.max_continuation_tokens) {
            return LookupTableStatus::BOUNDS_EXCEEDED;
        }
        if (record_bytes != expected_bytes || record_bytes > size - offset) {
            return LookupTableStatus::CORRUPT;
        }
        if (readU32(data, offset + 8) != 0) {
            return LookupTableStatus::CORRUPT;
        }
        const size_t key_offset = offset + kRecordHeaderBytes;
        if (previous_key_count != 0) {
            const size_t common = std::min(
                previous_key_count, static_cast<size_t>(key_count));
            bool strictly_less = false;
            bool equal_prefix = true;
            for (size_t token = 0; token < common; ++token) {
                const int32_t before =
                    readI32(data, previous_key_offset +
                                 token * sizeof(int32_t));
                const int32_t after =
                    readI32(data, key_offset + token * sizeof(int32_t));
                if (before != after) {
                    strictly_less = before < after;
                    equal_prefix = false;
                    break;
                }
            }
            if (equal_prefix) {
                strictly_less =
                    previous_key_count < static_cast<size_t>(key_count);
            }
            if (!strictly_less) {
                return LookupTableStatus::CORRUPT;
            }
        }
        previous_key_offset = key_offset;
        previous_key_count = key_count;
        offset += record_bytes;
    }
    if (offset != size) return LookupTableStatus::CORRUPT;

    metadata.format_version = kVersion;
    metadata.entry_count = entries;
    metadata.file_bytes = size;
    metadata.tenant_digest = hexDigest(
        std::span<const std::byte, 32>(data + 48, 32));
    metadata.model_digest = hexDigest(
        std::span<const std::byte, 32>(data + 80, 32));
    metadata.tokenizer_digest = hexDigest(
        std::span<const std::byte, 32>(data + 112, 32));
    metadata.table_digest = hexDigest(
        std::span<const std::byte, 32>(data + 144, 32));
    return LookupTableStatus::OK;
}

LookupTableStatus writeFileAll(
    const std::filesystem::path& path, std::span<const std::byte> bytes) {
#ifdef _WIN32
    FileHandle file(CreateFileW(
        path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr));
    if (!file) return LookupTableStatus::IO_ERROR;
    size_t offset = 0;
    while (offset < bytes.size()) {
        DWORD count = 0;
        const auto requested = static_cast<DWORD>(
            std::min<size_t>(bytes.size() - offset, MAXDWORD));
        if (!WriteFile(file.get(), bytes.data() + offset, requested,
                       &count, nullptr) || count == 0) {
            return LookupTableStatus::IO_ERROR;
        }
        offset += count;
    }
    if (!FlushFileBuffers(file.get())) return LookupTableStatus::IO_ERROR;
#else
    const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL
#ifdef O_CLOEXEC
                          | O_CLOEXEC
#endif
                          , 0600);
    if (fd < 0) return LookupTableStatus::IO_ERROR;
    std::unique_ptr<int, decltype([](int* p) {
        if (*p >= 0) ::close(*p);
        delete p;
    })> closer(new int(fd));
    size_t offset = 0;
    while (offset < bytes.size()) {
        const auto count = ::write(
            fd, bytes.data() + offset, bytes.size() - offset);
        if (count > 0) offset += static_cast<size_t>(count);
        else if (count < 0 && errno == EINTR) continue;
        else return LookupTableStatus::IO_ERROR;
    }
    while (::fsync(fd) != 0) {
        if (errno != EINTR) return LookupTableStatus::IO_ERROR;
    }
#endif
    return LookupTableStatus::OK;
}

LookupTableStatus syncDirectory(const std::filesystem::path& directory) {
#ifdef _WIN32
    FileHandle handle(CreateFileW(
        directory.c_str(), GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
    if (!handle || !FlushFileBuffers(handle.get())) {
        return LookupTableStatus::IO_ERROR;
    }
#else
    const int fd = ::open(directory.c_str(), O_RDONLY
#ifdef O_DIRECTORY
                          | O_DIRECTORY
#endif
#ifdef O_CLOEXEC
                          | O_CLOEXEC
#endif
    );
    if (fd < 0) return LookupTableStatus::IO_ERROR;
    int result;
    do { result = ::fsync(fd); } while (result != 0 && errno == EINTR);
    ::close(fd);
    if (result != 0) return LookupTableStatus::IO_ERROR;
#endif
    return LookupTableStatus::OK;
}

std::filesystem::path stagingPath(
    const std::filesystem::path& destination) {
    static std::atomic<uint64_t> sequence{0};
    auto name = destination.filename().string();
    name += ".tmp.";
    name += std::to_string(sequence.fetch_add(1));
    name += ".";
    name += std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count());
    return destination.parent_path() / name;
}

} // namespace

struct LookupTable::Impl {
    std::filesystem::path path;
    MappedFile mapping;
    LookupScope scope;
    LookupTableMetadata metadata;
};

LookupTable::LookupTable() = default;
LookupTable::LookupTable(std::unique_ptr<Impl> impl)
    : impl_(std::move(impl)) {}
LookupTable::~LookupTable() = default;
LookupTable::LookupTable(LookupTable&&) noexcept = default;
LookupTable& LookupTable::operator=(LookupTable&&) noexcept = default;

std::pair<LookupTableStatus, std::unique_ptr<LookupTable>>
LookupTable::open(const std::filesystem::path& path,
                  const LookupScope& scope,
                  const Limits& limits) {
    if (!scope.valid() || !validLimits(limits)) {
        return {LookupTableStatus::CAPABILITY_UNAVAILABLE, nullptr};
    }
    auto impl = std::make_unique<Impl>();
    impl->path = path;
    impl->scope = scope;
    if (!MappedFile::open(path, impl->mapping)) {
        return {LookupTableStatus::IO_ERROR, nullptr};
    }
    const auto status = validateTable(
        impl->mapping.data(), impl->mapping.size(),
        scope, limits, impl->metadata);
    if (status != LookupTableStatus::OK) {
        return {status, nullptr};
    }
    return {LookupTableStatus::OK,
            std::unique_ptr<LookupTable>(new LookupTable(std::move(impl)))};
}

LookupTableStatus LookupTable::persist(
    const std::filesystem::path& path,
    const LookupScope& scope,
    const std::vector<LookupTableEntry>& entries,
    const Limits& limits) {
    if (!scope.valid() || !validLimits(limits)) {
        return LookupTableStatus::CAPABILITY_UNAVAILABLE;
    }
    if (entries.size() > limits.max_entries) {
        return LookupTableStatus::BOUNDS_EXCEEDED;
    }

    size_t total = kHeaderBytes;
    bool arithmetic_ok = true;
    for (const auto& entry : entries) {
        if (entry.ngram.empty() || entry.continuation.empty() ||
            entry.ngram.size() > limits.max_ngram_tokens ||
            entry.continuation.size() > limits.max_continuation_tokens) {
            return LookupTableStatus::BOUNDS_EXCEEDED;
        }
        const size_t tokens = checkedAdd(
            entry.ngram.size(), entry.continuation.size(), arithmetic_ok);
        const size_t token_bytes = checkedAdd(
            tokens, tokens, arithmetic_ok) * 2;
        total = checkedAdd(total,
            checkedAdd(kRecordHeaderBytes, token_bytes, arithmetic_ok),
            arithmetic_ok);
        if (!arithmetic_ok || total > limits.max_file_bytes) {
            return LookupTableStatus::BOUNDS_EXCEEDED;
        }
    }

    std::vector<const LookupTableEntry*> ordered;
    ordered.reserve(entries.size());
    for (const auto& entry : entries) ordered.push_back(&entry);
    std::stable_sort(ordered.begin(), ordered.end(), recordLess);
    for (size_t i = 1; i < ordered.size(); ++i) {
        if (ordered[i - 1]->ngram == ordered[i]->ngram) {
            return LookupTableStatus::CORRUPT;
        }
    }

    std::vector<std::byte> output(total, std::byte{0});
    std::copy(kMagic.begin(), kMagic.end(), output.begin());
    writeU32(output.data(), 8, kVersion);
    writeU32(output.data(), 12, static_cast<uint32_t>(kHeaderBytes));
    writeU64(output.data(), 16, entries.size());
    writeU64(output.data(), 24, total - kHeaderBytes);
    writeU64(output.data(), 32, total);
    const auto tenant = stringDigest(scope.tenant_id);
    const auto model = stringDigest(scope.model_id);
    const auto tokenizer = stringDigest(scope.tokenizer_id);
    std::memcpy(output.data() + 48, tenant.data(), tenant.size());
    std::memcpy(output.data() + 80, model.data(), model.size());
    std::memcpy(output.data() + 112, tokenizer.data(), tokenizer.size());

    size_t offset = kHeaderBytes;
    for (const auto* entry : ordered) {
        const size_t record_bytes =
            kRecordHeaderBytes +
            (entry->ngram.size() + entry->continuation.size()) * sizeof(int32_t);
        writeU32(output.data(), offset,
                 static_cast<uint32_t>(entry->ngram.size()));
        writeU32(output.data(), offset + 4,
                 static_cast<uint32_t>(entry->continuation.size()));
        writeU32(output.data(), offset + 12,
                 static_cast<uint32_t>(record_bytes));
        size_t token_offset = offset + kRecordHeaderBytes;
        for (const int token : entry->ngram) {
            writeU32(output.data(), token_offset,
                     static_cast<uint32_t>(token));
            token_offset += sizeof(int32_t);
        }
        for (const int token : entry->continuation) {
            writeU32(output.data(), token_offset,
                     static_cast<uint32_t>(token));
            token_offset += sizeof(int32_t);
        }
        offset += record_bytes;
    }
    const auto table_digest = tableDigest(
        std::span<const std::byte>(output.data(), output.size()));
    std::memcpy(output.data() + 144, table_digest.data(), table_digest.size());

    const auto parent = path.parent_path().empty()
        ? std::filesystem::path(".") : path.parent_path();
    std::error_code error;
    std::filesystem::create_directories(parent, error);
    if (error) return LookupTableStatus::IO_ERROR;
    const auto staged = stagingPath(path);
    struct StagingCleanup {
        std::filesystem::path path;
        ~StagingCleanup() {
            std::error_code ignored;
            std::filesystem::remove(path, ignored);
        }
    } cleanup{staged};
    if (writeFileAll(staged, output) != LookupTableStatus::OK) {
        return LookupTableStatus::IO_ERROR;
    }

#ifdef _WIN32
    if (!MoveFileExW(
            staged.c_str(), path.c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        return LookupTableStatus::IO_ERROR;
    }
#else
    if (::rename(staged.c_str(), path.c_str()) != 0) {
        return LookupTableStatus::IO_ERROR;
    }
#endif
    if (syncDirectory(parent) != LookupTableStatus::OK) {
        return LookupTableStatus::IO_ERROR;
    }
    std::filesystem::remove(staged, error);
    return LookupTableStatus::OK;
}

LookupTableProbe LookupTable::probe(
    const LookupScope& scope,
    const std::vector<int>& context_tokens,
    size_t max_draft) const {
    LookupTableProbe result;
    if (!impl_) {
        result.status = LookupTableStatus::CAPABILITY_UNAVAILABLE;
        result.error = "lookup table is not open";
        return result;
    }
    if (scope != impl_->scope) {
        result.status = LookupTableStatus::CAPABILITY_UNAVAILABLE;
        result.error = "lookup table scope mismatch";
        return result;
    }
    result.table_digest = impl_->metadata.table_digest;
    result.ssd_io_operations = 1;
    const std::byte* data = impl_->mapping.data();
    const size_t size = impl_->mapping.size();
    size_t offset = kHeaderBytes;
    result.ssd_io_bytes = kHeaderBytes;
    size_t best_match = 0;
    size_t best_length = 0;
    size_t best_value_count = 0;
    for (uint64_t i = 0; i < impl_->metadata.entry_count; ++i) {
        if (size - offset < kRecordHeaderBytes) {
            result.status = LookupTableStatus::CORRUPT;
            result.error = "record header exceeds mapped bounds";
            return result;
        }
        const auto key_count = readU32(data, offset);
        const auto value_count = readU32(data, offset + 4);
        const auto record_bytes = readU32(data, offset + 12);
        if (record_bytes < kRecordHeaderBytes ||
            record_bytes > size - offset) {
            result.status = LookupTableStatus::CORRUPT;
            result.error = "record exceeds mapped bounds";
            return result;
        }
        result.ssd_io_bytes += record_bytes;
        const bool suffix_fits = key_count <= context_tokens.size();
        bool equal = suffix_fits;
        const size_t key_offset = offset + kRecordHeaderBytes;
        for (size_t token = 0; equal && token < key_count; ++token) {
            equal = readI32(data, key_offset + token * sizeof(int32_t)) ==
                    context_tokens[context_tokens.size() - key_count + token];
        }
        if (equal && key_count > best_match) {
            best_match = key_count;
            best_length = key_offset + key_count * sizeof(int32_t);
            best_value_count = value_count;
        }
        offset += record_bytes;
    }
    if (best_match == 0) {
        result.status = LookupTableStatus::MISS;
        return result;
    }
    if (max_draft == 0) max_draft = best_value_count;
    max_draft = std::min(max_draft, best_value_count);
    result.proposed_token_ids.reserve(max_draft);
    for (size_t i = 0; i < max_draft; ++i) {
        result.proposed_token_ids.push_back(
            readI32(data, best_length + i * sizeof(int32_t)));
    }
    result.proposal_bytes =
        result.proposed_token_ids.size() * sizeof(int);
    result.status = LookupTableStatus::OK;
    return result;
}

const LookupTableMetadata& LookupTable::metadata() const noexcept {
    static const LookupTableMetadata empty;
    return impl_ ? impl_->metadata : empty;
}

const std::filesystem::path& LookupTable::path() const noexcept {
    static const std::filesystem::path empty;
    return impl_ ? impl_->path : empty;
}

} // namespace llm
} // namespace themis
