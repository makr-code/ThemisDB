// Copyright 2026 ThemisDB
// Licensed under MIT License

#include "sharding/recovery_set_activation_journal.h"

#include <openssl/evp.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <set>
#include <stdexcept>
#include <system_error>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

namespace themis::sharding {
namespace {

using Json = nlohmann::json;
namespace fs = std::filesystem;

constexpr std::string_view kActivationRecordKey = "recovery_set_activation";
constexpr uint32_t kManifestVersion = 1;
constexpr std::string_view kDirectoryDigestDomain =
    "themis-recovery-set-directory-v1";

using DigestContext = std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)>;

std::string roleName(RecoverySetActivationJournal::ArtifactRole role) {
    using Role = RecoverySetActivationJournal::ArtifactRole;
    switch (role) {
        case Role::DatabaseCheckpoint:
            return "database_checkpoint";
        case Role::RaftSnapshot:
            return "raft_snapshot";
        case Role::TwoPhaseCommitDecisions:
            return "two_phase_commit_decisions";
        case Role::ParticipantRecoveryState:
            return "participant_recovery_state";
    }
    throw std::invalid_argument("recovery-set artifact role is unknown");
}

RecoverySetActivationJournal::ArtifactRole parseRole(
    std::string_view name) {
    using Role = RecoverySetActivationJournal::ArtifactRole;
    if (name == "database_checkpoint") {
        return Role::DatabaseCheckpoint;
    }
    if (name == "raft_snapshot") {
        return Role::RaftSnapshot;
    }
    if (name == "two_phase_commit_decisions") {
        return Role::TwoPhaseCommitDecisions;
    }
    if (name == "participant_recovery_state") {
        return Role::ParticipantRecoveryState;
    }
    throw std::runtime_error("recovery-set manifest has an unknown artifact role");
}

bool hasExactKeys(const Json& value,
                  std::initializer_list<std::string_view> expected) {
    if (!value.is_object() || value.size() != expected.size()) {
        return false;
    }
    return std::all_of(expected.begin(), expected.end(),
                       [&value](std::string_view key) {
                           return value.contains(std::string(key));
                       });
}

uint64_t parseUnsigned(const Json& value, std::string_view field) {
    if (value.is_number_unsigned()) {
        return value.get<uint64_t>();
    }
    if (value.is_number_integer()) {
        const auto signed_value = value.get<int64_t>();
        if (signed_value >= 0) {
            return static_cast<uint64_t>(signed_value);
        }
    }
    throw std::runtime_error("recovery-set manifest field is not a non-negative integer: " +
                             std::string(field));
}

std::string parseString(const Json& value, std::string_view field) {
    if (!value.is_string()) {
        throw std::runtime_error("recovery-set manifest field is not a string: " +
                                 std::string(field));
    }
    return value.get<std::string>();
}

Json serializeManifest(const RecoverySetActivationJournal::Manifest& manifest) {
    Json artifacts = Json::array();
    for (const auto& artifact : manifest.artifacts) {
        artifacts.push_back(Json{
            {"role", roleName(artifact.role)},
            {"relative_path", artifact.relative_path},
            {"sha256", artifact.sha256},
        });
    }

    return Json{
        {"version", kManifestVersion},
        {"raft_group_id", manifest.raft_group_id},
        {"database_generation", manifest.database_generation},
        {"activation_epoch", manifest.activation_epoch},
        {"snapshot_index", manifest.snapshot_index},
        {"snapshot_term", manifest.snapshot_term},
        {"database_applied_index", manifest.database_applied_index},
        {"database_applied_term", manifest.database_applied_term},
        {"database_command_digest", manifest.database_command_digest},
        {"artifacts", std::move(artifacts)},
    };
}

RecoverySetActivationJournal::Manifest parseManifest(
    std::string_view encoded) {
    std::vector<std::set<std::string>> object_keys;
    bool duplicate_key = false;
    const auto parser_callback =
        [&object_keys, &duplicate_key](int depth,
                                      Json::parse_event_t event,
                                      Json& parsed) {
            if (event == Json::parse_event_t::object_start) {
                const auto object_depth = static_cast<size_t>(depth);
                if (object_keys.size() <= object_depth) {
                    object_keys.resize(object_depth + 1);
                }
                object_keys[object_depth].clear();
            } else if (event == Json::parse_event_t::key) {
                const auto object_depth =
                    depth > 0 ? static_cast<size_t>(depth - 1) : 0;
                if (object_keys.size() <= object_depth) {
                    object_keys.resize(object_depth + 1);
                }
                if (!object_keys[object_depth]
                         .insert(parsed.get<std::string>())
                         .second) {
                    duplicate_key = true;
                }
            }
            return true;
        };
    Json value =
        Json::parse(encoded.begin(), encoded.end(), parser_callback);
    if (duplicate_key) {
        throw std::runtime_error(
            "recovery-set manifest contains a duplicate JSON key");
    }
    if (!hasExactKeys(value, {"version", "raft_group_id",
                              "database_generation", "activation_epoch",
                              "snapshot_index", "snapshot_term",
                              "database_applied_index",
                              "database_applied_term",
                              "database_command_digest",
                              "artifacts"})) {
        throw std::runtime_error(
            "recovery-set manifest has missing or unexpected fields");
    }
    if (parseUnsigned(value.at("version"), "version") != kManifestVersion) {
        throw std::runtime_error("recovery-set manifest version is unsupported");
    }

    RecoverySetActivationJournal::Manifest manifest;
    manifest.raft_group_id = parseString(value.at("raft_group_id"),
                                         "raft_group_id");
    manifest.database_generation =
        parseString(value.at("database_generation"), "database_generation");
    manifest.activation_epoch =
        parseUnsigned(value.at("activation_epoch"), "activation_epoch");
    manifest.snapshot_index =
        parseUnsigned(value.at("snapshot_index"), "snapshot_index");
    manifest.snapshot_term =
        parseUnsigned(value.at("snapshot_term"), "snapshot_term");
    manifest.database_applied_index =
        parseUnsigned(value.at("database_applied_index"),
                      "database_applied_index");
    manifest.database_applied_term =
        parseUnsigned(value.at("database_applied_term"),
                      "database_applied_term");
    manifest.database_command_digest =
        parseString(value.at("database_command_digest"),
                    "database_command_digest");

    const auto& artifacts = value.at("artifacts");
    if (!artifacts.is_array()) {
        throw std::runtime_error(
            "recovery-set manifest artifacts field is not an array");
    }
    for (const auto& item : artifacts) {
        if (!hasExactKeys(item, {"role", "relative_path", "sha256"})) {
            throw std::runtime_error(
                "recovery-set artifact has missing or unexpected fields");
        }
        manifest.artifacts.push_back({
            parseRole(parseString(item.at("role"), "artifact.role")),
            parseString(item.at("relative_path"), "artifact.relative_path"),
            parseString(item.at("sha256"), "artifact.sha256"),
        });
    }
    return manifest;
}

bool validSha256(std::string_view value) {
    if (value.size() != 64) {
        return false;
    }
    return std::all_of(value.begin(), value.end(), [](unsigned char ch) {
        return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
    });
}

void updateDigest(EVP_MD_CTX* context, const void* data, size_t size) {
    if (EVP_DigestUpdate(context, data, size) != 1) {
        throw std::runtime_error("SHA-256 digest update failed");
    }
}

void updateLength(EVP_MD_CTX* context, uint64_t length) {
    std::array<unsigned char, sizeof(uint64_t)> encoded{};
    for (size_t i = 0; i < encoded.size(); ++i) {
        encoded[i] = static_cast<unsigned char>((length >> (i * 8)) & 0xffU);
    }
    updateDigest(context, encoded.data(), encoded.size());
}

void updateText(EVP_MD_CTX* context, std::string_view value) {
    updateLength(context, static_cast<uint64_t>(value.size()));
    if (!value.empty()) {
        updateDigest(context, value.data(), value.size());
    }
}

void updateFileContents(EVP_MD_CTX* context,
                        const fs::path& path,
                        uint64_t expected_size) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("cannot open recovery-set artifact: " +
                                 path.string());
    }

    std::array<char, 64 * 1024> buffer{};
    uint64_t total = 0;
    while (input) {
        input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const auto count = input.gcount();
        if (count > 0) {
            const auto bytes = static_cast<uint64_t>(count);
            if (total > std::numeric_limits<uint64_t>::max() - bytes) {
                throw std::runtime_error("recovery-set artifact size overflow");
            }
            total += bytes;
            updateDigest(context, buffer.data(), static_cast<size_t>(count));
        }
    }
    if (!input.eof() || total != expected_size) {
        throw std::runtime_error(
            "recovery-set artifact changed or could not be fully read: " +
            path.string());
    }
}

