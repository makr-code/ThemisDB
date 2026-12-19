#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>

namespace themis::vector_migration {

/**
 * @brief Inventory exact legacy `vec:` records from one read-only RocksDB snapshot.
 *
 * The database must be closed or an isolated checkpoint. Only the default
 * column family is inventoried. TVOWN claims are classified but never treated
 * as authoritative ownership.
 *
 * @param source_database Closed source database or isolated checkpoint path.
 * @return Inventory containing identifiers, sizes, classifications, and
 *         SHA-256 hashes, without vector payloads.
 * @throws std::runtime_error if read-only open, snapshot creation, or scan fails.
 */
[[nodiscard]] nlohmann::json assess(const std::filesystem::path& source_database);

/**
 * @brief Publish an assessment without replacing an existing report.
 *
 * The output must be outside and separate from the source database. Publication
 * writes a temporary file and atomically publishes a hard link, so the report
 * filesystem must support hard links.
 *
 * @param source_database Closed source database or isolated checkpoint path.
 * @param report_file Non-existing report path outside the source database.
 * @throws std::runtime_error if paths are invalid, publication would overwrite,
 *         or hard-link publication fails.
 */
void writeAssessment(const std::filesystem::path& source_database,
                     const std::filesystem::path& report_file);

/**
 * @brief Validate an operator-supplied authority mapping against an inventory.
 *
 * Every inventoried vector must be mapped exactly once. The function checks
 * snapshot identity and exact key, key-hash, and value-hash bindings. It never
 * infers authority from key spelling or TVOWN metadata and performs no writes.
 *
 * @param inventory_path Report produced by assess/writeAssessment.
 * @param mapping_path Explicit human/operator authority mapping.
 * @return The validated mapping for a later, separately gated operation.
 * @throws std::runtime_error for malformed, stale, incomplete, duplicate, or
 *         ambiguous mappings.
 */
[[nodiscard]] nlohmann::json validateMapping(
    const std::filesystem::path& inventory_path,
    const std::filesystem::path& mapping_path);

/// @brief Stage a validated legacy mapping into a new scoped v2 namespace DB.
/// @param source_database Closed source or isolated checkpoint used for assessment.
/// @param inventory_path Exact inventory report bound to the source snapshot.
/// @param mapping_path Validated authority mapping.
/// @param destination_database New, non-existing staging database directory.
/// @throws std::runtime_error if source/destination is invalid, snapshot hashes
///         changed, mappings are ambiguous, or staging cannot complete atomically.
void stageMapping(const std::filesystem::path& source_database,
                  const std::filesystem::path& inventory_path,
                  const std::filesystem::path& mapping_path,
                  const std::filesystem::path& destination_database);
struct StageOptions {
    std::filesystem::path source_database;
    std::filesystem::path inventory_file;
    std::filesystem::path mapping_file;
    std::filesystem::path plan_file;
    std::filesystem::path destination_database;
};

struct StageResult {
    std::size_t staged_records = 0;
    nlohmann::json status;
};

/**
 * @brief Stage validated legacy vectors into a new schema-v2 RocksDB.
 *
 * Mapping validation and the explicit operator plan are mandatory. The source
 * is opened read-only and is never modified. The destination must not exist and
 * is deleted if staging or reopen validation fails. Staging does not activate,
 * adopt, serve, cut over, replace, dual-read, or roll back any data.
 */
[[nodiscard]] StageResult stage(const StageOptions& options);

} // namespace themis::vector_migration
