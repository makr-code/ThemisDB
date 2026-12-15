#include "agent_skills/skill_registry.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <barrier>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {
namespace fs = std::filesystem;
using themis::errors::ErrorCode;
using themis::llm::SkillRegistry;
using themis::llm::SkillRegistryOptions;

class TemporaryDirectory {
public:
    TemporaryDirectory() {
        static std::atomic_uint64_t sequence{0};
        const auto timestamp = std::chrono::steady_clock::now()
                                   .time_since_epoch()
                                   .count();
        path_ = fs::temp_directory_path() /
                ("themis_skill_registry_" + std::to_string(timestamp) + "_" +
                 std::to_string(sequence.fetch_add(1)));
        fs::create_directories(path_);
    }

    ~TemporaryDirectory() {
        std::error_code error;
        fs::remove_all(path_, error);
    }

    [[nodiscard]] const fs::path& path() const { return path_; }

private:
    fs::path path_;
};

void writeFile(const fs::path& path, const std::string& contents) {
    fs::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary);
    if (!output.is_open()) {
        throw std::runtime_error("test fixture could not be written");
    }
    output.write(contents.data(), static_cast<std::streamsize>(contents.size()));
}

fs::path writeSkill(const fs::path& root,
                    const std::string& name,
                    const std::string& instructions = "Use the documented process.\n") {
    const auto package = root / name;
    writeFile(package / "SKILL.md",
              "---\nname: " + name + "\ndescription: Guide for " + name +
                  ".\n---\n" + instructions);
    return package;
}

SkillRegistryOptions optionsFor(const fs::path& root) {
    SkillRegistryOptions options;
    options.roots = {root};
    return options;
}

TEST(SkillRegistryTest, DiscoversMetadataAndLoadsInstructionsOnRequest) {
    TemporaryDirectory temporary;
    const auto root = temporary.path() / "skills";
    const auto package = writeSkill(root, "weather");
    writeSkill(root, "alpha", "Alpha instructions.\n");
    writeFile(package / "references" / "format.md", "Use Celsius.\n");

    SkillRegistry registry(optionsFor(root));
    const auto refresh_result = registry.refresh();
    ASSERT_TRUE(refresh_result);
    EXPECT_EQ(*refresh_result, 2u);

    const auto listed = registry.list();
    ASSERT_TRUE(listed);
    ASSERT_EQ(listed->size(), 2u);
    EXPECT_EQ((*listed)[0].name, "alpha");
    EXPECT_EQ((*listed)[0].description, "Guide for alpha.");
    EXPECT_EQ((*listed)[1].name, "weather");
    EXPECT_EQ((*listed)[1].description, "Guide for weather.");

    const auto document = registry.load("weather");
    ASSERT_TRUE(document);
    EXPECT_EQ(document->instructions, "Use the documented process.\n");
    ASSERT_EQ(document->descriptor.revision_sha256.size(), 64u);
    for (const char character : document->descriptor.revision_sha256) {
        EXPECT_TRUE(std::isxdigit(static_cast<unsigned char>(character)));
    }

    const auto resource = registry.readResource("weather", "references/format.md");
    ASSERT_TRUE(resource);
    EXPECT_EQ(*resource, "Use Celsius.\n");
}

TEST(SkillRegistryTest, ShippedDataToolGuidelinesLoadWithPinnedResource) {
    const auto repo_root =
        fs::path(__FILE__).parent_path().parent_path().parent_path();
    SkillRegistry registry(optionsFor(repo_root / "config" / "agent_skills"));
    ASSERT_TRUE(registry.refresh());

    const auto document = registry.load("themisdb-data-tool-guidelines");
    ASSERT_TRUE(document);
    EXPECT_EQ(document->descriptor.name, "themisdb-data-tool-guidelines");
    EXPECT_FALSE(document->instructions.empty());

    const auto resource = registry.readResourceWithRevision(
        document->descriptor.name, "references/tool-families.md",
        document->descriptor.revision_sha256);
    ASSERT_TRUE(resource);
    EXPECT_FALSE(resource->content.empty());
    EXPECT_EQ(resource->manifest_sha256, document->descriptor.revision_sha256);
    EXPECT_EQ(resource->resource_sha256.size(), 64u);
}

TEST(SkillRegistryTest, ManifestChangesRejectStaleSelectedRevision) {
    TemporaryDirectory temporary;
    const auto root = temporary.path() / "skills";
    const auto package = writeSkill(root, "docs");
    writeFile(package / "guide.md", "Resource.\n");

    SkillRegistry registry(optionsFor(root));
    ASSERT_TRUE(registry.refresh());
    const auto original = registry.load("docs");
    ASSERT_TRUE(original);

    writeFile(package / "SKILL.md",
              "---\nname: docs\ndescription: Guide for docs.\n---\nChanged instructions.\n");

    const auto changed = registry.load("docs");
    ASSERT_FALSE(changed);
    EXPECT_EQ(changed.error().code(),
              ErrorCode::ERR_LLM_SKILL_INVALID_METADATA);
    const auto stale_resource = registry.readResourceWithRevision("docs", "guide.md");
    ASSERT_FALSE(stale_resource);
    EXPECT_EQ(stale_resource.error().code(),
              ErrorCode::ERR_LLM_SKILL_INVALID_METADATA);
    const auto stale_content = registry.readResource("docs", "guide.md");
    ASSERT_FALSE(stale_content);
    EXPECT_EQ(stale_content.error().code(),
              ErrorCode::ERR_LLM_SKILL_INVALID_METADATA);

    ASSERT_TRUE(registry.refresh());
    const auto refreshed = registry.load("docs");
    ASSERT_TRUE(refreshed);
    EXPECT_EQ(refreshed->instructions, "Changed instructions.\n");
    EXPECT_NE(refreshed->descriptor.revision_sha256,
              original->descriptor.revision_sha256);
    const auto refreshed_resource = registry.readResourceWithRevision("docs", "guide.md");
    ASSERT_TRUE(refreshed_resource);
    EXPECT_EQ(refreshed_resource->manifest_sha256, refreshed->descriptor.revision_sha256);

    writeFile(package / "SKILL.md",
              "---\nname: docs\ndescription: New description.\n---\nChanged instructions.\n");
    const auto changed_description = registry.load("docs");
    ASSERT_FALSE(changed_description);
    EXPECT_EQ(changed_description.error().code(),
              ErrorCode::ERR_LLM_SKILL_INVALID_METADATA);
    const auto description_resource = registry.readResource("docs", "guide.md");
    ASSERT_FALSE(description_resource);
    EXPECT_EQ(description_resource.error().code(),
              ErrorCode::ERR_LLM_SKILL_INVALID_METADATA);
}

