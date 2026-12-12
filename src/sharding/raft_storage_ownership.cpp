/**
 * @file raft_storage_ownership.cpp
 * @brief Pure strict canonical encoding for Raft storage ownership bindings.
 */

#include "sharding/raft_storage_ownership.h"

#include <openssl/evp.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <initializer_list>
#include <limits>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#else
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/types.h>
#include <unistd.h>
#if !defined(O_NOFOLLOW)
#error "Raft storage ownership fencing requires POSIX O_NOFOLLOW support"
#endif
#endif

namespace themis::sharding {
namespace {

using Json = nlohmann::json;
using OrderedJson = nlohmann::ordered_json;

constexpr std::size_t kMaxIdentifierBytes = 128;
constexpr std::size_t kMaxRootPathBytes = 4096;

[[nodiscard]] bool isCanonicalIdentifier(std::string_view value) noexcept {
    if (value.empty() || value.size() > kMaxIdentifierBytes) {
        return false;
    }
    const auto is_alphanumeric = [](const unsigned char ch) noexcept {
        return (ch >= 'A' && ch <= 'Z') ||
               (ch >= 'a' && ch <= 'z') ||
               (ch >= '0' && ch <= '9');
    };
    if (!is_alphanumeric(static_cast<unsigned char>(value.front()))) {
        return false;
    }
    return std::all_of(value.begin() + 1, value.end(), [](const char ch) {
        const auto byte = static_cast<unsigned char>(ch);
        return (byte >= 'A' && byte <= 'Z') ||
               (byte >= 'a' && byte <= 'z') ||
               (byte >= '0' && byte <= '9') ||
               byte == '_' || byte == '-' || byte == '.' || byte == ':';
    });
}

void requireIdentifier(std::string_view value, std::string_view field) {
    if (!isCanonicalIdentifier(value)) {
        throw std::invalid_argument(
            std::string(field) +
            " must be a 1-128 byte canonical ASCII identifier");
    }
}

[[nodiscard]] std::string_view roleName(RaftStorageRootRole role) {
    switch (role) {
        case RaftStorageRootRole::Database:
            return "database";
        case RaftStorageRootRole::DatabaseWal:
            return "database_wal";
        case RaftStorageRootRole::SecondaryIndexes:
            return "secondary_indexes";
        case RaftStorageRootRole::RaftJournal:
            return "raft_journal";
        case RaftStorageRootRole::RaftSnapshots:
            return "raft_snapshots";
        case RaftStorageRootRole::RecoveryStaging:
            return "recovery_staging";
    }
    throw std::invalid_argument("storage root role is unsupported");
}

[[nodiscard]] RaftStorageRootRole parseRole(std::string_view role) {
    if (role == "database") {
        return RaftStorageRootRole::Database;
    }
    if (role == "database_wal") {
        return RaftStorageRootRole::DatabaseWal;
    }
    if (role == "secondary_indexes") {
        return RaftStorageRootRole::SecondaryIndexes;
    }
    if (role == "raft_journal") {
        return RaftStorageRootRole::RaftJournal;
    }
    if (role == "raft_snapshots") {
        return RaftStorageRootRole::RaftSnapshots;
    }
    if (role == "recovery_staging") {
        return RaftStorageRootRole::RecoveryStaging;
    }
    throw std::invalid_argument("storage root role is unsupported");
}

[[nodiscard]] bool containsUppercase(std::string_view path) noexcept {
    return std::any_of(path.begin(), path.end(), [](const unsigned char ch) {
        return ch >= 'A' && ch <= 'Z';
    });
}

[[nodiscard]] bool isCanonicalAbsoluteRoot(std::string_view path) noexcept {
    if (path.empty() || path.size() > kMaxRootPathBytes ||
        path.find('\\') != std::string_view::npos) {
        return false;
    }
    if (std::any_of(path.begin(), path.end(), [](const unsigned char ch) {
            return ch < 0x20 || ch == 0x7f;
        })) {
        return false;
    }

    const bool is_drive_path =
        path.size() >= 3 && path[0] >= 'a' && path[0] <= 'z' &&
        path[1] == ':' && path[2] == '/';
    const bool is_unc_path = path.starts_with("//");
    const bool is_posix_path = path.starts_with('/') && !is_unc_path;
    if (!is_drive_path && !is_unc_path && !is_posix_path) {
        return false;
    }
    if ((is_drive_path || is_unc_path) && containsUppercase(path)) {
        return false;
    }

    std::size_t component_start = is_drive_path ? 3 : (is_unc_path ? 2 : 1);
    if (path.size() == component_start) {
        return is_drive_path || is_posix_path;
    }
    if (path.back() == '/') {
        return false;
    }

    std::size_t required_components = is_unc_path ? 2 : 1;
    std::size_t component_count = 0;
    while (component_start < path.size()) {
        const auto separator = path.find('/', component_start);
        const auto component_end =
            separator == std::string_view::npos ? path.size() : separator;
        if (component_end == component_start) {
            return false;
        }
        const auto component =
            path.substr(component_start, component_end - component_start);
        if (component == "." || component == "..") {
            return false;
        }
        ++component_count;
        if (separator == std::string_view::npos) {
            break;
        }
        component_start = separator + 1;
    }
    return component_count >= required_components;
}

[[nodiscard]] bool pathIsPrefix(std::string_view parent,
                                std::string_view child) noexcept {
    if (parent == child) {
        return true;
    }
    if (!child.starts_with(parent)) {
        return false;
    }
    return parent.back() == '/' || child[parent.size()] == '/';
}

[[nodiscard]] bool exactFields(
    const Json& value, std::initializer_list<std::string_view> fields) {
    if (!value.is_object() || value.size() != fields.size()) {
        return false;
    }
    return std::all_of(fields.begin(), fields.end(), [&](std::string_view field) {
        return value.contains(std::string(field));
    });
}

[[nodiscard]] std::string requireString(const Json& value,
                                         std::string_view field) {
    if (!value.is_string()) {
        throw std::invalid_argument(
            std::string(field) + " must be a string");
    }
    return value.get<std::string>();
}

[[nodiscard]] std::uint64_t requirePositiveUnsigned(const Json& value,
                                                    std::string_view field) {
    std::uint64_t parsed = 0;
    if (value.is_number_unsigned()) {
        parsed = value.get<std::uint64_t>();
    } else if (value.is_number_integer()) {
        const auto signed_value = value.get<std::int64_t>();
        if (signed_value > 0) {
            parsed = static_cast<std::uint64_t>(signed_value);
        }
    }
    if (parsed == 0) {
        throw std::invalid_argument(
            std::string(field) + " must be a positive integer");
    }
    return parsed;
}

[[nodiscard]] Json parseStrictJson(std::string_view text) {
    std::vector<std::set<std::string>> object_keys;
    bool duplicate_key = false;
    const auto callback = [&object_keys, &duplicate_key](
                              const int,
                              const Json::parse_event_t event,
                              Json& parsed) {
        switch (event) {
            case Json::parse_event_t::object_start:
                object_keys.emplace_back();
                break;
            case Json::parse_event_t::key: {
                if (object_keys.empty() ||
                    !object_keys.back().insert(parsed.get<std::string>()).second) {
                    duplicate_key = true;
                }
                break;
            }
            case Json::parse_event_t::object_end:
                if (!object_keys.empty()) {
                    object_keys.pop_back();
                }
                break;
            default:
                break;
        }
        return true;
    };

    Json parsed;
    try {
        parsed = Json::parse(text.begin(), text.end(), callback, true, false);
    } catch (const Json::exception& error) {
        throw std::invalid_argument(
            std::string("invalid ownership record JSON: ") + error.what());
    }
    if (duplicate_key) {
        throw std::invalid_argument(
            "ownership record contains a duplicate object key");
    }
    if (!parsed.is_object()) {
        throw std::invalid_argument("ownership record root must be an object");
    }
    return parsed;
}

[[nodiscard]] std::vector<RaftStorageRoot> sortedRoots(
    const RaftStorageOwnershipRecord& record) {
    auto roots = record.roots;
    std::sort(roots.begin(), roots.end(), [](const auto& left, const auto& right) {
        return static_cast<unsigned>(left.role) <
               static_cast<unsigned>(right.role);
    });
    return roots;
}

[[nodiscard]] OrderedJson canonicalJson(
    const RaftStorageOwnershipRecord& record) {
    OrderedJson root = OrderedJson::object();
    root["schema_version"] = record.schema_version;
    root["data_shard_id"] = record.data_shard_id.value();
    root["raft_group_id"] = record.raft_group_id.value();
    root["node_id"] = record.node_id.value();
    root["raid_group_id"] = record.raid_group_id.value();
    root["database_generation"] = record.database_generation.value();
    root["local_storage_instance"] = record.local_storage_instance.value();

    OrderedJson roots = OrderedJson::array();
    for (const auto& storage_root : sortedRoots(record)) {
        OrderedJson entry = OrderedJson::object();
        entry["role"] = roleName(storage_root.role);
        entry["canonical_path"] = storage_root.canonical_path;
        roots.push_back(std::move(entry));
    }
    root["roots"] = std::move(roots);

    OrderedJson trust = OrderedJson::object();
    trust["identity"] = record.trust_policy.identity.value();
    trust["version"] = record.trust_policy.version;
    root["trust_policy"] = std::move(trust);

    OrderedJson authority = OrderedJson::object();
    if (const auto* genesis =
            std::get_if<AuthorizedRaftGenesis>(&record.authority)) {
        authority["kind"] = "authorized_genesis";
        authority["authorization_id"] = genesis->authorization_id.value();
    } else if (const auto* committed =
                   std::get_if<CommittedRaftConfigurationEpoch>(
                       &record.authority)) {
        authority["kind"] = "committed_configuration";
        authority["authorization_id"] = committed->authorization_id.value();
        authority["epoch"] = committed->epoch;
    } else {
        throw std::invalid_argument("ownership authority form is unsupported");
    }
    root["authority"] = std::move(authority);
    return root;
}

[[nodiscard]] RaftStorageOwnershipAuthority parseAuthority(
    const Json& authority) {
    if (!authority.is_object() || !authority.contains("kind") ||
        !authority["kind"].is_string()) {
        throw std::invalid_argument(
            "authority.kind is required and must be a string");
    }
    const auto kind = authority["kind"].get<std::string>();
    if (kind == "authorized_genesis") {
        if (!exactFields(authority, {"kind", "authorization_id"})) {
            throw std::invalid_argument(
                "authorized genesis has missing or unexpected fields");
        }
        return AuthorizedRaftGenesis{
            OwnershipAuthorizationId(
                requireString(authority["authorization_id"],
                              "authority.authorization_id"))};
    }
    if (kind == "committed_configuration") {
        if (!exactFields(authority,
                         {"kind", "authorization_id", "epoch"})) {
            throw std::invalid_argument(
                "committed configuration has missing or unexpected fields");
        }
        return CommittedRaftConfigurationEpoch{
            OwnershipAuthorizationId(
                requireString(authority["authorization_id"],
                              "authority.authorization_id")),
            requirePositiveUnsigned(authority["epoch"], "authority.epoch")};
    }
    throw std::invalid_argument("ownership authority kind is unsupported");
}

[[nodiscard]] RaftStorageOwnershipRecord parseRecord(
    const Json& root) {
    if (!exactFields(root,
                     {"schema_version", "data_shard_id", "raft_group_id",
                      "node_id", "raid_group_id", "database_generation",
                      "local_storage_instance", "roots", "trust_policy",
                      "authority"})) {
        throw std::invalid_argument(
            "ownership record has missing or unexpected fields");
    }
    if (!root["schema_version"].is_number_unsigned() &&
        !root["schema_version"].is_number_integer()) {
        throw std::invalid_argument("schema_version must be an integer");
    }
    const auto parsed_version =
        root["schema_version"].get<std::uint64_t>();
    if (parsed_version != kRaftStorageOwnershipVersion) {
        throw std::invalid_argument("ownership record version is unsupported");
    }

    const auto& trust = root["trust_policy"];
    if (!exactFields(trust, {"identity", "version"})) {
        throw std::invalid_argument(
            "trust_policy has missing or unexpected fields");
    }
    if (!root["roots"].is_array()) {
        throw std::invalid_argument("roots must be an array");
    }

    std::vector<RaftStorageRoot> roots;
    roots.reserve(root["roots"].size());
    for (const auto& entry : root["roots"]) {
        if (!exactFields(entry, {"role", "canonical_path"})) {
            throw std::invalid_argument(
                "storage root has missing or unexpected fields");
        }
        roots.push_back({
            parseRole(requireString(entry["role"], "roots.role")),
            requireString(entry["canonical_path"], "roots.canonical_path"),
        });
    }

    return {
        kRaftStorageOwnershipVersion,
        DataShardId(requireString(root["data_shard_id"], "data_shard_id")),
        RaftGroupId(requireString(root["raft_group_id"], "raft_group_id")),
        RaftStorageNodeId(requireString(root["node_id"], "node_id")),
        RaidGroupId(requireString(root["raid_group_id"], "raid_group_id")),
        DatabaseGeneration(requireString(root["database_generation"],
                                         "database_generation")),
        LocalStorageInstanceId(
            requireString(root["local_storage_instance"],
                          "local_storage_instance")),
        std::move(roots),
        {
            TrustPolicyIdentity(
                requireString(trust["identity"], "trust_policy.identity")),
            requirePositiveUnsigned(trust["version"], "trust_policy.version"),
        },
        parseAuthority(root["authority"]),
    };
}

}  // namespace

void validateRaftStorageOwnershipRecord(
    const RaftStorageOwnershipRecord& record) {
    if (record.schema_version != kRaftStorageOwnershipVersion) {
        throw std::invalid_argument("ownership record version is unsupported");
    }
    requireIdentifier(record.data_shard_id.value(), "data_shard_id");
    requireIdentifier(record.raft_group_id.value(), "raft_group_id");
    requireIdentifier(record.node_id.value(), "node_id");
    requireIdentifier(record.raid_group_id.value(), "raid_group_id");
    requireIdentifier(record.database_generation.value(),
                      "database_generation");
    requireIdentifier(record.local_storage_instance.value(),
                      "local_storage_instance");
    requireIdentifier(record.trust_policy.identity.value(),
                      "trust_policy.identity");
    if (record.trust_policy.version == 0) {
        throw std::invalid_argument("trust_policy.version must be positive");
    }

    if (const auto* genesis =
            std::get_if<AuthorizedRaftGenesis>(&record.authority)) {
        requireIdentifier(genesis->authorization_id.value(),
                          "authority.authorization_id");
    } else if (const auto* committed =
                   std::get_if<CommittedRaftConfigurationEpoch>(
                       &record.authority)) {
        requireIdentifier(committed->authorization_id.value(),
                          "authority.authorization_id");
        if (committed->epoch == 0) {
            throw std::invalid_argument(
                "authority.epoch must be positive for committed configuration");
        }
    } else {
        throw std::invalid_argument("ownership authority form is unsupported");
    }

    constexpr std::array required_roles{
        RaftStorageRootRole::Database,
        RaftStorageRootRole::DatabaseWal,
        RaftStorageRootRole::SecondaryIndexes,
        RaftStorageRootRole::RaftJournal,
        RaftStorageRootRole::RaftSnapshots,
        RaftStorageRootRole::RecoveryStaging,
    };
    if (record.roots.size() != required_roles.size()) {
        throw std::invalid_argument(
            "roots must contain exactly one entry for every required role");
    }

    std::set<RaftStorageRootRole> roles;
    for (const auto& root : record.roots) {
        (void)roleName(root.role);
        if (!roles.insert(root.role).second) {
            throw std::invalid_argument(
                "storage root role is duplicated");
        }
        if (!isCanonicalAbsoluteRoot(root.canonical_path)) {
            throw std::invalid_argument(
                "storage root path is not canonical absolute syntax");
        }
    }
    for (const auto role : required_roles) {
        if (!roles.contains(role)) {
            throw std::invalid_argument(
                "storage root set is missing a required role");
        }
    }
    for (std::size_t left = 0; left < record.roots.size(); ++left) {
        for (std::size_t right = left + 1; right < record.roots.size();
             ++right) {
            if (pathIsPrefix(record.roots[left].canonical_path,
                             record.roots[right].canonical_path) ||
                pathIsPrefix(record.roots[right].canonical_path,
                             record.roots[left].canonical_path)) {
                throw std::invalid_argument(
                    "storage root paths duplicate, nest, or alias each other");
            }
        }
    }
}

void validateRaftStorageOwnershipRecord(
    const RaftStorageOwnershipRecord& record,
    const RaftStorageOwnershipRecord& expected) {
    validateRaftStorageOwnershipRecord(record);
    validateRaftStorageOwnershipRecord(expected);
    if (canonicalJson(record).dump() != canonicalJson(expected).dump()) {
        throw std::invalid_argument(
            "ownership record conflicts with the expected binding");
    }
}

std::string encodeCanonicalRaftStorageOwnership(
    const RaftStorageOwnershipRecord& record) {
    validateRaftStorageOwnershipRecord(record);
    return canonicalJson(record).dump();
}

RaftStorageOwnershipRecord decodeCanonicalRaftStorageOwnership(
    std::string_view encoded) {
    const auto parsed = parseRecord(parseStrictJson(encoded));
    validateRaftStorageOwnershipRecord(parsed);
    if (canonicalJson(parsed).dump() != encoded) {
        throw std::invalid_argument(
            "ownership record encoding is not canonical");
    }
    return parsed;
}

std::string raftStorageOwnershipDigest(std::string_view canonical) {
    (void)decodeCanonicalRaftStorageOwnership(canonical);

    std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
    unsigned int digest_size = 0;
    if (EVP_Digest(canonical.data(), canonical.size(), digest.data(),
                   &digest_size, EVP_sha256(), nullptr) != 1 ||
        digest_size != 32) {
        throw std::runtime_error("ownership record SHA-256 computation failed");
    }

    constexpr char kHex[] = "0123456789abcdef";
    std::string output;
    output.reserve(64);
    for (unsigned int i = 0; i < digest_size; ++i) {
        output.push_back(kHex[digest[i] >> 4]);
        output.push_back(kHex[digest[i] & 0x0f]);
    }
    return output;
}

namespace {

constexpr std::string_view kRaftOwnershipLockFile =
    ".themis-raft-storage-ownership.lock";

[[nodiscard]] std::string systemError(int code) {
    return std::system_category().message(code);
}

[[nodiscard]] std::string normalizeRuntimePath(const std::filesystem::path& path) {
    std::error_code error;
    const auto absolute = std::filesystem::canonical(path, error);
    if (error) {
        throw std::runtime_error(
            "cannot canonicalize Raft ownership root '" + path.string() +
            "': " + error.message());
    }
    auto value = absolute.generic_string();
#if defined(_WIN32)
    if (value.starts_with("//?/")) {
        value.erase(0, 4);
    }
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char byte) {
                       return static_cast<char>(std::tolower(byte));
                   });
#endif
    return value;
}

