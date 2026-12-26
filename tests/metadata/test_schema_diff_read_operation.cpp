/**
 * @file test_schema_diff_read_operation.cpp
 * @brief Batch B9 canonical schema-version diff operation regressions.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include <gtest/gtest.h>

#include "index/secondary_index.h"
#include "metadata/imetadata_security_provider.h"
#include "metadata/schema_diff_read_operation.h"
#include "metadata/schema_manager.h"
#include "metadata/schema_version_manager.h"
#include "server/auth_middleware.h"
#include "storage/rocksdb_wrapper.h"

#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace {

using themis::AuthMiddleware;
using themis::RocksDBWrapper;
using themis::SchemaManager;
using themis::SchemaVersionManager;
using themis::metadata::InMemoryRbacMetadataSecurityProvider;
using themis::metadata::MetadataOperation;
using themis::metadata::SchemaDiffReadErrorCode;
using themis::metadata::SchemaDiffReadOperation;
using themis::metadata::SchemaDiffReadRequest;

constexpr std::string_view kToken = "schema-diff-operation-token";

std::filesystem::path temporaryDatabasePath() {
  return std::filesystem::temp_directory_path() /
      ("themis-schema-diff-operation-" +
       std::to_string(
           std::chrono::steady_clock::now().time_since_epoch().count()));
}

SchemaManager::PropertyInfo property(
    std::string name, std::string type, bool nullable = false,
    bool indexed = false) {
  SchemaManager::PropertyInfo result;
  result.name = std::move(name);
  result.type = std::move(type);
  result.nullable = nullable;
  result.indexed = indexed;
  return result;
}

class SchemaDiffReadOperationTest : public testing::Test {
protected:
  void SetUp() override {
    database_path = temporaryDatabasePath();
    RocksDBWrapper::Config config;
    config.db_path = database_path.string();
    config.enable_blobdb = false;
    database = std::make_shared<RocksDBWrapper>(config);
    ASSERT_TRUE(database->open());
    secondary = std::make_unique<themis::SecondaryIndexManager>(*database);
    schema = std::make_shared<SchemaManager>(*database, secondary.get());
    versions =
        std::make_shared<SchemaVersionManager>(*database, *schema);
    security = std::make_shared<InMemoryRbacMetadataSecurityProvider>();
    security->grant("schema-user", MetadataOperation::READ_SCHEMA, "orders");
    security->grant("schema-user", MetadataOperation::READ_SCHEMA,
                    "without_history");

    AuthMiddleware::TokenConfig token;
    token.token = std::string(kToken);
    token.user_id = "schema-user";
    token.tenant_id = "tenant-a";
    token.scopes = {"admin", "schema:read"};
    auth->addToken(std::move(token));

    SchemaManager::TableSchema first;
    first.name = "orders";
    first.type = "document";
    first.properties = {
        property("id", "integer"),
        property("legacy", "string"),
        property("status", "string", true)};
    ASSERT_TRUE(schema->setTableSchema("orders", first));
    ASSERT_TRUE(versions->createSchemaVersion(
        "orders", "test", "first").ok);

    SchemaManager::TableSchema second;
    second.name = "orders";
    second.type = "document";
    second.properties = {
        property("id", "string"),
        property("status", "string", true),
        property("created_at", "double", true, true)};
    ASSERT_TRUE(schema->setTableSchema("orders", second));
    ASSERT_TRUE(versions->createSchemaVersion(
        "orders", "test", "second").ok);

    operation = std::make_shared<SchemaDiffReadOperation>(
        versions, security, auth);
  }

  void TearDown() override {
    operation.reset();
    versions.reset();
    schema.reset();
    secondary.reset();
    if (database) {
      database->close();
    }
    database.reset();
    std::error_code ignored;
    std::filesystem::remove_all(database_path, ignored);
  }

  [[nodiscard]] std::string revision() const {
    return auth->authorize(kToken, "admin").credential_revision_handle;
  }

  [[nodiscard]] SchemaDiffReadRequest request() const {
    return {{"schema-user", "tenant-a", revision(), {}, std::nullopt, {}},
            "orders",
            std::string{"1"},
            std::string{"2"}};
  }

  std::filesystem::path database_path;
  std::shared_ptr<RocksDBWrapper> database;
  std::unique_ptr<themis::SecondaryIndexManager> secondary;
  std::shared_ptr<SchemaManager> schema;
  std::shared_ptr<SchemaVersionManager> versions;
  std::shared_ptr<InMemoryRbacMetadataSecurityProvider> security;
  std::shared_ptr<AuthMiddleware> auth =
      std::make_shared<AuthMiddleware>();
  std::shared_ptr<SchemaDiffReadOperation> operation;
};

TEST_F(SchemaDiffReadOperationTest,
       PublishesRealAddedRemovedAndModifiedProperties) {
  const auto outcome = operation->read(request());
  ASSERT_TRUE(outcome.succeeded()) << outcome.error->message;
  EXPECT_TRUE(outcome.result->value["diff_available"].get<bool>());
  EXPECT_EQ(outcome.result->value["collection"], "orders");
  EXPECT_EQ(outcome.result->value["table_name"], "orders");
  EXPECT_EQ(outcome.result->value["version_a"], 1u);
  EXPECT_EQ(outcome.result->value["version_b"], 2u);
  ASSERT_EQ(outcome.result->value["added"].size(), 1u);
  EXPECT_EQ(outcome.result->value["added"][0]["name"], "created_at");
  ASSERT_EQ(outcome.result->value["removed"].size(), 1u);
  EXPECT_EQ(outcome.result->value["removed"][0]["name"], "legacy");
  ASSERT_EQ(outcome.result->value["modified"].size(), 1u);
  EXPECT_EQ(outcome.result->value["modified"][0]["column"], "id");
}

TEST_F(SchemaDiffReadOperationTest, OmittedAndSameVersionsAreRealEmptyDiffs) {
  auto omitted = request();
  omitted.version_a.reset();
  omitted.version_b.reset();
  auto outcome = operation->read(omitted);
  ASSERT_TRUE(outcome.succeeded()) << outcome.error->message;
  EXPECT_EQ(outcome.result->value["version_a"], 2u);
  EXPECT_EQ(outcome.result->value["version_b"], 2u);
  EXPECT_TRUE(outcome.result->value["added"].empty());
  EXPECT_TRUE(outcome.result->value["removed"].empty());
  EXPECT_TRUE(outcome.result->value["modified"].empty());

  auto same = request();
  same.version_a = std::string{"1"};
  same.version_b = std::string{"1"};
  outcome = operation->read(same);
  ASSERT_TRUE(outcome.succeeded()) << outcome.error->message;
  EXPECT_TRUE(outcome.result->value["added"].empty());
  EXPECT_TRUE(outcome.result->value["removed"].empty());
  EXPECT_TRUE(outcome.result->value["modified"].empty());
}

TEST_F(SchemaDiffReadOperationTest, RejectsNonPositiveOrNonIntegerStrings) {
  for (const auto *invalid :
       {"", "0", "-1", "+1", " 1", "1 ", "1.0",
        "18446744073709551616"}) {
    auto invalid_request = request();
    invalid_request.version_a = std::string(invalid);
    const auto outcome = operation->read(invalid_request);
    ASSERT_TRUE(outcome.error) << invalid;
    EXPECT_EQ(outcome.error->code, SchemaDiffReadErrorCode::invalid_input)
        << invalid;
  }
}

TEST_F(SchemaDiffReadOperationTest,
       DistinguishesMissingHistoryAndMissingVersion) {
  auto no_history = request();
  no_history.collection = "without_history";
  no_history.version_a.reset();
  no_history.version_b.reset();
  auto outcome = operation->read(no_history);
  ASSERT_TRUE(outcome.error);
  EXPECT_EQ(outcome.error->code, SchemaDiffReadErrorCode::no_history);

  auto missing = request();
  missing.version_b = std::string{"99"};
  outcome = operation->read(missing);
  ASSERT_TRUE(outcome.error);
  EXPECT_EQ(outcome.error->code, SchemaDiffReadErrorCode::version_not_found);
}

TEST_F(SchemaDiffReadOperationTest,
       DeniedUnavailableAndStaleCredentialsFailBeforeDiffPublication) {
  security->revoke("schema-user", MetadataOperation::READ_SCHEMA, "orders");
  auto outcome = operation->read(request());
  ASSERT_TRUE(outcome.error);
  EXPECT_EQ(outcome.error->code, SchemaDiffReadErrorCode::forbidden);

  SchemaDiffReadOperation unavailable(nullptr, security, auth);
  outcome = unavailable.read(request());
  ASSERT_TRUE(outcome.error);
  EXPECT_EQ(outcome.error->code, SchemaDiffReadErrorCode::unavailable);

  security->grant("schema-user", MetadataOperation::READ_SCHEMA, "orders");
  const auto stale_request = request();
  auth->removeToken(std::string(kToken));
  outcome = operation->read(stale_request);
  ASSERT_TRUE(outcome.error);
  EXPECT_EQ(outcome.error->code, SchemaDiffReadErrorCode::stale_credential);
}

TEST_F(SchemaDiffReadOperationTest,
       CancellationDeadlineAndBackendFailureRemainExplicit) {
  std::stop_source cancellation;
  cancellation.request_stop();
  auto cancelled = request();
  cancelled.context.cancellation = cancellation.get_token();
  auto outcome = operation->read(cancelled);
  ASSERT_TRUE(outcome.error);
  EXPECT_EQ(outcome.error->code, SchemaDiffReadErrorCode::cancelled);

  auto expired = request();
  expired.context.deadline =
      std::chrono::steady_clock::now() - std::chrono::milliseconds(1);
  outcome = operation->read(expired);
  ASSERT_TRUE(outcome.error);
  EXPECT_EQ(outcome.error->code, SchemaDiffReadErrorCode::deadline_exceeded);

  database->close();
  outcome = operation->read(request());
  ASSERT_TRUE(outcome.error);
  EXPECT_EQ(outcome.error->code, SchemaDiffReadErrorCode::backend_failure);
}

} // namespace