TEST(SkillRegistryTest, RevisionPinningAcceptsExactDigestAndRejectsMismatch) {
    TemporaryDirectory temporary;
    const auto root = temporary.path() / "skills";
    const auto package = writeSkill(root, "docs", "Pinned instructions.\n");
    writeFile(package / "guide.md", "Pinned resource.\n");

    SkillRegistry registry(optionsFor(root));
    ASSERT_TRUE(registry.refresh());
    const auto selected = registry.list();
    ASSERT_TRUE(selected);
    ASSERT_EQ(selected->size(), 1u);
    const auto& revision = selected->front().revision_sha256;

    const auto exact_document = registry.load("docs", revision);
    ASSERT_TRUE(exact_document);
    EXPECT_EQ(exact_document->instructions, "Pinned instructions.\n");
    EXPECT_EQ(exact_document->descriptor.revision_sha256, revision);

    const auto exact_resource =
        registry.readResourceWithRevision("docs", "guide.md", revision);
    ASSERT_TRUE(exact_resource);
    EXPECT_EQ(exact_resource->content, "Pinned resource.\n");
    EXPECT_EQ(exact_resource->manifest_sha256, revision);

    const auto malformed = registry.load("docs", "not-a-digest");
    ASSERT_FALSE(malformed);
    EXPECT_EQ(malformed.error().code(), ErrorCode::ERR_LLM_SKILL_INVALID_METADATA);

    const std::string mismatch(64, '0');
    const auto mismatch_document = registry.load("docs", mismatch);
    ASSERT_FALSE(mismatch_document);
    EXPECT_EQ(mismatch_document.error().code(),
              ErrorCode::ERR_LLM_SKILL_INVALID_METADATA);

    const auto mismatch_resource =
        registry.readResourceWithRevision("docs", "guide.md", mismatch);
    ASSERT_FALSE(mismatch_resource);
    EXPECT_EQ(mismatch_resource.error().code(),
              ErrorCode::ERR_LLM_SKILL_INVALID_METADATA);

    writeSkill(root, "docs", "Changed instructions.\n");
    const auto stale_document = registry.load("docs", revision);
    ASSERT_FALSE(stale_document);
    EXPECT_EQ(stale_document.error().code(),
              ErrorCode::ERR_LLM_SKILL_INVALID_METADATA);

    const auto stale_resource =
        registry.readResourceWithRevision("docs", "guide.md", revision);
    ASSERT_FALSE(stale_resource);
    EXPECT_EQ(stale_resource.error().code(),
              ErrorCode::ERR_LLM_SKILL_INVALID_METADATA);
}

TEST(SkillRegistryTest, MissingManifestRejectsLoadAndResource) {
    TemporaryDirectory temporary;
    const auto root = temporary.path() / "skills";
    const auto package = writeSkill(root, "docs");
    writeFile(package / "guide.md", "Resource.\n");

    SkillRegistry registry(optionsFor(root));
    ASSERT_TRUE(registry.refresh());
    ASSERT_TRUE(fs::remove(package / "SKILL.md"));

    const auto document = registry.load("docs");
    ASSERT_FALSE(document);
    EXPECT_EQ(document.error().code(), ErrorCode::ERR_LLM_SKILL_NOT_FOUND);
    const auto resource = registry.readResourceWithRevision("docs", "guide.md");
    ASSERT_FALSE(resource);
    EXPECT_EQ(resource.error().code(), ErrorCode::ERR_LLM_SKILL_NOT_FOUND);
}

TEST(SkillRegistryTest, RemovedPackageDirectoryFailsUntilRefreshRecovers) {
    TemporaryDirectory temporary;
    const auto root = temporary.path() / "skills";
    const auto package = writeSkill(root, "docs", "Original instructions.\n");
    writeFile(package / "guide.md", "Resource.\n");

    SkillRegistry registry(optionsFor(root));
    ASSERT_TRUE(registry.refresh());

    std::error_code remove_error;
    fs::remove_all(package, remove_error);
    ASSERT_FALSE(remove_error);

    const auto document = registry.load("docs");
    ASSERT_FALSE(document);
    EXPECT_EQ(document.error().code(), ErrorCode::ERR_LLM_SKILL_NOT_FOUND);

    const auto resource = registry.readResourceWithRevision("docs", "guide.md");
    ASSERT_FALSE(resource);
    EXPECT_EQ(resource.error().code(), ErrorCode::ERR_LLM_SKILL_NOT_FOUND);

    const auto retained = registry.list();
    ASSERT_TRUE(retained);
    ASSERT_EQ(retained->size(), 1u);
    EXPECT_EQ(retained->front().name, "docs");

    writeSkill(root, "docs", "Recovered instructions.\n");
    writeFile(package / "guide.md", "Recovered resource.\n");

    const auto refreshed = registry.refresh();
    ASSERT_TRUE(refreshed);
    EXPECT_EQ(*refreshed, 1u);

    const auto recovered_document = registry.load("docs");
    ASSERT_TRUE(recovered_document);
    EXPECT_EQ(recovered_document->instructions, "Recovered instructions.\n");

    const auto recovered_resource =
        registry.readResourceWithRevision("docs", "guide.md");
    ASSERT_TRUE(recovered_resource);
    EXPECT_EQ(recovered_resource->content, "Recovered resource.\n");
}

