// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "excerpt/disclosure_lease.h"
#include "server/excerpt_disclosure_api_handler.h"

#include <gtest/gtest.h>

#include <memory>
#include <unordered_set>
#include <vector>

namespace {

namespace http = boost::beast::http;
using themis::server::ExcerptDisclosureApiHandler;

class ActiveRevalidator final
    : public themis::excerpt::IDisclosureRevalidator {
public:
    themis::excerpt::DisclosureRevalidationStatus revalidate(
        const themis::excerpt::DisclosureRevalidationRequest&) const override {
        return themis::excerpt::DisclosureRevalidationStatus::Active;
    }
};

class ActiveMaterializer final
    : public themis::excerpt::IDisclosureMaterializer {
public:
    themis::excerpt::DisclosureMaterializationResult materialize(
        const themis::excerpt::DisclosureRevalidationRequest&,
        std::string_view) const override {
        return {true, "application/json", R"({"entity":"authorized"})"};
    }
};

class RevokingMaterializer final
    : public themis::excerpt::IDisclosureMaterializer {
public:
    explicit RevokingMaterializer(
        themis::excerpt::DisclosureLeaseManager& leases)
        : leases_(leases) {}

    themis::excerpt::DisclosureMaterializationResult materialize(
        const themis::excerpt::DisclosureRevalidationRequest& request,
        std::string_view) const override {
        EXPECT_GT(leases_.revoke(
            request.identity.tenant_id,
            request.entity.knowledge_entity_id), 0U);
        return {true, "application/json",
                R"({"entity":"must-not-be-returned"})"};
    }

private:
    themis::excerpt::DisclosureLeaseManager& leases_;
};

class EvidenceRevokingRevalidator final
    : public themis::excerpt::IDisclosureRevalidator {
public:
    themis::excerpt::DisclosureRevalidationStatus revalidate(
        const themis::excerpt::DisclosureRevalidationRequest& request)
        const override {
        if (evidence_revoked && request.binding_id == "evidence-binding") {
            return themis::excerpt::DisclosureRevalidationStatus::BindingRevoked;
        }
        return themis::excerpt::DisclosureRevalidationStatus::Active;
    }

    mutable bool evidence_revoked = false;
};

class EvidenceRevokingMaterializer final
    : public themis::excerpt::IDisclosureMaterializer {
public:
    explicit EvidenceRevokingMaterializer(
        EvidenceRevokingRevalidator& revalidator)
        : revalidator_(revalidator) {}

    themis::excerpt::DisclosureMaterializationResult materialize(
        const themis::excerpt::DisclosureRevalidationRequest& request,
        std::string_view) const override {
        auto evidence = request;
        evidence.resource_id = "supporting-excerpt";
        evidence.binding_id = "evidence-binding";
        evidence.binding_revision = 11;
        evidence.source_revision_id = "evidence-revision";
        revalidator_.evidence_revoked = true;
        return {true, "application/json",
                R"({"synthesis":"must-not-be-returned"})",
                {std::move(evidence)}};
    }

private:
    EvidenceRevokingRevalidator& revalidator_;
};

class ExcerptDisclosureApiHandlerTest : public ::testing::Test {
protected:
    void SetUp() override {
        auth_ = std::make_shared<themis::AuthMiddleware>();
        auth_->addToken({"reader", "reader", "tenant-a", {"data:read"}});
        auth_->addToken({"writer", "writer", "tenant-a", {"data:write"}});
        leases_ = std::make_unique<themis::excerpt::DisclosureLeaseManager>(
            &revalidator_);
        handler_ = std::make_unique<themis::server::ExcerptDisclosureApiHandler>(
            auth_, leases_.get());
    }

    http::request<http::string_body> request(
        http::verb method,
        std::string target,
        std::string token,
        std::string body = {}) const {
        http::request<http::string_body> req{method, std::move(target), 11};
        req.set(http::field::authorization, "Bearer " + token);
        req.body() = std::move(body);
        req.prepare_payload();
        return req;
    }