[[nodiscard]] std::string unsignedHex(std::uint64_t value) {
    constexpr char digits[] = "0123456789abcdef";
    std::string result(16, '0');
    for (std::size_t index = result.size(); index-- > 0;) {
        result[index] = digits[value & 0x0fU];
        value >>= 4;
    }
    return result;
}

[[nodiscard]] std::string sha256Text(std::string_view text) {
    std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
    unsigned int digest_size = 0;
    if (EVP_Digest(text.data(), text.size(), digest.data(), &digest_size,
                   EVP_sha256(), nullptr) != 1 ||
        digest_size != 32) {
        throw std::runtime_error("ownership fence SHA-256 computation failed");
    }
    constexpr char digits[] = "0123456789abcdef";
    std::string result;
    result.reserve(64);
    for (unsigned int index = 0; index < digest_size; ++index) {
        result.push_back(digits[digest[index] >> 4]);
        result.push_back(digits[digest[index] & 0x0f]);
    }
    return result;
}

[[nodiscard]] std::string localFenceDescriptorDigest(
    const RaftStorageOwnershipRecord& record,
    const std::vector<RaftStorageRootIdentity>& roots) {
    Json value = Json::array();
    for (const auto& root : roots) {
        Json entry = Json::object();
        entry["role"] = roleName(root.role);
        entry["path"] = root.canonical_path;
        entry["filesystem"] = root.filesystem;
        entry["device"] = root.storage_device;
        entry["object"] = root.storage_object;
        value.push_back(std::move(entry));
    }
    const auto canonical = encodeCanonicalRaftStorageOwnership(record);
    return sha256Text(canonical + "\n" + value.dump());
}

