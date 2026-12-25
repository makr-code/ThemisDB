#include <gtest/gtest.h>
#include <chrono>
#include <filesystem>

#include "metadata/imetadata_security_provider.h"
#include "metadata/metadata_stats_read_operation.h"
#include "metadata/schema_manager.h"
#include "metadata/schema_read_operation.h"
#include "metadata/schema_validation_operation.h"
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
    class CountingSource final : public themis::metadata::ISchemaReadSource {
    public:
        themis::metadata::SchemaReadOutcome read(
            const themis::metadata::SchemaReadRequest&) override {
            ++calls;
            return themis::metadata::SchemaReadOutcome::success({
                themis::metadata::SchemaReadTarget::full_database,
                "*",
                nlohmann::json::object()});
        }

        int calls{0};
    };

    auto source = std::make_shared<CountingSource>();
    themis::metadata::SchemaReadOperation operation(source, nullptr);
    const auto outcome = operation.read({
        {"metadata-test-user", "tenant-a", {}, {}, std::nullopt, {}},
        themis::metadata::SchemaReadTarget::full_database,
        {},
        "*"});

    ASSERT_TRUE(outcome.error);
    EXPECT_EQ(outcome.error->code,
              themis::metadata::SchemaReadErrorCode::unavailable);
    EXPECT_EQ(source->calls, 0);
}

TEST(SchemaReadOperationTest, UnknownOrInvalidScopeFailsClosed) {
    class CountingSource final : public themis::metadata::ISchemaReadSource {
    public:
        themis::metadata::SchemaReadOutcome read(
            const themis::metadata::SchemaReadRequest&) override {
            ++calls;
            return themis::metadata::SchemaReadOutcome::success({
                themis::metadata::SchemaReadTarget::full_database,
                "*",
                nlohmann::json::object()});
        }

        int calls{0};
    };
    class CountingProvider final :
        public themis::metadata::InMemoryRbacMetadataSecurityProvider {
    public:
        bool hasPermission(
            std::string_view principal,
            themis::metadata::MetadataOperation operation,
            std::string_view resource) const override {
            ++calls;
            return InMemoryRbacMetadataSecurityProvider::hasPermission(
                principal, operation, resource);
        }

        void assertPermission(
            std::string_view principal,
            themis::metadata::MetadataOperation operation,
            std::string_view resource) const override {
            ++calls;
            InMemoryRbacMetadataSecurityProvider::assertPermission(
                principal, operation, resource);
        }

        mutable int calls{0};
    };

    auto source = std::make_shared<CountingSource>();
    auto provider = std::make_shared<CountingProvider>();
    themis::metadata::SchemaReadOperation operation(source, provider);

    const auto unknown = operation.read({
        {"metadata-test-user", "tenant-a", {}, {}, std::nullopt, {}},
        themis::metadata::SchemaReadTarget::full_database,
        {},
        "unknown-scope"});
    ASSERT_TRUE(unknown.error);
    EXPECT_EQ(unknown.error->code,
              themis::metadata::SchemaReadErrorCode::forbidden);
    EXPECT_EQ(source->calls, 0);
    EXPECT_EQ(provider->calls, 1);

    provider->calls = 0;
    const auto invalid = operation.read({
        {"metadata-test-user", "tenant-a", {}, {}, std::nullopt, {}},
        themis::metadata::SchemaReadTarget::full_database,
        {},
        ""});
    ASSERT_TRUE(invalid.error);
    EXPECT_EQ(invalid.error->code,
              themis::metadata::SchemaReadErrorCode::invalid_request);
    EXPECT_EQ(source->calls, 0);
    EXPECT_EQ(provider->calls, 0);
}

