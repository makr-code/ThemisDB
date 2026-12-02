#include <agent_skills/skill_registry.h>

#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;

int main(int argc, char** argv) {
    if (argc != 2) {
        return 1;
    }
    const fs::path root(argv[1]);
    fs::create_directories(root / "docs");
    {
        std::ofstream manifest(root / "docs" / "SKILL.md", std::ios::binary);
        manifest << "---\nname: docs\ndescription: Guide for docs.\n---\n"
                    "Use the documented process.\n";
        if (!manifest) {
            return 1;
        }
    }
    {
        std::ofstream resource(root / "docs" / "format.md", std::ios::binary);
        resource << "Use Celsius.\n";
        if (!resource) {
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
    return refresh && *refresh == 1 && list && list->size() == 1 &&
                   list->front().name == "docs" && document &&
                   document->instructions == "Use the documented process.\n" &&
                   document->descriptor.revision_sha256 ==
                       "9487b897f11fae40d0b25d6a973f11bc56c8bb79041261ab19bae76c1649cc08" &&
                   resource && resource->content == "Use Celsius.\n" &&
                   resource->manifest_sha256 == document->descriptor.revision_sha256 &&
                   resource->resource_sha256 ==
                       "8fc79a961f1ccd9ddfd99b681b0d8c3c4c92c939ada3177d044ca4ce305c3cc8" &&
                   !missing && !missing.error().message().empty()
               ? 0
               : 1;
}
