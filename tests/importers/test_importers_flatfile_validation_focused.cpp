// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include <gtest/gtest.h>

#include "importers/flatfile_importer.h"

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

using themis::importers::FlatFileImporter;
using themis::importers::ImportErrorCode;
using themis::importers::ImportOptions;
using themis::importers::json;

class FlatFileValidationTest : public ::testing::Test {
protected:
    void SetUp() override {
        path_ = std::filesystem::temp_directory_path() /
                ("themis-importers-" + std::to_string(
                    reinterpret_cast<std::uintptr_t>(this)) + extension_);
    }

    void TearDown() override {
        std::error_code ec;
        std::filesystem::remove(path_, ec);
    }

    void writeFile(const std::string& contents) {
        std::ofstream file(path_, std::ios::binary);
        ASSERT_TRUE(file.is_open());
        file << contents;
    }

    std::filesystem::path path_;
    std::string extension_ = ".csv";
};

bool hasError(const themis::importers::ImportStats& stats,
              ImportErrorCode code) {
    for (const auto& error : stats.structured_errors) {
        if (error.code == code) {
            return true;
        }
    }
    return false;
}

TEST_F(FlatFileValidationTest, RejectsUnsupportedConfiguredFormat) {
    FlatFileImporter importer;
    EXPECT_FALSE(importer.initialize(R"({"format":"xml"})"));
    EXPECT_FALSE(importer.initialize(R"({"delimiter_typo":";"})"));
}