TEST(SchemaValidationOperationBatchB4Test,
     DeniedAndMissingProvidersDoNotInvokeSchemaSource) {
    class CountingSource final
        : public themis::metadata::ISchemaReadSource {
    public:
        themis::metadata::SchemaReadOutcome read(
            const themis::metadata::SchemaReadRequest &) override {
            ++calls;
            return themis::metadata::SchemaReadOutcome::success(
                {themis::metadata::SchemaReadTarget::table,
                 "orders",
                 {{"name", "orders"},
                  {"properties", nlohmann::json::array()}}});
        }
        int calls{0};
    };
    class RecordingProvider final
        : public themis::metadata::InMemoryRbacMetadataSecurityProvider {
    public:
        void assertPermission(
            std::string_view principal,
            themis::metadata::MetadataOperation operation,
            std::string_view resource) const override {
            last_operation = operation;
            last_resource = std::string(resource);
            InMemoryRbacMetadataSecurityProvider::assertPermission(
                principal, operation, resource);
        }
        mutable themis::metadata::MetadataOperation last_operation{
            themis::metadata::MetadataOperation::ADMIN};
        mutable std::string last_resource;
    };

    auto source = std::make_shared<CountingSource>();
    auto provider = std::make_shared<RecordingProvider>();
    auto read = std::make_shared<themis::metadata::SchemaReadOperation>(
        source, provider);
    themis::metadata::SchemaValidationOperation operation(read);
    const themis::metadata::SchemaValidationRequest request{
        {"schema-user", "tenant-a", "credential-v1", {}, std::nullopt, {}},
        "orders",
        nlohmann::json::object()};

    auto outcome = operation.validate(request);
    ASSERT_TRUE(outcome.error);
    EXPECT_EQ(outcome.error->code,
              themis::metadata::SchemaValidationErrorCode::forbidden);
    EXPECT_EQ(provider->last_operation,
              themis::metadata::MetadataOperation::READ_SCHEMA);
    EXPECT_EQ(provider->last_resource, "orders");
    EXPECT_EQ(source->calls, 0);

    themis::metadata::SchemaValidationOperation missing_provider(nullptr);
    outcome = missing_provider.validate(request);
    ASSERT_TRUE(outcome.error);
    EXPECT_EQ(outcome.error->code,
              themis::metadata::SchemaValidationErrorCode::unavailable);
    EXPECT_EQ(source->calls, 0);
}

TEST(SchemaValidationOperationBatchB4Test,
     ValidatesRequiredNullabilityAndEverySupportedDeclaredType) {
    class TableSource final : public themis::metadata::ISchemaReadSource {
    public:
        themis::metadata::SchemaReadOutcome read(
            const themis::metadata::SchemaReadRequest &) override {
            nlohmann::json properties = nlohmann::json::array();
            for (const auto &entry :
                 {std::pair{"required", "string"},
                  std::pair{"integer", "integer"},
                  std::pair{"double", "double"},
                  std::pair{"boolean", "boolean"},
                  std::pair{"vector", "vector"},
                  std::pair{"binary", "binary"},
                  std::pair{"nothing", "null"}}) {
                properties.push_back(
                    {{"name", entry.first},
                     {"type", entry.second},
                     {"nullable", false}});
            }
            return themis::metadata::SchemaReadOutcome::success(
                {themis::metadata::SchemaReadTarget::table, "orders",
                 {{"name", "orders"}, {"properties", properties}}});
        }
    };
    auto provider =
        std::make_shared<InMemoryRbacMetadataSecurityProvider>();
    provider->grant(
        "schema-user", MetadataOperation::READ_SCHEMA, "orders");
    themis::metadata::SchemaValidationOperation operation(
        std::make_shared<themis::metadata::SchemaReadOperation>(
            std::make_shared<TableSource>(), provider));
    const themis::metadata::SchemaValidationRequest base_request{
        {"schema-user", "tenant-a", "credential-v1", {}, std::nullopt, {}},
        "orders",
        nlohmann::json{
            {"required", "value"},
            {"integer", 7},
            {"double", 1.5},
            {"boolean", true},
            {"vector", nlohmann::json::array({1, 2.5})},
            {"binary", nlohmann::json::array({0, 127, 255})},
            {"nothing", nullptr}}};

    auto outcome = operation.validate(base_request);
    ASSERT_TRUE(outcome.succeeded());
    EXPECT_TRUE(outcome.result->valid);
    EXPECT_TRUE(outcome.result->errors.empty());
    EXPECT_EQ(outcome.result->validation_scope, "required_fields");

    auto invalid = base_request;
    invalid.document["required"] = nullptr;
    invalid.document["integer"] = 1.5;
    invalid.document["double"] = 2;
    invalid.document["boolean"] = 1;
    invalid.document["vector"] = nlohmann::json::array({"not-number"});
    invalid.document["binary"] = nlohmann::json::array({256});
    invalid.document["nothing"] = "not-null";
    outcome = operation.validate(invalid);
    ASSERT_TRUE(outcome.succeeded());
    EXPECT_FALSE(outcome.result->valid);
    EXPECT_EQ(outcome.result->errors.size(), 7u);
}

