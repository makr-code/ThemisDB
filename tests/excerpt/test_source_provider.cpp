// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors
#include "excerpt/source_provider.h"

#include <gtest/gtest.h>

#include <limits>
#include <string>
#include <vector>

namespace {
using namespace themis::excerpt;

SourceRevision validRevision() {
    return {1, "source-1", "revision-1",
            std::string(64, 'a'), "origin-1", 1760000000000ULL, "rights-1"};
}

EntitySourceBinding activeBinding(std::uint64_t revision = 2) {
    return {1, "binding-1", {"tenant-1", "entity-1"}, revision,
            "source-1", "revision-1", "policy-1",
            EntitySourceBindingState::Active, 1760000000000ULL};
}

class TestSourceProvider final : public SourceProvider {
public:
    bool revision_available = true;
    bool rights_available = true;
    SourceRightsDecision rights_decision = SourceRightsDecision::Allowed;
    std::uint64_t resolved_at_ms = 1760000000001ULL;
    std::uint64_t valid_from_ms = 0;
    std::uint64_t valid_until_ms = 0;

    KnowledgeEntityResult<SourceRevision> resolveRevision(
        std::string_view source_id,
        std::string_view source_revision_id) const override {
        if (!revision_available ||
            source_id != "source-1" || source_revision_id != "revision-1") {
            return KnowledgeEntityError("source revision unavailable");
        }
        return validRevision();
    }