std::string finishDigest(EVP_MD_CTX* context) {
    std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
    unsigned int digest_size = 0;
    if (EVP_DigestFinal_ex(context, digest.data(), &digest_size) != 1 ||
        digest_size != 32) {
        throw std::runtime_error("SHA-256 digest finalization failed");
    }

    constexpr char digits[] = "0123456789abcdef";
    std::string output;
    output.reserve(digest_size * 2);
    for (unsigned int i = 0; i < digest_size; ++i) {
        output.push_back(digits[digest[i] >> 4]);
        output.push_back(digits[digest[i] & 0x0f]);
    }
    return output;
}

void rejectLinkOrReparsePoint(const fs::path& path) {
#ifdef _WIN32
    const DWORD attributes = ::GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        throw std::runtime_error("cannot inspect recovery-set artifact path: " +
                                 path.string());
    }
    if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        throw std::invalid_argument(
            "recovery-set artifacts cannot contain links or reparse points: " +
            path.string());
    }
#else
    std::error_code error;
    const auto status = fs::symlink_status(path, error);
    if (error) {
        throw std::runtime_error("cannot inspect recovery-set artifact path '" +
                                 path.string() + "': " + error.message());
    }
    if (fs::is_symlink(status)) {
        throw std::invalid_argument(
            "recovery-set artifacts cannot contain symbolic links: " +
            path.string());
    }