TEST(SchemaValidationOperationBatchB4Test,
     MissingTableInvalidInputAndUnsupportedDeclaredTypeAreExplicit) {
    class SelectedSource final
        : public themis::metadata::ISchemaReadSource {
    public:
        explicit SelectedSource(nlohmann::json value, bool found = true)
            : value_(std::move(value)), found_(found) {}
        themis::metadata::SchemaReadOutcome read(
            const themis::metadata::SchemaReadRequest &) override {
            if (!found_) {
                return themis::metadata::SchemaReadOutcome::failure(
                    themis::metadata::SchemaReadErrorCode::not_found,
                    "Schema not found");
            }
            return themis::metadata::SchemaReadOutcome::success(
                {themis::metadata::SchemaReadTarget::table, "orders",
                 value_});
        }
        nlohmann::json value_;
        bool found_;
    };
    auto provider =
        std::make_shared<InMemoryRbacMetadataSecurityProvider>();
    provider->grant(
        "schema-user", MetadataOperation::READ_SCHEMA, "orders");
    const auto make_operation =
        [&provider](std::shared_ptr<SelectedSource> source) {
          return themis::metadata::SchemaValidationOperation(
              std::make_shared<themis::metadata::SchemaReadOperation>(
                  std::move(source), provider));
        };
    themis::metadata::SchemaValidationRequest request{
        {"schema-user", "tenant-a", "credential-v1", {}, std::nullopt, {}},
        "orders",
        nlohmann::json::object()};

    auto operation = make_operation(
        std::make_shared<SelectedSource>(nlohmann::json::object(), false));
    auto outcome = operation.validate(request);
    ASSERT_TRUE(outcome.error);
    EXPECT_EQ(outcome.error->code,
              themis::metadata::SchemaValidationErrorCode::not_found);

    operation = make_operation(std::make_shared<SelectedSource>(
        nlohmann::json{{"properties", nlohmann::json::array()}}));
    auto invalid = request;
    invalid.collection.clear();
    outcome = operation.validate(invalid);
    ASSERT_TRUE(outcome.error);
    EXPECT_EQ(outcome.error->code,
              themis::metadata::SchemaValidationErrorCode::invalid_request);

    operation = make_operation(std::make_shared<SelectedSource>(
        nlohmann::json{{"properties",
                        nlohmann::json::array(
                            {{{"name", "custom"},
                              {"type", "date-time"},
                              {"nullable", true}}})}}));
    outcome = operation.validate(request);
    ASSERT_TRUE(outcome.error);
    EXPECT_EQ(outcome.error->code,
              themis::metadata::SchemaValidationErrorCode::unsupported_type);
    EXPECT_NE(outcome.error->message.find("date-time"), std::string::npos);
}

