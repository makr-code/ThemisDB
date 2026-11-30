// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors
#include "agent_skills/skill_registry.h"
#include "excerpt/synthesis_draft.h"

#include <gtest/gtest.h>

#include <array>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

TEST(ExcerptSkillContract, ShippedExamplesMatchLibraryContracts) {
    themis::llm::SkillRegistryOptions options;
    options.roots = {THEMIS_EXCERPT_SKILLS_DIR};
    themis::llm::SkillRegistry registry(std::move(options));
    ASSERT_TRUE(registry.refresh());

    constexpr auto skill_name = "excerpt-knowledge-entity";
    constexpr auto resource_path = "references/implemented-contracts.md";
    const auto skill = registry.load(skill_name);
    ASSERT_TRUE(skill);
    EXPECT_NE(skill->instructions.find(resource_path), std::string::npos);
    const auto resource = registry.readResource(skill_name, resource_path);
    ASSERT_TRUE(resource);

    std::array<std::string_view, 3> examples;
    const std::string_view text(*resource);
    std::size_t next = 0;
    for (auto& example : examples) {
        const auto start = text.find("```json", next);
        ASSERT_NE(start, std::string_view::npos);
        const auto body = text.find('\n', start);
        ASSERT_NE(body, std::string_view::npos);
        const auto end = text.find("```", body + 1);
        ASSERT_NE(end, std::string_view::npos);
        example = text.substr(body + 1, end - body - 1);
        next = end + 3;
    }
    EXPECT_EQ(text.find("```json", next), std::string_view::npos);

    const auto entity = themis::excerpt::decodeKnowledgeEntity(examples[0]);
    ASSERT_TRUE(entity) << entity.error().message();
    const auto excerpt = themis::excerpt::decodeExcerptDraft(examples[1]);
    ASSERT_TRUE(excerpt) << excerpt.error().message();
    const auto synthesis = themis::excerpt::decodeSynthesisDraft(examples[2]);
    ASSERT_TRUE(synthesis) << synthesis.error().message();
    EXPECT_EQ(entity->base.tenant_id, excerpt->knowledge_entity_ref.tenant_id);
    EXPECT_EQ(entity->base.knowledge_entity_id,
              excerpt->knowledge_entity_ref.knowledge_entity_id);

    std::vector<themis::excerpt::ExcerptDraft> snapshot{*excerpt};
    EXPECT_TRUE(themis::excerpt::checkSynthesisDraftReferences(*synthesis, snapshot));
    ++snapshot[0].revision;
    EXPECT_FALSE(themis::excerpt::checkSynthesisDraftReferences(*synthesis, snapshot));
}

} // namespace