    ActiveRevalidator revalidator_;
    std::shared_ptr<themis::AuthMiddleware> auth_;
    std::unique_ptr<themis::excerpt::DisclosureLeaseManager> leases_;
    std::unique_ptr<themis::server::ExcerptDisclosureApiHandler> handler_;
};

TEST_F(ExcerptDisclosureApiHandlerTest, PostRequiresWriteScope) {
    const auto req = request(
        http::verb::post,
        "/api/v1/excerpts/disclosures",
        "reader",
        R"({"knowledge_entity_id":"entity-1","binding_id":"binding-1","source_revision_id":"source-1","binding_revision":7})");
    const auto response = handler_->handleDisclosurePost(req);
    EXPECT_EQ(response.result_int(), 403);
}

TEST_F(ExcerptDisclosureApiHandlerTest, SuccessRequiresInjectedMaterializer) {
    const auto req = request(
        http::verb::post,
        "/api/v1/excerpts/disclosures",
        "writer",
        R"({"knowledge_entity_id":"entity-1","binding_id":"binding-1","source_revision_id":"source-1","binding_revision":7})");

    EXPECT_EQ(handler_->handleDisclosurePost(req).result_int(), 503);

    ActiveMaterializer materializer;
    ExcerptDisclosureApiHandler producing_handler(
        auth_, leases_.get(), &materializer);
    const auto success = producing_handler.handleDisclosurePost(req);
    EXPECT_EQ(success.result_int(), 200);
    EXPECT_NE(success.body().find("authorized"), std::string::npos);
}

TEST_F(ExcerptDisclosureApiHandlerTest,
       RevocationDuringMaterializationPreventsResponse) {
    const auto req = request(
        http::verb::post,
        "/api/v1/excerpts/disclosures",
        "writer",
        R"({"knowledge_entity_id":"entity-1","binding_id":"binding-1","source_revision_id":"source-1","binding_revision":7})");
    RevokingMaterializer materializer(*leases_);
    ExcerptDisclosureApiHandler handler(
        auth_, leases_.get(), &materializer);

    const auto response = handler.handleDisclosurePost(req);
    EXPECT_EQ(response.result_int(), 403);
    EXPECT_EQ(response.body().find("must-not-be-returned"),
              std::string::npos);
}

TEST_F(ExcerptDisclosureApiHandlerTest,
       EvidenceRevocationAfterMaterializationPreventsResponse) {
    const auto req = request(
        http::verb::get,
        "/api/v1/excerpts/synthesis/synthesis-1"
        "?knowledge_entity_id=entity-1"
        "&binding_id=binding-1"
        "&source_revision_id=source-1"
        "&binding_revision=7",
        "reader");
    EvidenceRevokingRevalidator revalidator;
    themis::excerpt::DisclosureLeaseManager leases(&revalidator);
    EvidenceRevokingMaterializer materializer(revalidator);
    ExcerptDisclosureApiHandler handler(
        auth_, &leases, &materializer);

    const auto response = handler.handleSynthesisGet(req);
    EXPECT_EQ(response.result_int(), 403);
    EXPECT_EQ(response.body().find("must-not-be-returned"),
              std::string::npos);
}

TEST_F(ExcerptDisclosureApiHandlerTest, MalformedJsonAndSelectorsReturn400) {
    const auto malformed = request(
        http::verb::post,
        "/api/v1/excerpts/disclosures",
        "writer",
        R"({"knowledge_entity_id":)");
    EXPECT_EQ(handler_->handleDisclosurePost(malformed).result_int(), 400);

    const auto missing = request(
        http::verb::post,
        "/api/v1/excerpts/disclosures",
        "writer",
        R"({"knowledge_entity_id":"entity-1"})");
    EXPECT_EQ(handler_->handleDisclosurePost(missing).result_int(), 400);

    const auto bad_selector = request(
        http::verb::post,
        "/api/v1/excerpts/disclosures",
        "writer",
        R"({"knowledge_entity_id":"entity-1","binding_id":"","source_revision_id":"source-1","binding_revision":7})");
    EXPECT_EQ(handler_->handleDisclosurePost(bad_selector).result_int(), 400);
}

TEST_F(ExcerptDisclosureApiHandlerTest, BindingRevisionMustBePositiveDecimalUint64) {
    const std::vector<std::string> revisions{
        "-1", "+1", "0", "18446744073709551616", " 7", "7x"};
    for (const auto& revision : revisions) {
        const auto target =
            "/api/v1/excerpts/disclosures"
            "?binding_id=binding-1"
            "&source_revision_id=source-1"
            "&binding_revision=" +
            revision;
        const auto req = request(
            http::verb::post,
            target,
            "writer",
            R"({"knowledge_entity_id":"entity-1"})");
        SCOPED_TRACE(revision);
        const auto response = handler_->handleDisclosurePost(req);
        EXPECT_EQ(response.result_int(), 400);
        EXPECT_NE(response.body().find("INVALID_INPUT"), std::string::npos);
    }
}

TEST_F(ExcerptDisclosureApiHandlerTest, JsonBindingRevisionRejectsNegativeAndOverflow) {
    const std::vector<std::string> revisions{
        "-1", "0", "18446744073709551616"};
    for (const auto& revision : revisions) {
        const auto body =
            R"({"knowledge_entity_id":"entity-1","binding_id":"binding-1","source_revision_id":"source-1","binding_revision":)" +
            revision + "}";
        const auto req = request(
            http::verb::post,
            "/api/v1/excerpts/disclosures",
            "writer",
            body);
        SCOPED_TRACE(revision);
        const auto response = handler_->handleDisclosurePost(req);
        EXPECT_EQ(response.result_int(), 400);
        EXPECT_NE(response.body().find("INVALID_INPUT"), std::string::npos);
    }
}

TEST_F(ExcerptDisclosureApiHandlerTest, JsonBindingRevisionRejectsStringAndFraction) {
    const std::vector<std::string> revisions{"\"7\"", "7.5"};
    for (const auto& revision : revisions) {
        const auto body =
            R"({"knowledge_entity_id":"entity-1","binding_id":"binding-1","source_revision_id":"source-1","binding_revision":)" +
            revision + "}";
        const auto req = request(
            http::verb::post,
            "/api/v1/excerpts/disclosures",
            "writer",
            body);
        SCOPED_TRACE(revision);
        const auto response = handler_->handleDisclosurePost(req);
        EXPECT_EQ(response.result_int(), 400);
        EXPECT_NE(response.body().find("INVALID_INPUT"), std::string::npos);
    }
}

TEST_F(ExcerptDisclosureApiHandlerTest, OpaqueSelectorsRejectControlBytes) {
    for (const std::string selector : {
             std::string("binding\1"),
             std::string("binding\t"),
             std::string("binding "),
             std::string("binding\r"),
             std::string("binding\x7f")}) {
        const auto body =
            R"({"knowledge_entity_id":"entity-1","binding_id":")" +
            selector +
            R"(","source_revision_id":"source-1","binding_revision":7})";
        const auto req = request(
            http::verb::post,
            "/api/v1/excerpts/disclosures",
            "writer",
            body);
        SCOPED_TRACE(selector);
        const auto response = handler_->handleDisclosurePost(req);
        EXPECT_EQ(response.result_int(), 400);
        EXPECT_NE(response.body().find("INVALID_INPUT"), std::string::npos);
    }
}

TEST_F(ExcerptDisclosureApiHandlerTest, ValidUnsignedRevisionIsAcceptedForProcessing) {
    const auto json_req = request(
        http::verb::post,
        "/api/v1/excerpts/disclosures",
        "writer",
        R"({"knowledge_entity_id":"entity-1","binding_id":"binding-1","source_revision_id":"source-1","binding_revision":18446744073709551615})");
    const auto json_response = handler_->handleDisclosurePost(json_req);
    EXPECT_TRUE(json_response.result_int() == 503 ||
                json_response.result_int() == 200);

    const auto query_req = request(
        http::verb::post,
        "/api/v1/excerpts/disclosures"
        "?binding_id=binding-1"
        "&source_revision_id=source-1"
        "&binding_revision=18446744073709551615",
        "writer",
        R"({"knowledge_entity_id":"entity-1"})");
    const auto query_response = handler_->handleDisclosurePost(query_req);
    EXPECT_TRUE(query_response.result_int() == 503 ||
                query_response.result_int() == 200);
}

} // namespace