TEST(SkillRegistryTest, ResourceRevisionIsReportedForOpenedBytes) {
    TemporaryDirectory temporary;
    const auto root = temporary.path() / "skills";
    const auto package = writeSkill(root, "docs");
    writeFile(package / "references" / "format.md", "Use Celsius.\n");

    SkillRegistry registry(optionsFor(root));
    ASSERT_TRUE(registry.refresh());
    const auto selected = registry.readResourceWithRevision(
        "docs", "references/format.md");
    ASSERT_TRUE(selected);
    EXPECT_EQ(selected->content, "Use Celsius.\n");
    EXPECT_EQ(selected->manifest_sha256,
              "9487b897f11fae40d0b25d6a973f11bc56c8bb79041261ab19bae76c1649cc08");
    EXPECT_EQ(selected->resource_sha256,
              "8fc79a961f1ccd9ddfd99b681b0d8c3c4c92c939ada3177d044ca4ce305c3cc8");

    writeFile(package / "references" / "format.md", "Use Fahrenheit.\n");
    const auto changed = registry.readResourceWithRevision(
        "docs", "references/format.md");
    ASSERT_TRUE(changed);
    EXPECT_EQ(changed->content, "Use Fahrenheit.\n");
    EXPECT_EQ(changed->resource_sha256,
              "8c944318dbe2a3ebcd1b702d3ef735a3175a2df95a68adc709f02874fd822208");
    EXPECT_EQ(changed->manifest_sha256, selected->manifest_sha256);
}

TEST(SkillRegistryTest, DiscoveryRejectsOversizedInstructionBodyAndRetainsSnapshot) {
    TemporaryDirectory temporary;
    const auto root = temporary.path() / "skills";
    const auto package = writeSkill(root, "bounded-body", std::string(8, 'x'));

    auto options = optionsFor(root);
    options.max_instruction_bytes = 8;
    SkillRegistry registry(std::move(options));

    ASSERT_TRUE(registry.refresh());
    const auto previous_snapshot = registry.list();
    ASSERT_TRUE(previous_snapshot);
    ASSERT_EQ(previous_snapshot->size(), 1u);

    writeFile(package / "SKILL.md",
              "---\nname: bounded-body\ndescription: Skill bounded body.\n---\n" +
                  std::string(9, 'x'));
    const auto refreshed = registry.refresh();
    ASSERT_FALSE(refreshed);
    EXPECT_EQ(refreshed.error().code(), ErrorCode::ERR_LLM_SKILL_SIZE_LIMIT);

    const auto retained_snapshot = registry.list();
    ASSERT_TRUE(retained_snapshot);
    ASSERT_EQ(retained_snapshot->size(), 1u);
    EXPECT_EQ(retained_snapshot->front().revision_sha256,
              previous_snapshot->front().revision_sha256);
}

TEST(SkillRegistryTest, DiscoveryRejectsManifestExceedingCombinedLimit) {
    TemporaryDirectory temporary;
    writeSkill(temporary.path() / "skills", "large-body",
               std::string(64 * 1024, 'x'));

    auto options = optionsFor(temporary.path() / "skills");
    options.max_instruction_bytes = 8;
    SkillRegistry registry(std::move(options));
    const auto refreshed = registry.refresh();

    ASSERT_FALSE(refreshed);
    EXPECT_EQ(refreshed.error().code(), ErrorCode::ERR_LLM_SKILL_SIZE_LIMIT);
}

TEST(SkillRegistryTest, DiscoveryEntryBudgetSpansRootsAndRetainsSnapshot) {
    TemporaryDirectory temporary;
    const auto first_root = temporary.path() / "first";
    const auto second_root = temporary.path() / "second";
    writeSkill(first_root, "alpha");
    writeSkill(second_root, "bravo");

    auto options = optionsFor(first_root);
    options.roots.push_back(second_root);
    options.max_entries_scanned = 2;
    SkillRegistry registry(std::move(options));
    const auto initial_refresh = registry.refresh();
    ASSERT_TRUE(initial_refresh);
    ASSERT_EQ(*initial_refresh, 2u);
    const auto previous_snapshot = registry.list();
    ASSERT_TRUE(previous_snapshot);
    ASSERT_EQ(previous_snapshot->size(), 2u);

    writeFile(second_root / "not-a-package.txt", "entry budget includes files\n");
    const auto over_budget_refresh = registry.refresh();
    ASSERT_FALSE(over_budget_refresh);
    EXPECT_EQ(over_budget_refresh.error().code(),
              ErrorCode::ERR_LLM_SKILL_SCAN_LIMIT);

    const auto retained_snapshot = registry.list();
    ASSERT_TRUE(retained_snapshot);
    ASSERT_EQ(retained_snapshot->size(), previous_snapshot->size());
    EXPECT_EQ((*retained_snapshot)[0].revision_sha256,
              (*previous_snapshot)[0].revision_sha256);
    EXPECT_EQ((*retained_snapshot)[1].revision_sha256,
              (*previous_snapshot)[1].revision_sha256);
}