#endif
}

void rejectPathLinks(const fs::path& root, const fs::path& path) {
    auto relative = path.lexically_relative(root);
    if (relative.empty() || relative.is_absolute() ||
        relative.has_root_name() || relative.has_root_directory()) {
        throw std::invalid_argument(
            "recovery-set artifact resolved outside its configured root");
    }

    rejectLinkOrReparsePoint(root);
    auto current = root;
    for (const auto& component : relative) {
        current /= component;
        rejectLinkOrReparsePoint(current);
    }
}

void initializeSha256(EVP_MD_CTX* context) {
    if (EVP_DigestInit_ex(context, EVP_sha256(), nullptr) != 1) {
        throw std::runtime_error("SHA-256 digest initialization failed");
    }
}

std::string hashFile(const fs::path& path) {
    std::error_code error;
    const auto before_size = fs::file_size(path, error);
    if (error) {
        throw std::runtime_error("cannot inspect recovery-set file '" +
                                 path.string() + "': " + error.message());
    }
    const auto before_time = fs::last_write_time(path, error);
    if (error) {
        throw std::runtime_error("cannot inspect recovery-set file timestamp '" +
                                 path.string() + "': " + error.message());
    }

    DigestContext context(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!context) {
        throw std::runtime_error("cannot allocate SHA-256 digest context");
    }
    initializeSha256(context.get());
    updateFileContents(context.get(), path, before_size);

    const auto after_size = fs::file_size(path, error);
    if (error || after_size != before_size) {
        throw std::runtime_error("recovery-set file changed while hashing: " +
                                 path.string());
    }
    const auto after_time = fs::last_write_time(path, error);
    if (error || after_time != before_time) {
        throw std::runtime_error("recovery-set file changed while hashing: " +
                                 path.string());
    }
    return finishDigest(context.get());
}