TEST_F(FlatFileValidationTest, RejectsAmbiguousDelimiterConfiguration) {
    FlatFileImporter importer;
    EXPECT_FALSE(importer.initialize(R"({"delimiter":"","quote_char":"'"})"));
    EXPECT_FALSE(importer.initialize(
        R"({"delimiter":"||","quote_char":"'"})"));
    EXPECT_FALSE(importer.initialize(
        R"({"delimiter":"|","quote_char":"|"})"));
}

TEST_F(FlatFileValidationTest, RejectsZeroBatchSizeBeforeReadingRows) {
    writeFile("id,name\n1,Alice\n");
    FlatFileImporter importer;
    ASSERT_TRUE(importer.initialize("{}"));
    ImportOptions options;
    options.batch_size = 0;

    const auto stats = importer.importData(path_.string(), options);

    EXPECT_EQ(stats.total_records, 0u);
    EXPECT_TRUE(hasError(stats, ImportErrorCode::INVALID_CONFIGURATION));
}

TEST_F(FlatFileValidationTest, RejectsWriteWithoutConfiguredSink) {
    writeFile("id,name\n1,Alice\n");
    FlatFileImporter importer;
    ASSERT_TRUE(importer.initialize("{}"));
    ImportOptions options;

    const auto stats = importer.importData(path_.string(), options);

    EXPECT_EQ(stats.total_records, 0u);
    EXPECT_EQ(stats.imported_records, 0u);
    EXPECT_TRUE(hasError(stats, ImportErrorCode::INVALID_CONFIGURATION));
}

TEST_F(FlatFileValidationTest, LabelsCallbackStopAsPartialProgress) {
    writeFile("id,name\n1,Alice\n2,Bob\n");
    FlatFileImporter importer;
    ASSERT_TRUE(importer.initialize("{}"));
    ImportOptions options;
    options.streaming_row_callback =
        [](const std::string&, const json&) { return false; };

    const auto stats = importer.importData(path_.string(), options);

    EXPECT_EQ(stats.total_records, 1u);
    EXPECT_EQ(stats.imported_records, 0u);
    EXPECT_TRUE(hasError(stats, ImportErrorCode::IMPORT_CANCELLED));
    EXPECT_FALSE(stats.warnings.empty());
}

TEST_F(FlatFileValidationTest, SkipsCsvRowsThatDoNotMatchHeaderWidth) {
    writeFile("id,name\n1\n2,Bob,extra\n3,Carol\n");
    FlatFileImporter importer;
    ASSERT_TRUE(importer.initialize("{}"));

    std::vector<json> rows;
    ImportOptions options;
    options.streaming_row_callback =
        [&rows](const std::string&, const json& row) {
            rows.push_back(row);
            return true;
        };

    const auto stats = importer.importData(path_.string(), options);

    EXPECT_EQ(stats.total_records, 3u);
    EXPECT_EQ(stats.failed_records, 2u);
    EXPECT_EQ(stats.imported_records, 1u);
    ASSERT_EQ(rows.size(), 1u);
    EXPECT_EQ(rows[0]["name"], "Carol");
    EXPECT_TRUE(hasError(stats, ImportErrorCode::COLUMN_COUNT_MISMATCH));
}

TEST_F(FlatFileValidationTest, AbortsCsvWidthMismatchWhenConfiguredToFailFast) {
    writeFile("id,name\n1\n2,Bob\n");
    FlatFileImporter importer;
    ASSERT_TRUE(importer.initialize("{}"));
    ImportOptions options;
    options.continue_on_error = false;
    options.streaming_row_callback =
        [](const std::string&, const json&) { return true; };

    const auto stats = importer.importData(path_.string(), options);

    EXPECT_EQ(stats.failed_records, 1u);
    EXPECT_EQ(stats.imported_records, 0u);
    EXPECT_TRUE(hasError(stats, ImportErrorCode::COLUMN_COUNT_MISMATCH));
}

TEST_F(FlatFileValidationTest, RejectsMalformedCsvQuoting) {
    writeFile("id,name\n1,\"Alice\n");
    FlatFileImporter importer;
    ASSERT_TRUE(importer.initialize("{}"));
    ImportOptions options;
    options.streaming_row_callback =
        [](const std::string&, const json&) { return true; };

    const auto stats = importer.importData(path_.string(), options);

    EXPECT_EQ(stats.failed_records, 1u);
    EXPECT_EQ(stats.imported_records, 0u);
    EXPECT_TRUE(hasError(stats, ImportErrorCode::PARSE_INSERT));
}

TEST_F(FlatFileValidationTest, RejectsEmptyJsonlDuringValidation) {
    extension_ = ".jsonl";
    path_.replace_extension(extension_);
    writeFile("");
    FlatFileImporter importer;
    ASSERT_TRUE(importer.initialize("{}"));
    std::vector<std::string> errors;

    EXPECT_FALSE(importer.validateSource(path_.string(), errors));
    ASSERT_FALSE(errors.empty());
    EXPECT_NE(errors.front().find("no records"), std::string::npos);
}

TEST_F(FlatFileValidationTest, RejectsCsvColumnMappingCollisions) {
    writeFile("first,second\none,two\n");
    FlatFileImporter importer;
    ASSERT_TRUE(importer.initialize("{}"));
    ImportOptions options;
    options.streaming_row_callback =
        [](const std::string&, const json&) { return true; };
    options.column_mappings = {{"first", "value"}, {"second", "value"}};

    const auto stats = importer.importData(path_.string(), options);

    EXPECT_EQ(stats.total_records, 0u);
    EXPECT_EQ(stats.imported_records, 0u);
    EXPECT_TRUE(hasError(stats, ImportErrorCode::IMPORT_SCHEMA_MISMATCH));
}

TEST_F(FlatFileValidationTest, RejectsJsonlColumnMappingCollisions) {
    extension_ = ".jsonl";
    path_.replace_extension(extension_);
    writeFile(R"({"first":"one","second":"two"})" "\n");
    FlatFileImporter importer;
    ASSERT_TRUE(importer.initialize("{}"));
    ImportOptions options;
    options.streaming_row_callback =
        [](const std::string&, const json&) { return true; };
    options.column_mappings = {{"first", "value"}, {"second", "value"}};

    const auto stats = importer.importData(path_.string(), options);

    EXPECT_EQ(stats.failed_records, 1u);
    EXPECT_EQ(stats.imported_records, 0u);
    EXPECT_TRUE(hasError(stats, ImportErrorCode::IMPORT_SCHEMA_MISMATCH));
}

#ifndef ARROW_ENABLED
TEST_F(FlatFileValidationTest, ParquetCapabilityIsNotReportedAsAvailable) {
    extension_ = ".parquet";
    path_.replace_extension(extension_);
    writeFile("PAR1");
    FlatFileImporter importer;
    ASSERT_TRUE(importer.initialize("{}"));
    std::vector<std::string> errors;

    EXPECT_FALSE(importer.validateSource(path_.string(), errors));
    ASSERT_FALSE(errors.empty());
    EXPECT_NE(errors.front().find("Apache Arrow"), std::string::npos);
}
#endif

}  // namespace