TEST(SkillRegistryTest, AggregateManifestBudgetAcceptsLimitAndRejectsLimitPlusOne) {
    TemporaryDirectory exact_temporary;
    const auto exact_first_root = exact_temporary.path() / "first";
    const auto exact_second_root = exact_temporary.path() / "second";
    writeSkill(exact_first_root, "alpha", "Same.\n");
    writeSkill(exact_second_root, "bravo", "Same.\n");
    const auto manifest_size = static_cast<std::size_t>(
        fs::file_size(exact_first_root / "alpha" / "SKILL.md"));
    ASSERT_EQ(fs::file_size(exact_second_root / "bravo" / "SKILL.md"), manifest_size);

    auto exact_options = optionsFor(exact_first_root);
    exact_options.roots.push_back(exact_second_root);
    exact_options.max_total_manifest_bytes = manifest_size * 2;
    SkillRegistry exact_registry(std::move(exact_options));
    const auto exact_refresh = exact_registry.refresh();
    ASSERT_TRUE(exact_refresh);
    EXPECT_EQ(*exact_refresh, 2u);

    TemporaryDirectory limited_temporary;
    const auto limited_first_root = limited_temporary.path() / "first";
    const auto limited_second_root = limited_temporary.path() / "second";
    writeSkill(limited_first_root, "alpha", "Same.\n");
    fs::create_directories(limited_second_root);
    auto limited_options = optionsFor(limited_first_root);
    limited_options.roots.push_back(limited_second_root);
    limited_options.max_total_manifest_bytes = manifest_size * 2 - 1;
    SkillRegistry limited_registry(std::move(limited_options));
    ASSERT_TRUE(limited_registry.refresh());
    const auto previous_snapshot = limited_registry.list();
    ASSERT_TRUE(previous_snapshot);
    ASSERT_EQ(previous_snapshot->size(), 1u);

    writeSkill(limited_second_root, "bravo", "Same.\n");
    const auto over_budget_refresh = limited_registry.refresh();
    ASSERT_FALSE(over_budget_refresh);
    EXPECT_EQ(over_budget_refresh.error().code(),
              ErrorCode::ERR_LLM_SKILL_SCAN_LIMIT);

    const auto retained_snapshot = limited_registry.list();
    ASSERT_TRUE(retained_snapshot);
    ASSERT_EQ(retained_snapshot->size(), previous_snapshot->size());
    EXPECT_EQ(retained_snapshot->front().revision_sha256,
              previous_snapshot->front().revision_sha256);
}

TEST(SkillRegistryTest, RejectsZeroDiscoveryBudgets) {
    TemporaryDirectory temporary;
    const auto root = temporary.path() / "skills";
    fs::create_directories(root);

    for (const bool zero_entry_limit : {true, false}) {
        SCOPED_TRACE(zero_entry_limit);
        auto options = optionsFor(root);
        if (zero_entry_limit) {
            options.max_entries_scanned = 0;
        } else {
            options.max_total_manifest_bytes = 0;
        }
        SkillRegistry registry(std::move(options));
        const auto refreshed = registry.refresh();
        ASSERT_FALSE(refreshed);
        EXPECT_EQ(refreshed.error().code(), ErrorCode::ERR_UTIL_INVALID_ARGUMENT);
        EXPECT_FALSE(registry.list());
    }
}

TEST(SkillRegistryTest, FrontmatterLimitIncludesClosingDelimiter) {
    const std::string header = "---\nname: docs\ndescription: Guide for docs.\n---\n";
    for (const int adjustment : {-1, 0, 1}) {
        SCOPED_TRACE(adjustment);
        TemporaryDirectory temporary;
        const auto root = temporary.path() / "skills";
        writeFile(root / "docs" / "SKILL.md", header + "Body.\n");
        auto options = optionsFor(root);
        options.max_frontmatter_bytes =
            static_cast<std::size_t>(static_cast<int>(header.size()) + adjustment);
        SkillRegistry registry(std::move(options));
        const auto refreshed = registry.refresh();
        if (adjustment < 0) {
            ASSERT_FALSE(refreshed);
            EXPECT_EQ(refreshed.error().code(), ErrorCode::ERR_LLM_SKILL_SIZE_LIMIT);
        } else {
            ASSERT_TRUE(refreshed);
            EXPECT_EQ(*refreshed, 1u);
            ASSERT_TRUE(registry.load("docs"));
        }
    }
}

TEST(SkillRegistryTest, ManifestAndInstructionByteLimitsRespectBoundaries) {
    const std::string header = "---\nname: docs\ndescription: Guide for docs.\n---\n";
    for (const std::size_t length : {7u, 8u, 9u}) {
        SCOPED_TRACE(length);
        TemporaryDirectory temporary;
        const auto root = temporary.path() / "skills";
        writeFile(root / "docs" / "SKILL.md", header + std::string(length, 'x'));
        auto options = optionsFor(root);
        options.max_frontmatter_bytes = header.size();
        options.max_instruction_bytes = 8;
        SkillRegistry registry(options);
        const auto refreshed = registry.refresh();
        if (length > options.max_instruction_bytes) {
            ASSERT_FALSE(refreshed);
            EXPECT_EQ(refreshed.error().code(), ErrorCode::ERR_LLM_SKILL_SIZE_LIMIT);
        } else {
            ASSERT_TRUE(refreshed);
            const auto document = registry.load("docs");
            ASSERT_TRUE(document);
            EXPECT_EQ(document->instructions, std::string(length, 'x'));
        }

        options.max_frontmatter_bytes += 10;
        SkillRegistry relaxed_manifest(std::move(options));
        if (length > 8) {
            const auto relaxed_refresh = relaxed_manifest.refresh();
            ASSERT_FALSE(relaxed_refresh);
            EXPECT_EQ(relaxed_refresh.error().code(), ErrorCode::ERR_LLM_SKILL_SIZE_LIMIT);
        } else {
            ASSERT_TRUE(relaxed_manifest.refresh());
            const auto document = relaxed_manifest.load("docs");
            ASSERT_TRUE(document);
            EXPECT_EQ(document->instructions, std::string(length, 'x'));
        }
    }
}

TEST(SkillRegistryTest, ResourceByteLimitRespectsBoundaries) {
    TemporaryDirectory temporary;
    const auto root = temporary.path() / "skills";
    const auto package = writeSkill(root, "docs");
    auto options = optionsFor(root);
    options.max_resource_bytes = 8;
    SkillRegistry registry(std::move(options));
    ASSERT_TRUE(registry.refresh());

    for (const std::size_t length : {7u, 8u, 9u}) {
        SCOPED_TRACE(length);
        writeFile(package / "resource.txt", std::string(length, 'x'));
        const auto resource = registry.readResourceWithRevision("docs", "resource.txt");
        if (length > 8) {
            ASSERT_FALSE(resource);
            EXPECT_EQ(resource.error().code(), ErrorCode::ERR_LLM_SKILL_SIZE_LIMIT);
        } else {
            ASSERT_TRUE(resource);
            EXPECT_EQ(resource->content, std::string(length, 'x'));
        }
    }
}

