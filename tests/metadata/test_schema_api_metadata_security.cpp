#include <gtest/gtest.h>
#include <chrono>
#include <filesystem>

#include "metadata/imetadata_security_provider.h"
#include "metadata/schema_manager.h"
#include "server/auth_middleware.h"
#include "server/schema_api_handler.h"
#include "storage/rocksdb_wrapper.h"

namespace {

constexpr std::string_view kTestToken = "metadata-security-test-token";
using themis::AuthMiddleware;
using themis::RocksDBWrapper;
using themis::SchemaManager;
using themis::metadata::InMemoryRbacMetadataSecurityProvider;
using themis::metadata::MetadataOperation;
using themis::server::SchemaApiHandler;
namespace http = boost::beast::http;

std::shared_ptr<AuthMiddleware> makeAuthenticatedUser() {
    auto auth = std::make_shared<AuthMiddleware>();
    AuthMiddleware::TokenConfig token;
    token.token = std::string{kTestToken};
    token.user_id = "metadata-test-user";
    token.tenant_id = "tenant-a";
    token.scopes = {"schema:read", "schema:write"};
    auth->addToken(token);
    return auth;
}

http::request<http::string_body> makeRequest(
    http::verb method,
    std::string target,
    bool include_token = true) {
    http::request<http::string_body> req{method, std::move(target), 11};
    if (include_token) {
        req.set(http::field::authorization,
                std::string{"Bearer "} + std::string{kTestToken});
    }
    return req;
}

struct MetadataSecurityHandlerFixture : testing::Test {
    std::shared_ptr<InMemoryRbacMetadataSecurityProvider> provider =
        std::make_shared<InMemoryRbacMetadataSecurityProvider>();
    std::shared_ptr<AuthMiddleware> auth = makeAuthenticatedUser();
    SchemaApiHandler handler{nullptr, nullptr, nullptr};

    MetadataSecurityHandlerFixture() {
        handler.setMetadataSecurityProvider(provider);
        handler.setAuthMiddleware(auth);
        handler.setDatabaseTenantId("tenant-a");
    }
};

TEST_F(MetadataSecurityHandlerFixture, MissingBearerIdentityIsRejected) {
    const auto response = handler.handleGetSchema(
        makeRequest(http::verb::get, "/api/v1/schema", false));

    EXPECT_EQ(response.result(), http::status::unauthorized);
}

TEST_F(MetadataSecurityHandlerFixture, InvalidPrincipalIsRejectedBeforeProviderScan) {
    auto request = makeRequest(http::verb::get, "/api/v1/schema", false);
    request.set(http::field::authorization, "Bearer unknown-token");

    const auto response = handler.handleGetSchema(request);

    EXPECT_EQ(response.result(), http::status::unauthorized);
}

TEST_F(MetadataSecurityHandlerFixture, MissingAuthenticatedTenantIsRejected) {
    AuthMiddleware::TokenConfig token;
    token.token = "tenantless-token";
    token.user_id = "tenantless-user";
    token.scopes = {"schema:read"};
    auth->addToken(std::move(token));
    auto request = makeRequest(http::verb::get, "/api/v1/schema", false);
    request.set(http::field::authorization, "Bearer tenantless-token");

    const auto response = handler.handleGetSchema(request);

    EXPECT_EQ(response.result(), http::status::unauthorized);
}

TEST_F(MetadataSecurityHandlerFixture, CrossTenantPrincipalIsRejected) {
    AuthMiddleware::TokenConfig token;
    token.token = "cross-tenant-token";
    token.user_id = "cross-tenant-user";
    token.tenant_id = "tenant-b";
    token.scopes = {"schema:read"};
    auth->addToken(std::move(token));
    auto request = makeRequest(http::verb::get, "/api/v1/schema", false);
    request.set(http::field::authorization, "Bearer cross-tenant-token");

    const auto response = handler.handleGetSchema(request);

    EXPECT_EQ(response.result(), http::status::forbidden);
}

TEST_F(MetadataSecurityHandlerFixture, SchemaReadChecksTheRequestedTableGrant) {
    provider->grant("metadata-test-user", MetadataOperation::READ_SCHEMA, "orders");

    const auto denied = handler.handleGetTable(
        makeRequest(http::verb::get, "/api/v1/schema/tables/users"));
    EXPECT_EQ(denied.result(), http::status::forbidden);

    const auto allowed = handler.handleGetTable(
        makeRequest(http::verb::get, "/api/v1/schema/tables/orders"));
    EXPECT_EQ(allowed.result(), http::status::service_unavailable);
}

TEST_F(MetadataSecurityHandlerFixture, TableResourceIsNotTruncatedAtPathSeparator) {
    provider->grant("metadata-test-user", MetadataOperation::READ_SCHEMA, "orders");

    const auto response = handler.handleGetTable(
        makeRequest(http::verb::get, "/api/v1/schema/tables/orders/private"));

    EXPECT_EQ(response.result(), http::status::forbidden);
}

TEST_F(MetadataSecurityHandlerFixture, InformationSchemaReadChecksTableGrant) {
    provider->grant("metadata-test-user", MetadataOperation::READ_SCHEMA, "orders");

    const auto denied = handler.handleGetInformationSchema(
        makeRequest(http::verb::get, "/api/v1/information_schema/columns/users"));
    EXPECT_EQ(denied.result(), http::status::forbidden);

    const auto allowed = handler.handleGetInformationSchema(
        makeRequest(http::verb::get, "/api/v1/information_schema/columns/orders"));
    EXPECT_EQ(allowed.result(), http::status::service_unavailable);
}

TEST_F(MetadataSecurityHandlerFixture, StatisticsCollectionRequiresWriteGrant) {
    provider->grant("metadata-test-user", MetadataOperation::READ_STATISTICS, "orders");
    auto request = makeRequest(http::verb::post, "/api/v1/metadata/stats/orders");

    const auto denied = handler.handleCollectStats(request);
    EXPECT_EQ(denied.result(), http::status::forbidden);

    provider->grant("metadata-test-user", MetadataOperation::WRITE_STATISTICS, "orders");
    const auto allowed = handler.handleCollectStats(request);
    EXPECT_EQ(allowed.result(), http::status::service_unavailable);
}

TEST(SchemaApiMetadataSecurityTest, MissingProviderFailsClosedBeforeSchemaManager) {
    SchemaApiHandler handler{nullptr, nullptr, nullptr};
    handler.setAuthMiddleware(makeAuthenticatedUser());
    handler.setDatabaseTenantId("tenant-a");
    const auto response = handler.handleGetSchema(
        makeRequest(http::verb::get, "/api/v1/schema"));

    EXPECT_EQ(response.result(), http::status::service_unavailable);
    EXPECT_NE(response.body().find("Metadata authorization provider is not configured"),
              std::string::npos);
}

class SchemaMutationResponseTest : public testing::Test {
protected:
    void SetUp() override {
        const auto timestamp = std::chrono::high_resolution_clock::now()
            .time_since_epoch().count();
        db_path_ = (std::filesystem::temp_directory_path() /
                    ("schema_mutation_http_" + std::to_string(timestamp))).string();

        RocksDBWrapper::Config config;
        config.db_path = db_path_;
        config.enable_blobdb = false;
        storage_ = std::make_shared<RocksDBWrapper>(config);
        ASSERT_TRUE(storage_->open());
        schema_manager_ = std::make_unique<SchemaManager>(*storage_);
        handler_ = std::make_unique<SchemaApiHandler>(
            storage_, nullptr, schema_manager_.get());
        provider_ = std::make_shared<InMemoryRbacMetadataSecurityProvider>();
        provider_->grant(
            "metadata-test-user", MetadataOperation::WRITE_SCHEMA, "*");
        auth_ = makeAuthenticatedUser();
        handler_->setMetadataSecurityProvider(provider_);
        handler_->setAuthMiddleware(auth_);
        handler_->setDatabaseTenantId("tenant-a");
    }

