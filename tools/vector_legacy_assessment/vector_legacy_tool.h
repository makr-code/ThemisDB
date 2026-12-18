#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>

namespace themis::vector_migration {

/// @brief Inventory legacy `vec:` records from one read-only RocksDB snapshot.
/// @param source_database Closed source database or isolated checkpoint path.
/// @return Inventory with per-record key/value hashes; all ownership claims
///         remain unresolved, including valid TVOWN metadata.
/// @throws std::runtime_error if the source cannot be opened read-only, the
///         snapshot scan fails, or an inventory digest cannot be computed.
[[nodiscard]] nlohmann::json assess(const std::filesystem::path& source_database);

/// @brief Write a read-only vector inventory without replacing existing files.
/// @param source_database Closed source database or isolated checkpoint path.
/// @param report_file New report path outside and separate from the source.
/// @throws std::runtime_error if paths are invalid, the report exists, hard
///         links are unsupported, or reading/writing/publishing fails.
void writeAssessment(const std::filesystem::path& source_database,
                     const std::filesystem::path& report_file);

/// @brief Validate a human-reviewed legacy-to-scoped mapping against an inventory.
/// @param inventory_path Exact inventory JSON from assess/writeAssessment.
/// @param mapping_path Mapping JSON that binds exact key/value hashes to tenant,
///        collection, logical index and primary key.
/// @return The validated mapping normalized for staging.
/// @throws std::runtime_error for malformed, ambiguous, incomplete, conflicting,
///         changed-snapshot or unsupported mapping records.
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

} // namespace themis::vector_migration