TEST(SkillRegistryTest, RejectsOverflowingManifestLimit) {
    TemporaryDirectory temporary;
    const auto root = temporary.path() / "skills";
    fs::create_directories(root);
    auto options = optionsFor(root);
    options.max_instruction_bytes = std::numeric_limits<std::size_t>::max();
    SkillRegistry registry(options);

    auto refreshed = registry.refresh();
    ASSERT_FALSE(refreshed);
    EXPECT_EQ(refreshed.error().code(), ErrorCode::ERR_UTIL_INVALID_ARGUMENT);
    ASSERT_FALSE(registry.list());

    writeSkill(root, "docs");
    refreshed = registry.refresh();
    ASSERT_FALSE(refreshed);
    EXPECT_EQ(refreshed.error().code(), ErrorCode::ERR_UTIL_INVALID_ARGUMENT);
    ASSERT_FALSE(registry.list());

    options.max_instruction_bytes =
        std::numeric_limits<std::size_t>::max() - options.max_frontmatter_bytes;
    SkillRegistry valid_registry(std::move(options));
    ASSERT_TRUE(valid_registry.refresh());
    ASSERT_TRUE(valid_registry.load("docs"));
}

TEST(SkillRegistryTest, DiscoversThousandPackages) {
    TemporaryDirectory temporary;
    const auto root = temporary.path() / "skills";
    for (int index = 0; index < 1000; ++index) {
        writeSkill(root, "skill-" + std::to_string(index), "Body.\n");
    }
    SkillRegistry registry(optionsFor(root));
    const auto refreshed = registry.refresh();
    ASSERT_TRUE(refreshed);
    EXPECT_EQ(*refreshed, 1000u);
    const auto listed = registry.list();
    ASSERT_TRUE(listed);
    ASSERT_EQ(listed->size(), 1000u);
    const auto selected = registry.load("skill-999");
    ASSERT_TRUE(selected);
    EXPECT_EQ(selected->instructions, "Body.\n");
}

TEST(SkillRegistryTest, RejectsOversizedFrontmatterDuringDiscovery) {
    TemporaryDirectory temporary;
    writeSkill(temporary.path() / "skills", "large-metadata",
               "Instructions.\n");

    auto options = optionsFor(temporary.path() / "skills");
    options.max_frontmatter_bytes = 16;
    SkillRegistry registry(std::move(options));
    const auto refreshed = registry.refresh();

    ASSERT_FALSE(refreshed);
    EXPECT_EQ(refreshed.error().code(), ErrorCode::ERR_LLM_SKILL_SIZE_LIMIT);
}

TEST(SkillRegistryTest, ListRequiresSuccessfulRefresh) {
    TemporaryDirectory temporary;
    SkillRegistry registry(optionsFor(temporary.path()));

    const auto listed = registry.list();
    ASSERT_FALSE(listed);
    EXPECT_EQ(listed.error().code(),
              ErrorCode::ERR_LLM_SKILL_REGISTRY_NOT_INITIALIZED);
}

TEST(SkillRegistryTest, InvalidManifestDoesNotReplacePreviousSnapshot) {
    TemporaryDirectory temporary;
    const auto root = temporary.path() / "skills";
    writeSkill(root, "valid");

    SkillRegistry registry(optionsFor(root));
    ASSERT_TRUE(registry.refresh());

    writeFile(root / "broken" / "SKILL.md", "name: broken\ndescription: missing fences\n");
    const auto refresh_result = registry.refresh();
    ASSERT_FALSE(refresh_result);
    EXPECT_EQ(refresh_result.error().code(),
              ErrorCode::ERR_LLM_SKILL_INVALID_METADATA);

    const auto listed = registry.list();
    ASSERT_TRUE(listed);
    ASSERT_EQ(listed->size(), 1u);
    EXPECT_EQ(listed->front().name, "valid");
}

TEST(SkillRegistryTest, FailedSecondRootRefreshRetainsSnapshotUntilRecovery) {
    TemporaryDirectory temporary;
    const auto first_root = temporary.path() / "first";
    const auto second_root = temporary.path() / "second";
    const auto alpha = writeSkill(first_root, "alpha", "Original instructions.\n");
    writeSkill(second_root, "beta");
    writeFile(alpha / "guide.md", "Original resource.\n");

    auto options = optionsFor(first_root);
    options.roots.push_back(second_root);
    SkillRegistry registry(std::move(options));
    ASSERT_TRUE(registry.refresh());
    const auto original = registry.list();
    ASSERT_TRUE(original);
    ASSERT_EQ(original->size(), 2u);

    writeSkill(first_root, "gamma");
    const auto duplicate = writeSkill(second_root, "alpha");
    const auto rejected_duplicate = registry.refresh();
    ASSERT_FALSE(rejected_duplicate);
    EXPECT_EQ(rejected_duplicate.error().code(), ErrorCode::ERR_LLM_SKILL_DUPLICATE_NAME);
    auto retained = registry.list();
    ASSERT_TRUE(retained);
    ASSERT_EQ(retained->size(), original->size());
    for (std::size_t i = 0; i < original->size(); ++i) {
        EXPECT_EQ((*retained)[i].name, (*original)[i].name);
        EXPECT_EQ((*retained)[i].description, (*original)[i].description);
        EXPECT_EQ((*retained)[i].package_root, (*original)[i].package_root);
        EXPECT_EQ((*retained)[i].revision_sha256, (*original)[i].revision_sha256);
    }
    ASSERT_TRUE(fs::remove(duplicate / "SKILL.md"));

    writeFile(second_root / "broken" / "SKILL.md", "not frontmatter\n");
    const auto rejected_manifest = registry.refresh();
    ASSERT_FALSE(rejected_manifest);
    EXPECT_EQ(rejected_manifest.error().code(), ErrorCode::ERR_LLM_SKILL_INVALID_METADATA);
    retained = registry.list();
    ASSERT_TRUE(retained);
    ASSERT_EQ(retained->size(), 2u);
    EXPECT_EQ((*retained)[0].name, "alpha");
    EXPECT_EQ((*retained)[1].name, "beta");

    ASSERT_TRUE(fs::remove(alpha / "SKILL.md"));
    const auto unavailable = registry.load("alpha");
    ASSERT_FALSE(unavailable);
    EXPECT_EQ(unavailable.error().code(), ErrorCode::ERR_LLM_SKILL_NOT_FOUND);
    const auto unavailable_resource = registry.readResource("alpha", "guide.md");
    ASSERT_FALSE(unavailable_resource);
    EXPECT_EQ(unavailable_resource.error().code(), ErrorCode::ERR_LLM_SKILL_NOT_FOUND);
    retained = registry.list();
    ASSERT_TRUE(retained);
    ASSERT_EQ(retained->size(), 2u);
    EXPECT_EQ((*retained)[0].revision_sha256, (*original)[0].revision_sha256);

    writeSkill(first_root, "alpha", "Original instructions.\n");
    ASSERT_TRUE(fs::remove(second_root / "broken" / "SKILL.md"));
    const auto recovered = registry.refresh();
    ASSERT_TRUE(recovered);
    EXPECT_EQ(*recovered, 3u);
    const auto published = registry.list();
    ASSERT_TRUE(published);
    ASSERT_EQ(published->size(), 3u);
    EXPECT_EQ((*published)[0].name, "alpha");
    EXPECT_EQ((*published)[1].name, "beta");
    EXPECT_EQ((*published)[2].name, "gamma");
    const auto loaded = registry.load("alpha");
    ASSERT_TRUE(loaded);
    EXPECT_EQ(loaded->instructions, "Original instructions.\n");
}

