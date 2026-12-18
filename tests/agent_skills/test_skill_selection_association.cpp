#include "llm/skill_selection_association.h"

#include <gtest/gtest.h>

#include <array>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <utility>

namespace {

namespace fs = std::filesystem;
using themis::errors::ErrorCode;
using themis::llm::SkillRegistry;
using themis::llm::SkillRegistryOptions;
using themis::llm::SkillSelectionIssuer;
using themis::llm::SkillSelectionPolicyDecision;
using themis::llm::SkillSelectionRequest;

class TemporaryDirectory {
public:
    TemporaryDirectory() {
        static std::atomic_uint64_t sequence{0};
        path_ = fs::temp_directory_path() /
                ("themis_skill_selection_" +
                 std::to_string(std::chrono::steady_clock::now()
                                    .time_since_epoch()
                                    .count()) +
                 "_" + std::to_string(sequence.fetch_add(1)));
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
    ASSERT_TRUE(output.is_open());
    output.write(contents.data(), static_cast<std::streamsize>(contents.size()));
}

std::string readFile(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    EXPECT_TRUE(input.is_open());
    return std::string(std::istreambuf_iterator<char>(input), {});
}

fs::path writeSkill(const fs::path& root, std::string_view name,
                    std::string_view instructions = "Pinned guidance.\n") {
    const auto package = root / name;
    writeFile(package / "SKILL.md",
              "---\nname: " + std::string(name) + "\ndescription: Guide.\n---\n" +
                  std::string(instructions));
    return package;
}

std::shared_ptr<SkillRegistry> registryFor(const fs::path& root) {
    SkillRegistryOptions options;
    options.roots = {root};
    auto registry = std::make_shared<SkillRegistry>(std::move(options));
    EXPECT_TRUE(registry->refresh());
    return registry;
}

SkillSelectionRequest baseRequest(
    const fs::path& package_root,
    const themis::llm::SkillDescriptor& descriptor) {
    SkillSelectionRequest request;
    request.package_root = package_root;
    request.name = descriptor.name;
    request.manifest_revision_sha256 = descriptor.revision_sha256;
    request.authenticated_principal = "principal-1";
    request.tenant = "tenant-1";
    request.resolved_mode = "agentic";
    request.policy_decision = SkillSelectionPolicyDecision::Allow;
    request.evaluated_at = std::chrono::steady_clock::now();
    return request;
}

TEST(SkillSelectionAssociationTest, BindsHostIdentityAndRevalidatesExactResource) {
    TemporaryDirectory temporary;
    const auto package = writeSkill(temporary.path(), "host-selection");
    writeFile(package / "references" / "scope.md", "authorized scope\n");
    const auto manifest_before = readFile(package / "SKILL.md");
    const auto resource_before =
        readFile(package / "references" / "scope.md");
    auto registry = registryFor(temporary.path());
    const auto descriptors = registry->list();
    ASSERT_TRUE(descriptors);
    const auto resource = registry->readResourceWithRevision(
        "host-selection", "references/scope.md",
        descriptors->front().revision_sha256);
    ASSERT_TRUE(resource);

    auto request = baseRequest(package, descriptors->front());
    request.resource_path = "references/scope.md";
    request.resource_revision_sha256 = resource->resource_sha256;
    SkillSelectionIssuer issuer(registry);
    const auto selection = issuer.issue(std::move(request));
    ASSERT_TRUE(selection);

    EXPECT_TRUE(selection->handle() == selection->handle());
    EXPECT_EQ(selection->authenticatedPrincipal(), "principal-1");
    EXPECT_EQ(selection->tenant(), "tenant-1");
    EXPECT_EQ(selection->resolvedMode(), "agentic");
    EXPECT_EQ(selection->policyDecision(),
              SkillSelectionPolicyDecision::Allow);
    ASSERT_TRUE(selection->resourcePath());
    EXPECT_EQ(*selection->resourcePath(), "references/scope.md");

    const auto revalidated = issuer.revalidate(*selection);
    ASSERT_TRUE(revalidated);
    ASSERT_TRUE(revalidated->resource);
    EXPECT_EQ(revalidated->resource->content, "authorized scope\n");
    EXPECT_FALSE(revalidated->document);
    EXPECT_EQ(readFile(package / "SKILL.md"), manifest_before);
    EXPECT_EQ(readFile(package / "references" / "scope.md"),
              resource_before);

    for (const auto& identity :
         std::array<std::string, 3>{"principal-2", "tenant-2", "rag"}) {
        auto foreign_request = baseRequest(package, descriptors->front());
        if (identity == "principal-2") {
            foreign_request.authenticated_principal = identity;
        } else if (identity == "tenant-2") {
            foreign_request.tenant = identity;
        } else {
            foreign_request.resolved_mode = identity;
        }
        SkillSelectionIssuer foreign(registry);
        const auto foreign_selection =
            foreign.issue(std::move(foreign_request));
        ASSERT_TRUE(foreign_selection);
        const auto cross_issuer =
            foreign.revalidate(*selection);
        ASSERT_FALSE(cross_issuer);
        EXPECT_EQ(cross_issuer.error().code(),
                  ErrorCode::ERR_QUERY_ACCESS_DENIED);
    }
}

TEST(SkillSelectionAssociationTest, DeniedOrMalformedHostInputFailsClosed) {
    TemporaryDirectory temporary;
    const auto package = writeSkill(temporary.path(), "host-selection");
    auto registry = registryFor(temporary.path());
    const auto descriptors = registry->list();
    ASSERT_TRUE(descriptors);
    SkillSelectionIssuer issuer(registry);
    auto request = baseRequest(package, descriptors->front());

    request.policy_decision = SkillSelectionPolicyDecision::Deny;
    auto denied = issuer.issue(request);
    ASSERT_FALSE(denied);
    EXPECT_EQ(denied.error().code(), ErrorCode::ERR_QUERY_ACCESS_DENIED);

    request.policy_decision = SkillSelectionPolicyDecision::Allow;
    auto manifest_only = issuer.issue(request);
    ASSERT_TRUE(manifest_only);
    auto manifest_content = issuer.revalidate(*manifest_only);
    ASSERT_TRUE(manifest_content);
    ASSERT_TRUE(manifest_content->document);
    EXPECT_EQ(manifest_content->document->instructions, "Pinned guidance.\n");
    EXPECT_FALSE(manifest_content->resource);

    request.resource_path = "references/scope.md";
    auto partial_resource = issuer.issue(request);
    ASSERT_FALSE(partial_resource);
    EXPECT_EQ(partial_resource.error().code(),
              ErrorCode::ERR_UTIL_INVALID_ARGUMENT);

    SkillSelectionIssuer missing(nullptr);
    auto unavailable = missing.issue(request);
    ASSERT_FALSE(unavailable);
    EXPECT_EQ(unavailable.error().code(),
              ErrorCode::ERR_UTIL_INVALID_ARGUMENT);

    auto spoofed_name = request;
    spoofed_name.name = "spoofed-name";
    EXPECT_FALSE(issuer.issue(spoofed_name));
    auto spoofed_root = request;
    spoofed_root.package_root = temporary.path() / "missing";
    EXPECT_FALSE(issuer.issue(spoofed_root));
    auto spoofed_revision = request;
    spoofed_revision.manifest_revision_sha256 =
        std::string(64, '0');
    EXPECT_FALSE(issuer.issue(spoofed_revision));
    auto untrusted_future = request;
    untrusted_future.evaluated_at =
        std::chrono::steady_clock::now() + std::chrono::minutes(1);
    EXPECT_FALSE(issuer.issue(untrusted_future));
}

TEST(SkillSelectionAssociationTest, RevalidationRejectsEveryIdentityMismatch) {
    TemporaryDirectory first_root;
    TemporaryDirectory second_root;
    TemporaryDirectory holding_root;
    const auto package = writeSkill(first_root.path(), "host-selection");
    writeFile(package / "references" / "scope.md", "original\n");
    SkillRegistryOptions options;
    options.roots = {first_root.path(), second_root.path()};
    auto first_registry = std::make_shared<SkillRegistry>(std::move(options));
    ASSERT_TRUE(first_registry->refresh());
    const auto descriptors = first_registry->list();
    ASSERT_TRUE(descriptors);
    const auto resource = first_registry->readResourceWithRevision(
        "host-selection", "references/scope.md",
        descriptors->front().revision_sha256);
    ASSERT_TRUE(resource);
    auto request = baseRequest(package, descriptors->front());
    request.resource_path = "references/scope.md";
    request.resource_revision_sha256 = resource->resource_sha256;
    SkillSelectionIssuer first_issuer(first_registry);
    const auto selection = first_issuer.issue(std::move(request));
    ASSERT_TRUE(selection);

    const auto moved_package = second_root.path() / "host-selection";
    fs::rename(package, moved_package);
    ASSERT_TRUE(first_registry->refresh());
    auto wrong_root = first_issuer.revalidate(*selection);
    ASSERT_FALSE(wrong_root);
    EXPECT_EQ(wrong_root.error().code(),
              ErrorCode::ERR_LLM_SKILL_INVALID_METADATA);

    const auto held_package = holding_root.path() / "host-selection";
    fs::rename(moved_package, held_package);
    const auto different_package =
        writeSkill(second_root.path(), "different-selection");
    ASSERT_TRUE(first_registry->refresh());
    auto wrong_name = first_issuer.revalidate(*selection);
    ASSERT_FALSE(wrong_name);
    EXPECT_EQ(wrong_name.error().code(), ErrorCode::ERR_LLM_SKILL_NOT_FOUND);

    fs::remove_all(different_package);
    fs::rename(held_package, moved_package);
    fs::rename(moved_package, package);
    ASSERT_TRUE(first_registry->refresh());
    writeFile(package / "references" / "scope.md", "changed\n");
    auto wrong_resource = first_issuer.revalidate(*selection);
    ASSERT_FALSE(wrong_resource);
    EXPECT_EQ(wrong_resource.error().code(),
              ErrorCode::ERR_LLM_SKILL_INVALID_METADATA);

    writeFile(package / "SKILL.md",
              "---\nname: host-selection\ndescription: Changed.\n---\n"
              "Changed guidance.\n");
    auto wrong_manifest = first_issuer.revalidate(*selection);
    ASSERT_FALSE(wrong_manifest);
    EXPECT_EQ(wrong_manifest.error().code(),
              ErrorCode::ERR_LLM_SKILL_INVALID_METADATA);
}

} // namespace
