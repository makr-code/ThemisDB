// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "excerpt/source_provider.h"
#include "importers/wikipedia_excerpt_adapter.h"

#include <gtest/gtest.h>

#include <string>

namespace {

using themis::excerpt::SnapshotSourceRevisionProvider;
using themis::excerpt::SourceRevision;
using themis::excerpt::SourceRightsRecord;
using themis::excerpt::SourceRightsStatus;
using themis::excerpt::EntitySourceBinding;
using themis::excerpt::EntitySourceBindingState;
using themis::excerpt::KnowledgeEntityReference;
using themis::excerpt::CompositeSourceRevisionProvider;

SourceRevision makeRevision(
    std::string source_id,
    std::string revision_id,
    std::string rights_ref) {
    SourceRevision revision;
    revision.schema_version = 1;
    revision.source_id = std::move(source_id);
    revision.source_revision_id = std::move(revision_id);
    revision.content_digest = std::string(64, 'a');
    revision.origin_ref = "snapshot-origin";
    revision.captured_at_ms = 1760000000000ULL;
    revision.rights_record_ref = std::move(rights_ref);
    return revision;
}

TEST(SnapshotSourceRevisionProvider, GrantsOnlyExactRevisionAndGrantedRights) {
    SnapshotSourceRevisionProvider provider(
        {makeRevision("wikipedia", "revision-1", "rights-1")},
        {SourceRightsRecord{1, "rights-1", SourceRightsStatus::Granted,
                            1760000000000ULL}});

    const auto allowed =
        provider.resolve("wikipedia", "revision-1");
    EXPECT_TRUE(allowed.isUseAllowed());
    ASSERT_TRUE(allowed.revision);
    ASSERT_TRUE(allowed.rights);
    EXPECT_EQ(allowed.rights->status, SourceRightsStatus::Granted);

    const auto missing =
        provider.resolve("wikipedia", "revision-missing");
    EXPECT_FALSE(missing.isUseAllowed());
}

TEST(SnapshotSourceRevisionProvider, MissingRevokedAndAmbiguousRightsFailClosed) {
    SnapshotSourceRevisionProvider missing_rights(
        {makeRevision("source", "revision", "rights-missing")},
        {});
    EXPECT_FALSE(missing_rights.resolve("source", "revision").isUseAllowed());

    SnapshotSourceRevisionProvider revoked(
        {makeRevision("source", "revision", "rights-revoked")},
        {SourceRightsRecord{1, "rights-revoked", SourceRightsStatus::Revoked,
                            1760000000000ULL}});
    EXPECT_FALSE(revoked.resolve("source", "revision").isUseAllowed());

    SnapshotSourceRevisionProvider unknown(
        {makeRevision("source", "revision", "rights-unknown")},
        {SourceRightsRecord{1, "rights-unknown", SourceRightsStatus::Unknown,
                            1760000000000ULL}});
    EXPECT_FALSE(unknown.resolve("source", "revision").isUseAllowed());

    SnapshotSourceRevisionProvider ambiguous(
        {makeRevision("source", "revision", "rights-ambiguous"),
         makeRevision("source", "revision", "rights-ambiguous")},
        {SourceRightsRecord{1, "rights-ambiguous", SourceRightsStatus::Granted,
                            1760000000000ULL}});
    const auto result = ambiguous.resolve("source", "revision");
    EXPECT_FALSE(result.isUseAllowed());
}

TEST(SnapshotSourceRevisionProvider, DuplicateRightsRecordsFailClosed) {
    SnapshotSourceRevisionProvider provider(
        {makeRevision("source", "revision", "rights-1")},
        {SourceRightsRecord{1, "rights-1", SourceRightsStatus::Granted,
                            1760000000000ULL},
         SourceRightsRecord{1, "rights-1", SourceRightsStatus::Revoked,
                            1760000000001ULL}});

    const auto result = provider.resolve("source", "revision");
    EXPECT_FALSE(result.isUseAllowed());
    EXPECT_TRUE(result.revision.has_value());
    EXPECT_FALSE(result.rights.has_value());
}

TEST(CompositeSourceRevisionProvider, RoutesOnlyUniqueRegisteredSources) {
    SnapshotSourceRevisionProvider granted(
        {makeRevision("granted-source", "revision", "rights-1")},
        {SourceRightsRecord{1, "rights-1", SourceRightsStatus::Granted,
                            1760000000000ULL}});
    SnapshotSourceRevisionProvider unknown(
        {makeRevision("unknown-source", "revision", "rights-2")},
        {SourceRightsRecord{1, "rights-2", SourceRightsStatus::Unknown,
                            1760000000000ULL}});

    CompositeSourceRevisionProvider composite({
        {"granted-source", &granted},
        {"unknown-source", &unknown}
    });
    EXPECT_TRUE(composite.resolve(
        "granted-source", "revision").isUseAllowed());
    EXPECT_FALSE(composite.resolve(
        "unknown-source", "revision").isUseAllowed());
    EXPECT_FALSE(composite.resolve(
        "unregistered-source", "revision").revision.has_value());

    CompositeSourceRevisionProvider duplicate({
        {"granted-source", &granted},
        {"granted-source", &unknown}
    });
    EXPECT_FALSE(duplicate.resolve(
        "granted-source", "revision").revision.has_value());
}

TEST(SourceAdmission, RequiresActiveExactBindingAndGrantedRights) {
    SnapshotSourceRevisionProvider provider(
        {makeRevision("wikipedia", "revision-1", "rights-1")},
        {SourceRightsRecord{1, "rights-1", SourceRightsStatus::Granted,
                            1760000000000ULL}});
    const auto resolution =
        provider.resolve("wikipedia", "revision-1");

    EntitySourceBinding binding;
    binding.schema_version = 1;
    binding.binding_id = "binding-1";
    binding.knowledge_entity_ref =
        KnowledgeEntityReference{"tenant-1", "entity-1"};
    binding.binding_revision = 1;
    binding.source_id = "wikipedia";
    binding.source_revision_id = "revision-1";
    binding.binding_policy_ref = "policy-1";
    binding.state = EntitySourceBindingState::Active;
    binding.created_at_ms = 1760000000000ULL;

    const auto admitted = themis::excerpt::admitSourceUse(
        binding, resolution);
    EXPECT_TRUE(admitted);

    binding.state = EntitySourceBindingState::Revoked;
    EXPECT_FALSE(themis::excerpt::admitSourceUse(
        binding, resolution));

    binding.state = EntitySourceBindingState::Active;
    binding.source_revision_id = "revision-stale";
    EXPECT_FALSE(themis::excerpt::admitSourceUse(
        binding, resolution));

    SnapshotSourceRevisionProvider no_rights(
        {makeRevision("wikipedia", "revision-1", "rights-missing")},
        {});
    binding.source_revision_id = "revision-1";
    EXPECT_FALSE(themis::excerpt::admitSourceUse(
        binding, no_rights.resolve("wikipedia", "revision-1")));
}

TEST(WikipediaSourceRevisionProvider, ProducesUnknownRightsAndNeverAllowsUse) {
    themis::importers::WikipediaDatasetSnapshot snapshot;
    snapshot.pages.emplace(
        1,
        themis::importers::WikipediaPageRecord{
            1, 0, "Alpha", 11, false, {}, "2026-01-01T00:00:00Z",
            "en", "checksum"});
    snapshot.revisions.emplace(
        11,
        themis::importers::WikipediaRevisionRecord{
            11, 1, "2026-01-01T00:00:00Z", "sha1", "[[Beta]]", "comment"});

    themis::importers::WikipediaSourceRevisionProvider provider(
        "mini-1", 1760000000000ULL, snapshot);
    const auto resolved = provider.resolve("mini-1", "11");
    ASSERT_TRUE(resolved.revision.has_value());
    ASSERT_TRUE(resolved.rights.has_value());
    EXPECT_EQ(resolved.revision->source_revision_id, "11");
    EXPECT_EQ(resolved.revision->content_digest.size(), 64U);
    EXPECT_EQ(resolved.rights->status,
              themis::excerpt::SourceRightsStatus::Unknown);
    EXPECT_FALSE(resolved.isUseAllowed());

    EXPECT_FALSE(provider.resolve("mini-1", "missing").revision.has_value());
}

} // namespace