TEST(MetadataStatsReadOperationBatchB1Test,
     MissingDependenciesAndDenialDoNotInvokeSource) {
    class CountingSource final
        : public themis::metadata::IMetadataStatsReadSource {
    public:
        themis::metadata::MetadataStatsReadOutcome read(
            const themis::metadata::MetadataStatsReadContext&) override {
            ++calls;
            return themis::metadata::MetadataStatsReadOutcome::success(
                {nlohmann::json{{"statistics", true}}});
        }
        int calls{0};
    };
    class RecordingProvider final
        : public themis::metadata::InMemoryRbacMetadataSecurityProvider {
    public:
        void assertPermission(
            std::string_view principal,
            themis::metadata::MetadataOperation operation,
            std::string_view resource) const override {
            last_operation = operation;
            last_resource = std::string(resource);
            InMemoryRbacMetadataSecurityProvider::assertPermission(
                principal, operation, resource);
        }
        mutable themis::metadata::MetadataOperation last_operation{
            themis::metadata::MetadataOperation::ADMIN};
        mutable std::string last_resource;
    };

    auto source = std::make_shared<CountingSource>();
    auto provider = std::make_shared<RecordingProvider>();
    const themis::metadata::MetadataStatsReadContext context{
        "stats-user", "tenant-a", {}, {}, std::nullopt, {}};

    themis::metadata::MetadataStatsReadOperation missing_source(nullptr, provider);
    auto outcome = missing_source.read(context);
    ASSERT_TRUE(outcome.error);
    EXPECT_EQ(outcome.error->code,
              themis::metadata::MetadataStatsReadErrorCode::unavailable);

    themis::metadata::MetadataStatsReadOperation missing_security(source, nullptr);
    outcome = missing_security.read(context);
    ASSERT_TRUE(outcome.error);
    EXPECT_EQ(outcome.error->code,
              themis::metadata::MetadataStatsReadErrorCode::unavailable);
    EXPECT_EQ(source->calls, 0);

    themis::metadata::MetadataStatsReadOperation operation(source, provider);
    provider->grant(
        "stats-user", themis::metadata::MetadataOperation::READ_SCHEMA, "*");
    outcome = operation.read(context);
    ASSERT_TRUE(outcome.error);
    EXPECT_EQ(outcome.error->code,
              themis::metadata::MetadataStatsReadErrorCode::forbidden);
    EXPECT_EQ(provider->last_operation,
              themis::metadata::MetadataOperation::READ_STATISTICS);
    EXPECT_EQ(provider->last_resource, "*");
    EXPECT_EQ(source->calls, 0);

    provider->grant(
        "stats-user",
        themis::metadata::MetadataOperation::READ_STATISTICS,
        "orders");
    outcome = operation.read(context);
    ASSERT_TRUE(outcome.error);
    EXPECT_EQ(outcome.error->code,
              themis::metadata::MetadataStatsReadErrorCode::forbidden);
    EXPECT_EQ(source->calls, 0);

    provider->grant(
        "stats-user",
        themis::metadata::MetadataOperation::READ_STATISTICS,
        "*");
    outcome = operation.read(context);
    ASSERT_TRUE(outcome.succeeded());
    EXPECT_EQ(source->calls, 1);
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
            (void)storage_->close();
            storage_.reset();
        }
        std::filesystem::remove_all(db_path_);
    }

    http::response<http::string_body> putSchema(std::string body) {
        auto request = makeRequest(http::verb::put, "/api/v1/schema/orders");
        request.body() = std::move(body);
        return handler_->handlePutSchema(request);
    }

    http::response<http::string_body> patchSchema(std::string body) {
        auto request = makeRequest(http::verb::patch, "/api/v1/schema/orders");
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
    ASSERT_TRUE(storage_->close().has_value());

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
    ASSERT_TRUE(storage_->close().has_value());

    const auto response = patchSchema(R"({"type":"document"})");

    EXPECT_EQ(response.result(), http::status::internal_server_error);
}

} // namespace
