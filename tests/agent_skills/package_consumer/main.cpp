#include <agent_skills/skill_registry.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

namespace fs = std::filesystem;

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "Expected a fixture directory\n";
        return 1;
    }
    const fs::path root(argv[1]);
    fs::create_directories(root / "docs");
    {
        std::ofstream manifest(root / "docs" / "SKILL.md", std::ios::binary);
        manifest << "---\nname: docs\ndescription: Guide for docs.\n---\n"
                    "Use the documented process.\n";
        if (!manifest) {
            std::cerr << "Failed to write manifest\n";
            return 1;
        }
    }
    {
        std::ofstream resource(root / "docs" / "format.md", std::ios::binary);
        resource << "Use Celsius.\n";
        if (!resource) {
            std::cerr << "Failed to write resource\n";
            return 1;
        }
    }

    themis::llm::SkillRegistryOptions options;
    options.roots = {root};
    themis::llm::SkillRegistry registry(options);
    const auto refresh = registry.refresh();
    const auto list = registry.list();
    const auto document = registry.load("docs");
    const auto resource = registry.readResourceWithRevision("docs", "format.md");
    const auto missing = registry.load("missing");
    if (!refresh || *refresh != 1 || !list || list->size() != 1 ||
        list->front().name != "docs") {
        std::cerr << "Discovery or list failed\n";
        return 1;
    }
    if (!document || document->instructions != "Use the documented process.\n" ||
        document->descriptor.revision_sha256 !=
            "9487b897f11fae40d0b25d6a973f11bc56c8bb79041261ab19bae76c1649cc08") {
        std::cerr << "Manifest content or digest mismatch\n";
        return 1;
    }
    if (!resource || resource->content != "Use Celsius.\n" ||
        resource->manifest_sha256 != document->descriptor.revision_sha256 ||
        resource->resource_sha256 !=
            "8fc79a961f1ccd9ddfd99b681b0d8c3c4c92c939ada3177d044ca4ce305c3cc8") {
        std::cerr << "Resource content or digest mismatch\n";
        return 1;
    }
    if (missing || missing.error().message().empty()) {
        std::cerr << "Missing-skill error or host error registry failed\n";
        return 1;
    }
    return 0;
}
