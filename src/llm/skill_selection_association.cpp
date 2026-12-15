/**
 * @file skill_selection_association.cpp
 * @brief Host-only issuance and pinned revalidation of Agent Skill selections.
 */

#include "llm/skill_selection_association.h"
#include "utils/error_registry.h"

#include <system_error>
#include <utility>

namespace themis::llm {
namespace {

namespace fs = std::filesystem;
using ::themis::errors::ErrorCode;

template <typename T>
[[nodiscard]] ::themis::Result<T> selectionError(
    ErrorCode code, std::string message) {
    return ::themis::Err<T>(
        code, "SkillSelectionAssociation: " + std::move(message));
}

[[nodiscard]] bool isLowerSha256(std::string_view revision) {
    if (revision.size() != 64) {
        return false;
    }
    for (const auto character : revision) {
        if (!((character >= '0' && character <= '9') ||
              (character >= 'a' && character <= 'f'))) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] ::themis::Result<fs::path> canonicalPackageRoot(
    const fs::path& path) {
    if (path.empty()) {
        return selectionError<fs::path>(
            ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "package root must not be empty");
    }
    std::error_code error;
    auto canonical = fs::canonical(path, error);
    if (error) {
        return selectionError<fs::path>(
            ErrorCode::ERR_LLM_SKILL_PATH_ESCAPE,
            "package root cannot be canonicalized");
    }
    error.clear();
    if (!fs::is_directory(canonical, error) || error) {
        return selectionError<fs::path>(
            ErrorCode::ERR_LLM_SKILL_PATH_ESCAPE,
            "package root is not a directory");
    }
    return canonical.lexically_normal();
}

[[nodiscard]] ::themis::Result<std::optional<std::string>> normalizeResource(
    std::optional<std::string> resource_path,
    const std::optional<std::string>& resource_revision) {
    if (resource_path.has_value() != resource_revision.has_value()) {
        return selectionError<std::optional<std::string>>(
            ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "resource path and revision must be selected together");
    }
    if (!resource_path) {
        return std::optional<std::string>{};
    }
    if (resource_path->empty()) {
        return selectionError<std::optional<std::string>>(
            ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "selected resource path must not be empty");
    }

    fs::path path;
    try {
        path = fs::path(std::u8string(resource_path->begin(), resource_path->end()));
    } catch (const fs::filesystem_error&) {
        return selectionError<std::optional<std::string>>(
            ErrorCode::ERR_LLM_SKILL_PATH_ESCAPE,
            "selected resource path is not a valid UTF-8 path");
    }
    if (path.empty() || path.is_absolute() || path.has_root_name() ||
        path.has_root_directory()) {
        return selectionError<std::optional<std::string>>(
            ErrorCode::ERR_LLM_SKILL_PATH_ESCAPE,
            "selected resource path must be package-relative");
    }
    for (const auto& component : path) {
        if (component.empty() || component == "." || component == "..") {
            return selectionError<std::optional<std::string>>(
                ErrorCode::ERR_LLM_SKILL_PATH_ESCAPE,
                "selected resource path contains an invalid component");
        }
    }
    const auto normalized = path.lexically_normal().generic_u8string();
    return std::optional<std::string>{
        std::string(normalized.begin(), normalized.end())};
}

[[nodiscard]] ::themis::Result<SkillDescriptor> findExactDescriptor(
    const SkillRegistry& skills,
    const SkillSelectionAssociation& selection) {
    auto listed = skills.list();
    if (!listed) {
        return ::tl::unexpected(listed.error());
    }
    for (const auto& descriptor : *listed) {
        if (descriptor.name != selection.name()) {
            continue;
        }
        auto actual_root = canonicalPackageRoot(descriptor.package_root);
        if (!actual_root || *actual_root != selection.packageRoot()) {
            return selectionError<SkillDescriptor>(
                ErrorCode::ERR_LLM_SKILL_INVALID_METADATA,
                "selected package root no longer matches the registry");
        }
        if (descriptor.revision_sha256 !=
            selection.manifestRevisionSha256()) {
            return selectionError<SkillDescriptor>(
                ErrorCode::ERR_LLM_SKILL_INVALID_METADATA,
                "selected manifest revision no longer matches the registry");
        }
        return descriptor;
    }
    return selectionError<SkillDescriptor>(
        ErrorCode::ERR_LLM_SKILL_NOT_FOUND,
        "selected skill name is not present in the registry");
}

} // namespace

SkillSelectionAssociation::SkillSelectionAssociation(
    SkillSelectionRequest request, SkillSelectionHandle handle)
    : handle_(std::move(handle)),
      fields_(std::move(request)) {}

const SkillSelectionHandle& SkillSelectionAssociation::handle() const noexcept {
    return handle_;
}

const fs::path& SkillSelectionAssociation::packageRoot() const noexcept {
    return fields_.package_root;
}

const std::string& SkillSelectionAssociation::name() const noexcept {
    return fields_.name;
}

const std::string& SkillSelectionAssociation::manifestRevisionSha256()
    const noexcept {
    return fields_.manifest_revision_sha256;
}

const std::optional<std::string>& SkillSelectionAssociation::resourcePath()
    const noexcept {
    return fields_.resource_path;
}

const std::optional<std::string>&
SkillSelectionAssociation::resourceRevisionSha256() const noexcept {
    return fields_.resource_revision_sha256;
}

const std::string& SkillSelectionAssociation::authenticatedPrincipal()
    const noexcept {
    return fields_.authenticated_principal;
}

const std::string& SkillSelectionAssociation::tenant() const noexcept {
    return fields_.tenant;
}

const std::string& SkillSelectionAssociation::resolvedMode() const noexcept {
    return fields_.resolved_mode;
}

SkillSelectionPolicyDecision
SkillSelectionAssociation::policyDecision() const noexcept {
    return fields_.policy_decision;
}

std::chrono::steady_clock::time_point
SkillSelectionAssociation::evaluatedAt() const noexcept {
    return fields_.evaluated_at;
}

SkillSelectionIssuer::SkillSelectionIssuer(
    std::shared_ptr<SkillRegistry> skills)
    : skills_(std::move(skills)),
      issuer_token_(std::make_shared<SkillSelectionHandle::IssuerToken>()) {}

::themis::Result<SkillSelectionAssociation> SkillSelectionIssuer::issue(
    SkillSelectionRequest request) const {
    if (!skills_) {
        return selectionError<SkillSelectionAssociation>(
            ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "a non-null SkillRegistry is required");
    }
    if (request.name.empty() ||
        request.authenticated_principal.empty() || request.tenant.empty() ||
        request.resolved_mode.empty()) {
        return selectionError<SkillSelectionAssociation>(
            ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "name, authenticated principal, tenant, and resolved mode are required");
    }
    if (request.policy_decision != SkillSelectionPolicyDecision::Allow) {
        return selectionError<SkillSelectionAssociation>(
            ErrorCode::ERR_QUERY_ACCESS_DENIED,
            "only an allow decision can issue a selection");
    }
    if (request.evaluated_at == std::chrono::steady_clock::time_point{} ||
        request.evaluated_at > std::chrono::steady_clock::now()) {
        return selectionError<SkillSelectionAssociation>(
            ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "policy evaluation time must be a past or present monotonic time");
    }
    if (!isLowerSha256(request.manifest_revision_sha256) ||
        (request.resource_revision_sha256 &&
         !isLowerSha256(*request.resource_revision_sha256))) {
        return selectionError<SkillSelectionAssociation>(
            ErrorCode::ERR_LLM_SKILL_INVALID_METADATA,
            "selected revisions must be lowercase SHA-256 digests");
    }

    auto root = canonicalPackageRoot(request.package_root);
    if (!root) {
        return ::tl::unexpected(root.error());
    }
    request.package_root = std::move(*root);
    auto normalized_path =
        normalizeResource(std::move(request.resource_path),
                         request.resource_revision_sha256);
    if (!normalized_path) {
        return ::tl::unexpected(normalized_path.error());
    }
    request.resource_path = std::move(*normalized_path);

    SkillSelectionAssociation selection(
        std::move(request),
        SkillSelectionHandle(std::make_shared<SkillSelectionHandle::State>(
            SkillSelectionHandle::State{issuer_token_})));
    auto descriptor = findExactDescriptor(*skills_, selection);
    if (!descriptor) {
        return ::tl::unexpected(descriptor.error());
    }

    auto document = skills_->load(
        selection.name(), selection.manifestRevisionSha256());
    if (!document) {
        return ::tl::unexpected(document.error());
    }
    auto loaded_root = canonicalPackageRoot(document->descriptor.package_root);
    if (!loaded_root || *loaded_root != selection.packageRoot()) {
        return selectionError<SkillSelectionAssociation>(
            ErrorCode::ERR_LLM_SKILL_INVALID_METADATA,
            "pinned manifest resolved from an unexpected package root");
    }

    if (selection.resourcePath()) {
        auto resource = skills_->readResourceWithRevision(
            selection.name(), *selection.resourcePath(),
            selection.manifestRevisionSha256());
        if (!resource) {
            return ::tl::unexpected(resource.error());
        }
        if (resource->resource_sha256 !=
            *selection.resourceRevisionSha256()) {
            return selectionError<SkillSelectionAssociation>(
                ErrorCode::ERR_LLM_SKILL_INVALID_METADATA,
                "selected resource revision does not match its exact bytes");
        }
    }
    return selection;
}

::themis::Result<SkillSelectionContent> SkillSelectionIssuer::revalidate(
    const SkillSelectionAssociation& selection) const {
    if (!skills_) {
        return selectionError<SkillSelectionContent>(
            ErrorCode::ERR_UTIL_INVALID_ARGUMENT,
            "a non-null SkillRegistry is required");
    }
    if (!selection.handle_.state_ ||
        selection.handle_.state_->issuer != issuer_token_) {
        return selectionError<SkillSelectionContent>(
            ErrorCode::ERR_QUERY_ACCESS_DENIED,
            "selection was not issued by this trusted host");
    }

    auto descriptor = findExactDescriptor(*skills_, selection);
    if (!descriptor) {
        return ::tl::unexpected(descriptor.error());
    }
    auto document = skills_->load(
        selection.name(), selection.manifestRevisionSha256());
    if (!document) {
        return ::tl::unexpected(document.error());
    }
    auto loaded_root = canonicalPackageRoot(document->descriptor.package_root);
    if (!loaded_root || *loaded_root != selection.packageRoot()) {
        return selectionError<SkillSelectionContent>(
            ErrorCode::ERR_LLM_SKILL_INVALID_METADATA,
            "revalidated manifest resolved from an unexpected package root");
    }

    if (!selection.resourcePath()) {
        return SkillSelectionContent{std::move(*document), std::nullopt};
    }
    auto resource = skills_->readResourceWithRevision(
        selection.name(), *selection.resourcePath(),
        selection.manifestRevisionSha256());
    if (!resource) {
        return ::tl::unexpected(resource.error());
    }
    if (resource->resource_sha256 !=
        *selection.resourceRevisionSha256()) {
        return selectionError<SkillSelectionContent>(
            ErrorCode::ERR_LLM_SKILL_INVALID_METADATA,
            "resource bytes no longer match the selected revision");
    }
    return SkillSelectionContent{std::nullopt, std::move(*resource)};
}

} // namespace themis::llm