struct TreeEntry {
    fs::path path;
    std::string relative_path;
    bool is_directory = false;
    uint64_t size = 0;
    fs::file_time_type modified_at;
};

std::string hashDirectory(const fs::path& directory) {
    std::vector<TreeEntry> entries;
    std::error_code error;
    const auto root_modified_at = fs::last_write_time(directory, error);
    if (error) {
        throw std::runtime_error("cannot inspect recovery-set directory '" +
                                 directory.string() + "': " + error.message());
    }
    for (fs::recursive_directory_iterator iterator(directory), end;
         iterator != end; ++iterator) {
        const auto path = iterator->path();
        rejectLinkOrReparsePoint(path);
        const auto status = iterator->status();
        const auto modified_at = fs::last_write_time(path, error);
        if (error) {
            throw std::runtime_error(
                "cannot inspect recovery-set entry timestamp '" +
                path.string() + "': " + error.message());
        }
        if (fs::is_directory(status)) {
            entries.push_back({path,
                               path.lexically_relative(directory).generic_string(),
                               true,
                               0,
                               modified_at});
        } else if (fs::is_regular_file(status)) {
            const auto size = fs::file_size(path, error);
            if (error) {
                throw std::runtime_error(
                    "cannot inspect recovery-set file '" + path.string() +
                    "': " + error.message());
            }
            entries.push_back({
                path,
                path.lexically_relative(directory).generic_string(),
                false,
                size,
                modified_at,
            });
        } else {
            throw std::invalid_argument(
                "recovery-set directory contains an unsupported entry: " +
                path.string());
        }
    }
    std::sort(entries.begin(), entries.end(),
              [](const TreeEntry& left, const TreeEntry& right) {
                  return left.relative_path < right.relative_path;
              });

    DigestContext context(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!context) {
        throw std::runtime_error("cannot allocate SHA-256 digest context");
    }
    initializeSha256(context.get());
    updateText(context.get(), kDirectoryDigestDomain);
    for (const auto& entry : entries) {
        const char type = entry.is_directory ? 'D' : 'F';
        updateDigest(context.get(), &type, sizeof(type));
        updateText(context.get(), entry.relative_path);
        if (!entry.is_directory) {
            updateLength(context.get(), entry.size);
            updateText(context.get(), hashFile(entry.path));
        }
    }
    for (const auto& entry : entries) {
        const auto current_time = fs::last_write_time(entry.path, error);
        if (error || current_time != entry.modified_at) {
            throw std::runtime_error(
                "recovery-set directory changed while hashing: " +
                entry.path.string());
        }
        if (!entry.is_directory && fs::file_size(entry.path, error) != entry.size) {
            throw std::runtime_error(
                "recovery-set file changed while hashing: " +
                entry.path.string());
        }
        if (error) {
            throw std::runtime_error(
                "cannot recheck recovery-set file size: " + error.message());
        }
    }
    const auto current_root_time = fs::last_write_time(directory, error);
    if (error || current_root_time != root_modified_at) {
        throw std::runtime_error(
            "recovery-set directory changed while hashing: " +
            directory.string());
    }
    return finishDigest(context.get());
}

bool pathComponentsEqual(const fs::path& left, const fs::path& right) {
#ifdef _WIN32
    const auto& left_native = left.native();
    const auto& right_native = right.native();
    return ::CompareStringOrdinal(
               left_native.c_str(), static_cast<int>(left_native.size()),
               right_native.c_str(), static_cast<int>(right_native.size()),
               TRUE) == CSTR_EQUAL;
#else
    return left == right;
#endif
}

bool isPathPrefix(const fs::path& parent, const fs::path& child) {
    auto parent_it = parent.begin();
    auto child_it = child.begin();
    for (; parent_it != parent.end(); ++parent_it, ++child_it) {
        if (child_it == child.end() ||
            !pathComponentsEqual(*parent_it, *child_it)) {
            return false;
        }
    }
    return true;
}

}  // namespace