[[nodiscard]] bool isDescendant(
    const std::filesystem::path& parent,
    const std::filesystem::path& child) {
    auto parent_it = parent.begin();
    auto child_it = child.begin();
    for (; parent_it != parent.end() && child_it != child.end();
         ++parent_it, ++child_it) {
#if defined(_WIN32)
        std::string left = parent_it->generic_string();
        std::string right = child_it->generic_string();
        std::transform(left.begin(), left.end(), left.begin(),
                       [](unsigned char byte) {
                           return static_cast<char>(std::tolower(byte));
                       });
        std::transform(right.begin(), right.end(), right.begin(),
                       [](unsigned char byte) {
                           return static_cast<char>(std::tolower(byte));
                       });
        if (left != right) {
            return false;
        }
#else
        if (*parent_it != *child_it) {
            return false;
        }
#endif
    }
    return parent_it == parent.end();
}

struct HeldRoot;

#if defined(_WIN32)

struct HeldRoot {
    RaftStorageRootIdentity identity;
    std::filesystem::path path;
    HANDLE root_handle{INVALID_HANDLE_VALUE};
    HANDLE lock_handle{INVALID_HANDLE_VALUE};
    BY_HANDLE_FILE_INFORMATION root_information{};
    std::wstring final_path;

    HeldRoot() = default;
    HeldRoot(const HeldRoot&) = delete;
    HeldRoot& operator=(const HeldRoot&) = delete;
    HeldRoot(HeldRoot&& other) noexcept
        : identity(std::move(other.identity)), path(std::move(other.path)),
          root_handle(std::exchange(other.root_handle, INVALID_HANDLE_VALUE)),
          lock_handle(std::exchange(other.lock_handle, INVALID_HANDLE_VALUE)),
          root_information(other.root_information),
          final_path(std::move(other.final_path)) {}
    HeldRoot& operator=(HeldRoot&& other) noexcept {
        if (this != &other) {
            if (lock_handle != INVALID_HANDLE_VALUE) {
                ::CloseHandle(lock_handle);
            }
            if (root_handle != INVALID_HANDLE_VALUE) {
                ::CloseHandle(root_handle);
            }
            identity = std::move(other.identity);
            path = std::move(other.path);
            root_handle = std::exchange(other.root_handle, INVALID_HANDLE_VALUE);
            lock_handle = std::exchange(other.lock_handle, INVALID_HANDLE_VALUE);
            root_information = other.root_information;
            final_path = std::move(other.final_path);
        }
        return *this;
    }
    ~HeldRoot() {
        if (lock_handle != INVALID_HANDLE_VALUE) {
            ::CloseHandle(lock_handle);
        }
        if (root_handle != INVALID_HANDLE_VALUE) {
            ::CloseHandle(root_handle);
        }
    }
};

