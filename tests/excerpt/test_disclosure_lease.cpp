// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "excerpt/disclosure_lease.h"

#include <gtest/gtest.h>

#include <chrono>

namespace {

using themis::excerpt::DisclosureLeaseManager;
using themis::excerpt::DisclosureRevalidationRequest;
using themis::excerpt::DisclosureRevalidationStatus;
using themis::excerpt::DisclosureLeaseStatus;
using themis::excerpt::IDisclosureRevalidator;

class TestRevalidator final : public IDisclosureRevalidator {
public:
    DisclosureRevalidationStatus revalidate(
        const DisclosureRevalidationRequest& request) const override {
        if (request.identity.tenant_id == "revoked-tenant") {
            return DisclosureRevalidationStatus::BindingRevoked;
        }
        if (request.entity.tenant_id != request.identity.tenant_id) {
            return DisclosureRevalidationStatus::CrossTenant;
        }
        if (!available) {
            return DisclosureRevalidationStatus::RevalidationUnavailable;
        }
        return revoked ? DisclosureRevalidationStatus::BindingRevoked
                       : DisclosureRevalidationStatus::Active;
    }

    bool available = true;
    bool revoked = false;
};

DisclosureRevalidationRequest validRequest() {
    return {
        {"principal-1", "tenant-1"},
        {"tenant-1", "entity-1"},
        "resource-1",
        "binding-1",
        7,
        "source-revision-1"};
}

TEST(DisclosureLeaseTest, AcquireHoldsThroughAsyncWindowAndFinalRevalidation) {
    TestRevalidator revalidator;
    DisclosureLeaseManager manager(&revalidator, std::chrono::seconds{30});
    const auto now = DisclosureLeaseManager::Clock::now();

    const auto [status, lease] = manager.acquire(validRequest(), now);
    ASSERT_EQ(status, DisclosureLeaseStatus::Active);
    EXPECT_TRUE(lease.active(now + std::chrono::seconds{1}));
    EXPECT_EQ(manager.revalidate(
                  lease, now + std::chrono::seconds{1}),
              DisclosureLeaseStatus::Active);
}

TEST(DisclosureLeaseTest, RevocationPreventsFinalRevalidation) {
    TestRevalidator revalidator;
    DisclosureLeaseManager manager(&revalidator, std::chrono::seconds{30});
    const auto now = DisclosureLeaseManager::Clock::now();
    const auto [status, lease] = manager.acquire(validRequest(), now);
    ASSERT_EQ(status, DisclosureLeaseStatus::Active);

    revalidator.revoked = true;
    EXPECT_EQ(manager.revalidate(lease, now),
              DisclosureLeaseStatus::Revoked);

    revalidator.revoked = false;
    EXPECT_EQ(manager.revoke("tenant-1", "entity-1"), 1U);
    EXPECT_EQ(manager.revalidate(lease, now),
              DisclosureLeaseStatus::Revoked);
}

TEST(DisclosureLeaseTest, ExpiryAndUnavailableProviderFailClosed) {
    TestRevalidator revalidator;
    DisclosureLeaseManager manager(&revalidator, std::chrono::seconds{1});
    const auto now = DisclosureLeaseManager::Clock::now();
    const auto [status, lease] = manager.acquire(validRequest(), now);
    ASSERT_EQ(status, DisclosureLeaseStatus::Active);
    EXPECT_EQ(manager.revalidate(lease, now + std::chrono::seconds{2}),
              DisclosureLeaseStatus::Expired);

    revalidator.available = false;
    const auto unavailable = manager.acquire(validRequest(), now);
    EXPECT_EQ(unavailable.first,
              DisclosureLeaseStatus::RevalidationUnavailable);
}

TEST(DisclosureLeaseTest, CrossTenantAndMissingIdentityAreDenied) {
    TestRevalidator revalidator;
    DisclosureLeaseManager manager(&revalidator);
    const auto now = DisclosureLeaseManager::Clock::now();

    auto request = validRequest();
    request.entity.tenant_id = "other-tenant";
    EXPECT_EQ(manager.acquire(request, now).first,
              DisclosureLeaseStatus::CrossTenant);

    request = validRequest();
    request.identity.principal.clear();
    EXPECT_EQ(manager.acquire(request, now).first,
              DisclosureLeaseStatus::AuthenticationRequired);
}

TEST(DisclosureLeaseTest, MissingRevalidatorAlwaysFailsClosed) {
    DisclosureLeaseManager manager(nullptr);
    const auto now = DisclosureLeaseManager::Clock::now();
    EXPECT_EQ(manager.acquire(validRequest(), now).first,
              DisclosureLeaseStatus::RevalidationUnavailable);
}

TEST(DisclosureLeaseTest, ExpiredEntriesArePrunedAndCapacityIsBounded) {
    TestRevalidator revalidator;
    DisclosureLeaseManager manager(
        &revalidator, std::chrono::seconds{1}, 2);
    const auto now = DisclosureLeaseManager::Clock::now();

    ASSERT_EQ(manager.acquire(validRequest(), now).first,
              DisclosureLeaseStatus::Active);
    auto second = validRequest();
    second.entity.knowledge_entity_id = "entity-2";
    ASSERT_EQ(manager.acquire(second, now).first,
              DisclosureLeaseStatus::Active);
    EXPECT_EQ(manager.retainedLeaseCount(), 2U);

    auto third = validRequest();
    third.entity.knowledge_entity_id = "entity-3";
    ASSERT_EQ(manager.acquire(third, now).first,
              DisclosureLeaseStatus::Active);
    EXPECT_EQ(manager.retainedLeaseCount(), 2U);

    EXPECT_EQ(manager.pruneExpired(now + std::chrono::seconds{2}), 2U);
    EXPECT_EQ(manager.retainedLeaseCount(), 0U);
}

TEST(DisclosureLeaseTest, ReacquisitionUsesUniqueLeaseIdentity) {
    TestRevalidator revalidator;
    DisclosureLeaseManager manager(&revalidator);
    const auto now = DisclosureLeaseManager::Clock::now();

    const auto first = manager.acquire(validRequest(), now);
    ASSERT_EQ(first.first, DisclosureLeaseStatus::Active);
    const auto second = manager.acquire(validRequest(), now);
    ASSERT_EQ(second.first, DisclosureLeaseStatus::Active);
    EXPECT_NE(first.second.id(), second.second.id());

    EXPECT_EQ(manager.revoke("tenant-1", "entity-1"), 2U);
    EXPECT_EQ(manager.revalidate(first.second, now),
              DisclosureLeaseStatus::Revoked);
    EXPECT_EQ(manager.revalidate(second.second, now),
              DisclosureLeaseStatus::Revoked);
}

TEST(DisclosureLeaseTest, InvalidCapacityLimitFailsClosedAtConstruction) {
    TestRevalidator revalidator;
    EXPECT_THROW(
        DisclosureLeaseManager(
            &revalidator, std::chrono::seconds{30}, 0),
        std::invalid_argument);
}

} // namespace