TEST(SkillRegistryTest, ConcurrentRefreshAndReadersObserveCompleteSnapshots) {
    TemporaryDirectory temporary;
    const auto root = temporary.path() / "skills";
    writeSkill(root, "alpha", "Stable instructions.\n");

    SkillRegistry registry(optionsFor(root));
    ASSERT_TRUE(registry.refresh());
    writeSkill(root, "beta", "New instructions.\n");

    std::barrier start{2};
    std::barrier first_published{2};
    std::atomic<bool> finished{false};
    std::atomic<bool> failed{false};
    std::thread refresher([&] {
        start.arrive_and_wait();
        const auto first = registry.refresh();
        if (!first || *first != 2u) {
            failed.store(true);
        }
        first_published.arrive_and_wait();
        for (int attempt = 0; attempt < 31 && !failed.load(); ++attempt) {
            const auto refreshed = registry.refresh();
            if (!refreshed || *refreshed != 2u) {
                failed.store(true);
                break;
            }
        }
        finished.store(true);
    });

    const auto old_snapshot = registry.list();
    const bool observed_old = old_snapshot && old_snapshot->size() == 1u &&
        (*old_snapshot)[0].name == "alpha";
    start.arrive_and_wait();
    first_published.arrive_and_wait();
    const auto new_snapshot = registry.list();
    const bool observed_new = new_snapshot && new_snapshot->size() == 2u &&
        (*new_snapshot)[0].name == "alpha" && (*new_snapshot)[1].name == "beta";
    do {
        const auto listed = registry.list();
        if (!listed || (listed->size() != 1u && listed->size() != 2u) ||
            (*listed)[0].name != "alpha" ||
            (listed->size() == 2u && (*listed)[1].name != "beta")) {
            failed.store(true);
            break;
        }
        const auto document = registry.load("alpha");
        if (!document || document->instructions != "Stable instructions.\n") {
            failed.store(true);
            break;
        }
        std::this_thread::yield();
    } while (!finished.load());
    refresher.join();

    EXPECT_TRUE(observed_old);
    EXPECT_TRUE(observed_new);
    EXPECT_FALSE(failed.load());
    const auto listed = registry.list();
    ASSERT_TRUE(listed);
    EXPECT_EQ(listed->size(), 2u);
}

TEST(SkillRegistryTest, DuplicateFrontmatterKeysAreRejected) {
    TemporaryDirectory temporary;
    writeFile(temporary.path() / "skills" / "docs" / "SKILL.md",
              "---\nname: docs\nname: alternate\ndescription: Guide.\n---\n");

    SkillRegistry registry(optionsFor(temporary.path() / "skills"));
    const auto refreshed = registry.refresh();

    ASSERT_FALSE(refreshed);
    EXPECT_EQ(refreshed.error().code(),
              ErrorCode::ERR_LLM_SKILL_INVALID_METADATA);
}

TEST(SkillRegistryTest, NonAsciiPackageNameReturnsMetadataError) {
    TemporaryDirectory temporary;
    const auto root = temporary.path() / "skills";
    writeSkill(root, "valid");
    SkillRegistry registry(optionsFor(root));
    ASSERT_TRUE(registry.refresh());

    const auto non_ascii = fs::path(u8"\U0001F600");
    writeFile(root / non_ascii / "SKILL.md",
              "---\nname: docs\ndescription: Guide.\n---\nBody.\n");

    const auto refreshed = registry.refresh();
    ASSERT_FALSE(refreshed);
    EXPECT_EQ(refreshed.error().code(), ErrorCode::ERR_LLM_SKILL_INVALID_METADATA);
    const auto retained = registry.list();
    ASSERT_TRUE(retained);
    ASSERT_EQ(retained->size(), 1u);
    EXPECT_EQ(retained->front().name, "valid");
}

TEST(SkillRegistryTest, InvalidUtf8InIgnoredFrontmatterTextIsRejected) {
    TemporaryDirectory temporary;
    std::string manifest =
        "---\nname: docs\ndescription: Guide.\n# ignored comment ";
    manifest.append("\xc3", 1);
    manifest.append("\n---\nInstructions are loaded later.\n");
    writeFile(temporary.path() / "skills" / "docs" / "SKILL.md", manifest);

    SkillRegistry registry(optionsFor(temporary.path() / "skills"));
    const auto refreshed = registry.refresh();

    ASSERT_FALSE(refreshed);
    EXPECT_EQ(refreshed.error().code(), ErrorCode::ERR_LLM_SKILL_INVALID_CONTENT);
}