RecoverySetActivationJournal::RecoverySetActivationJournal(Config config)
    : config_(std::move(config)) {
    if (config_.expected_raft_group_id.empty() ||
        config_.expected_database_generation.empty()) {
        throw std::invalid_argument(
            "recovery-set journal requires a Raft group and DB generation");
    }
    if (config_.max_journal_records == 0 ||
        config_.max_manifest_bytes == 0 ||
        config_.max_manifest_bytes > 16 * 1024 * 1024) {
        throw std::invalid_argument(
            "recovery-set journal limits are outside the supported range");
    }
    if (config_.journal_directory.empty() || config_.artifact_root.empty()) {
        throw std::invalid_argument(
            "recovery-set journal and artifact roots are required");
    }

    std::error_code error;
    if (!fs::is_directory(config_.artifact_root, error) || error) {
        throw std::invalid_argument(
            "recovery-set artifact root must be an existing directory");
    }
    artifact_root_ = fs::canonical(config_.artifact_root, error);
    if (error) {
        throw std::runtime_error("cannot resolve recovery-set artifact root: " +
                                 error.message());
    }

    fs::create_directories(config_.journal_directory, error);
    if (error) {
        throw std::runtime_error("cannot create recovery-set journal directory: " +
                                 error.message());
    }
    journal_directory_ = fs::canonical(config_.journal_directory, error);
    if (error) {
        throw std::runtime_error("cannot resolve recovery-set journal directory: " +
                                 error.message());
    }
    if (isPathPrefix(artifact_root_, journal_directory_) ||
        isPathPrefix(journal_directory_, artifact_root_)) {
        throw std::invalid_argument(
            "recovery-set journal and artifact roots must be disjoint");
    }

    themis::WALStorage::Config wal_config;
    wal_config.dir = journal_directory_.string();
    wal_config.fsync_on_write = true;
    wal_config.recovery_mode = themis::WALStorage::RecoveryMode::Strict;
    wal_config.reject_incomplete_tail = true;
    wal_config.max_key_bytes = 64;
    wal_config.max_value_bytes = config_.max_manifest_bytes;

    themis::WALStorage::RecoveryResult recovery_result;
    auto opened = themis::WALStorage::open(
        wal_config,
        [this](const themis::WALStorage::Entry& entry) {
            recoverEntry(entry);
            return true;
        },
        &recovery_result);
    if (!opened) {
        throw std::runtime_error(
            "cannot strictly recover recovery-set activation journal: " +
            opened.error().context());
    }
    if (recovery_result.status !=
        themis::WALStorage::RecoveryStatus::Complete) {
        throw std::runtime_error(
            "recovery-set activation journal recovery was not complete: " +
            recovery_result.error_message);
    }
    wal_ = std::move(*opened);

    if (active_manifest_) {
        verifyManifestArtifacts(*active_manifest_);
    }
}

std::string RecoverySetActivationJournal::calculateArtifactDigest(
    std::string_view relative_path) const {
    std::lock_guard lock(mutex_);
    return digestArtifactPath(resolveArtifactPath(relative_path));
}

