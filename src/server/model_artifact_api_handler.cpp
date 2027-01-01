/**
 * @file model_artifact_api_handler.cpp
 * @brief Authenticated HTTP access to tenant-scoped Analytics artifacts and run metadata.
 */
#include "server/model_artifact_api_handler.h"
#include "api/tracing_middleware.h"
#include "training/training_interfaces.h"
#include "utils/logger.h"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>

#include <nlohmann/json.hpp>

namespace themis::server {
namespace {

constexpr std::string_view kCollectionPath{"/api/v1/ml/artifacts"};
constexpr std::string_view kTrainingRunCollectionPath{
    "/api/v1/ml/artifacts/training-runs"};
constexpr std::string_view kItemPathPrefix{"/api/v1/ml/artifacts/"};
constexpr std::string_view kReadScope{"analytics:artifacts:read"};
constexpr std::string_view kWriteScope{"analytics:artifacts:write"};
constexpr std::string_view kPurgeScope{"analytics:artifacts:purge"};
constexpr std::size_t kMaxCursorBytes = 16 * 1024;
constexpr std::size_t kMaxAliasRequestBytes = 16 * 1024;

using json = nlohmann::json;

std::string_view pathOnly(std::string_view target) noexcept {
    const auto query_pos = target.find('?');
    return target.substr(0, query_pos);
}

bool isPathSegment(std::string_view value) noexcept {
    if (value.empty() || value.size() > 1024 || value == "." || value == "..") {
        return false;
    }
    return std::all_of(value.begin(), value.end(), [](unsigned char ch) {
        return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
               (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' ||
               ch == '.' || ch == '~';
    });
}

std::optional<themisdb::analytics::ModelArtifactIdentity> parseIdentity(
    std::string_view path) {
    if (path.size() <= kItemPathPrefix.size() ||
        path.substr(0, kItemPathPrefix.size()) != kItemPathPrefix) {
        return std::nullopt;
    }

    path.remove_prefix(kItemPathPrefix.size());
    const auto first_slash = path.find('/');
    if (first_slash == std::string_view::npos) {
        return std::nullopt;
    }
    const auto second_slash = path.find('/', first_slash + 1);
    if (second_slash == std::string_view::npos ||
        path.find('/', second_slash + 1) != std::string_view::npos) {
        return std::nullopt;
    }

    const auto kind = path.substr(0, first_slash);
    const auto model = path.substr(first_slash + 1, second_slash - first_slash - 1);
    const auto version = path.substr(second_slash + 1);
    if (!isPathSegment(kind) || !isPathSegment(model) || !isPathSegment(version)) {
        return std::nullopt;
    }

    return themisdb::analytics::ModelArtifactIdentity{
        {}, std::string(kind), std::string(model), std::string(version)};
}

bool isAliasRoute(std::string_view path) noexcept {
    if (path.size() <= kItemPathPrefix.size() ||
        path.substr(0, kItemPathPrefix.size()) != kItemPathPrefix) {
        return false;
    }

    path.remove_prefix(kItemPathPrefix.size());
    const auto kind_end = path.find('/');
    const auto model_end = kind_end == std::string_view::npos
        ? std::string_view::npos
        : path.find('/', kind_end + 1);
    const auto alias_marker_end = model_end == std::string_view::npos
        ? std::string_view::npos
        : path.find('/', model_end + 1);
    if (kind_end == std::string_view::npos ||
        model_end == std::string_view::npos ||
        alias_marker_end == std::string_view::npos ||
        path.find('/', alias_marker_end + 1) != std::string_view::npos) {
        return false;
    }
    return path.substr(model_end + 1, alias_marker_end - model_end - 1) == "aliases";
}

std::optional<themisdb::analytics::ModelArtifactAliasIdentity> parseAliasIdentity(
    std::string_view path) {
    if (!isAliasRoute(path)) {
        return std::nullopt;
    }

    path.remove_prefix(kItemPathPrefix.size());
    const auto kind_end = path.find('/');
    const auto model_end = path.find('/', kind_end + 1);
    const auto alias_marker_end = path.find('/', model_end + 1);
    const auto kind = path.substr(0, kind_end);
    const auto model = path.substr(kind_end + 1, model_end - kind_end - 1);
    const auto alias = path.substr(alias_marker_end + 1);
    if (!isPathSegment(kind) || !isPathSegment(model) || !isPathSegment(alias)) {
        return std::nullopt;
    }

    return themisdb::analytics::ModelArtifactAliasIdentity{
        {}, std::string(kind), std::string(model), std::string(alias)};
}

bool isPurgeRoute(std::string_view path) noexcept {
    constexpr std::string_view kPurgeSuffix{"/purge"};
    return path.size() > kPurgeSuffix.size() &&
           path.compare(path.size() - kPurgeSuffix.size(),
                        kPurgeSuffix.size(), kPurgeSuffix) == 0;
}

std::optional<themisdb::analytics::ModelArtifactIdentity> parsePurgeIdentity(
    std::string_view path) {
    constexpr std::string_view kPurgeSuffix{"/purge"};
    if (!isPurgeRoute(path)) {
        return std::nullopt;
    }
    path.remove_suffix(kPurgeSuffix.size());
    return parseIdentity(path);
}

bool isJsonContentType(std::string_view content_type) {
    const auto semicolon = content_type.find(';');
    auto media_type = content_type.substr(0, semicolon);
    while (!media_type.empty() &&
           std::isspace(static_cast<unsigned char>(media_type.front()))) {
        media_type.remove_prefix(1);
    }
    while (!media_type.empty() &&
           std::isspace(static_cast<unsigned char>(media_type.back()))) {
        media_type.remove_suffix(1);
    }
    return boost::beast::iequals(media_type, "application/json");
}

int hexDigit(char ch) noexcept {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

std::optional<std::string> decodeQueryComponent(std::string_view input) {
    std::string decoded;
    decoded.reserve(input.size());
    for (std::size_t i = 0; i < input.size(); ++i) {
        if (input[i] == '%') {
            if (input.size() - i < 3) return std::nullopt;
            const int high = hexDigit(input[i + 1]);
            const int low = hexDigit(input[i + 2]);
            if (high < 0 || low < 0) return std::nullopt;
            decoded.push_back(static_cast<char>((high << 4) | low));
            i += 2;
        } else {
            decoded.push_back(input[i] == '+' ? ' ' : input[i]);
        }
    }
    return decoded;
}

std::optional<std::map<std::string, std::string>> parseQuery(
    std::string_view target) {
    const auto query_pos = target.find('?');
    if (query_pos == std::string_view::npos) {
        return std::map<std::string, std::string>{};
    }

    std::map<std::string, std::string> parameters;
    auto query = target.substr(query_pos + 1);
    while (!query.empty()) {
        const auto ampersand = query.find('&');
        const auto pair = query.substr(0, ampersand);
        const auto equals = pair.find('=');
        if (equals == std::string_view::npos || equals == 0) {
            return std::nullopt;
        }

        auto key = decodeQueryComponent(pair.substr(0, equals));
        auto value = decodeQueryComponent(pair.substr(equals + 1));
        if (!key || key->empty() || !value ||
            !parameters.emplace(std::move(*key), std::move(*value)).second) {
            return std::nullopt;
        }
        if (ampersand == std::string_view::npos) {
            break;
        }
        query.remove_prefix(ampersand + 1);
        if (query.empty()) {
            return std::nullopt;
        }
    }
    return parameters;
}

bool isOctetStream(std::string_view content_type) {
    const auto semicolon = content_type.find(';');
    auto media_type = content_type.substr(0, semicolon);
    while (!media_type.empty() &&
           std::isspace(static_cast<unsigned char>(media_type.front()))) {
        media_type.remove_prefix(1);
    }
    while (!media_type.empty() &&
           std::isspace(static_cast<unsigned char>(media_type.back()))) {
        media_type.remove_suffix(1);
    }
    return boost::beast::iequals(media_type, "application/octet-stream");
}

http::status readStatusToHttp(
    themisdb::analytics::ModelArtifactStore::ReadStatus status) noexcept {
    using ReadStatus = themisdb::analytics::ModelArtifactStore::ReadStatus;
    switch (status) {
        case ReadStatus::NotFound: return http::status::not_found;
        case ReadStatus::Tombstoned: return http::status::gone;
        case ReadStatus::TooLarge: return http::status::payload_too_large;
        case ReadStatus::InvalidInput: return http::status::bad_request;
        case ReadStatus::Corrupt: return http::status::internal_server_error;
        case ReadStatus::StorageError: return http::status::service_unavailable;
        case ReadStatus::Found: break;
    }
    return http::status::internal_server_error;
}

http::status aliasReadStatusToHttp(
    themisdb::analytics::ModelArtifactStore::AliasReadStatus status) noexcept {
    using AliasReadStatus = themisdb::analytics::ModelArtifactStore::AliasReadStatus;
    switch (status) {
        case AliasReadStatus::NotFound:
        case AliasReadStatus::TargetNotFound: return http::status::not_found;
        case AliasReadStatus::TargetTombstoned: return http::status::gone;
        case AliasReadStatus::TargetIncompatible:
            return http::status::unprocessable_entity;
        case AliasReadStatus::TooLarge: return http::status::payload_too_large;
        case AliasReadStatus::InvalidInput: return http::status::bad_request;
        case AliasReadStatus::Corrupt: return http::status::internal_server_error;
        case AliasReadStatus::StorageError: return http::status::service_unavailable;
        case AliasReadStatus::Found: break;
    }
    return http::status::internal_server_error;
}

std::optional<std::string_view> trainingRunStatusName(
    themis::training::JobStatus status) noexcept {
    using themis::training::JobStatus;
    switch (status) {
        case JobStatus::Queued: return "QUEUED";
        case JobStatus::Running: return "RUNNING";
        case JobStatus::Completed: return "COMPLETED";
        case JobStatus::Failed: return "FAILED";
        case JobStatus::Cancelled: return "CANCELLED";
    }
    return std::nullopt;
}

std::optional<themis::training::JobStatus> trainingRunStatusFromName(
    std::string_view status) noexcept {
    using themis::training::JobStatus;
    if (status == "QUEUED") return JobStatus::Queued;
    if (status == "RUNNING") return JobStatus::Running;
    if (status == "COMPLETED") return JobStatus::Completed;
    if (status == "FAILED") return JobStatus::Failed;
    if (status == "CANCELLED") return JobStatus::Cancelled;
    return std::nullopt;
}

} // namespace

ModelArtifactApiHandler::ModelArtifactApiHandler(
    std::shared_ptr<themis::RocksDBWrapper> storage,
    std::shared_ptr<::themis::AuthMiddleware> auth,
    uint64_t max_payload_bytes,
    std::size_t max_page_size,
    int64_t purge_min_retention_ms,
    std::shared_ptr<::themis::utils::AuditLogger> audit_logger,
    bool verify_dataset_snapshots)
    : auth_(std::move(auth))
    , audit_logger_(std::move(audit_logger))
    , store_(std::move(storage), max_payload_bytes, max_page_size)
    , max_payload_bytes_(max_payload_bytes)
    , max_page_size_(max_page_size)
    , purge_min_retention_ms_(purge_min_retention_ms)
    , verify_dataset_snapshots_(verify_dataset_snapshots) {
    if (purge_min_retention_ms_ <= 0) {
        throw std::invalid_argument(
            "purge_min_retention_ms must be a positive integer");
    }
    const auto reconciliation = store_.reconcile();
    if (reconciliation.status ==
            themisdb::analytics::ModelArtifactStore::ReconciliationStatus::Corrupt) {
        throw std::runtime_error(
            "Analytics model artifact reconciliation rejected corrupt lifecycle state");
    }
    if (reconciliation.status ==
            themisdb::analytics::ModelArtifactStore::ReconciliationStatus::StorageError) {
        throw std::runtime_error(
            "Analytics model artifact reconciliation could not read durable lifecycle state");
    }
}

http::response<http::string_body> ModelArtifactApiHandler::handle(
    const http::request<http::string_body>& req) {
    const auto target = std::string_view(req.target().data(), req.target().size());
    const auto path = pathOnly(target);
    const bool is_collection = path == kCollectionPath;
    const bool is_training_run_collection = path == kTrainingRunCollectionPath;
    const bool is_training_run_transition =
        path.size() > kTrainingRunCollectionPath.size() + 1 &&
        path.substr(0, kTrainingRunCollectionPath.size()) ==
            kTrainingRunCollectionPath &&
        path[kTrainingRunCollectionPath.size()] == '/';
    const bool is_alias = isAliasRoute(path);
    const bool is_purge = isPurgeRoute(path);
    const bool is_training_run_create =
        is_training_run_collection && req.method() == http::verb::post;
    const bool is_item = !is_purge && !is_alias && !is_training_run_collection &&
                         !is_training_run_transition && path.size() > kItemPathPrefix.size() &&
                         path.substr(0, kItemPathPrefix.size()) == kItemPathPrefix;
    if (!is_collection && !is_training_run_collection && !is_training_run_transition &&
        !is_item && !is_alias && !is_purge) {
        return makeErrorResponse(http::status::not_found, "Artifact route not found", req);
    }

    const bool is_list =
        (is_collection || is_training_run_collection) && req.method() == http::verb::get;
    const bool is_read = (is_item || is_alias) && req.method() == http::verb::get;
    const bool is_write =
        (is_item && (req.method() == http::verb::put || req.method() == http::verb::delete_)) ||
        (is_alias && req.method() == http::verb::put) ||
        (is_purge && (req.method() == http::verb::post ||
                      req.method() == http::verb::delete_)) ||
        (is_training_run_transition && req.method() == http::verb::patch) ||
        is_training_run_create;
    if (!is_list && !is_read && !is_write) {
        return makeErrorResponse(http::status::method_not_allowed,
            "Method is not supported for this artifact route", req);
    }

    std::string tenant_id;
    std::string actor_id;
    http::response<http::string_body> auth_error;
    const auto required_scope =
        is_purge ? kPurgeScope :
        (is_list || is_read) ? kReadScope :
        kWriteScope;
    if (!resolveTenant(req, required_scope, tenant_id, actor_id, auth_error)) {
        return auth_error;
    }

    if (is_training_run_transition) {
        if (target.find('?') != std::string_view::npos) {
            return makeErrorResponse(http::status::bad_request,
                "Training-run transitions do not accept query parameters", req);
        }
        const auto run_id = std::string(path.substr(
            kTrainingRunCollectionPath.size() + 1));
        if (!isPathSegment(run_id)) {
            return makeErrorResponse(http::status::bad_request,
                "Training-run path must contain one non-empty URL-unreserved run ID", req);
        }
        if (req.body().size() > kMaxAliasRequestBytes) {
            return makeErrorResponse(http::status::payload_too_large,
                "Training-run transition exceeds the configured maximum", req);
        }
        const auto content_type = req[http::field::content_type];
        if (!isJsonContentType(
                std::string_view(content_type.data(), content_type.size()))) {
            return makeErrorResponse(http::status::unsupported_media_type,
                "Content-Type must be application/json", req);
        }
        const auto document = json::parse(req.body(), nullptr, false);
        if (document.is_discarded() || !document.is_object() ||
            document.size() != 2 || !document.contains("expected_status") ||
            !document.contains("status") ||
            !document["expected_status"].is_string() ||
            !document["status"].is_string()) {
            return makeErrorResponse(http::status::bad_request,
                "Transition body requires expected_status and status", req);
        }
        const auto expected_status_name =
            document["expected_status"].get<std::string>();
        const auto desired_status_name =
            document["status"].get<std::string>();
        const auto expected_status =
            trainingRunStatusFromName(expected_status_name);
        const auto desired_status =
            trainingRunStatusFromName(desired_status_name);
        if (!expected_status || !desired_status) {
            return makeErrorResponse(http::status::bad_request,
                "Training-run status is not recognized", req);
        }

        const themisdb::analytics::TrainingRunIdentity identity{
            tenant_id, run_id};
        const auto status = store_.transitionTrainingRun(
            identity, *expected_status, *desired_status);
        using TransitionStatus =
            themisdb::analytics::ModelArtifactStore::TrainingRunTransitionStatus;
        switch (status) {
            case TransitionStatus::Updated:
                auditLifecycleEvent(
                    ::themis::utils::SecurityEventType::DATA_WRITE,
                    actor_id, "ml/artifacts/training-runs/" + run_id,
                    json{{"operation", "training_run_transition"},
                         {"tenant_id", tenant_id},
                         {"outcome", "updated"},
                         {"run_id", run_id},
                         {"from_status", expected_status_name},
                         {"to_status", desired_status_name}});
                return makeResponse(http::status::ok,
                    json{{"run_id", run_id},
                         {"status", desired_status_name}}.dump(), req);
            case TransitionStatus::Conflict:
                return makeErrorResponse(http::status::conflict,
                    "Expected training-run status no longer matches current state", req);
            case TransitionStatus::InvalidTransition:
                return makeErrorResponse(http::status::conflict,
                    "Requested training-run transition is not permitted", req);
            case TransitionStatus::NotFound:
                return makeErrorResponse(http::status::not_found,
                    "Training run not found", req);
            case TransitionStatus::InvalidInput:
                return makeErrorResponse(http::status::bad_request,
                    "Invalid training-run transition", req);
            case TransitionStatus::Corrupt:
                return makeErrorResponse(http::status::internal_server_error,
                    "Training-run record failed integrity validation", req);
            case TransitionStatus::StorageError:
                return makeErrorResponse(http::status::service_unavailable,
                    "Training-run storage is unavailable", req);
        }
    }

    if (is_training_run_create) {
        if (target.find('?') != std::string_view::npos) {
            return makeErrorResponse(http::status::bad_request,
                "Training-run creation does not accept query parameters", req);
        }
        if (req.body().size() > kMaxAliasRequestBytes) {
            return makeErrorResponse(http::status::payload_too_large,
                "Training-run creation request exceeds the configured maximum", req);
        }
        const auto content_type = req[http::field::content_type];
        if (!isJsonContentType(
                std::string_view(content_type.data(), content_type.size()))) {
            return makeErrorResponse(http::status::unsupported_media_type,
                "Content-Type must be application/json", req);
        }
        const auto document = json::parse(req.body(), nullptr, false);
        if (document.is_discarded() || !document.is_object() ||
            document.size() != 3 ||
            !document.contains("run_id") ||
            !document.contains("dataset_collection") ||
            !document.contains("dataset_revision_ref") ||
            !document["run_id"].is_string() ||
            !document["dataset_collection"].is_string() ||
            !document["dataset_revision_ref"].is_string()) {
            return makeErrorResponse(http::status::bad_request,
                "Creation body requires run_id, dataset_collection, and dataset_revision_ref", req);
        }
        const auto run_id =
            document["run_id"].get<std::string>();
        const auto collection =
            document["dataset_collection"].get<std::string>();
        const auto revision =
            document["dataset_revision_ref"].get<std::string>();

        const themisdb::analytics::TrainingRunIdentity identity{
            tenant_id, run_id};
        const themisdb::analytics::InternalDatasetRevisionRef dataset{
            collection, revision};
        std::optional<themisdb::analytics::ModelArtifactStore::DatasetSnapshot>
            captured_snapshot;
        if (verify_dataset_snapshots_) {
            auto snapshot_result = store_.captureDatasetSnapshot(
                tenant_id, collection);
            using SnapshotStatus =
                themisdb::analytics::ModelArtifactStore::DatasetSnapshotStatus;
            switch (snapshot_result.status) {
                case SnapshotStatus::Captured:
                    captured_snapshot = std::move(snapshot_result.snapshot);
                    break;
                case SnapshotStatus::NotFound:
                    return makeErrorResponse(http::status::not_found,
                        "Training dataset collection is empty or does not exist", req);
                case SnapshotStatus::TooLarge:
                    return makeErrorResponse(http::status::payload_too_large,
                        "Training dataset snapshot exceeds configured limits", req);
                case SnapshotStatus::InvalidInput:
                    return makeErrorResponse(http::status::bad_request,
                        "Invalid tenant-scoped dataset collection", req);
                case SnapshotStatus::Corrupt:
                    return makeErrorResponse(http::status::internal_server_error,
                        "Training dataset snapshot contains corrupt records", req);
                case SnapshotStatus::StorageError:
                    return makeErrorResponse(http::status::service_unavailable,
                        "Unable to capture training dataset snapshot", req);
            }
            if (!captured_snapshot) {
                return makeErrorResponse(http::status::internal_server_error,
                    "Training dataset snapshot did not contain captured metadata", req);
            }
        }
        const auto status = captured_snapshot
            ? store_.createTrainingRun(identity, dataset, *captured_snapshot)
            : store_.createTrainingRun(identity, dataset);
        using CreateStatus =
            themisdb::analytics::ModelArtifactStore::TrainingRunCreateStatus;
        switch (status) {
            case CreateStatus::Created:
                auditLifecycleEvent(
                    ::themis::utils::SecurityEventType::DATA_WRITE,
                    actor_id, "ml/artifacts/training-runs/" + run_id,
                    json{{"operation", "training_run_create"},
                         {"tenant_id", tenant_id},
                         {"outcome", "created"},
                         {"run_id", run_id},
                         {"dataset_collection", collection},
                         {"dataset_revision_ref", revision},
                         {"dataset_revision_verified",
                          captured_snapshot.has_value()},
                         {"dataset_snapshot_materialized",
                          captured_snapshot.has_value()},
                         {"dataset_snapshot_sequence",
                          captured_snapshot
                              ? json(captured_snapshot->rocksdb_sequence)
                              : json(nullptr)},
                         {"dataset_snapshot_record_count",
                          captured_snapshot
                              ? json(captured_snapshot->record_count)
                              : json(nullptr)},
                         {"dataset_snapshot_encoded_bytes",
                          captured_snapshot
                              ? json(captured_snapshot->encoded_bytes)
                              : json(nullptr)},
                         {"dataset_snapshot_sha256",
                          captured_snapshot
                              ? json(captured_snapshot->sha256)
                              : json(nullptr)}});
                return makeResponse(http::status::created,
                    json{{"run_id", run_id},
                         {"dataset_revision_verified",
                          captured_snapshot.has_value()},
                         {"dataset_snapshot_materialized",
                          captured_snapshot.has_value()},
                         {"dataset_snapshot_sequence",
                          captured_snapshot
                              ? json(captured_snapshot->rocksdb_sequence)
                              : json(nullptr)},
                         {"dataset_snapshot_record_count",
                          captured_snapshot
                              ? json(captured_snapshot->record_count)
                              : json(nullptr)},
                         {"dataset_snapshot_encoded_bytes",
                          captured_snapshot
                              ? json(captured_snapshot->encoded_bytes)
                              : json(nullptr)},
                         {"dataset_snapshot_sha256",
                          captured_snapshot
                              ? json(captured_snapshot->sha256)
                              : json(nullptr)},
                         {"status", "QUEUED"}}.dump(), req);
            case CreateStatus::Unchanged:
                {
                    const auto existing = store_.getTrainingRun(identity);
                    if (existing.status !=
                            themisdb::analytics::ModelArtifactStore::TrainingRunReadStatus::Found ||
                        !existing.run) {
                        return makeErrorResponse(http::status::service_unavailable,
                            "Unable to read existing training run", req);
                    }
                    const auto existing_status = trainingRunStatusName(existing.run->status);
                    if (!existing_status) {
                        return makeErrorResponse(http::status::internal_server_error,
                            "Training run contains an unsupported status", req);
                    }
                    return makeResponse(http::status::ok,
                        json{{"run_id", run_id},
                             {"unchanged", true},
                             {"dataset_revision_verified",
                              existing.run->dataset_revision_verified},
                             {"dataset_snapshot_materialized",
                              existing.run->dataset_revision_verified},
                             {"dataset_snapshot_sequence",
                              existing.run->dataset_revision_verified
                                  ? json(existing.run->dataset_snapshot_sequence)
                                  : json(nullptr)},
                             {"dataset_snapshot_record_count",
                              existing.run->dataset_revision_verified
                                  ? json(existing.run->dataset_snapshot_record_count)
                                  : json(nullptr)},
                             {"dataset_snapshot_encoded_bytes",
                              existing.run->dataset_revision_verified
                                  ? json(existing.run->dataset_snapshot_encoded_bytes)
                                  : json(nullptr)},
                             {"dataset_snapshot_sha256",
                              existing.run->dataset_revision_verified
                                  ? json(existing.run->dataset_snapshot_sha256)
                                  : json(nullptr)},
                             {"status", std::string(*existing_status)}}.dump(), req);
                }
            case CreateStatus::Conflict:
                return makeErrorResponse(http::status::conflict,
                    "Run ID is already associated with a different dataset revision", req);
            case CreateStatus::InvalidInput:
                return makeErrorResponse(http::status::bad_request,
                    "Invalid training-run identity or dataset reference", req);
            case CreateStatus::Corrupt:
                return makeErrorResponse(http::status::internal_server_error,
                    "Existing training-run record failed integrity validation", req);
            case CreateStatus::StorageError:
                return makeErrorResponse(http::status::service_unavailable,
                    "Artifact storage is unavailable", req);
        }
    }

    if (is_list) {
        const auto query = parseQuery(target);
        if (!query) {
            return makeErrorResponse(http::status::bad_request, "Malformed query parameters", req);
        }
        for (const auto& [key, value] : *query) {
            (void)value;
            if (key != "page_size" && key != "cursor") {
                return makeErrorResponse(http::status::bad_request,
                    "Only page_size and cursor query parameters are supported", req);
            }
        }

        std::size_t page_size = max_page_size_;
        if (const auto size_it = query->find("page_size"); size_it != query->end()) {
            std::size_t parsed_size = 0;
            const auto* begin = size_it->second.data();
            const auto* end = begin + size_it->second.size();
            const auto [parsed_end, error] = std::from_chars(begin, end, parsed_size);
            if (error != std::errc{} || parsed_end != end || parsed_size == 0 ||
                parsed_size > max_page_size_) {
                return makeErrorResponse(http::status::bad_request,
                    "page_size must be between 1 and the configured maximum", req);
            }
            page_size = parsed_size;
        }

        std::string cursor;
        if (const auto cursor_it = query->find("cursor"); cursor_it != query->end()) {
            if (cursor_it->second.size() > kMaxCursorBytes) {
                return makeErrorResponse(http::status::bad_request, "cursor is too long", req);
            }
            cursor = cursor_it->second;
        }

        if (is_training_run_collection) {
            auto page = store_.listTrainingRuns(tenant_id, page_size, cursor);
            using ListStatus = themisdb::analytics::ModelArtifactStore::TrainingRunListStatus;
            if (page.status != ListStatus::Ok) {
                const auto status = page.status == ListStatus::InvalidInput
                    ? http::status::bad_request
                    : page.status == ListStatus::Corrupt
                        ? http::status::internal_server_error
                        : http::status::service_unavailable;
                return makeErrorResponse(status, "Unable to list training runs", req);
            }

            json runs = json::array();
            for (const auto& run : page.runs) {
                const auto status = trainingRunStatusName(run.status);
                if (!status) {
                    return makeErrorResponse(http::status::internal_server_error,
                        "Training run contains an unsupported status", req);
                }
                runs.push_back({
                    {"run_id", run.identity.run_id},
                    {"dataset_collection", run.dataset.collection},
                    {"dataset_revision_ref", run.dataset.revision},
                    {"dataset_revision_verified", run.dataset_revision_verified},
                    {"dataset_snapshot_materialized",
                     run.dataset_revision_verified},
                    {"dataset_snapshot_sequence",
                     run.dataset_revision_verified
                         ? json(run.dataset_snapshot_sequence)
                         : json(nullptr)},
                    {"dataset_snapshot_record_count",
                     run.dataset_revision_verified
                         ? json(run.dataset_snapshot_record_count)
                         : json(nullptr)},
                    {"dataset_snapshot_encoded_bytes",
                     run.dataset_revision_verified
                         ? json(run.dataset_snapshot_encoded_bytes)
                         : json(nullptr)},
                    {"dataset_snapshot_sha256",
                     run.dataset_revision_verified
                         ? json(run.dataset_snapshot_sha256)
                         : json(nullptr)},
                    {"status", std::string(*status)},
                    {"created_at_unix_ms", run.created_at_unix_ms},
                    {"updated_at_unix_ms", run.updated_at_unix_ms},
                    {"output_artifact",
                     run.output_artifact
                         ? json{{"artifact_kind",
                                 run.output_artifact->artifact_kind},
                                {"model_id", run.output_artifact->model_id},
                                {"version", run.output_artifact->version},
                                {"sha256", run.output_artifact_sha256}}
                         : json(nullptr)},
                    {"execution_error",
                     run.execution_error.empty()
                         ? json(nullptr)
                         : json(run.execution_error)}
                });
            }
            return makeResponse(http::status::ok,
                json{{"runs", std::move(runs)},
                     {"next_cursor", page.next_cursor}}.dump(), req);
        }

        auto page = store_.listPage(tenant_id, page_size, cursor);
        if (page.status != themisdb::analytics::ModelArtifactStore::ListStatus::Ok) {
            const auto status = page.status ==
                    themisdb::analytics::ModelArtifactStore::ListStatus::InvalidInput
                ? http::status::bad_request
                : page.status == themisdb::analytics::ModelArtifactStore::ListStatus::Corrupt
                    ? http::status::internal_server_error
                    : http::status::service_unavailable;
            return makeErrorResponse(status, "Unable to list model artifacts", req);
        }

        json artifacts = json::array();
        for (const auto& artifact : page.artifacts) {
            artifacts.push_back({
                {"artifact_kind", artifact.identity.artifact_kind},
                {"model_id", artifact.identity.model_id},
                {"version", artifact.identity.version},
                {"payload_size", artifact.payload_size},
                {"sha256", artifact.sha256},
                {"tombstoned", artifact.tombstoned}
            });
        }
        return makeResponse(http::status::ok,
            json{{"artifacts", std::move(artifacts)},
                 {"next_cursor", page.next_cursor}}.dump(), req);
    }

    if (is_alias) {
        if (target.find('?') != std::string_view::npos) {
            return makeErrorResponse(http::status::bad_request,
                "Alias routes do not accept query parameters", req);
        }
        auto alias_identity = parseAliasIdentity(path);
        if (!alias_identity) {
            return makeErrorResponse(http::status::bad_request,
                "Alias path must contain valid kind, model_id, and alias segments", req);
        }
        alias_identity->tenant_id = tenant_id;

        if (req.method() == http::verb::get) {
            const auto result = store_.getAlias(*alias_identity, max_payload_bytes_);
            if (result.status !=
                    themisdb::analytics::ModelArtifactStore::AliasReadStatus::Found ||
                !result.artifact) {
                return makeErrorResponse(aliasReadStatusToHttp(result.status),
                    "Unable to resolve model artifact alias", req);
            }

            std::string body(result.artifact->payload.begin(), result.artifact->payload.end());
            auto response = makeResponse(http::status::ok, body, req);
            response.set(http::field::content_type, "application/octet-stream");
            response.set(http::field::etag,
                "\"sha256:" + result.artifact->sha256 + "\"");
            response.set("X-Themis-Artifact-Version", result.artifact->identity.version);
            return response;
        }

        if (req.body().size() > kMaxAliasRequestBytes) {
            return makeErrorResponse(http::status::payload_too_large,
                "Alias promotion request exceeds the configured maximum", req);
        }
        const auto content_type = req[http::field::content_type];
        if (!isJsonContentType(
                std::string_view(content_type.data(), content_type.size()))) {
            return makeErrorResponse(http::status::unsupported_media_type,
                "Content-Type must be application/json", req);
        }

        const auto document = json::parse(req.body(), nullptr, false);
        if (document.is_discarded() || !document.is_object() ||
            document.size() != 2 || !document.contains("version") ||
            !document.contains("expected_version") ||
            !document["version"].is_string() ||
            !(document["expected_version"].is_string() ||
              document["expected_version"].is_null())) {
            return makeErrorResponse(http::status::bad_request,
                "Promotion body must contain version and expected_version", req);
        }

        const auto version = document["version"].get<std::string>();
        if (!isPathSegment(version)) {
            return makeErrorResponse(http::status::bad_request,
                "version must be a non-empty URL-unreserved identifier", req);
        }
        std::optional<std::string> expected_version;
        if (document["expected_version"].is_string()) {
            expected_version = document["expected_version"].get<std::string>();
            if (!isPathSegment(*expected_version)) {
                return makeErrorResponse(http::status::bad_request,
                    "expected_version must be null or a URL-unreserved identifier", req);
            }
        }

        using AliasPromoteStatus = themisdb::analytics::ModelArtifactStore::AliasPromoteStatus;
        const auto status = store_.promoteAlias(
            *alias_identity, version, std::move(expected_version));
        switch (status) {
            case AliasPromoteStatus::Promoted:
                auditLifecycleEvent(
                    ::themis::utils::SecurityEventType::DATA_WRITE,
                    actor_id,
                    "ml/artifacts/" + alias_identity->artifact_kind + "/" +
                        alias_identity->model_id + "/aliases/" +
                        alias_identity->alias,
                    json{{"operation", "artifact_alias_promote"},
                         {"tenant_id", tenant_id},
                         {"outcome", "promoted"},
                         {"artifact_kind", alias_identity->artifact_kind},
                         {"model_id", alias_identity->model_id},
                         {"alias", alias_identity->alias},
                         {"version", version}});
                return makeResponse(http::status::ok,
                    json{{"promoted", true}, {"version", version}}.dump(), req);
            case AliasPromoteStatus::Unchanged:
                return makeResponse(http::status::ok,
                    json{{"promoted", false}, {"unchanged", true},
                         {"version", version}}.dump(), req);
            case AliasPromoteStatus::Conflict:
                return makeErrorResponse(http::status::conflict,
                    "Alias changed or did not match expected_version", req);
            case AliasPromoteStatus::TargetNotFound:
                return makeErrorResponse(http::status::not_found,
                    "Target model artifact not found", req);
            case AliasPromoteStatus::TargetTombstoned:
                return makeErrorResponse(http::status::gone,
                    "Target model artifact is tombstoned", req);
            case AliasPromoteStatus::TargetIncompatible:
                return makeErrorResponse(http::status::unprocessable_entity,
                    "Target model artifact is not inference-ready for its kind", req);
            case AliasPromoteStatus::TooLarge:
                return makeErrorResponse(http::status::payload_too_large,
                    "Target model artifact exceeds the configured maximum", req);
            case AliasPromoteStatus::InvalidInput:
                return makeErrorResponse(http::status::bad_request,
                    "Invalid alias identity or target version", req);
            case AliasPromoteStatus::Corrupt:
                return makeErrorResponse(http::status::internal_server_error,
                    "Target model artifact or alias failed integrity validation", req);
            case AliasPromoteStatus::StorageError:
                return makeErrorResponse(http::status::service_unavailable,
                    "Artifact storage is unavailable", req);
        }
        return makeErrorResponse(http::status::internal_server_error,
            "Unhandled alias promotion status", req);
    }

    if (is_purge) {
        if (target.find('?') != std::string_view::npos) {
            return makeErrorResponse(http::status::bad_request,
                "Purge routes do not accept query parameters", req);
        }
        auto identity = parsePurgeIdentity(path);
        if (!identity) {
            return makeErrorResponse(http::status::bad_request,
                "Purge path must contain valid kind, model_id, and version segments", req);
        }
        identity->tenant_id = tenant_id;

        if (req.body().size() > kMaxAliasRequestBytes) {
            return makeErrorResponse(http::status::payload_too_large,
                "Purge request exceeds the configured maximum", req);
        }
        const auto content_type = req[http::field::content_type];
        if (!isJsonContentType(
                std::string_view(content_type.data(), content_type.size()))) {
            return makeErrorResponse(http::status::unsupported_media_type,
                "Content-Type must be application/json", req);
        }
        const auto document = json::parse(req.body(), nullptr, false);
        if (document.is_discarded() || !document.is_object() || !document.empty()) {
            return makeErrorResponse(http::status::bad_request,
                "Purge body must be an empty JSON object", req);
        }

        if (!auditLifecycleEvent(
                ::themis::utils::SecurityEventType::DATA_DELETE,
                actor_id,
                "ml/artifacts/" + identity->artifact_kind + "/" +
                    identity->model_id + "/" + identity->version,
                json{{"operation", "artifact_purge"},
                     {"tenant_id", tenant_id},
                     {"outcome", "requested"},
                     {"artifact_kind", identity->artifact_kind},
                     {"model_id", identity->model_id},
                     {"version", identity->version},
                     {"minimum_retention_ms", purge_min_retention_ms_}})) {
            return makeErrorResponse(
                http::status::service_unavailable,
                "Required purge audit persistence failed", req);
        }
        const auto status = store_.purge(
            *identity, themisdb::analytics::ModelArtifactRetentionPolicy{
                purge_min_retention_ms_});
        using PurgeStatus = themisdb::analytics::ModelArtifactStore::PurgeStatus;
        switch (status) {
            case PurgeStatus::Purged:
                return makeResponse(http::status::ok,
                    json{{"purged", true},
                         {"minimum_retention_ms", purge_min_retention_ms_}}.dump(), req);
            case PurgeStatus::AlreadyPurged:
            case PurgeStatus::NotFound:
                return makeErrorResponse(http::status::not_found,
                    "Artifact not found", req);
            case PurgeStatus::NotTombstoned:
                return makeErrorResponse(http::status::conflict,
                    "Artifact must be tombstoned before purge", req);
            case PurgeStatus::RetentionBlocked:
                return makeErrorResponse(http::status::conflict,
                    "Artifact retention interval has not elapsed or tombstone time is unknown", req);
            case PurgeStatus::AliasReferenced:
                return makeErrorResponse(http::status::conflict,
                    "Artifact is still referenced by an alias", req);
            case PurgeStatus::ServingLeaseReferenced:
                return makeErrorResponse(http::status::conflict,
                    "Artifact is still referenced by an active serving lease", req);
            case PurgeStatus::InvalidInput:
                return makeErrorResponse(http::status::bad_request,
                    "Invalid artifact purge request", req);
            case PurgeStatus::Corrupt:
                return makeErrorResponse(http::status::internal_server_error,
                    "Artifact failed integrity validation", req);
            case PurgeStatus::StorageError:
                return makeErrorResponse(http::status::service_unavailable,
                    "Artifact storage is unavailable", req);
        }
        return makeErrorResponse(http::status::internal_server_error,
            "Unhandled artifact purge status", req);
    }

    if (target.find('?') != std::string_view::npos) {
        return makeErrorResponse(http::status::bad_request,
            "Item routes do not accept query parameters", req);
    }
    auto identity = parseIdentity(path);
    if (!identity) {
        return makeErrorResponse(http::status::bad_request,
            "Artifact path must contain valid kind, model_id, and version segments", req);
    }
    identity->tenant_id = tenant_id;

    if (is_read) {
        const auto result = store_.get(*identity, max_payload_bytes_);
        if (result.status != themisdb::analytics::ModelArtifactStore::ReadStatus::Found ||
            !result.artifact) {
            return makeErrorResponse(readStatusToHttp(result.status),
                "Unable to read model artifact", req);
        }

        std::string body(result.artifact->payload.begin(), result.artifact->payload.end());
        auto response = makeResponse(
            http::status::ok, body, req);
        response.set(http::field::content_type, "application/octet-stream");
        response.set(http::field::etag,
            "\"sha256:" + result.artifact->sha256 + "\"");
        return response;
    }

    if (req.method() == http::verb::put) {
        const auto content_type = req[http::field::content_type];
        if (!isOctetStream(std::string_view(content_type.data(), content_type.size()))) {
            return makeErrorResponse(http::status::unsupported_media_type,
                "Content-Type must be application/octet-stream", req);
        }
        if (req.body().empty()) {
            return makeErrorResponse(http::status::bad_request,
                "Model artifact payload must not be empty", req);
        }
        if (req.body().size() > max_payload_bytes_) {
            return makeErrorResponse(http::status::payload_too_large,
                "Model artifact payload exceeds the configured maximum", req);
        }

        const auto status = store_.put(*identity, req.body());
        using PutStatus = themisdb::analytics::ModelArtifactStore::PutStatus;
        switch (status) {
            case PutStatus::Stored:
                auditLifecycleEvent(
                    ::themis::utils::SecurityEventType::DATA_WRITE,
                    actor_id,
                    "ml/artifacts/" + identity->artifact_kind + "/" +
                        identity->model_id + "/" + identity->version,
                    json{{"operation", "artifact_publish"},
                         {"tenant_id", tenant_id},
                         {"outcome", "stored"},
                         {"artifact_kind", identity->artifact_kind},
                         {"model_id", identity->model_id},
                         {"version", identity->version},
                         {"payload_size", req.body().size()}});
                return makeResponse(http::status::created,
                    json{{"stored", true}}.dump(), req);
            case PutStatus::Unchanged:
                return makeResponse(http::status::ok,
                    json{{"stored", false}, {"unchanged", true}}.dump(), req);
            case PutStatus::Conflict:
                return makeErrorResponse(http::status::conflict,
                    "Artifact identity already contains different or tombstoned content", req);
            case PutStatus::TooLarge:
                return makeErrorResponse(http::status::payload_too_large,
                    "Stored artifact exceeds the configured maximum", req);
            case PutStatus::UnsupportedKind:
                return makeErrorResponse(http::status::unprocessable_entity,
                    "Artifact kind must be automl or forecast", req);
            case PutStatus::IncompatiblePayload:
                return makeErrorResponse(http::status::unprocessable_entity,
                    "Model artifact payload is malformed or not inference-ready", req);
            case PutStatus::InvalidInput:
                return makeErrorResponse(http::status::bad_request,
                    "Invalid artifact identity or payload", req);
            case PutStatus::Corrupt:
                return makeErrorResponse(http::status::internal_server_error,
                    "Stored artifact failed integrity validation", req);
            case PutStatus::StorageError:
                return makeErrorResponse(http::status::service_unavailable,
                    "Artifact storage is unavailable", req);
        }
    }

    const auto status = store_.tombstone(*identity);
    using TombstoneStatus = themisdb::analytics::ModelArtifactStore::TombstoneStatus;
    switch (status) {
        case TombstoneStatus::Tombstoned:
            auditLifecycleEvent(
                ::themis::utils::SecurityEventType::DATA_DELETE,
                actor_id,
                "ml/artifacts/" + identity->artifact_kind + "/" +
                    identity->model_id + "/" + identity->version,
                json{{"operation", "artifact_tombstone"},
                     {"tenant_id", tenant_id},
                     {"outcome", "tombstoned"},
                     {"artifact_kind", identity->artifact_kind},
                     {"model_id", identity->model_id},
                     {"version", identity->version}});
            return makeResponse(http::status::ok,
                json{{"tombstoned", true}}.dump(), req);
        case TombstoneStatus::AlreadyTombstoned:
            return makeResponse(http::status::ok,
                json{{"tombstoned", true}}.dump(), req);
        case TombstoneStatus::NotFound:
            return makeErrorResponse(http::status::not_found, "Model artifact not found", req);
        case TombstoneStatus::TooLarge:
            return makeErrorResponse(http::status::payload_too_large,
                "Stored artifact exceeds the configured maximum", req);
        case TombstoneStatus::InvalidInput:
            return makeErrorResponse(http::status::bad_request, "Invalid artifact identity", req);
        case TombstoneStatus::Corrupt:
            return makeErrorResponse(http::status::internal_server_error,
                "Stored artifact failed integrity validation", req);
        case TombstoneStatus::StorageError:
            return makeErrorResponse(http::status::service_unavailable,
                "Artifact storage is unavailable", req);
    }
    return makeErrorResponse(http::status::internal_server_error,
        "Unhandled artifact storage status", req);
}

http::response<http::string_body> ModelArtifactApiHandler::makeResponse(
    http::status status,
    const std::string& body,
    const http::request<http::string_body>& req) const {
    http::response<http::string_body> response{status, req.version()};
    response.set(http::field::server, "THEMIS/0.1.0");
    response.set(http::field::content_type, "application/json");
    response.set(http::field::cache_control, "no-store");
    response.set("X-Content-Type-Options", "nosniff");
    response.keep_alive(req.keep_alive());
    response.body() = body;
    response.prepare_payload();
    return response;
}

http::response<http::string_body> ModelArtifactApiHandler::makeErrorResponse(
    http::status status,
    const std::string& message,
    const http::request<http::string_body>& req) const {
    return makeResponse(status,
        json{{"error", true},
             {"message", message},
             {"status_code", static_cast<int>(status)}}.dump(), req);
}

bool ModelArtifactApiHandler::resolveTenant(
    const http::request<http::string_body>& req,
    std::string_view required_scope,
    std::string& tenant_id,
    std::string& actor_id,
    http::response<http::string_body>& error) const {
    if (!auth_ || !auth_->isEnabled()) {
        error = makeErrorResponse(http::status::service_unavailable,
            "Artifact API requires configured authentication", req);
        return false;
    }

    const auto auth_header = req[http::field::authorization];
    if (auth_header.empty()) {
        error = makeErrorResponse(http::status::unauthorized,
            "Authentication required", req);
        return false;
    }
    const auto token = themis::AuthMiddleware::extractBearerToken(
        std::string_view(auth_header.data(), auth_header.size()));
    if (!token) {
        error = makeErrorResponse(http::status::unauthorized,
            "Invalid authorization header", req);
        return false;
    }

    const auto authorization = auth_->authorize(*token, required_scope);
    if (!authorization.authorized) {
        error = makeErrorResponse(http::status::forbidden,
            "Insufficient permission for model artifact operation", req);
        return false;
    }
    if (authorization.tenant_id.empty()) {
        error = makeErrorResponse(http::status::forbidden,
            "Authenticated principal has no tenant scope", req);
        return false;
    }

    tenant_id = authorization.tenant_id;
    actor_id = authorization.user_id;
    return true;
}

bool ModelArtifactApiHandler::auditLifecycleEvent(
    ::themis::utils::SecurityEventType event_type,
    const std::string& actor_id,
    const std::string& resource,
    const nlohmann::json& details) const {
    if (!audit_logger_) {
        return false;
    }
    auto enriched = details;
    const auto& correlation_id =
        ::themis::api::TracingMiddleware::currentCorrelationId();
    enriched["correlation_id"] = correlation_id.empty()
        ? "unavailable"
        : correlation_id;
    try {
        audit_logger_->logSecurityEvent(event_type, actor_id, resource, enriched);
    } catch (const std::exception& error) {
        THEMIS_ERROR("Model artifact lifecycle audit failed for '{}': {}",
                     resource, error.what());
        return false;
    }
    return true;
}

} // namespace themis::server