TEST(SkillRegistryTest, DuplicateNamesAcrossRootsAreRejected) {
    TemporaryDirectory temporary;
    const auto first_root = temporary.path() / "first";
    const auto second_root = temporary.path() / "second";
    writeSkill(first_root, "shared");
    writeSkill(second_root, "shared");

    auto options = optionsFor(first_root);
    options.roots.push_back(second_root);
    SkillRegistry registry(std::move(options));
    const auto refreshed = registry.refresh();

    ASSERT_FALSE(refreshed);
    EXPECT_EQ(refreshed.error().code(),
              ErrorCode::ERR_LLM_SKILL_DUPLICATE_NAME);
    EXPECT_FALSE(registry.list());
}

TEST(SkillRegistryTest, UnicodeResourcePathIsReadable) {
    TemporaryDirectory temporary;
    const auto root = temporary.path() / "skills";
    const auto package = writeSkill(root, "docs");
    writeFile(package / "references" / fs::path(u8"\u65e5\u672c\u8a9e.md"),
              "Unicode resource.\n");

    SkillRegistry registry(optionsFor(root));
    ASSERT_TRUE(registry.refresh());
    const auto resource =
        registry.readResourceWithRevision(
            "docs", "references/\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e.md");
    ASSERT_TRUE(resource);
    EXPECT_EQ(resource->content, "Unicode resource.\n");
}

#ifndef _WIN32
TEST(SkillRegistryTest, FifoResourceDoesNotBlockOrReturnContent) {
    TemporaryDirectory temporary;
    const auto root = temporary.path() / "skills";
    const auto package = writeSkill(root, "docs");
    ASSERT_EQ(::mkfifo((package / "fifo.md").c_str(), 0600), 0);

    SkillRegistry registry(optionsFor(root));
    ASSERT_TRUE(registry.refresh());

    const auto resource =
        registry.readResourceWithRevision("docs", "fifo.md");
    ASSERT_FALSE(resource);
    EXPECT_EQ(resource.error().code(), ErrorCode::ERR_LLM_SKILL_IO_FAILED);
}
#endif

TEST(SkillRegistryTest, RejectsTraversalAndOversizedResources) {
    TemporaryDirectory temporary;
    const auto root = temporary.path() / "skills";
    const auto package = writeSkill(root, "docs");
    writeFile(package / "large.md", "123456789");

    auto options = optionsFor(root);
    options.max_resource_bytes = 8;
    SkillRegistry registry(std::move(options));
    ASSERT_TRUE(registry.refresh());

    const auto traversal = registry.readResource("docs", "../outside.md");
    ASSERT_FALSE(traversal);
    EXPECT_EQ(traversal.error().code(), ErrorCode::ERR_LLM_SKILL_PATH_ESCAPE);

    const auto absolute = registry.readResource(
        "docs", (temporary.path() / "outside.md").string());
    ASSERT_FALSE(absolute);
    EXPECT_EQ(absolute.error().code(), ErrorCode::ERR_LLM_SKILL_PATH_ESCAPE);

    const auto oversized = registry.readResource("docs", "large.md");
    ASSERT_FALSE(oversized);
    EXPECT_EQ(oversized.error().code(), ErrorCode::ERR_LLM_SKILL_SIZE_LIMIT);
}

TEST(SkillRegistryTest, MissingResourceReturnsNotFound) {
    TemporaryDirectory temporary;
    const auto root = temporary.path() / "skills";
    writeSkill(root, "docs");

    SkillRegistry registry(optionsFor(root));
    ASSERT_TRUE(registry.refresh());

    const auto resource = registry.readResource("docs", "references/missing.md");
    ASSERT_FALSE(resource);
    EXPECT_EQ(resource.error().code(), ErrorCode::ERR_LLM_SKILL_NOT_FOUND);
}

TEST(SkillRegistryTest, RejectsInvalidUtf8AndNulInResourcePaths) {
    TemporaryDirectory temporary;
    const auto root = temporary.path() / "skills";
    writeSkill(root, "docs");

    SkillRegistry registry(optionsFor(root));
    ASSERT_TRUE(registry.refresh());

    const std::string invalid_utf8_path("\xc3\x28", 2);
    const auto invalid_utf8 = registry.readResource("docs", invalid_utf8_path);
    ASSERT_FALSE(invalid_utf8);
    EXPECT_EQ(invalid_utf8.error().code(), ErrorCode::ERR_LLM_SKILL_PATH_ESCAPE);

    const std::string nul_path("missing\0file.md", 15);
    const auto nul = registry.readResource("docs", nul_path);
    ASSERT_FALSE(nul);
    EXPECT_EQ(nul.error().code(), ErrorCode::ERR_LLM_SKILL_PATH_ESCAPE);
}

TEST(SkillRegistryTest, RejectsSymlinkedResources) {
    TemporaryDirectory temporary;
    const auto root = temporary.path() / "skills";
    const auto package = writeSkill(root, "docs");
    const auto outside = temporary.path() / "outside.md";
    writeFile(outside, "outside package\n");

    std::error_code error;
    fs::create_symlink(outside, package / "linked.md", error);
    if (error) {
        GTEST_SKIP() << "Symlink creation is not permitted in this environment";
    }

    SkillRegistry registry(optionsFor(root));
    ASSERT_TRUE(registry.refresh());
    const auto resource = registry.readResource("docs", "linked.md");
    ASSERT_FALSE(resource);
    EXPECT_EQ(resource.error().code(), ErrorCode::ERR_LLM_SKILL_PATH_ESCAPE);
}