    void TearDown() override {
        handler_.reset();
        schema_manager_.reset();
        if (storage_) {
            storage_->close();
            storage_.reset();
        }
        std::filesystem::remove_all(db_path_);
    }

    http::response<http::string_body> putSchema(std::string body) {
        auto request = makeRequest(http::verb::put, "/api/v1/schema/tables/orders");
        request.body() = std::move(body);
        return handler_->handlePutSchema(request);
    }

    http::response<http::string_body> patchSchema(std::string body) {
        auto request = makeRequest(http::verb::patch, "/api/v1/schema/tables/orders");
        request.body() = std::move(body);
        return handler_->handlePatchSchema(request);
    }

    std::string db_path_;
    std::shared_ptr<RocksDBWrapper> storage_;
    std::unique_ptr<SchemaManager> schema_manager_;
    std::unique_ptr<SchemaApiHandler> handler_;
    std::shared_ptr<InMemoryRbacMetadataSecurityProvider> provider_;
    std::shared_ptr<AuthMiddleware> auth_;
};

TEST_F(SchemaMutationResponseTest, PutRejectsInvalidSchemaAsBadRequest) {
    const auto response = putSchema(R"({"name":"orders","type":"unknown"})");

    EXPECT_EQ(response.result(), http::status::bad_request);
}

TEST_F(SchemaMutationResponseTest, PutRejectsNonObjectBodyAsBadRequest) {
    const auto response = putSchema(R"(["not","a","schema"])");

    EXPECT_EQ(response.result(), http::status::bad_request);
}

TEST_F(SchemaMutationResponseTest, PutReportsStorageFailureAsServerError) {
    storage_->close();

    const auto response = putSchema(R"({"name":"orders","type":"relational"})");

    EXPECT_EQ(response.result(), http::status::internal_server_error);
}

TEST_F(SchemaMutationResponseTest, PatchRejectsMissingTableAsBadRequest) {
    const auto response = patchSchema(R"({"type":"document"})");

    EXPECT_EQ(response.result(), http::status::bad_request);
}

TEST_F(SchemaMutationResponseTest, PatchReportsStorageFailureAsServerError) {
    SchemaManager::TableSchema schema;
    schema.name = "orders";
    schema.type = "relational";
    ASSERT_TRUE(schema_manager_->setTableSchema("orders", schema));
    storage_->close();

    const auto response = patchSchema(R"({"type":"document"})");

    EXPECT_EQ(response.result(), http::status::internal_server_error);
}

} // namespace