[[nodiscard]] std::wstring finalPathByHandle(HANDLE handle) {
    std::vector<wchar_t> buffer(512);
    DWORD length = ::GetFinalPathNameByHandleW(
        handle, buffer.data(), static_cast<DWORD>(buffer.size()),
        FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (length == 0) {
        throw std::runtime_error("cannot obtain final Raft ownership root path: " +
                                 systemError(static_cast<int>(::GetLastError())));
    }
    if (length >= buffer.size()) {
        buffer.resize(static_cast<std::size_t>(length) + 1);
        length = ::GetFinalPathNameByHandleW(
            handle, buffer.data(), static_cast<DWORD>(buffer.size()),
            FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        if (length == 0 || length >= buffer.size()) {
            throw std::runtime_error(
                "cannot obtain final Raft ownership root path");
        }
    }
    return std::wstring(buffer.data(), length);
}

void rejectReparseComponents(const std::filesystem::path& path) {
    auto absolute = path;
    auto current = absolute.root_path();
    for (std::filesystem::path::const_iterator it = absolute.begin(),
                                               end = absolute.end();
         it != end; ++it) {
        if (it == absolute.begin()) {
            continue;
        }
        current /= *it;
        const DWORD attributes = ::GetFileAttributesW(current.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            throw std::runtime_error(
                "cannot inspect Raft ownership root component '" +
                current.string() + "': " +
                systemError(static_cast<int>(::GetLastError())));
        }
        if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            throw std::invalid_argument(
                "Raft ownership root contains a reparse-point component: " +
                current.string());
        }
    }
}

HeldRoot acquireRoot(const RaftStorageRoot& root) {
    HeldRoot held;
    held.path = std::filesystem::path(root.canonical_path);
    rejectReparseComponents(held.path);
    const auto canonical = normalizeRuntimePath(held.path);
    if (canonical != root.canonical_path) {
        throw std::invalid_argument(
            "Raft ownership root is not its stable canonical path: " +
            root.canonical_path);
    }

    held.root_handle = ::CreateFileW(
        held.path.c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
        nullptr);
    if (held.root_handle == INVALID_HANDLE_VALUE) {
        throw std::runtime_error(
            "cannot open Raft ownership root '" + root.canonical_path + "': " +
            systemError(static_cast<int>(::GetLastError())));
    }
    if (!::GetFileInformationByHandle(
            held.root_handle, &held.root_information) ||
        (held.root_information.dwFileAttributes &
         FILE_ATTRIBUTE_DIRECTORY) == 0 ||
        (held.root_information.dwFileAttributes &
         FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        throw std::invalid_argument(
            "Raft ownership root is not a regular non-reparse directory: " +
            root.canonical_path);
    }
    held.final_path = finalPathByHandle(held.root_handle);
    if (normalizeRuntimePath(std::filesystem::path(held.final_path)) !=
        root.canonical_path) {
        throw std::invalid_argument(
            "Raft ownership root changed during canonical inspection");
    }

    std::array<wchar_t, 32768> volume_path{};
    if (!::GetVolumePathNameW(
            held.path.c_str(), volume_path.data(),
            static_cast<DWORD>(volume_path.size()))) {
        throw std::runtime_error(
            "cannot identify Raft ownership root volume: " +
            systemError(static_cast<int>(::GetLastError())));
    }
    const UINT drive_type = ::GetDriveTypeW(volume_path.data());
    if (drive_type != DRIVE_FIXED) {
        throw std::invalid_argument(
            "Raft ownership root is on a remote, removable, or unsupported volume");
    }
    std::array<wchar_t, 64> filesystem{};
    DWORD volume_serial = 0;
    if (!::GetVolumeInformationW(
            volume_path.data(), nullptr, 0, &volume_serial, nullptr, nullptr,
            filesystem.data(), static_cast<DWORD>(filesystem.size()))) {
        throw std::runtime_error(
            "cannot inspect Raft ownership root filesystem: " +
            systemError(static_cast<int>(::GetLastError())));
    }
    std::wstring filesystem_name(filesystem.data());
    std::transform(filesystem_name.begin(), filesystem_name.end(),
                   filesystem_name.begin(), ::towlower);
    if (filesystem_name != L"ntfs" && filesystem_name != L"refs") {
        throw std::invalid_argument(
            "Raft ownership root uses an unsupported Windows filesystem");
    }

    const auto lock_path =
        held.path / std::filesystem::path(std::string(kRaftOwnershipLockFile));
    held.lock_handle = ::CreateFileW(
        lock_path.c_str(), GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (held.lock_handle == INVALID_HANDLE_VALUE) {
        throw std::runtime_error(
            "cannot open local Raft ownership lock '" + lock_path.string() +
            "': " + systemError(static_cast<int>(::GetLastError())));
    }
    BY_HANDLE_FILE_INFORMATION lock_information{};
    if (!::GetFileInformationByHandle(
            held.lock_handle, &lock_information) ||
        ::GetFileType(held.lock_handle) != FILE_TYPE_DISK ||
        (lock_information.dwFileAttributes &
         FILE_ATTRIBUTE_DIRECTORY) != 0 ||
        (lock_information.dwFileAttributes &
         FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        throw std::invalid_argument(
            "Raft ownership lock is not a regular non-reparse file");
    }
    FILE_STANDARD_INFO standard{};
    if (::GetFileInformationByHandleEx(
            held.lock_handle, FileStandardInfo, &standard,
            sizeof(standard)) == 0 ||
        standard.NumberOfLinks != 1) {
        throw std::invalid_argument(
            "Raft ownership lock has unknown or aliased hard-link identity");
    }
    OVERLAPPED region{};
    if (!::LockFileEx(
            held.lock_handle,
            LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY,
            0, 1, 0, &region)) {
        throw std::runtime_error(
            "local Raft ownership root is already exclusively locked: " +
            root.canonical_path + " (" +
            systemError(static_cast<int>(::GetLastError())) + ")");
    }

    FILE_ID_INFO file_id{};
    if (!::GetFileInformationByHandleEx(
            held.root_handle, FileIdInfo, &file_id, sizeof(file_id))) {
        throw std::runtime_error(
            "cannot inspect stable Raft ownership object identity: " +
            systemError(static_cast<int>(::GetLastError())));
    }
    std::string object;
    object.reserve(32);
    for (const unsigned char byte : file_id.FileId.Identifier) {
        object.push_back("0123456789abcdef"[byte >> 4]);
        object.push_back("0123456789abcdef"[byte & 0x0f]);
    }
    held.identity = {
        root.role,
        root.canonical_path,
        std::filesystem::path(filesystem_name).string(),
        unsignedHex(file_id.VolumeSerialNumber) + ":" +
            unsignedHex(static_cast<std::uint32_t>(volume_serial)),
        std::move(object),
    };
    return held;
}

void validateHeldRoot(const HeldRoot& held) {
    rejectReparseComponents(held.path);
    if (normalizeRuntimePath(held.path) != held.identity.canonical_path) {
        throw std::runtime_error(
            "Raft ownership root canonical path changed while fenced");
    }
    HANDLE reopened = ::CreateFileW(
        held.path.c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
        nullptr);
    if (reopened == INVALID_HANDLE_VALUE) {
        throw std::runtime_error(
            "Raft ownership root disappeared while fenced");
    }
    BY_HANDLE_FILE_INFORMATION information{};
    const bool same =
        ::GetFileInformationByHandle(reopened, &information) != 0 &&
        information.dwVolumeSerialNumber ==
            held.root_information.dwVolumeSerialNumber &&
        information.nFileIndexHigh ==
            held.root_information.nFileIndexHigh &&
        information.nFileIndexLow == held.root_information.nFileIndexLow;
    ::CloseHandle(reopened);
    if (!same) {
        throw std::runtime_error(
            "Raft ownership root object changed while fenced");
    }
    const auto current_path = finalPathByHandle(held.root_handle);
    if (current_path != held.final_path) {
        throw std::runtime_error(
            "Raft ownership root handle identity changed while fenced");
    }
}

#else

struct HeldRoot {
    RaftStorageRootIdentity identity;
    std::filesystem::path path;
    int root_fd{-1};
    int lock_fd{-1};
    struct stat root_stat{};
    struct stat lock_stat{};

    HeldRoot() = default;
    HeldRoot(const HeldRoot&) = delete;
    HeldRoot& operator=(const HeldRoot&) = delete;
    HeldRoot(HeldRoot&& other) noexcept
        : identity(std::move(other.identity)), path(std::move(other.path)),
          root_fd(std::exchange(other.root_fd, -1)),
          lock_fd(std::exchange(other.lock_fd, -1)),
          root_stat(other.root_stat), lock_stat(other.lock_stat) {}
    HeldRoot& operator=(HeldRoot&& other) noexcept {
        if (this != &other) {
            if (lock_fd >= 0) {
                ::close(lock_fd);
            }
            if (root_fd >= 0) {
                ::close(root_fd);
            }
            identity = std::move(other.identity);
            path = std::move(other.path);
            root_fd = std::exchange(other.root_fd, -1);
            lock_fd = std::exchange(other.lock_fd, -1);
            root_stat = other.root_stat;
            lock_stat = other.lock_stat;
        }
        return *this;
    }
    ~HeldRoot() {
        if (lock_fd >= 0) {
            ::close(lock_fd);
        }
        if (root_fd >= 0) {
            ::close(root_fd);
        }
    }
};

void rejectSymlinkComponents(const std::filesystem::path& path) {
    auto current = path.root_path();
    for (std::filesystem::path::const_iterator it = path.begin(),
                                               end = path.end();
         it != end; ++it) {
        if (it == path.begin()) {
            continue;
        }
        current /= *it;
        struct stat information{};
        if (::lstat(current.c_str(), &information) != 0) {
            throw std::runtime_error(
                "cannot inspect Raft ownership path component '" +
                current.string() + "': " + systemError(errno));
        }
        if (S_ISLNK(information.st_mode)) {
            throw std::invalid_argument(
                "Raft ownership root contains a symbolic-link component: " +
                current.string());
        }
    }
}

[[nodiscard]] std::string filesystemName(long type) {
    constexpr long kExt2 = 0xEF53;
    constexpr long kXfs = 0x58465342;
    constexpr long kBtrfs = 0x9123683e;
    constexpr long kTmpfs = 0x01021994;
    constexpr long kOverlayFs = 0x794c7630;
    switch (type) {
        case kExt2: return "ext";
        case kXfs: return "xfs";
        case kBtrfs: return "btrfs";
        case kTmpfs: return "tmpfs";
        case kOverlayFs: return "overlayfs";
        default:
            throw std::invalid_argument(
                "Raft ownership root uses an unsupported or network filesystem");
    }
}

HeldRoot acquireRoot(const RaftStorageRoot& root) {
    HeldRoot held;
    held.path = std::filesystem::path(root.canonical_path);
    rejectSymlinkComponents(held.path);
    if (normalizeRuntimePath(held.path) != root.canonical_path) {
        throw std::invalid_argument(
            "Raft ownership root is not its stable canonical path: " +
            root.canonical_path);
    }
    held.root_fd = ::open(
        held.path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (held.root_fd < 0) {
        throw std::runtime_error(
            "cannot open Raft ownership root '" + root.canonical_path +
            "': " + systemError(errno));
    }
    if (::fstat(held.root_fd, &held.root_stat) != 0 ||
        !S_ISDIR(held.root_stat.st_mode)) {
        throw std::invalid_argument(
            "Raft ownership root is not a regular directory");
    }
    struct statfs filesystem{};
    if (::fstatfs(held.root_fd, &filesystem) != 0) {
        throw std::runtime_error(
            "cannot inspect Raft ownership root filesystem: " +
            systemError(errno));
    }
    const auto filesystem_name =
        filesystemName(static_cast<long>(filesystem.f_type));

    held.lock_fd = ::openat(
        held.root_fd, std::string(kRaftOwnershipLockFile).c_str(),
        O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (held.lock_fd < 0) {
        throw std::runtime_error(
            "cannot open local Raft ownership lock: " + systemError(errno));
    }
    if (::fstat(held.lock_fd, &held.lock_stat) != 0 ||
        !S_ISREG(held.lock_stat.st_mode) ||
        held.lock_stat.st_nlink != 1) {
        throw std::invalid_argument(
            "Raft ownership lock is not a unique regular file");
    }
    int lock_result;
    do {
        lock_result = ::flock(held.lock_fd, LOCK_EX | LOCK_NB);
    } while (lock_result != 0 && errno == EINTR);
    if (lock_result != 0) {
        throw std::runtime_error(
            "local Raft ownership root is already exclusively locked: " +
            root.canonical_path + " (" + systemError(errno) + ")");
    }
    held.identity = {
        root.role,
        root.canonical_path,
        filesystem_name,
        unsignedHex(static_cast<std::uint64_t>(held.root_stat.st_dev)),
        unsignedHex(static_cast<std::uint64_t>(held.root_stat.st_ino)),
    };
    return held;
}

void validateHeldRoot(const HeldRoot& held) {
    rejectSymlinkComponents(held.path);
    if (normalizeRuntimePath(held.path) != held.identity.canonical_path) {
        throw std::runtime_error(
            "Raft ownership root canonical path changed while fenced");
    }
    struct stat root_stat{};
    struct stat lock_stat{};
    if (::stat(held.path.c_str(), &root_stat) != 0 ||
        root_stat.st_dev != held.root_stat.st_dev ||
        root_stat.st_ino != held.root_stat.st_ino) {
        throw std::runtime_error(
            "Raft ownership root object changed while fenced");
    }
    if (::fstat(held.lock_fd, &lock_stat) != 0 ||
        lock_stat.st_dev != held.lock_stat.st_dev ||
        lock_stat.st_ino != held.lock_stat.st_ino) {
        throw std::runtime_error(
            "Raft ownership lock object changed while fenced");
    }
    const auto lock_path =
        held.path / std::filesystem::path(std::string(kRaftOwnershipLockFile));
    struct stat lock_path_stat{};
    if (::lstat(lock_path.c_str(), &lock_path_stat) != 0 ||
        lock_path_stat.st_dev != held.lock_stat.st_dev ||
        lock_path_stat.st_ino != held.lock_stat.st_ino ||
        !S_ISREG(lock_path_stat.st_mode) ||
        lock_path_stat.st_nlink != 1) {
        throw std::runtime_error(
            "Raft ownership lock path changed while fenced");
    }
}

#endif

[[nodiscard]] std::vector<RaftStorageRoot> sortedOwnershipRoots(
    const RaftStorageOwnershipRecord& record) {
    auto roots = record.roots;
    std::sort(roots.begin(), roots.end(), [](const auto& left, const auto& right) {
        return static_cast<unsigned>(left.role) <
               static_cast<unsigned>(right.role);
    });
    return roots;
}

}  // namespace

struct RaftStorageLocalFence::Impl {
    RaftStorageLocalFenceDescriptor descriptor;
    std::vector<HeldRoot> held_roots;
};

RaftStorageLocalFence::RaftStorageLocalFence(std::unique_ptr<Impl> impl)
    : impl_(std::move(impl)) {}

RaftStorageLocalFence::RaftStorageLocalFence(
    RaftStorageLocalFence&&) noexcept = default;
RaftStorageLocalFence& RaftStorageLocalFence::operator=(
    RaftStorageLocalFence&&) noexcept = default;
RaftStorageLocalFence::~RaftStorageLocalFence() = default;

std::unique_ptr<RaftStorageLocalFence> RaftStorageLocalFence::acquire(
    const RaftStorageOwnershipRecord& record) {
    validateRaftStorageOwnershipRecord(record);
    auto impl = std::make_unique<Impl>();
    impl->descriptor.ownership_record_digest =
        raftStorageOwnershipDigest(encodeCanonicalRaftStorageOwnership(record));

    std::vector<std::filesystem::path> paths;
    paths.reserve(record.roots.size());
    for (const auto& root : sortedOwnershipRoots(record)) {
        paths.emplace_back(root.canonical_path);
    }
    for (std::size_t left = 0; left < paths.size(); ++left) {
        for (std::size_t right = left + 1; right < paths.size(); ++right) {
            if (isDescendant(paths[left], paths[right]) ||
                isDescendant(paths[right], paths[left])) {
                throw std::invalid_argument(
                    "Raft ownership roots duplicate or nest after native canonicalization");
            }
        }
    }

    impl->held_roots.reserve(record.roots.size());
    for (const auto& root : sortedOwnershipRoots(record)) {
        impl->held_roots.push_back(acquireRoot(root));
    }
    for (const auto& held : impl->held_roots) {
        impl->descriptor.roots.push_back(held.identity);
    }
    for (std::size_t left = 0; left < impl->descriptor.roots.size(); ++left) {
        for (std::size_t right = left + 1;
             right < impl->descriptor.roots.size(); ++right) {
            const auto& first = impl->descriptor.roots[left];
            const auto& second = impl->descriptor.roots[right];
            if (first.storage_device == second.storage_device &&
                first.storage_object == second.storage_object) {
                throw std::invalid_argument(
                    "Raft ownership roots alias the same stable storage object");
            }
        }
    }
    impl->descriptor.local_fence_digest =
        localFenceDescriptorDigest(record, impl->descriptor.roots);
    return std::unique_ptr<RaftStorageLocalFence>(
        new RaftStorageLocalFence(std::move(impl)));
}

const RaftStorageLocalFenceDescriptor&
RaftStorageLocalFence::descriptor() const noexcept {
    return impl_->descriptor;
}

void RaftStorageLocalFence::validateCurrent() const {
    if (!impl_) {
        throw std::runtime_error("Raft storage local fence is not active");
    }
    for (const auto& held : impl_->held_roots) {
        validateHeldRoot(held);
    }
}

void validateRaftStorageOwnershipFenceProof(
    const RaftStorageLocalFence& local_fence,
    const RaftStorageOwnershipFenceProof& proof) {
    local_fence.validateCurrent();
    const auto& descriptor = local_fence.descriptor();
    if (proof.authority_identity.empty() ||
        proof.authority_identity.size() > 256 ||
        proof.authority_epoch == 0 ||
        proof.ownership_record_digest !=
            descriptor.ownership_record_digest ||
        proof.local_fence_digest != descriptor.local_fence_digest) {
        throw std::invalid_argument(
            "external ownership authority proof is missing or does not exactly bind the record and local fence");
    }
    const auto now = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count());
    if (proof.issued_at_unix_ms == 0 ||
        proof.expires_at_unix_ms <= proof.issued_at_unix_ms ||
        proof.issued_at_unix_ms > now ||
        proof.expires_at_unix_ms <= now) {
        throw std::invalid_argument(
            "external ownership authority proof is stale, expired, or not yet valid");
    }
}

}  // namespace themis::sharding