    KnowledgeEntityResult<SourceRightsSnapshot> resolveCurrentRights(
        std::string_view rights_record_ref) const override {
        if (!rights_available || rights_record_ref != "rights-1") {
            return KnowledgeEntityError("current rights unavailable");
        }
        return SourceRightsSnapshot{
            1, std::string(rights_record_ref), rights_decision, resolved_at_ms,
            valid_from_ms, valid_until_ms};
    }
};

const SourceRightsObservation validObservation{
    1760000000001ULL, 1000ULL};

TEST(SourceProviderAdmission, AdmitsOnlyLatestActiveBindingWithAllowedRights) {
    TestSourceProvider provider;
    const auto binding = activeBinding();
    const std::vector<EntitySourceBinding> history{binding};
    EXPECT_TRUE(admitEntitySourceBinding(
        provider, binding, history,
        validObservation));
}

TEST(SourceProviderAdmission, RejectsStaleFutureAndAcceptsFreshRights) {
    TestSourceProvider provider;
    const auto binding = activeBinding();
    const std::vector<EntitySourceBinding> history{binding};

    provider.resolved_at_ms = 1760000000001ULL;
    EXPECT_TRUE(admitEntitySourceBinding(
        provider, binding, history, validObservation));

    provider.resolved_at_ms = 1760000000001ULL;
    EXPECT_FALSE(admitEntitySourceBinding(
        provider, binding, history,
        SourceRightsObservation{1760000100001ULL, 1000ULL}));

    EXPECT_FALSE(admitEntitySourceBinding(
        provider, binding, history,
        SourceRightsObservation{1760000000000ULL, 1000ULL}));
}

TEST(SourceProviderAdmission, EnforcesProviderOwnedValidityWindow) {
    TestSourceProvider provider;
    const auto binding = activeBinding();
    const std::vector<EntitySourceBinding> history{binding};

    // Both bounds omitted means unbounded.
    EXPECT_TRUE(admitEntitySourceBinding(
        provider, binding, history, validObservation));

    // valid-from-only.
    provider.valid_from_ms = 1760000000000ULL;
    EXPECT_TRUE(admitEntitySourceBinding(
        provider, binding, history, validObservation));
    provider.resolved_at_ms = 1759999999999ULL;
    EXPECT_FALSE(admitEntitySourceBinding(
        provider, binding, history, validObservation));
    provider.resolved_at_ms = validObservation.observed_at_ms;
    EXPECT_FALSE(admitEntitySourceBinding(
        provider, binding, history,
        SourceRightsObservation{1759999999999ULL, 1000ULL}));

    // valid-until-only.
    provider.valid_from_ms = 0;
    provider.valid_until_ms = 1760000000002ULL;
    provider.resolved_at_ms = 1760000000001ULL;
    EXPECT_TRUE(admitEntitySourceBinding(
        provider, binding, history, validObservation));
    provider.resolved_at_ms = 1760000000003ULL;
    EXPECT_FALSE(admitEntitySourceBinding(
        provider, binding, history, validObservation));
    provider.resolved_at_ms = 1760000000001ULL;
    EXPECT_FALSE(admitEntitySourceBinding(
        provider, binding, history,
        SourceRightsObservation{1760000000003ULL, 1000ULL}));

    // Both bounds are independently checked for resolution and observation.
    provider.valid_from_ms = 1760000000000ULL;
    provider.valid_until_ms = 1760000000100ULL;
    EXPECT_TRUE(admitEntitySourceBinding(
        provider, binding, history, validObservation));
    provider.valid_until_ms = 1760000000000ULL;
    EXPECT_FALSE(admitEntitySourceBinding(
        provider, binding, history, validObservation));
}

TEST(SourceProviderAdmission, HandlesMaximumAgeAndTimestampBoundaries) {
    TestSourceProvider provider;
    const auto binding = activeBinding();
    const std::vector<EntitySourceBinding> history{binding};

    provider.resolved_at_ms = validObservation.observed_at_ms;
    EXPECT_TRUE(admitEntitySourceBinding(
        provider, binding, history,
        SourceRightsObservation{validObservation.observed_at_ms, 0ULL}));

    provider.resolved_at_ms = validObservation.observed_at_ms - 1;
    EXPECT_FALSE(admitEntitySourceBinding(
        provider, binding, history,
        SourceRightsObservation{validObservation.observed_at_ms, 0ULL}));

    provider.resolved_at_ms = std::numeric_limits<std::uint64_t>::max() - 1;
    EXPECT_TRUE(admitEntitySourceBinding(
        provider, binding, history,
        SourceRightsObservation{
            std::numeric_limits<std::uint64_t>::max(), 1ULL}));

    provider.resolved_at_ms = 1ULL;
    EXPECT_TRUE(admitEntitySourceBinding(
        provider, binding, history,
        SourceRightsObservation{
            std::numeric_limits<std::uint64_t>::max(),
            std::numeric_limits<std::uint64_t>::max()}));

    provider.resolved_at_ms = std::numeric_limits<std::uint64_t>::max();
    EXPECT_FALSE(admitEntitySourceBinding(
        provider, binding, history,
        SourceRightsObservation{1ULL, 0ULL}));
}

TEST(SourceProviderAdmission, CompatibilityOverloadFailsClosedWithoutObservation) {
    TestSourceProvider provider;
    const auto binding = activeBinding();
    const std::vector<EntitySourceBinding> history{binding};

    EXPECT_FALSE(admitEntitySourceBinding(provider, binding, history));
}

TEST(SourceProviderAdmission, RevokedBindingFailsClosed) {
    TestSourceProvider provider;
    const auto active = activeBinding(2);
    auto revoked = activeBinding(3);
    revoked.state = EntitySourceBindingState::Revoked;
    const std::vector<EntitySourceBinding> history{active, revoked};
    EXPECT_FALSE(admitEntitySourceBinding(
        provider, active, history, validObservation));
    EXPECT_FALSE(admitEntitySourceBinding(
        provider, revoked, history, validObservation));
}

TEST(SourceProviderAdmission, StaleBindingFailsClosed) {
    TestSourceProvider provider;
    const auto stale = activeBinding(2);
    auto latest = activeBinding(3);
    latest.source_revision_id = "revision-2";
    const std::vector<EntitySourceBinding> history{stale, latest};

    const auto stale_result = admitEntitySourceBinding(
        provider, stale, history, validObservation);
    ASSERT_FALSE(stale_result);
    EXPECT_EQ(stale_result.error().message(), "binding revoked or stale");
}

TEST(SourceProviderAdmission, MissingProviderOrRightsEvidenceFailsClosed) {
    TestSourceProvider provider;
    const auto binding = activeBinding();
    const std::vector<EntitySourceBinding> history{binding};

    provider.revision_available = false;
    EXPECT_FALSE(admitEntitySourceBinding(
        provider, binding, history, validObservation));

    provider.revision_available = true;
    provider.rights_available = false;
    EXPECT_FALSE(admitEntitySourceBinding(
        provider, binding, history, validObservation));

    provider.rights_available = true;
    provider.rights_decision = SourceRightsDecision::Denied;
    EXPECT_FALSE(admitEntitySourceBinding(
        provider, binding, history, validObservation));

    provider.rights_decision = SourceRightsDecision::Unavailable;
    EXPECT_FALSE(admitEntitySourceBinding(
        provider, binding, history, validObservation));
}

TEST(SourceProviderAdmission, RejectsAmbiguousOrOutOfScopeHistory) {
    TestSourceProvider provider;
    const auto binding = activeBinding();
    auto other = binding;
    other.knowledge_entity_ref.tenant_id = "tenant-2";
    EXPECT_FALSE(admitEntitySourceBinding(
        provider, binding, std::vector<EntitySourceBinding>{binding, other},
        validObservation));
    EXPECT_FALSE(admitEntitySourceBinding(
        provider, binding, {}, validObservation));

    auto duplicate = binding;
    duplicate.binding_policy_ref = "other-policy";
    EXPECT_FALSE(admitEntitySourceBinding(
        provider, binding, std::vector<EntitySourceBinding>{binding, duplicate},
        validObservation));

    EXPECT_FALSE(admitEntitySourceBinding(
        provider, binding, std::vector<EntitySourceBinding>{binding, binding},
        validObservation));
}

class TestBindingHistoryProvider final : public BindingHistoryProvider {
public:
    KnowledgeEntityResult<std::vector<EntitySourceBinding>> bindingHistory(
        const DisclosureIdentity& identity,
        std::string_view knowledge_entity_id,
        std::string_view binding_id) const override {
        if (!history_available ||
            identity.tenant_id != "tenant-1" ||
            knowledge_entity_id != "entity-1" ||
            binding_id != "binding-1") {
            return KnowledgeEntityError("binding history unavailable");
        }
        return history;
    }

