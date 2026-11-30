// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors
#pragma once

#include "excerpt/knowledge_entity.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace themis::excerpt {

/// @brief Distinguishes source quotations from paraphrased statements.
enum class ExcerptEntryKind { Quotation, Paraphrase };

/// @brief Opaque source revision and locator selectors, not evidence of access or fidelity.
struct SourceLocator {
    std::string source_id;
    std::string revision_id;
    std::string scheme;
    std::string value;
};

/// @brief An attributed statement; annotations are held separately.
struct ExcerptEntry {
    ExcerptEntryKind kind = ExcerptEntryKind::Quotation;
    std::string text;
    SourceLocator source;
};

/// @brief Separate commentary attached to a zero-based entry index.
struct ExcerptAnnotation {
    std::uint64_t entry_index = 0;
    std::string text;
};

/// @brief Caller-owned draft evidence; neither review nor publication is implied.
struct ExcerptDraft {
    std::uint32_t schema_version = 0;
    std::string excerpt_id;
    KnowledgeEntityReference knowledge_entity_ref;
    std::uint64_t revision = 0;
    std::string question;
    std::vector<ExcerptEntry> entries;
    std::vector<ExcerptAnnotation> annotations;
};

/**
 * @brief Decode the closed version-1 JSON shape of an Excerpt draft.
 * @param json Borrowed UTF-8 JSON, at most 65536 bytes and 32 nesting levels.
 * @return Owned draft, or InvalidArgument for malformed JSON, unknown,
 *         duplicate or missing fields, non-draft state, invalid references,
 *         kinds, revisions, text, entry indices or resource limits.
 * @throws std::bad_alloc if memory allocation fails.
 * @note IDs and locator schemes use 1-256 UTF-8 bytes without ASCII whitespace
 *       or controls. Question, locator and annotation text are at most 4096
 *       bytes, entry text at most 8192; text must be nonempty, contain no NUL
 *       and not consist solely of ASCII whitespace. Entries number 1-64;
 *       annotations number 0-64. Source/revision IDs and locators are opaque.
 * @note Stateless; independent calls are safe concurrently. This checks shape
 *       only, not source existence, quotation fidelity, rights, authorization,
 *       revision monotonicity, persistence, review or publication.
 */
[[nodiscard]] KnowledgeEntityResult<ExcerptDraft> decodeExcerptDraft(std::string_view json);

/**
 * @brief Validate and encode a draft using the version-1 JSON shape.
 * @param draft Caller-owned draft, borrowed unmodified for the call; it must
 *        not be concurrently modified.
 * @return Owned UTF-8 JSON, or InvalidArgument for any decoder constraint or
 *         invalid enum. The encoded state is always draft.
 * @throws std::bad_alloc if memory allocation fails.
 * @note Revalidates mutable values. Does not resolve sources, authorize,
 *       persist, review or publish. Concurrent calls require unmodified input.
 */
[[nodiscard]] KnowledgeEntityResult<std::string> encodeExcerptDraft(const ExcerptDraft& draft);

} // namespace themis::excerpt
