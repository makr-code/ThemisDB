/**
 * @file skill_registry.h
 * @brief Read-only discovery and loading of portable Agent Skill packages.
 */

#pragma once

#include "utils/expected.h"

#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace themis::llm {

/**
 * @brief Resource limits and explicitly configured roots for skill packages.
 *
 * A package is a child directory containing a `SKILL.md`. Discovery parses
 * bounded YAML frontmatter and reads the whole manifest, bounded by the sum of
 * the frontmatter and instruction limits, to compute its revision digest.
 * The instruction body must also fit its separate limit during discovery and
 * loading. Each refresh also bounds immediate directory entries and aggregate
 * manifest bytes across all configured roots.
 */
struct SkillRegistryOptions {
    std::vector<std::filesystem::path> roots;
    std::size_t max_frontmatter_bytes = 16 * 1024;
    std::size_t max_instruction_bytes = 1024 * 1024;
    std::size_t max_resource_bytes = 1024 * 1024;
    /**
     * @brief Maximum immediate directory entries examined across all roots per
     *        refresh; defaults to 4,096 and must be positive.
     * @note Non-directory entries count toward this budget.
     */
    std::size_t max_entries_scanned = 4096;
    /**
     * @brief Maximum total bytes returned from SKILL.md reads per refresh
     *        across all roots; defaults to 64 MiB and must be positive.
     * @note A manifest that grows after its size check can consume one extra
     *       overflow-detection byte.
     */
    std::size_t max_total_manifest_bytes = 64 * 1024 * 1024;
};

/**
 * @brief Metadata available without loading a skill's instructions.
 */
struct SkillDescriptor {
    std::string name;
    std::string description;
    std::filesystem::path package_root;
    /// SHA-256 of the bounded SKILL.md bytes selected at discovery/load.
    std::string revision_sha256;
};

/**
 * @brief A selected skill's metadata and Markdown instruction body.
 */
struct SkillDocument {
    SkillDescriptor descriptor;
    std::string instructions;
};

/** @brief A resource read with explicit manifest and file identities. */
struct SkillResource {
    std::string content;
    std::string manifest_sha256;
    std::string resource_sha256;
};

/**
 * @brief Discovers Agent Skill packages and loads their content on demand.
 *
 * @note Call refresh() before list(), load(), or readResource(). Refresh is
 *       atomic: on failure, readers continue to see the last successful
 *       snapshot. Concurrent readers are supported.
 * @note Package content is untrusted text. This class never executes scripts
 *       and does not grant tool or database permissions.
 * @note Path checks and file opens are not atomic against concurrent filesystem
 *       replacement. Configured roots, package contents, and their parents
 *       must not be writable by untrusted users while this registry is in use.
 */
class SkillRegistry {
public:
    /**
     * @brief Construct a registry with explicit package roots and read limits.
     * @param options Configured roots and maximum frontmatter/instruction/
     *        resource sizes, plus per-refresh entry and aggregate manifest
     *        byte budgets. Roots are not scanned until refresh() is called.
     */
    explicit SkillRegistry(SkillRegistryOptions options);

    /**
     * @brief Scan configured roots and atomically publish discovered metadata.
     * @return Number of discovered packages, or a typed error for invalid roots,
     *         invalid limits, malformed/ambiguous metadata, invalid UTF-8
     *         frontmatter, size or scan limits, duplicate names, unsafe paths,
     *         or filesystem failures.
     * @note Limit validation, including overflow of the combined manifest
     *       limit, occurs even if the configured roots contain no packages.
     *       Each published descriptor's metadata and revision digest are
     *       derived from the same bounded manifest read. A manifest is not
     *       published if its instruction body exceeds max_instruction_bytes.
     *       Entry and aggregate manifest-byte limits apply across all roots.
     *       Exceeding either returns ERR_LLM_SKILL_SCAN_LIMIT without replacing
     *       the previous snapshot. If a manifest grows after its size check,
     *       the read may consume one extra overflow-detection byte.
     * @note Concurrent refresh calls scan independently and publish complete
     *       snapshots in completion order, not invocation order. A host that
     *       requires a serialized refresh schedule must serialize calls
     *       externally; no latest-started-wins or generation-order guarantee
     *       is provided.
     */
    [[nodiscard]] ::themis::Result<std::size_t> refresh();

    /**
     * @brief Return the current metadata snapshot in name-sorted order.
     * @return Descriptors without instruction bodies, or an error if refresh()
     *         has not completed successfully.
     */
    [[nodiscard]] ::themis::Result<std::vector<SkillDescriptor>> list() const;

    /**
     * @brief Load one skill's instructions after validating its current manifest.
     * @param name Exact, case-sensitive skill name from the metadata snapshot.
     * @return The selected skill document, or a typed error if it is missing,
     *         the registry is uninitialized, changed since discovery,
     *         malformed, invalid UTF-8, unsafe/unreadable, or exceeds configured
     *         limits.
     */
    [[nodiscard]] ::themis::Result<SkillDocument> load(
        std::string_view name) const;

    /**
     * @brief Read a resource beneath a selected package directory.
     * @param name Exact skill name from the metadata snapshot.
     * @param relative_path Non-empty UTF-8 package-relative path without NUL
     *        bytes; absolute paths, traversal components, symlinks, and
     *        out-of-root targets are rejected.
     * @return UTF-8 resource contents, or a typed error on an uninitialized
     *         registry, changed or missing manifest, invalid paths, missing
     *         files, encoding errors, or size-limit violations.
     */
    [[nodiscard]] ::themis::Result<std::string> readResource(
        std::string_view name,
        std::string_view relative_path) const;

    /**
     * @brief Read a resource and return its manifest/file SHA-256 identities.
     * @param name Exact discovered skill name.
     * @param relative_path Bounded package-relative resource path.
     * @return Resource bytes and identities, or a typed error if the registry
     *         is uninitialized, the manifest has changed or is missing, or
     *         path, content, filesystem, or size validation fails.
     * @note The returned values describe the bytes opened by this call. They
     *       do not create an atomic package revision across separate calls.
     */
    [[nodiscard]] ::themis::Result<SkillResource> readResourceWithRevision(
        std::string_view name,
        std::string_view relative_path) const;

private:
    struct Snapshot {
        std::unordered_map<std::string, SkillDescriptor> skills;
    };

    [[nodiscard]] std::shared_ptr<const Snapshot> snapshot() const;

    SkillRegistryOptions options_;
    mutable std::shared_mutex mutex_;
    std::shared_ptr<const Snapshot> snapshot_;
};

} // namespace themis::llm