    std::vector<EntitySourceBinding> history;
    bool history_available = true;
};

TEST(SourceBindingDisclosureRevalidator, FailsClosedAndAdmitsCurrentBinding) {
    TestSourceProvider provider;
    const auto binding = activeBinding();
    TestBindingHistoryProvider histories;
    histories.history = {binding};

    SourceBindingDisclosureRevalidator revalidator(
        provider, histories,
        SourceRightsObservation{0, UINT64_C(1000000000000)});
    DisclosureRevalidationRequest request{
        {"principal-1", "tenant-1"},
        {"tenant-1", "entity-1"},
        "entity-1",
        "binding-1",
        2,
        "revision-1"};

    EXPECT_EQ(revalidator.revalidate(request),
              DisclosureRevalidationStatus::Active);

    histories.history_available = false;
    EXPECT_EQ(revalidator.revalidate(request),
              DisclosureRevalidationStatus::RevalidationUnavailable);

    histories.history_available = true;
    histories.history = {};
    EXPECT_EQ(revalidator.revalidate(request),
              DisclosureRevalidationStatus::BindingRevoked);
}

TEST(SnapshotSourceProvider, RoutesOnlyUniqueExactSnapshots) {
    SnapshotSourceProvider provider(
        {validRevision()},
        {{1, "rights-1", SourceRightsDecision::Allowed,
          1760000000001ULL, 0, 0}});
    const auto revision = provider.resolveRevision("source-1", "revision-1");
    ASSERT_TRUE(revision);
    const auto rights = provider.resolveCurrentRights("rights-1");
    ASSERT_TRUE(rights);
    EXPECT_EQ(rights->decision, SourceRightsDecision::Allowed);
    EXPECT_FALSE(provider.resolveRevision("source-1", "missing"));
    EXPECT_FALSE(provider.resolveCurrentRights("missing"));
}

TEST(CompositeSourceProvider, RejectsDuplicateRegistrationsAndRights) {
    SnapshotSourceProvider first(
        {validRevision()},
        {{1, "rights-1", SourceRightsDecision::Allowed,
          1760000000001ULL, 0, 0}});
    SnapshotSourceProvider second(
        {validRevision()},
        {{1, "rights-1", SourceRightsDecision::Denied,
          1760000000001ULL, 0, 0}});
    CompositeSourceProvider duplicate({
        {"source-1", &first},
        {"source-1", &second}});
    EXPECT_FALSE(duplicate.resolveRevision("source-1", "revision-1"));
    EXPECT_FALSE(duplicate.resolveCurrentRights("rights-1"));
}

TEST(SnapshotBindingHistoryProvider, ReturnsOnlyExactAuthorityScope) {
    const auto binding = activeBinding();
    SnapshotBindingHistoryProvider histories({binding});
    const auto result = histories.bindingHistory(
        {"principal-1", "tenant-1", "credential-1"},
        "entity-1", "binding-1");
    ASSERT_TRUE(result);
    EXPECT_EQ(result->size(), 1U);
    EXPECT_FALSE(histories.bindingHistory(
        {"principal-1", "tenant-1", "credential-1"},
        "other", "binding-1"));
}

} // namespace