void RecoverySetActivationJournal::activate(Manifest manifest) {
    std::lock_guard lock(mutex_);
    if (poisoned_) {
        throw std::runtime_error(
            "recovery-set activation journal is poisoned; strict reopen is required");
    }
    if (recovered_record_count_ >= config_.max_journal_records) {
        throw std::invalid_argument(
            "recovery-set activation journal reached its configured record limit");
    }

    validateManifestStructure(manifest);
    std::sort(manifest.artifacts.begin(), manifest.artifacts.end(),
              [](const Artifact& left, const Artifact& right) {
                  return roleName(left.role) < roleName(right.role);
              });
    if (active_manifest_) {
        verifyManifestArtifacts(*active_manifest_);
        const auto& previous = *active_manifest_;
        if (previous.activation_epoch == std::numeric_limits<uint64_t>::max() ||
            manifest.activation_epoch != previous.activation_epoch + 1 ||
            manifest.snapshot_index <= previous.snapshot_index ||
            manifest.snapshot_term < previous.snapshot_term) {
            throw std::invalid_argument(
                "recovery-set activation must advance epoch and Raft boundary");
        }
    } else if (manifest.activation_epoch != 1) {
        throw std::invalid_argument(
            "first recovery-set activation epoch must be 1");
    }

    verifyManifestArtifacts(manifest);
    const auto encoded = serializeManifest(manifest).dump();
    if (encoded.size() > config_.max_manifest_bytes) {
        throw std::invalid_argument(
            "recovery-set activation manifest exceeds configured byte limit");
    }
    if (!wal_) {
        poisoned_ = true;
        throw std::runtime_error("recovery-set activation WAL is unavailable");
    }

    auto appended = wal_->appendPut(kActivationRecordKey, encoded);
    if (!appended) {
        poisoned_ = true;
        throw std::runtime_error(
            "recovery-set activation append failed; strict reopen is required: " +
            appended.error().context());
    }
    if (last_replayed_sequence_ == std::numeric_limits<uint64_t>::max() ||
        *appended != last_replayed_sequence_ + 1 ||
        *appended != wal_->lastSequence()) {
        poisoned_ = true;
        throw std::runtime_error(
            "recovery-set activation sequence is uncertain; strict reopen is required");
    }
    active_manifest_ = std::move(manifest);
    last_replayed_sequence_ = *appended;
    ++recovered_record_count_;
}

std::optional<RecoverySetActivationJournal::Manifest>
RecoverySetActivationJournal::active() const {
    std::lock_guard lock(mutex_);
    if (poisoned_) {
        throw std::runtime_error(
            "recovery-set activation journal is poisoned; strict reopen is required");
    }
    if (!active_manifest_) {
        return std::nullopt;
    }
    verifyManifestArtifacts(*active_manifest_);
    return active_manifest_;
}

void RecoverySetActivationJournal::recoverEntry(
    const themis::WALStorage::Entry& entry) {
    if (last_replayed_sequence_ == std::numeric_limits<uint64_t>::max() ||
        entry.sequence != last_replayed_sequence_ + 1 ||
        entry.type != themis::WALStorage::EntryType::PUT ||
        entry.key != kActivationRecordKey) {
        throw std::runtime_error(
            "recovery-set activation journal contains an unexpected record");
    }
    if (recovered_record_count_ >= config_.max_journal_records) {
        throw std::runtime_error(
            "recovery-set activation journal exceeds configured record limit");
    }

    Manifest manifest;
    try {
        manifest = parseManifest(entry.value);
        validateManifestStructure(manifest);
    } catch (const std::exception& error) {
        throw std::runtime_error(
            "recovery-set activation record is invalid: " +
            std::string(error.what()));
    }
    if (active_manifest_) {
        const auto& previous = *active_manifest_;
        if (previous.activation_epoch == std::numeric_limits<uint64_t>::max() ||
            manifest.activation_epoch != previous.activation_epoch + 1 ||
            manifest.snapshot_index <= previous.snapshot_index ||
            manifest.snapshot_term < previous.snapshot_term) {
            throw std::runtime_error(
                "recovery-set activation history has a non-monotonic boundary");
        }
    } else if (manifest.activation_epoch != 1) {
        throw std::runtime_error(
            "recovery-set activation history does not start at epoch 1");
    }

    active_manifest_ = std::move(manifest);
    last_replayed_sequence_ = entry.sequence;
    ++recovered_record_count_;
}

