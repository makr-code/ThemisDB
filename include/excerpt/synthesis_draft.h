// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors
#pragma once

#include "excerpt/excerpt_draft.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace themis::excerpt {

/// @brief Excerpt revision selector scoped to the enclosing synthesis entity.
/// @note The trusted host must resolve and authorize this selector; it is not proof.
struct ExcerptRevisionReference {
    std::string excerpt_id;
    std::uint64_t revision = 0;
};

/// @brief Draft assertion with separate supporting and opposing excerpt references.
struct SynthesisClaim {
    std::string text;
    std::vector<ExcerptRevisionReference> supporting_excerpts;
    std::vector<ExcerptRevisionReference> counterevidence;
};

/// @brief Caller-owned synthesis draft, not a primary source or publication.
struct SynthesisDraft {
    std::uint32_t schema_version = 0;
    std::string synthesis_id;
    KnowledgeEntityReference knowledge_entity_ref;
    std::uint64_t revision = 0;
    std::vector<SynthesisClaim> claims;
    std::vector<std::string> unresolved_questions;
};

/**
 * @brief Decode the closed version-1 JSON shape of a synthesis draft.
 * @param json Borrowed UTF-8 JSON, at most 65536 bytes and 32 nesting levels.
 * @return Owned draft, or InvalidArgument for malformed JSON, unknown,
 *         duplicate or missing fields, non-draft state, invalid IDs, text,
 *         revisions or resource limits.
 * @throws std::bad_alloc if memory allocation fails.
 * @note IDs use 1-256 UTF-8 bytes without ASCII whitespace or controls.
 *       Claim and question text is nonempty, at most 4096 UTF-8 bytes,
 *       without NUL and not solely ASCII whitespace. There are 1-64 claims,
 *       each with 1-64 supporting and 0-64 opposing excerpt references,
 *       and 0-64 questions. All revisions are positive.
 * @note Stateless; independent calls are safe concurrently. References select
 *       excerpt revisions in the enclosing tenant/entity. The codec does not
 *       resolve them or verify support, provenance, rights, authorization,
 *       persistence, review or publication.
 */
[[nodiscard]] KnowledgeEntityResult<SynthesisDraft> decodeSynthesisDraft(std::string_view json);

/**
 * @brief Validate and encode a synthesis draft using the version-1 JSON shape.
 * @param draft Caller-owned draft, borrowed unmodified for the call; it must
 *        not be concurrently modified.
 * @return Owned UTF-8 JSON, or InvalidArgument for any decoder constraint.
 *         The encoded state is always draft.
 * @throws std::bad_alloc if memory allocation fails.
 * @note Revalidates mutable values without resolving references or authorizing,
 *       persisting, reviewing or publishing. Concurrent calls require unmodified input.
 */
[[nodiscard]] KnowledgeEntityResult<std::string> encodeSynthesisDraft(const SynthesisDraft& draft);

/**
 * @brief Check all synthesis selectors against caller-supplied excerpt drafts.
 * @param synthesis Borrowed draft; it must not be concurrently modified.
 * @param excerpts Borrowed candidate snapshot, at most 8192 drafts and 8 MiB
 *        of combined encoded JSON; it must not be concurrently modified.
 * @return Success if all inputs have valid shapes, all candidates share the
 *         synthesis tenant/entity, all candidate ID/revision pairs are unique,
 *         and every support and counterevidence selector matches exactly.
 *         InvalidArgument otherwise; diagnostics do not include content.
 * @throws std::bad_alloc if memory allocation fails.
 * @note Different revisions of the same excerpt ID are allowed. The inputs and
 *       result are not retained; concurrent independent calls are safe.
 *       Success only reflects the provided snapshot, not authoritative storage,
 *       source fidelity or rights, authorization, freshness, review or a
 *       publication fence. The trusted host must enforce those separately.
 */
[[nodiscard]] KnowledgeEntityResult<std::monostate> checkSynthesisDraftReferences(
    const SynthesisDraft& synthesis, std::span<const ExcerptDraft> excerpts);

} // namespace themis::excerpt
