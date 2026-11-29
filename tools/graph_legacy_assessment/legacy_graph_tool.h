#pragma once

#include <cstddef>
#include <filesystem>
#include <nlohmann/json.hpp>

namespace themis::graph_migration {

struct StageOptions {
    std::filesystem::path source_database;
    std::filesystem::path inventory_file;
    std::filesystem::path mapping_file;
    std::filesystem::path staging_database;
    // A nonzero limit durably pauses a staging run after this many additional
    // mappings. It is also useful for bounded maintenance windows.
    std::size_t max_records = 0;
};

struct StageResult {
    bool complete = false;
    std::size_t completed_records = 0;
    nlohmann::json status;
};

nlohmann::json assess(const std::filesystem::path& source_database);
void writeAssessment(const std::filesystem::path& source_database,
                     const std::filesystem::path& report_file);
StageResult stage(const StageOptions& options);

} // namespace themis::graph_migration