void RecoverySetActivationJournal::validateManifestStructure(
    const Manifest& manifest) const {
    if (manifest.raft_group_id != config_.expected_raft_group_id ||
        manifest.database_generation !=
            config_.expected_database_generation) {
        throw std::invalid_argument(
            "recovery-set manifest identity does not match journal configuration");
    }
    if (manifest.activation_epoch == 0 || manifest.snapshot_index == 0 ||
        manifest.snapshot_term == 0) {
        throw std::invalid_argument(
            "recovery-set activation epoch, snapshot index, and term must be positive");
    }
    if (manifest.database_applied_index != manifest.snapshot_index ||
        manifest.database_applied_term != manifest.snapshot_term ||
        !validSha256(manifest.database_command_digest)) {
        throw std::invalid_argument(
            "recovery-set DB watermark must match the Raft boundary and carry a SHA-256 command digest");
    }
    if (manifest.artifacts.size() != 4) {
        throw std::invalid_argument(
            "recovery-set manifest must contain exactly four required artifacts");
    }

    std::set<ArtifactRole> roles;
    std::vector<fs::path> paths;
    for (const auto& artifact : manifest.artifacts) {
        (void)roleName(artifact.role);
        if (!roles.insert(artifact.role).second) {
            throw std::invalid_argument(
                "recovery-set manifest contains a duplicate artifact role");
        }
        if (!validSha256(artifact.sha256)) {
            throw std::invalid_argument(
                "recovery-set artifact SHA-256 must be 64 lowercase hex characters");
        }
        const fs::path relative_path(artifact.relative_path);
        for (const auto& existing_path : paths) {
            if (isPathPrefix(existing_path, relative_path) ||
                isPathPrefix(relative_path, existing_path)) {
                throw std::invalid_argument(
                    "recovery-set manifest has duplicate or overlapping artifact paths");
            }
        }
        (void)resolveArtifactPath(artifact.relative_path);
        paths.push_back(relative_path);
    }
    if (roles.size() != 4) {
        throw std::invalid_argument(
            "recovery-set manifest omits a required artifact role");
    }
}

void RecoverySetActivationJournal::verifyManifestArtifacts(
    const Manifest& manifest) const {
    for (const auto& artifact : manifest.artifacts) {
        try {
            const auto path = resolveArtifactPath(artifact.relative_path);
            const auto actual_digest = digestArtifactPath(path);
            if (actual_digest == artifact.sha256) {
                continue;
            }
            throw std::runtime_error(
                "recovery-set artifact digest mismatch for role " +
                roleName(artifact.role));
        } catch (const std::exception& error) {
            throw std::runtime_error(
                "recovery-set artifact validation failed for role " +
                roleName(artifact.role) + ": " + error.what());
        }
    }
}

std::string RecoverySetActivationJournal::digestArtifactPath(
    const fs::path& path) const {
    rejectPathLinks(artifact_root_, path);
    std::error_code error;
    const auto status = fs::status(path, error);
    if (error) {
        throw std::runtime_error("cannot inspect recovery-set artifact '" +
                                 path.string() + "': " + error.message());
    }
    if (fs::is_regular_file(status)) {
        return hashFile(path);
    }
    if (fs::is_directory(status)) {
        return hashDirectory(path);
    }
    throw std::invalid_argument(
        "recovery-set artifact must be a regular file or directory: " +
        path.string());
}

fs::path RecoverySetActivationJournal::resolveArtifactPath(
    std::string_view relative_path) const {
    if (relative_path.empty() || relative_path.find('\\') != std::string_view::npos ||
        relative_path.find(':') != std::string_view::npos) {
        throw std::invalid_argument(
            "recovery-set artifact path must be a non-empty canonical relative path");
    }
    const fs::path relative{std::string(relative_path)};
    if (relative.is_absolute() || relative.has_root_name() ||
        relative.has_root_directory() ||
        relative.lexically_normal().generic_string() != relative_path) {
        throw std::invalid_argument(
            "recovery-set artifact path must be canonical and relative");
    }
    for (const auto& component : relative) {
        if (component == "." || component == "..") {
            throw std::invalid_argument(
                "recovery-set artifact path cannot contain dot components");
        }
    }

    auto candidate = artifact_root_;
    for (const auto& component : relative) {
        candidate /= component;
    }
    if (isPathPrefix(journal_directory_, candidate) ||
        isPathPrefix(candidate, journal_directory_)) {
        throw std::invalid_argument(
            "recovery-set artifact cannot overlap the activation journal");
    }
    return candidate;
}

}  // namespace themis::sharding
