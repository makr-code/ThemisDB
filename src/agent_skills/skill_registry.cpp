/**
 * @file skill_registry.cpp
 * @brief Filesystem-backed, progressively disclosed Agent Skill packages.
 */

#include "agent_skills/skill_registry.h"
#include "utils/error_registry.h"

#include <yaml-cpp/yaml.h>
#include <openssl/evp.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cctype>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <system_error>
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
#include <unistd.h>
#ifndef O_NOFOLLOW
#error "Agent Skill safe file opening requires POSIX O_NOFOLLOW support"
#endif
#endif

namespace themis::llm {
namespace {

namespace fs = std::filesystem;
using ::themis::errors::ErrorCode;

constexpr std::string_view kSkillFileName = "SKILL.md";

template <typename T>
[[nodiscard]] ::themis::Result<T> skillError(ErrorCode code,
                                              std::string context) {
    return ::themis::Err<T>(code, "SkillRegistry: " + std::move(context));
}

[[nodiscard]] ::themis::Result<std::string> sha256Hex(std::string_view contents) {
    std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
    unsigned int digest_size = 0;
    EVP_MD_CTX* context = EVP_MD_CTX_new();
    if (!context) {
        return skillError<std::string>(
            ErrorCode::ERR_LLM_SKILL_IO_FAILED, "cannot allocate a package digest context");
    }
    struct ContextDeleter {
        void operator()(EVP_MD_CTX* value) const noexcept { EVP_MD_CTX_free(value); }
    };
    std::unique_ptr<EVP_MD_CTX, ContextDeleter> owned_context(context);
    if (EVP_DigestInit_ex(owned_context.get(), EVP_sha256(), nullptr) != 1 ||
        EVP_DigestUpdate(owned_context.get(), contents.data(), contents.size()) != 1 ||
        EVP_DigestFinal_ex(owned_context.get(), digest.data(), &digest_size) != 1 ||
        digest_size != 32) {
        return skillError<std::string>(
            ErrorCode::ERR_LLM_SKILL_IO_FAILED, "cannot compute a package digest");
    }
    std::ostringstream hex;
    hex << std::hex << std::setfill('0');
    for (unsigned int index = 0; index < digest_size; ++index) {
        hex << std::setw(2) << static_cast<unsigned int>(digest[index]);
    }
    return hex.str();
}

[[nodiscard]] bool isWithinRoot(const fs::path& candidate,
                                const fs::path& root) {
    auto candidate_part = candidate.begin();
    for (auto root_part = root.begin(); root_part != root.end();
         ++root_part, ++candidate_part) {
        if (candidate_part == candidate.end() || *candidate_part != *root_part) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool isMissingPathError(const std::error_code& error) {
    return error == std::errc::no_such_file_or_directory ||
           error == std::errc::not_a_directory;
}

[[nodiscard]] bool isValidSkillName(std::string_view name) {
    if (name.empty() || name.size() > 64 || name.front() == '-' ||
        name.back() == '-') {
        return false;
    }

    bool previous_hyphen = false;
    for (const unsigned char character : name) {
        const bool is_lower_alnum =
            (character >= static_cast<unsigned char>('a') &&
             character <= static_cast<unsigned char>('z')) ||
            (character >= static_cast<unsigned char>('0') &&
             character <= static_cast<unsigned char>('9'));
        if (character == static_cast<unsigned char>('-')) {
            if (previous_hyphen) {
                return false;
            }
            previous_hyphen = true;
            continue;
        }
        if (!is_lower_alnum) {
            return false;
        }
        previous_hyphen = false;
    }
    return true;
}

[[nodiscard]] bool isValidUtf8(std::string_view text) {
    std::size_t index = 0;
    while (index < text.size()) {
        const auto first = static_cast<unsigned char>(text[index]);
        if (first <= 0x7f) {
            ++index;
            continue;
        }

        std::size_t continuation_count = 0;
        unsigned char second_min = 0x80;
        unsigned char second_max = 0xbf;
        if (first >= 0xc2 && first <= 0xdf) {
            continuation_count = 1;
        } else if (first >= 0xe0 && first <= 0xef) {
            continuation_count = 2;
            if (first == 0xe0) {
                second_min = 0xa0;
            } else if (first == 0xed) {
                second_max = 0x9f;
            }
        } else if (first >= 0xf0 && first <= 0xf4) {
            continuation_count = 3;
            if (first == 0xf0) {
                second_min = 0x90;
            } else if (first == 0xf4) {
                second_max = 0x8f;
            }
        } else {
            return false;
        }

        if (index + continuation_count >= text.size()) {
            return false;
        }
        const auto second = static_cast<unsigned char>(text[index + 1]);
        if (second < second_min || second > second_max) {
            return false;
        }
        for (std::size_t offset = 2; offset <= continuation_count; ++offset) {
            const auto continuation =
                static_cast<unsigned char>(text[index + offset]);
            if (continuation < 0x80 || continuation > 0xbf) {
                return false;
            }
        }
        index += continuation_count + 1;
    }
    return true;
}

[[nodiscard]] bool isValidRevisionSha256(std::string_view revision) {
    if (revision.size() != 64) {
        return false;
    }
    for (const unsigned char character : revision) {
        if (!((character >= static_cast<unsigned char>('0') &&
               character <= static_cast<unsigned char>('9')) ||
              (character >= static_cast<unsigned char>('a') &&
               character <= static_cast<unsigned char>('f')))) {
            return false;
        }
    }
    return true;
}

class OpenedFile final {
public:
#ifdef _WIN32
    using Handle = HANDLE;
    static constexpr Handle kInvalidHandle = INVALID_HANDLE_VALUE;
#else
    using Handle = int;
    static constexpr Handle kInvalidHandle = -1;
#endif

    explicit OpenedFile(Handle handle) noexcept : handle_(handle) {}
    ~OpenedFile() { reset(); }

    OpenedFile(const OpenedFile&) = delete;
    OpenedFile& operator=(const OpenedFile&) = delete;

    OpenedFile(OpenedFile&& other) noexcept
        : handle_(std::exchange(other.handle_, kInvalidHandle)) {}
    OpenedFile& operator=(OpenedFile&& other) noexcept {
        if (this != &other) {
            reset();
            handle_ = std::exchange(other.handle_, kInvalidHandle);
        }
        return *this;
    }

    [[nodiscard]] Handle get() const noexcept { return handle_; }

private:
    void reset() noexcept {
#ifdef _WIN32
        if (handle_ != kInvalidHandle) {
            ::CloseHandle(handle_);
        }
#else
        if (handle_ != kInvalidHandle) {
            ::close(handle_);
        }
#endif
        handle_ = kInvalidHandle;
    }

    Handle handle_;
};

#ifdef _WIN32
[[nodiscard]] bool openedHandleMatchesPath(
    HANDLE handle,
    const fs::path& expected_path) {
    const auto required = ::GetFinalPathNameByHandleW(
        handle, nullptr, 0, VOLUME_NAME_DOS);
    if (required == 0) {
        return false;
    }
    std::vector<wchar_t> resolved(required + 1);
    const auto written = ::GetFinalPathNameByHandleW(
        handle, resolved.data(), static_cast<DWORD>(resolved.size()),
        VOLUME_NAME_DOS);
    if (written == 0 || written >= resolved.size()) {
        return false;
    }
    std::wstring actual(resolved.data(), written);
    std::wstring expected(expected_path.native());
    constexpr std::wstring_view kExtendedPrefix = L"\\\\?\\";
    constexpr std::wstring_view kExtendedUncPrefix = L"\\\\?\\UNC\\";
    if (actual.rfind(kExtendedUncPrefix, 0) == 0) {
        actual = L"\\\\" + actual.substr(kExtendedUncPrefix.size());
    } else if (actual.rfind(kExtendedPrefix, 0) == 0) {
        actual.erase(0, kExtendedPrefix.size());
    }
    if (expected.rfind(kExtendedUncPrefix, 0) == 0) {
        expected = L"\\\\" + expected.substr(kExtendedUncPrefix.size());
    } else if (expected.rfind(kExtendedPrefix, 0) == 0) {
        expected.erase(0, kExtendedPrefix.size());
    }
    return ::CompareStringOrdinal(
               actual.c_str(), static_cast<int>(actual.size()),
               expected.c_str(), static_cast<int>(expected.size()), TRUE) ==
           CSTR_EQUAL;
}

[[nodiscard]] ::themis::Result<OpenedFile> openWindowsDirectory(
    const fs::path& path) {
    HANDLE handle = ::CreateFileW(
        path.native().c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_BACKUP_SEMANTICS |
            FILE_FLAG_OPEN_REPARSE_POINT,
        nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        const auto error = ::GetLastError();
        return skillError<OpenedFile>(
            error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND
                ? ErrorCode::ERR_LLM_SKILL_NOT_FOUND
                : ErrorCode::ERR_LLM_SKILL_IO_FAILED,
            "cannot open a package parent directory");
    }
    OpenedFile opened(handle);
    BY_HANDLE_FILE_INFORMATION information{};
    if (!::GetFileInformationByHandle(handle, &information)) {
        return skillError<OpenedFile>(
            ErrorCode::ERR_LLM_SKILL_IO_FAILED,
            "cannot inspect a package parent directory");
    }
    if ((information.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 ||
        (information.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
        return skillError<OpenedFile>(
            ErrorCode::ERR_LLM_SKILL_PATH_ESCAPE,
            "package parent is not a regular directory");
    }
    if (!openedHandleMatchesPath(handle, path)) {
        return skillError<OpenedFile>(
            ErrorCode::ERR_LLM_SKILL_PATH_ESCAPE,
            "package parent resolved outside the selected path");
    }
    return std::move(opened);
}
#endif

[[nodiscard]] ErrorCode posixOpenError(
#ifndef _WIN32
    int directory,
    const char* component,
#endif
    int error) noexcept {
#ifdef _WIN32
    (void)error;
    return ErrorCode::ERR_LLM_SKILL_IO_FAILED;
#else
    if (error == ELOOP) {
        return ErrorCode::ERR_LLM_SKILL_PATH_ESCAPE;
    }
    if (error == ENOENT || error == ENOTDIR) {
        struct stat link_information {};
        if (::fstatat(
                directory, component, &link_information,
                AT_SYMLINK_NOFOLLOW) == 0 &&
            S_ISLNK(link_information.st_mode)) {
            return ErrorCode::ERR_LLM_SKILL_PATH_ESCAPE;
        }
        return ErrorCode::ERR_LLM_SKILL_NOT_FOUND;
    }
    return ErrorCode::ERR_LLM_SKILL_IO_FAILED;
#endif
}

[[nodiscard]] ::themis::Result<OpenedFile> openPackageFile(
    const fs::path& package_root,
    const fs::path& relative_path) {
    if (relative_path.empty() || relative_path.is_absolute() ||
        relative_path.has_root_name() || relative_path.has_root_directory()) {
        return skillError<OpenedFile>(
            ErrorCode::ERR_LLM_SKILL_PATH_ESCAPE,
            "resource path must be package-relative");
    }
    std::vector<fs::path> components;
    for (const auto& component : relative_path) {
        if (component.empty() || component == "." || component == "..") {
            return skillError<OpenedFile>(
                ErrorCode::ERR_LLM_SKILL_PATH_ESCAPE,
                "resource path contains an invalid component");
        }
        components.push_back(component);
    }
    if (components.empty()) {
        return skillError<OpenedFile>(
            ErrorCode::ERR_LLM_SKILL_NOT_FOUND, "package file path is empty");
    }

    fs::path current_component;
    for (const auto& component : package_root) {
        current_component /= component;
        std::error_code filesystem_error;
        const auto status = fs::symlink_status(current_component, filesystem_error);
        if (filesystem_error) {
            if (isMissingPathError(filesystem_error)) {
                return skillError<OpenedFile>(
                    ErrorCode::ERR_LLM_SKILL_NOT_FOUND,
                    "package directory component does not exist");
            }
            return skillError<OpenedFile>(
                ErrorCode::ERR_LLM_SKILL_IO_FAILED,
                "cannot inspect a package directory component");
        }
        if (fs::is_symlink(status)) {
            return skillError<OpenedFile>(
                ErrorCode::ERR_LLM_SKILL_PATH_ESCAPE,
                "package directory component cannot be a symlink");
        }
    }

#ifdef _WIN32
    auto package_handle = openWindowsDirectory(package_root);
    if (!package_handle) {
        return ::tl::unexpected(package_handle.error());
    }

    fs::path candidate = package_root;
    for (std::size_t index = 0; index < components.size(); ++index) {
        const bool final_component = index + 1 == components.size();
        candidate /= components[index];
        HANDLE file_handle = ::CreateFileW(
            candidate.native().c_str(),
            GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr,
            OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT |
                (final_component ? 0 : FILE_FLAG_BACKUP_SEMANTICS),
            nullptr);
        if (file_handle == INVALID_HANDLE_VALUE) {
            const auto error = ::GetLastError();
            return skillError<OpenedFile>(
                error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND
                    ? ErrorCode::ERR_LLM_SKILL_NOT_FOUND
                    : ErrorCode::ERR_LLM_SKILL_IO_FAILED,
                "cannot open a package file component");
        }
        OpenedFile file_owner(file_handle);
        BY_HANDLE_FILE_INFORMATION information{};
        if (!::GetFileInformationByHandle(file_handle, &information)) {
            return skillError<OpenedFile>(
                ErrorCode::ERR_LLM_SKILL_IO_FAILED,
                "cannot inspect a package file component");
        }
        const bool is_directory =
            (information.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if ((information.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 ||
            is_directory == final_component) {
            return skillError<OpenedFile>(
                ErrorCode::ERR_LLM_SKILL_PATH_ESCAPE,
                "package path component is a reparse point or has an invalid type");
        }
        if (!openedHandleMatchesPath(file_handle, candidate)) {
            return skillError<OpenedFile>(
                ErrorCode::ERR_LLM_SKILL_PATH_ESCAPE,
                "package component resolved outside the selected path");
        }
        if (final_component) {
            return std::move(file_owner);
        }
    }
#else
    constexpr int directory_flags =
        O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW;
    if (!package_root.is_absolute()) {
        return skillError<OpenedFile>(
            ErrorCode::ERR_LLM_SKILL_IO_FAILED,
            "package root is not canonical");
    }
    int current_directory = ::open("/", directory_flags);
    if (current_directory < 0) {
        return skillError<OpenedFile>(
            ErrorCode::ERR_LLM_SKILL_IO_FAILED,
            "cannot open the filesystem root");
    }
    OpenedFile directory_owner(current_directory);
    for (const auto& root_component : package_root.relative_path()) {
        const int next_directory = ::openat(
            directory_owner.get(), root_component.c_str(), directory_flags);
        if (next_directory < 0) {
            const int error = errno;
            return skillError<OpenedFile>(
                posixOpenError(
                    directory_owner.get(), root_component.c_str(), error),
                "cannot open a package root component");
        }
        directory_owner = OpenedFile(next_directory);
    }
    for (std::size_t index = 0; index < components.size(); ++index) {
        const bool final_component = index + 1 == components.size();
        const int flags =
            O_RDONLY | O_CLOEXEC | O_NOFOLLOW |
            (final_component ? O_NONBLOCK : O_DIRECTORY);
        const int next = ::openat(
            directory_owner.get(), components[index].c_str(), flags);
        if (next < 0) {
            const int error = errno;
            return skillError<OpenedFile>(
                posixOpenError(
                    directory_owner.get(), components[index].c_str(), error),
                "cannot open a package file component");
        }
        OpenedFile next_owner(next);
        if (!final_component) {
            directory_owner = std::move(next_owner);
            continue;
        }
        struct stat information {};
        if (::fstat(next, &information) != 0) {
            return skillError<OpenedFile>(
                ErrorCode::ERR_LLM_SKILL_IO_FAILED,
                "cannot inspect a package file");
        }
        if (!S_ISREG(information.st_mode)) {
            return skillError<OpenedFile>(
                ErrorCode::ERR_LLM_SKILL_IO_FAILED,
                "package resource is not a regular file");
        }
        return std::move(next_owner);
    }
#endif
    return skillError<OpenedFile>(
        ErrorCode::ERR_LLM_SKILL_NOT_FOUND, "package file is missing");
}

[[nodiscard]] ::themis::Result<std::string> readLimitedFile(
    const fs::path& package_root,
    const fs::path& relative_path,
    std::size_t maximum_bytes,
    ErrorCode size_error) {
    auto opened = openPackageFile(package_root, relative_path);
    if (!opened) {
        return ::tl::unexpected(opened.error());
    }

#ifdef _WIN32
    LARGE_INTEGER file_size{};
    if (!::GetFileSizeEx(opened->get(), &file_size)) {
        return skillError<std::string>(
            ErrorCode::ERR_LLM_SKILL_IO_FAILED, "cannot inspect a package file");
    }
    if (file_size.QuadPart < 0 ||
        static_cast<unsigned long long>(file_size.QuadPart) > maximum_bytes) {
        return skillError<std::string>(
            size_error, "configured file read limit exceeded");
    }
    const auto initial_size = static_cast<std::size_t>(file_size.QuadPart);
#else
    struct stat information {};
    if (::fstat(opened->get(), &information) != 0) {
        return skillError<std::string>(
            ErrorCode::ERR_LLM_SKILL_IO_FAILED, "cannot inspect a package file");
    }
    if (information.st_size < 0 ||
        static_cast<unsigned long long>(information.st_size) > maximum_bytes) {
        return skillError<std::string>(
            size_error, "configured file read limit exceeded");
    }
    const auto initial_size = static_cast<std::size_t>(information.st_size);
#endif

    std::string contents;
    contents.reserve(initial_size);
    std::array<char, 4096> buffer{};
    while (true) {
        const auto remaining_bytes = maximum_bytes - contents.size();
        const auto requested_bytes =
            remaining_bytes < buffer.size() ? remaining_bytes + 1 : buffer.size();
#ifdef _WIN32
        DWORD read_count = 0;
        if (!::ReadFile(
                opened->get(), buffer.data(),
                static_cast<DWORD>(requested_bytes), &read_count, nullptr)) {
            return skillError<std::string>(
                ErrorCode::ERR_LLM_SKILL_IO_FAILED,
                "failed while reading a package file");
        }
#else
        ssize_t read_count;
        do {
            read_count = ::read(opened->get(), buffer.data(), requested_bytes);
        } while (read_count < 0 && errno == EINTR);
        if (read_count < 0) {
            return skillError<std::string>(
                ErrorCode::ERR_LLM_SKILL_IO_FAILED,
                "failed while reading a package file");
        }
#endif
        if (read_count == 0) {
            break;
        }
        const auto count = static_cast<std::size_t>(read_count);
        if (count > remaining_bytes) {
            return skillError<std::string>(
                size_error, "configured file read limit exceeded");
        }
        contents.append(buffer.data(), count);
    }
    if (!isValidUtf8(contents)) {
        return skillError<std::string>(
            ErrorCode::ERR_LLM_SKILL_INVALID_CONTENT, "package content is not valid UTF-8");
    }
    return contents;
}

struct ParsedFrontmatter {
    SkillDescriptor descriptor;
    std::size_t body_offset = 0;
};

[[nodiscard]] ::themis::Result<ParsedFrontmatter> parseFrontmatter(
    std::string_view contents,
    const fs::path& package_root,
    std::size_t maximum_bytes) {
    if (!isValidUtf8(contents)) {
        return skillError<ParsedFrontmatter>(
            ErrorCode::ERR_LLM_SKILL_INVALID_CONTENT,
            "SKILL.md frontmatter is not valid UTF-8");
    }

    std::size_t offset = 0;
    std::size_t header_bytes = 0;
    bool exceeded_limit = false;
    auto nextLine = [&contents, &offset, &header_bytes, maximum_bytes]()
        -> std::optional<std::string_view> {
        if (offset >= contents.size()) {
            return std::nullopt;
        }
        const auto newline = contents.find('\n', offset);
        const auto line_end =
            newline == std::string_view::npos ? contents.size() : newline;
        auto line = contents.substr(offset, line_end - offset);
        offset = newline == std::string_view::npos ? contents.size() : newline + 1;
        header_bytes += offset - (line_end - line.size());
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        if (header_bytes > maximum_bytes) {
            return std::nullopt;
        }
        return line;
    };

    const auto opening = nextLine();
    if (header_bytes > maximum_bytes) {
        return skillError<ParsedFrontmatter>(
            ErrorCode::ERR_LLM_SKILL_SIZE_LIMIT, "frontmatter size limit exceeded");
    }
    if (!opening || *opening != "---") {
        return skillError<ParsedFrontmatter>(
            ErrorCode::ERR_LLM_SKILL_INVALID_METADATA,
            "SKILL.md must start with YAML frontmatter");
    }

    std::string yaml_text;
    bool closed = false;
    while (true) {
        const auto line = nextLine();
        if (header_bytes > maximum_bytes) {
            exceeded_limit = true;
            break;
        }
        if (!line) {
            break;
        }
        if (*line == "---") {
            closed = true;
            break;
        }
        yaml_text.append(*line);
        yaml_text.push_back('\n');
    }
    if (exceeded_limit) {
        return skillError<ParsedFrontmatter>(
            ErrorCode::ERR_LLM_SKILL_SIZE_LIMIT, "frontmatter size limit exceeded");
    }
    if (!closed) {
        return skillError<ParsedFrontmatter>(
            ErrorCode::ERR_LLM_SKILL_INVALID_METADATA,
            "SKILL.md frontmatter closing delimiter is missing");
    }

    YAML::Node metadata;
    try {
        metadata = YAML::Load(yaml_text);
    } catch (const YAML::Exception&) {
        return skillError<ParsedFrontmatter>(
            ErrorCode::ERR_LLM_SKILL_INVALID_METADATA, "YAML frontmatter is malformed");
    }
    if (!metadata.IsMap() || !metadata["name"] || !metadata["name"].IsScalar() ||
        !metadata["description"] || !metadata["description"].IsScalar()) {
        return skillError<ParsedFrontmatter>(
            ErrorCode::ERR_LLM_SKILL_INVALID_METADATA,
            "frontmatter requires scalar name and description fields");
    }

    std::set<std::string> metadata_keys;
    try {
        for (const auto& entry : metadata) {
            if (!entry.first.IsScalar() ||
                !metadata_keys.insert(entry.first.as<std::string>()).second) {
                return skillError<ParsedFrontmatter>(
                    ErrorCode::ERR_LLM_SKILL_INVALID_METADATA,
                    "frontmatter keys must be unique scalar values");
            }
        }
    } catch (const YAML::Exception&) {
        return skillError<ParsedFrontmatter>(
            ErrorCode::ERR_LLM_SKILL_INVALID_METADATA,
            "frontmatter keys must be unique scalar values");
    }

    std::string name;
    std::string description;
    try {
        name = metadata["name"].as<std::string>();
        description = metadata["description"].as<std::string>();
    } catch (const YAML::Exception&) {
        return skillError<ParsedFrontmatter>(
            ErrorCode::ERR_LLM_SKILL_INVALID_METADATA,
            "frontmatter name and description must be strings");
    }

    if (!isValidSkillName(name) || fs::path(name) != package_root.filename()) {
        return skillError<ParsedFrontmatter>(
            ErrorCode::ERR_LLM_SKILL_INVALID_METADATA,
            "skill name must be a lowercase package name matching its directory");
    }
    if (description.empty() || description.size() > 1024 ||
        !isValidUtf8(description)) {
        return skillError<ParsedFrontmatter>(
            ErrorCode::ERR_LLM_SKILL_INVALID_METADATA,
            "description must be non-empty UTF-8 text of at most 1024 bytes");
    }

    return ParsedFrontmatter{
        SkillDescriptor{std::move(name), std::move(description), package_root, {}},
        offset,
    };
}

[[nodiscard]] ::themis::Result<SkillDescriptor> findSkill(
    const std::unordered_map<std::string, SkillDescriptor>& skills,
    std::string_view name) {
    if (!isValidSkillName(name)) {
        return skillError<SkillDescriptor>(
            ErrorCode::ERR_LLM_SKILL_NOT_FOUND,
            "requested skill name is not a valid package name");
    }
    const auto found = skills.find(std::string(name));
    if (found == skills.end()) {
        return skillError<SkillDescriptor>(
            ErrorCode::ERR_LLM_SKILL_NOT_FOUND, "requested skill was not discovered");
    }
    return found->second;
}

} // namespace

SkillRegistry::SkillRegistry(SkillRegistryOptions options)
    : options_(std::move(options)) {}

std::shared_ptr<const SkillRegistry::Snapshot> SkillRegistry::snapshot() const {
    std::shared_lock lock(mutex_);
    return snapshot_;
}

::themis::Result<std::size_t> SkillRegistry::refresh() {
    if (options_.roots.empty() || options_.max_frontmatter_bytes == 0 ||
        options_.max_instruction_bytes == 0 || options_.max_resource_bytes == 0 ||
        options_.max_entries_scanned == 0 ||
        options_.max_total_manifest_bytes == 0) {
        return skillError<std::size_t>(
            ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "at least one root and positive file-size and discovery limits are required");
    }
    if (options_.max_instruction_bytes >
        std::numeric_limits<std::size_t>::max() - options_.max_frontmatter_bytes) {
        return skillError<std::size_t>(
            ErrorCode::ERR_UTIL_INVALID_ARGUMENT, "configured size limits overflow");
    }
    const auto maximum_manifest_bytes =
        options_.max_frontmatter_bytes + options_.max_instruction_bytes;

    std::map<std::string, SkillDescriptor> discovered;
    std::size_t entries_scanned = 0;
    std::size_t manifest_bytes_read = 0;
    for (const auto& configured_root : options_.roots) {
        std::error_code filesystem_error;
        const auto root = fs::canonical(configured_root, filesystem_error);
        if (filesystem_error || !fs::is_directory(root, filesystem_error) ||
            filesystem_error) {
            return skillError<std::size_t>(
                ErrorCode::ERR_LLM_SKILL_IO_FAILED,
                "a configured package root is missing or not a directory");
        }

        fs::directory_iterator iterator(root, filesystem_error);
        if (filesystem_error) {
            return skillError<std::size_t>(
                ErrorCode::ERR_LLM_SKILL_IO_FAILED, "cannot scan a configured package root");
        }
        const fs::directory_iterator end;
        while (iterator != end) {
            if (entries_scanned >= options_.max_entries_scanned) {
                return skillError<std::size_t>(
                    ErrorCode::ERR_LLM_SKILL_SCAN_LIMIT,
                    "configured discovery entry limit exceeded");
            }
            ++entries_scanned;
            const auto entry = *iterator;
            const auto entry_status = entry.symlink_status(filesystem_error);
            if (filesystem_error) {
                return skillError<std::size_t>(
                    ErrorCode::ERR_LLM_SKILL_IO_FAILED,
                    "cannot inspect a package directory entry");
            }
            if (fs::is_symlink(entry_status)) {
                return skillError<std::size_t>(
                    ErrorCode::ERR_LLM_SKILL_PATH_ESCAPE,
                    "configured roots cannot contain symlinked package entries");
            }
            if (fs::is_directory(entry_status)) {
                const auto package_root = fs::canonical(entry.path(), filesystem_error);
                if (filesystem_error || !isWithinRoot(package_root, root)) {
                    return skillError<std::size_t>(
                        ErrorCode::ERR_LLM_SKILL_PATH_ESCAPE,
                        "package directory resolves outside its configured root");
                }

                const auto manifest = package_root / kSkillFileName;
                const auto manifest_status = fs::symlink_status(manifest, filesystem_error);
                if (filesystem_error == std::errc::no_such_file_or_directory) {
                    filesystem_error.clear();
                } else if (filesystem_error) {
                    return skillError<std::size_t>(
                        ErrorCode::ERR_LLM_SKILL_IO_FAILED,
                        "cannot inspect a package manifest");
                } else if (fs::exists(manifest_status)) {
                    if (fs::is_symlink(manifest_status) ||
                        !fs::is_regular_file(manifest_status)) {
                        return skillError<std::size_t>(
                            ErrorCode::ERR_LLM_SKILL_PATH_ESCAPE,
                            "SKILL.md must be a regular, non-symlink file");
                    }
                    const auto canonical_manifest = fs::canonical(manifest, filesystem_error);
                    if (filesystem_error || !isWithinRoot(canonical_manifest, package_root)) {
                        return skillError<std::size_t>(
                            ErrorCode::ERR_LLM_SKILL_PATH_ESCAPE,
                            "SKILL.md resolves outside its package directory");
                    }

                    const auto remaining_manifest_bytes =
                        options_.max_total_manifest_bytes - manifest_bytes_read;
                    const auto manifest_read_limit =
                        remaining_manifest_bytes < maximum_manifest_bytes
                            ? remaining_manifest_bytes
                            : maximum_manifest_bytes;
                    const auto manifest_limit_error =
                        remaining_manifest_bytes <= maximum_manifest_bytes
                            ? ErrorCode::ERR_LLM_SKILL_SCAN_LIMIT
                            : ErrorCode::ERR_LLM_SKILL_SIZE_LIMIT;
                    auto manifest_contents = readLimitedFile(
                        package_root,
                        fs::path(kSkillFileName),
                        manifest_read_limit,
                        manifest_limit_error);
                    if (!manifest_contents) {
                        return ::tl::unexpected(manifest_contents.error());
                    }
                    if (manifest_contents->size() > remaining_manifest_bytes) {
                        return skillError<std::size_t>(
                            ErrorCode::ERR_LLM_SKILL_SCAN_LIMIT,
                            "configured aggregate manifest-byte limit exceeded");
                    }
                    manifest_bytes_read += manifest_contents->size();
                    auto parsed = parseFrontmatter(
                        *manifest_contents, package_root, options_.max_frontmatter_bytes);
                    if (!parsed) {
                        return ::tl::unexpected(parsed.error());
                    }
                    const auto instruction_size =
                        manifest_contents->size() - parsed->body_offset;
                    if (instruction_size > options_.max_instruction_bytes) {
                        return skillError<std::size_t>(
                            ErrorCode::ERR_LLM_SKILL_SIZE_LIMIT,
                            "instruction size limit exceeded");
                    }
                    auto revision = sha256Hex(*manifest_contents);
                    if (!revision) {
                        return ::tl::unexpected(revision.error());
                    }
                    parsed->descriptor.revision_sha256 = std::move(*revision);
                    const bool inserted = discovered.emplace(
                        parsed->descriptor.name, parsed->descriptor).second;
                    if (!inserted) {
                        return skillError<std::size_t>(
                            ErrorCode::ERR_LLM_SKILL_DUPLICATE_NAME,
                            "multiple packages use the same skill name");
                    }
                }
            }
            iterator.increment(filesystem_error);
            if (filesystem_error) {
                return skillError<std::size_t>(
                    ErrorCode::ERR_LLM_SKILL_IO_FAILED,
                    "failed while scanning a configured package root");
            }
        }
    }

    auto next_snapshot = std::make_shared<Snapshot>();
    next_snapshot->skills.reserve(discovered.size());
    for (auto& [name, descriptor] : discovered) {
        next_snapshot->skills.emplace(name, std::move(descriptor));
    }

    const auto count = next_snapshot->skills.size();
    {
        std::unique_lock lock(mutex_);
        snapshot_ = std::move(next_snapshot);
    }
    return count;
}

::themis::Result<std::vector<SkillDescriptor>> SkillRegistry::list() const {
    const auto current = snapshot();
    if (!current) {
        return skillError<std::vector<SkillDescriptor>>(
            ErrorCode::ERR_LLM_SKILL_REGISTRY_NOT_INITIALIZED,
            "refresh must succeed before listing skills");
    }

    std::vector<SkillDescriptor> skills;
    skills.reserve(current->skills.size());
    for (const auto& [name, descriptor] : current->skills) {
        (void)name;
        skills.push_back(descriptor);
    }
    std::sort(skills.begin(), skills.end(),
              [](const SkillDescriptor& left, const SkillDescriptor& right) {
                  return left.name < right.name;
              });
    return skills;
}

::themis::Result<SkillDocument> SkillRegistry::load(std::string_view name) const {
    const auto current = snapshot();
    if (!current) {
        return skillError<SkillDocument>(
            ErrorCode::ERR_LLM_SKILL_REGISTRY_NOT_INITIALIZED,
            "refresh must succeed before loading skills");
    }
    auto descriptor = findSkill(current->skills, name);
    if (!descriptor) {
        return ::tl::unexpected(descriptor.error());
    }

    if (options_.max_instruction_bytes >
        std::numeric_limits<std::size_t>::max() - options_.max_frontmatter_bytes) {
        return skillError<SkillDocument>(
            ErrorCode::ERR_UTIL_INVALID_ARGUMENT, "configured size limits overflow");
    }
    const auto maximum_bytes =
        options_.max_frontmatter_bytes + options_.max_instruction_bytes;
    auto contents = readLimitedFile(
        descriptor->package_root,
        fs::path(kSkillFileName),
        maximum_bytes,
        ErrorCode::ERR_LLM_SKILL_SIZE_LIMIT);
    if (!contents) {
        return ::tl::unexpected(contents.error());
    }

    auto parsed = parseFrontmatter(
        *contents, descriptor->package_root, options_.max_frontmatter_bytes);
    if (!parsed) {
        return ::tl::unexpected(parsed.error());
    }
    if (parsed->descriptor.name != descriptor->name ||
        parsed->descriptor.description != descriptor->description) {
        return skillError<SkillDocument>(
            ErrorCode::ERR_LLM_SKILL_INVALID_METADATA,
            "manifest changed after the last successful refresh");
    }
    auto revision = sha256Hex(*contents);
    if (!revision) {
        return ::tl::unexpected(revision.error());
    }
    if (*revision != descriptor->revision_sha256) {
        return skillError<SkillDocument>(
            ErrorCode::ERR_LLM_SKILL_INVALID_METADATA,
            "skill revision changed after the last successful refresh");
    }

    const auto body_size = contents->size() - parsed->body_offset;
    if (body_size > options_.max_instruction_bytes) {
        return skillError<SkillDocument>(
            ErrorCode::ERR_LLM_SKILL_SIZE_LIMIT, "instruction size limit exceeded");
    }
    return SkillDocument{
        std::move(*descriptor),
        contents->substr(parsed->body_offset),
        std::move(*contents),
    };
}

::themis::Result<SkillDocument> SkillRegistry::load(
    std::string_view name,
    std::string_view revision_sha256) const {
    if (!isValidRevisionSha256(revision_sha256)) {
        return skillError<SkillDocument>(
            ErrorCode::ERR_LLM_SKILL_INVALID_METADATA,
            "revision SHA-256 must be 64 lowercase hexadecimal characters");
    }

    auto document = load(name);
    if (!document) {
        return ::tl::unexpected(document.error());
    }
    if (document->descriptor.revision_sha256 != revision_sha256) {
        return skillError<SkillDocument>(
            ErrorCode::ERR_LLM_SKILL_INVALID_METADATA,
            "selected skill revision no longer matches the current manifest");
    }
    return document;
}

::themis::Result<std::string> SkillRegistry::readResource(
    std::string_view name,
    std::string_view relative_path) const {
    auto revision = readResourceWithRevision(name, relative_path);
    if (!revision) {
        return ::tl::unexpected(revision.error());
    }
    return std::move(revision->content);
}

::themis::Result<SkillResource> SkillRegistry::readResourceWithRevision(
    std::string_view name,
    std::string_view relative_path) const {
    const auto current = snapshot();
    if (!current) {
        return skillError<SkillResource>(
            ErrorCode::ERR_LLM_SKILL_REGISTRY_NOT_INITIALIZED,
            "refresh must succeed before reading resources");
    }
    auto descriptor = findSkill(current->skills, name);
    if (!descriptor) {
        return ::tl::unexpected(descriptor.error());
    }

    if (!isValidUtf8(relative_path) ||
        relative_path.find('\0') != std::string_view::npos) {
        return skillError<SkillResource>(
            ErrorCode::ERR_LLM_SKILL_PATH_ESCAPE,
            "resource path must be valid UTF-8 without NUL bytes");
    }

    fs::path requested_path;
    try {
        requested_path =
            fs::path(std::u8string(relative_path.begin(), relative_path.end()));
    } catch (const std::range_error&) {
        return skillError<SkillResource>(
            ErrorCode::ERR_LLM_SKILL_PATH_ESCAPE,
            "resource path cannot be represented by the filesystem");
    }
    if (options_.max_instruction_bytes >
        std::numeric_limits<std::size_t>::max() -
            options_.max_frontmatter_bytes) {
        return skillError<SkillResource>(
            ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "configured size limits overflow");
    }
    const auto manifest_max =
        options_.max_frontmatter_bytes + options_.max_instruction_bytes;
    auto manifest = readLimitedFile(
        descriptor->package_root,
        fs::path(kSkillFileName),
        manifest_max,
        ErrorCode::ERR_LLM_SKILL_SIZE_LIMIT);
    if (!manifest) {
        return ::tl::unexpected(manifest.error());
    }
    auto manifest_revision = sha256Hex(*manifest);
    if (!manifest_revision) {
        return ::tl::unexpected(manifest_revision.error());
    }
    if (*manifest_revision != descriptor->revision_sha256) {
        return skillError<SkillResource>(
            ErrorCode::ERR_LLM_SKILL_INVALID_METADATA,
            "skill revision changed after the last successful refresh");
    }
    auto content = readLimitedFile(
        descriptor->package_root,
        requested_path,
        options_.max_resource_bytes,
        ErrorCode::ERR_LLM_SKILL_SIZE_LIMIT);
    if (!content) {
        return ::tl::unexpected(content.error());
    }
    auto resource_revision = sha256Hex(*content);
    if (!resource_revision) {
        return ::tl::unexpected(resource_revision.error());
    }
    return SkillResource{
        std::move(*content),
        std::move(*manifest_revision),
        std::move(*resource_revision),
    };
}

::themis::Result<SkillResource> SkillRegistry::readResourceWithRevision(
    std::string_view name,
    std::string_view relative_path,
    std::string_view revision_sha256) const {
    if (!isValidRevisionSha256(revision_sha256)) {
        return skillError<SkillResource>(
            ErrorCode::ERR_LLM_SKILL_INVALID_METADATA,
            "revision SHA-256 must be 64 lowercase hexadecimal characters");
    }

    auto resource = readResourceWithRevision(name, relative_path);
    if (!resource) {
        return ::tl::unexpected(resource.error());
    }
    if (resource->manifest_sha256 != revision_sha256) {
        return skillError<SkillResource>(
            ErrorCode::ERR_LLM_SKILL_INVALID_METADATA,
            "selected skill revision no longer matches the current manifest");
    }
    return resource;
}

} // namespace themis::llm
