#include <gtest/gtest.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "index/index_list_read_operation.h"
#include "metadata/imetadata_security_provider.h"

namespace {

class CountingIndexListSource final
    : public themis::index::IndexListReadSource {
public:
  themis::index::IndexListReadOutcome
  read(const themis::index::IndexListReadContext &) override {
    ++calls;
    return themis::index::IndexListReadOutcome::success({
        nlohmann::json::array()});
  }

  int calls{0};
};

class RecordingMetadataProvider final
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

TEST(IndexListReadOperationBatchB1Test,
     MissingDependenciesAndDenialDoNotInvokeSource) {
  auto source = std::make_shared<CountingIndexListSource>();
  auto provider = std::make_shared<RecordingMetadataProvider>();
  const themis::index::IndexListReadContext context{
      "index-user", "tenant-a", {}, {}, std::nullopt, {}};

  themis::index::IndexListReadOperation missing_source(nullptr, provider);
  auto outcome = missing_source.read(context);
  ASSERT_TRUE(outcome.error);
  EXPECT_EQ(outcome.error->code,
            themis::index::IndexListReadErrorCode::unavailable);

  themis::index::IndexListReadOperation missing_security(source, nullptr);
  outcome = missing_security.read(context);
  ASSERT_TRUE(outcome.error);
  EXPECT_EQ(outcome.error->code,
            themis::index::IndexListReadErrorCode::unavailable);
  EXPECT_EQ(source->calls, 0);

  provider->grant(
      "index-user",
      themis::metadata::MetadataOperation::READ_STATISTICS,
      "*");
  themis::index::IndexListReadOperation operation(source, provider);
  outcome = operation.read(context);
  ASSERT_TRUE(outcome.error);
  EXPECT_EQ(outcome.error->code,
            themis::index::IndexListReadErrorCode::forbidden);
  EXPECT_EQ(provider->last_operation,
            themis::metadata::MetadataOperation::READ_SCHEMA);
  EXPECT_EQ(provider->last_resource, "*");
  EXPECT_EQ(source->calls, 0);

  provider->grant(
      "index-user", themis::metadata::MetadataOperation::READ_SCHEMA,
      "orders");
  outcome = operation.read(context);
  ASSERT_TRUE(outcome.error);
  EXPECT_EQ(outcome.error->code,
            themis::index::IndexListReadErrorCode::forbidden);
  EXPECT_EQ(source->calls, 0);

  provider->grant(
      "index-user", themis::metadata::MetadataOperation::READ_SCHEMA,
      "*");
  outcome = operation.read(context);
  ASSERT_TRUE(outcome.succeeded());
  EXPECT_EQ(source->calls, 1);
}

} // namespace
