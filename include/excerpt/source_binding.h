// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors
#pragma once

#include "excerpt/knowledge_entity.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace themis::excerpt {

/// @brief Immutable identity and provenance metadata for one captured source version.
/// @note The digest detects byte changes only. It does not authenticate origin,
///       establish rights, or authorize use. The trusted source provider owns
///       revision creation, origin resolution, and current rights lookup.
struct SourceRevision {
    std::uint32_t schema_version = 0; ///< Independent source-record schema; version 1 is supported.
    std::string source_id; ///< Stable opaque identity of the source.
    std::string source_revision_id; ///< Non-reused identity of this captured source revision.
    std::string content_digest; ///< Lowercase hexadecimal SHA-256 digest of captured bytes.
    std::string origin_ref; ///< Opaque reference resolved only by the registered source provider.
    std::uint64_t captured_at_ms = 0; ///< Positive host-captured Unix timestamp in milliseconds.
    std::string rights_record_ref; ///< Opaque rights-authority handle, never an allow flag.
};

/// @brief State of one immutable revision of an entity-to-source association.
enum class EntitySourceBindingState {
    Active, ///< The latest binding revision may be considered by host policy.
    Revoked ///< The host must deny use of this binding revision.
};

/// @brief Binds one exact source revision to one knowledge entity.
/// @note Each binding revision is immutable. A change or revocation is
///       represented by a new revision; the host resolves the latest revision
///       before use. This value contains no credentials or authorization grant.
struct EntitySourceBinding {
    std::uint32_t schema_version = 0; ///< Independent binding-record schema; version 1 is supported.
    std::string binding_id; ///< Stable, non-reused identity of this entity/source association.
    KnowledgeEntityReference knowledge_entity_ref; ///< Exact tenant and knowledge-entity selector.
    std::uint64_t binding_revision = 0; ///< Positive, strictly increasing revision for binding_id.
    std::string source_id; ///< Opaque source identity selected by this binding.
    std::string source_revision_id; ///< Exact source revision selected by this binding.
    std::string binding_policy_ref; ///< Host-owned policy reference; contains no grants.
    EntitySourceBindingState state = EntitySourceBindingState::Active; ///< Active or terminal revoked state.
    std::uint64_t created_at_ms = 0; ///< Positive host-captured Unix timestamp in milliseconds.
};

/**
 * @brief Decode the closed version-1 JSON shape of a source revision.
 * @param json Borrowed UTF-8 JSON, at most 65536 bytes and 32 nesting levels.
 * @return Owned revision, or InvalidArgument for malformed fields, unsupported
 *         versions, invalid identifiers/digest, or a zero capture timestamp.
 * @throws std::bad_alloc if memory allocation fails.
 * @note Identifiers are opaque, case-sensitive, 1-256 UTF-8 bytes with no
 *       ASCII whitespace or control characters. The only supported digest
 *       algorithm is SHA-256 with 64 lowercase hexadecimal digits. The
 *       positive timestamp is host-provided Unix milliseconds. This codec
 *       does not verify source existence, origin, rights, or authenticity.
 *       Parsing is stateless and safe for concurrent calls on independent
 *       inputs.
 */
[[nodiscard]] KnowledgeEntityResult<SourceRevision> decodeSourceRevision(
    std::string_view json);

/**
 * @brief Validate and encode a version-1 source revision.
 * @param revision Caller-owned value, borrowed without concurrent modification.
 * @return Owned UTF-8 JSON, or InvalidArgument when any decoder constraint is
 *         violated.
 * @throws std::bad_alloc if memory allocation fails.
 * @note Encoding validates shape only; it does not admit a source or authorize
 *       any operation. Concurrent calls require unmodified input.
 */
[[nodiscard]] KnowledgeEntityResult<std::string> encodeSourceRevision(
    const SourceRevision& revision);

/**
 * @brief Decode the closed version-1 JSON shape of an entity source binding.
 * @param json Borrowed UTF-8 JSON, at most 65536 bytes and 32 nesting levels.
 * @return Owned binding, or InvalidArgument for malformed fields, unsupported
 *         versions, invalid identifiers/state, or non-positive revisions or
 *         timestamps.
 * @throws std::bad_alloc if memory allocation fails.
 * @note The entity and source references are selectors only. This codec does
 *       not resolve them, verify the latest binding revision, check current
 *       source rights, or authorize entity use. Parsing is stateless and safe
 *       for concurrent calls on independent inputs. Identifiers are opaque,
 *       case-sensitive, 1-256 UTF-8 bytes with no ASCII whitespace or
 *       controls. Binding revision and creation timestamp are positive
 *       unsigned integers; latest-revision ordering is enforced by the host.
 */
[[nodiscard]] KnowledgeEntityResult<EntitySourceBinding> decodeEntitySourceBinding(
    std::string_view json);

/**
 * @brief Validate and encode a version-1 entity source binding revision.
 * @param binding Caller-owned value, borrowed without concurrent modification.
 * @return Owned UTF-8 JSON, or InvalidArgument when any decoder constraint is
 *         violated.
 * @throws std::bad_alloc if memory allocation fails.
 * @note Active and revoked values have the same shape. A transition must be
 *       stored as a new immutable binding revision by the trusted host.
 *       Concurrent calls require unmodified input. This codec does not
 *       authorize or persist the binding.
 */
[[nodiscard]] KnowledgeEntityResult<std::string> encodeEntitySourceBinding(
    const EntitySourceBinding& binding);

} // namespace themis::excerpt