TEST(SkillRegistryTest, ResourceReplacementRaceNeverFollowsExternalSymlink) {
    TemporaryDirectory temporary;
    const auto root = temporary.path() / "skills";
    const auto package = writeSkill(root, "docs");
    const auto resource_path = package / "guide.md";
    const std::string safe_content = "In-package resource.\n";
    const std::string outside_content = "outside-secret-must-not-be-read\n";
    const auto outside = temporary.path() / "outside.md";
    writeFile(resource_path, safe_content);
    writeFile(outside, outside_content);

    std::error_code symlink_error;
    fs::create_symlink(outside, package / "symlink-probe", symlink_error);
    if (symlink_error) {
        GTEST_SKIP() << "Symlink creation is not permitted in this environment";
    }
    ASSERT_TRUE(fs::remove(package / "symlink-probe", symlink_error));

    SkillRegistry registry(optionsFor(root));
    ASSERT_TRUE(registry.refresh());

    std::barrier start{2};
    std::atomic<bool> violated{false};
    std::thread replacer([&] {
        start.arrive_and_wait();
        for (int attempt = 0; attempt < 400; ++attempt) {
            std::error_code ignored;
            fs::remove(resource_path, ignored);
            fs::create_symlink(outside, resource_path, ignored);
            std::this_thread::yield();
            fs::remove(resource_path, ignored);
            writeFile(resource_path, safe_content);
        }
    });

    start.arrive_and_wait();
    for (int attempt = 0; attempt < 4000; ++attempt) {
        const auto resource = registry.readResource("docs", "guide.md");
        if (resource &&
            resource->find(outside_content) != std::string::npos) {
            violated.store(true);
            break;
        }
        std::this_thread::yield();
    }
    replacer.join();

    writeFile(resource_path, safe_content);
    const auto restored = registry.readResource("docs", "guide.md");
    ASSERT_TRUE(restored);
    EXPECT_EQ(*restored, safe_content);
    EXPECT_FALSE(violated.load());
}

TEST(SkillRegistryTest, RejectsSymlinkedPackageDirectoryDuringDiscovery) {
    TemporaryDirectory temporary;
    const auto root = temporary.path() / "skills";
    const auto target = writeSkill(temporary.path() / "external", "docs");
    fs::create_directories(root);

    std::error_code error;
    fs::create_directory_symlink(target, root / "docs", error);
    if (error) {
        GTEST_SKIP() << "Symlink creation is not permitted in this environment";
    }

    SkillRegistry registry(optionsFor(root));
    const auto refreshed = registry.refresh();

    ASSERT_FALSE(refreshed);
    EXPECT_EQ(refreshed.error().code(), ErrorCode::ERR_LLM_SKILL_PATH_ESCAPE);
}

TEST(SkillRegistryTest, RejectsSymlinkedManifestDuringDiscovery) {
    TemporaryDirectory temporary;
    const auto root = temporary.path() / "skills";
    const auto package = root / "docs";
    fs::create_directories(package);
    const auto outside = temporary.path() / "SKILL.md";
    writeFile(outside,
              "---\nname: docs\ndescription: External manifest.\n---\n");

    std::error_code error;
    fs::create_symlink(outside, package / "SKILL.md", error);
    if (error) {
        GTEST_SKIP() << "Symlink creation is not permitted in this environment";
    }

    SkillRegistry registry(optionsFor(root));
    const auto refreshed = registry.refresh();

    ASSERT_FALSE(refreshed);
    EXPECT_EQ(refreshed.error().code(), ErrorCode::ERR_LLM_SKILL_PATH_ESCAPE);
}

TEST(SkillRegistryTest, RejectsManifestReplacedBySymlinkAfterRefresh) {
    TemporaryDirectory temporary;
    const auto root = temporary.path() / "skills";
    const auto package = writeSkill(root, "docs");
    const auto outside = temporary.path() / "outside.md";
    writeFile(outside, "---\nname: docs\ndescription: outside\n---\nsecret\n");

    SkillRegistry registry(optionsFor(root));
    ASSERT_TRUE(registry.refresh());

    std::error_code error;
    fs::remove(package / "SKILL.md", error);
    ASSERT_FALSE(error);
    fs::create_symlink(outside, package / "SKILL.md", error);
    if (error) {
        GTEST_SKIP() << "Symlink creation is not permitted in this environment";
    }

    const auto document = registry.load("docs");
    ASSERT_FALSE(document);
    EXPECT_EQ(document.error().code(), ErrorCode::ERR_LLM_SKILL_PATH_ESCAPE);
}

TEST(SkillRegistryTest, RejectsPackageRootReplacedBySymlinkAfterRefresh) {
    TemporaryDirectory temporary;
    const auto root = temporary.path() / "skills";
    writeSkill(root, "docs");

    SkillRegistry registry(optionsFor(root));
    ASSERT_TRUE(registry.refresh());

    const auto external_root = temporary.path() / "external_skills";
    const auto external_package = writeSkill(external_root, "docs");
    writeFile(external_package / "private.md", "external content\n");

    std::error_code error;
    const auto moved_root = temporary.path() / "original_skills";
    fs::rename(root, moved_root, error);
    if (error) {
        GTEST_SKIP() << "Root replacement is not permitted in this environment";
    }
    fs::create_directory_symlink(external_root, root, error);
    if (error) {
        GTEST_SKIP() << "Directory symlink creation is not permitted in this environment";
    }

    const auto document = registry.load("docs");
    ASSERT_FALSE(document);
    EXPECT_EQ(document.error().code(), ErrorCode::ERR_LLM_SKILL_PATH_ESCAPE);

    const auto resource = registry.readResource("docs", "private.md");
    ASSERT_FALSE(resource);
    EXPECT_EQ(resource.error().code(), ErrorCode::ERR_LLM_SKILL_PATH_ESCAPE);
}

TEST(SkillRegistryTest, RejectsInvalidUtf8Resources) {
    TemporaryDirectory temporary;
    const auto root = temporary.path() / "skills";
    const auto package = writeSkill(root, "docs");
    writeFile(package / "invalid.txt", std::string("\xc3\x28", 2));

    SkillRegistry registry(optionsFor(root));
    ASSERT_TRUE(registry.refresh());
    const auto resource = registry.readResource("docs", "invalid.txt");
    ASSERT_FALSE(resource);
    EXPECT_EQ(resource.error().code(), ErrorCode::ERR_LLM_SKILL_INVALID_CONTENT);
}

} // namespace
