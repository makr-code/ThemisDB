// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace themis::excerpt {

/// @brief Excerpt contract validation error classification.
enum class KnowledgeEntityErrorCode { InvalidArgument };

/// @brief Validation failure with a non-content-bearing diagnostic.
/// @note This value does not depend on the process-wide error registry.
class KnowledgeEntityError {
public:
    /// @brief Store a non-content-bearing validation diagnostic.
    /// @param context Diagnostic text, owned by this value.
    explicit KnowledgeEntityError(std::string context)
        : context_(std::move(context)) {}

    /// @brief Return the validation error code.
    [[nodiscard]] KnowledgeEntityErrorCode code() const noexcept {
        return KnowledgeEntityErrorCode::InvalidArgument;
    }
    /// @brief Return the owned, non-content-bearing diagnostic.
    [[nodiscard]] const std::string& context() const noexcept { return context_; }
    /// @brief Return the diagnostic without requiring the global error registry.
    [[nodiscard]] const std::string& message() const noexcept { return context_; }

private:
    std::string context_;
};

/**
 * @brief Owned success value or validation error for Excerpt operations.
 * @tparam T Value type.
 * @note Check the boolean result before dereferencing or accessing error().
 *       Wrong-alternative access throws std::bad_variant_access.
 */
template <typename T>
class KnowledgeEntityResult {
public:
    /// @brief Construct a successful result that owns value.
    /// @param value Value to move into the result.
    KnowledgeEntityResult(T value) : value_(std::in_place_index<0>, std::move(value)) {}
    /// @brief Construct a failed result that owns error.
    /// @param error Validation failure to move into the result.
    KnowledgeEntityResult(KnowledgeEntityError error)
        : value_(std::in_place_index<1>, std::move(error)) {}
    /// @brief Whether this result contains a value.
    [[nodiscard]] explicit operator bool() const noexcept { return value_.index() == 0; }
    /// @brief Return the value; throws std::bad_variant_access on error.
    [[nodiscard]] T& operator*() { return std::get<0>(value_); }
    /// @brief Return the value; throws std::bad_variant_access on error.
    [[nodiscard]] const T& operator*() const { return std::get<0>(value_); }
    /// @brief Return the value's address; throws std::bad_variant_access on error.
    [[nodiscard]] T* operator->() { return &std::get<0>(value_); }
    /// @brief Return the value's address; throws std::bad_variant_access on error.
    [[nodiscard]] const T* operator->() const { return &std::get<0>(value_); }
    /// @brief Return the error; throws std::bad_variant_access on success.
    [[nodiscard]] const KnowledgeEntityError& error() const { return std::get<1>(value_); }

private:
    std::variant<T, KnowledgeEntityError> value_;
};

/// @brief Knowledge category; distinct from Wiki page/chunk record types.
enum class KnowledgeEntityKind { Domain, Personal };

/// @brief Administrative state, not an evidence publication state.
enum class KnowledgeEntityState { Active, Archived, Deleting };

/// @brief Tenant-scoped selector; possession of a reference grants no access.
struct KnowledgeEntityReference {
    std::string tenant_id;
    std::string knowledge_entity_id;
};

/// @brief Separate knowledge aggregate metadata; no content or grants.
/// @note IDs and ownership must be resolved and authorized by the trusted host.
struct KnowledgeBaseEntity {
    std::uint32_t schema_version = 0;
    std::string knowledge_entity_id;
    KnowledgeEntityKind kind = KnowledgeEntityKind::Domain;
    std::string tenant_id;
    std::string workspace_id;
    std::string owner_ref;
    std::string policy_ref;
    std::uint64_t revision = 0;
    KnowledgeEntityState state = KnowledgeEntityState::Active;
    std::uint64_t created_at_ms = 0;
    std::uint64_t updated_at_ms = 0;
};

/// @brief Domain-specific scope, independently versioned from the base.
struct DomainEntityProfile {
    std::uint32_t schema_version = 0;
    KnowledgeEntityReference knowledge_entity_ref;
    std::uint64_t profile_revision = 0;
    std::string domain_ref;
    std::string scope;
};

/// @brief Personal scope; subject is independent of the responsible owner.
struct PersonalEntityProfile {
    std::uint32_t schema_version = 0;
    KnowledgeEntityReference knowledge_entity_ref;
    std::uint64_t profile_revision = 0;
    std::string subject_ref;
    std::string scope;
};

/// @brief Validated shape of a base and exactly one matching profile.
/// @note Value-owned data is mutable by callers. Validation does not establish
///       identity uniqueness, access rights, durable creation or readiness.
struct KnowledgeEntityDocument {
    KnowledgeBaseEntity base;
    std::variant<DomainEntityProfile, PersonalEntityProfile> profile;
};

/**
 * @brief Decode the closed version-1 JSON shape for a base and matching profile.
 * @param json UTF-8 JSON, at most 65536 bytes and 32 nesting levels, borrowed
 *        for this call only.
 * @return Owned document on success; InvalidArgument with a
 *         non-content-bearing diagnostic on malformed JSON, duplicate or
 *         unknown fields, unsupported versions, invalid values, missing/mixed
 *         profiles or a kind, tenant or entity reference mismatch.
 * @throws std::bad_alloc if memory allocation fails.
 * @note IDs are opaque, case-sensitive, 1-256 UTF-8 bytes with no ASCII
 *       whitespace or control characters. Scope is nonempty, not all ASCII
 *       whitespace, contains no NUL and is at most 4096 UTF-8 bytes.
 *       Revisions must be positive; timestamps are unsigned
 *       Unix milliseconds and updated_at_ms must not precede created_at_ms.
 *       Only version 1 is supported separately for the base and profile.
 * @note Parsing is stateless and safe for concurrent calls on independent
 *       inputs. It does not authenticate, authorize, persist, enforce revision
 *       monotonicity or verify host-provided timestamps and references.
 */
[[nodiscard]] KnowledgeEntityResult<KnowledgeEntityDocument> decodeKnowledgeEntity(
    std::string_view json);

/**
 * @brief Validate and encode a base and matching profile using the version-1 JSON shape.
 * @param document Caller-owned data, borrowed without modification for the call;
 *        it must not be concurrently modified.
 * @return Owned UTF-8 JSON, or InvalidArgument with a
 *         non-content-bearing diagnostic if any field, enum, profile kind,
 *         reference or version violates the decoder's contract.
 * @throws std::bad_alloc if memory allocation fails.
 * @note This revalidates mutable values but does not authorize or persist them.
 *       Concurrent calls are safe when the inputs are not modified.
 */
[[nodiscard]] KnowledgeEntityResult<std::string> encodeKnowledgeEntity(
    const KnowledgeEntityDocument& document);

} // namespace themis::excerpt
