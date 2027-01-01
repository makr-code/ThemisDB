#include <gtest/gtest.h>

#include "graph/graph_traversal_operation.h"
#include "index/detail/vector_ownership_schema.h"
#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "query/cross_domain_read_endpoints.h"
#include "query/cross_domain_read_operation.h"
#include "server/auth_middleware.h"
#include "server/mcp_server.h"
#include "mcp_test_access.h"
#include "server/policy_engine.h"
#include "server/scoped_vector_writer_registry.h"
#include "server/tenant_entity_operation_service.h"
#include "server/tenant_manager.h"
#include "storage/base_entity.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/transaction_manager.h"

#include <atomic>
#include <boost/asio/io_context.hpp>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace {

using json = nlohmann::json;

themis::BaseEntity ownedVector(std::string primary_key,
                               std::string_view tenant,
                               std::string_view collection) {
  themis::BaseEntity entity(std::move(primary_key));
  entity.setField("embedding", std::vector<float>{0.25F, 0.5F, 0.75F});
  const auto ownership =
      themis::index::detail::encodeVectorOwnership({
          1, std::string(tenant), std::string(collection),
          entity.getPrimaryKey()});
  EXPECT_TRUE(ownership);
  entity.setField("vector_ownership", *ownership);
  return entity;
}

themis::VectorGenerationContract generationContract() {
  themis::VectorGenerationContract contract;
  contract.embedding_model_id = "cross-domain-read-model";
  contract.embedding_model_hash = "sha256-cross-domain-read-model";
  contract.embedding_dim = 3;
  contract.chunking_profile_id = "cross-domain-read-profile";
  contract.chunking_profile_hash = "sha256-cross-domain-read-profile";
  contract.index_schema_version = "2.0";
#ifdef THEMIS_HNSW_ENABLED
  contract.ann_backend = "hnsw";
#else
  contract.ann_backend = "brute-force";
#endif
  return contract;
}

themis::BaseEntity node(std::string primary_key, std::string name) {
  themis::BaseEntity entity(std::move(primary_key));
  entity.setField("id", entity.getPrimaryKey());
  entity.setField("name", std::move(name));
  return entity;
}

themis::BaseEntity edge(std::string primary_key, std::string from,
                        std::string to, std::string collection) {
  themis::BaseEntity entity(std::move(primary_key));
  entity.setField("id", entity.getPrimaryKey());
  entity.setField("_from", std::move(from));
  entity.setField("_to", std::move(to));
  entity.setField("_graph", std::move(collection));
  entity.setField("_type", std::string("LINK"));
  return entity;
}

class CrossDomainReadE2ETest : public ::testing::Test {
protected:
  void SetUp() override {
    static std::atomic<std::uint64_t> sequence{0};
    tenant_id_ =
        "cross-read-" +
        std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()) +
        "-" + std::to_string(sequence.fetch_add(1));
    path_ = std::filesystem::temp_directory_path() / tenant_id_;
    themis::TenantConfig tenant;
    tenant.tenant_id = tenant_id_;
    tenant.display_name = tenant_id_;
    ASSERT_EQ(tenants_.createTenant(tenant),
              themis::TenantManager::CreateResult::Success);
    tenant_created_ = true;

    reopen();
    publishFixture();
  }

  void TearDown() override {
    stopHost();
    releaseProviders();
    if (tenant_created_) {
      (void)tenants_.deleteTenant(tenant_id_);
    }
    std::error_code error;
    std::filesystem::remove_all(path_, error);
    EXPECT_FALSE(error) << error.message();
  }

  void stopHost() {
    if (server_) {
      server_->stop();
    }
    server_.reset();
  }

  void releaseProviders() {
    operation_.reset();
    graph_operation_.reset();
    entity_operations_.reset();
    registry_.reset();
    transactions_.reset();
    scoped_vector_.reset();
    graph_.reset();
    secondary_.reset();
    policies_.reset();
    auth_.reset();
    if (database_) {
      (void)database_->close();
    }
    database_.reset();
  }

  void reopen() {
    stopHost();
    releaseProviders();

    themis::RocksDBWrapper::Config config;
    config.db_path = path_.string();
    database_ = std::make_shared<themis::RocksDBWrapper>(config);
    ASSERT_TRUE(database_->open());
    secondary_ =
        std::make_shared<themis::SecondaryIndexManager>(*database_);
    graph_ = std::make_shared<themis::GraphIndexManager>(
        *database_, themis::GraphIndexManager::StorageMode::FreshV2);
    scoped_vector_ =
        std::make_shared<themis::VectorIndexManager>(*database_);
    const auto initialized = scoped_vector_->initScoped(
        {tenant_id_, collection_}, "documents-vectors", 3,
        themis::VectorIndexManager::Metric::L2, 16, 100, 64, "",
        generationContract());
    ASSERT_TRUE(initialized.ok) << initialized.message;
    registry_ =
        std::make_shared<themis::server::ScopedVectorWriterRegistry>();
    ASSERT_TRUE(registry_->registerWriter(
        {tenant_id_, collection_, "documents-vectors", scoped_vector_}));
    transactions_ = std::make_shared<themis::TransactionManager>(
        *database_, *secondary_, *graph_, *scoped_vector_);

    auth_ = std::make_shared<themis::AuthMiddleware>();
    themis::AuthMiddleware::TokenConfig token;
    token.token = "cross-domain-reader";
    token.user_id = principal_;
    token.tenant_id = tenant_id_;
    token.scopes = {"admin", "data:read", "data:write"};
    auth_->addToken(token);
    const auto authorization =
        auth_->authorize(token.token, "data:read");
    ASSERT_TRUE(authorization.authorized) << authorization.reason;
    credential_revision_ = authorization.credential_revision_handle;

    policies_ = std::make_shared<themis::PolicyEngine>();
    themis::PolicyEngine::Policy grant;
    grant.id = "cross-domain-documents";
    grant.subjects = {principal_};
    grant.actions = {"read", "write"};
    grant.resources = {
        *themis::PolicyEngine::canonicalTenantCollectionResource(
            tenant_id_, collection_)};
    policies_->addPolicy(std::move(grant));

    entity_operations_ =
        std::make_shared<themis::server::TenantEntityOperationService>(
            transactions_, auth_, policies_.get(), &tenants_);
    graph_operation_ = themis::graph::makeGraphTraversalOperation(
        graph_, policies_, auth_, tenant_id_);
    operation_ = std::make_shared<themis::query::CrossDomainReadOperation>(
        database_, entity_operations_, registry_, graph_operation_, tenant_id_);
  }

  void publishFixture() {
    const auto transaction_id =
        transactions_->beginTransaction(tenant_id_);
    auto transaction = transactions_->getTransaction(transaction_id);
    ASSERT_TRUE(transaction);
    ASSERT_TRUE(transaction
                    ->putEntity(
                        collection_,
                        themis::BaseEntity::fromJson(
                            "root",
                            R"({"name":"root","kind":"relational","generation":1})"))
                    .ok);
    ASSERT_TRUE(transaction->putNode(node("root", "root-node")).ok);
    ASSERT_TRUE(transaction->putNode(node("child", "child-node")).ok);
    ASSERT_TRUE(transaction->addEdge(
                    edge("root-child", "root", "child", collection_)).ok);
    const auto vector_status = transaction->addVector(
        ownedVector("root", tenant_id_, collection_));
    ASSERT_TRUE(vector_status.ok) << vector_status.message;
    ASSERT_TRUE(transactions_->commitTransaction(transaction_id).ok);
  }

  void startHost() {
    themis::server::McpServer::Config config;
    config.enable_stdio = false;
    config.enable_sse = false;
    config.enable_websocket = false;
    server_ = std::make_shared<themis::server::McpServer>(ioc_, config);
    server_->setAuthorizationProviders(auth_, nullptr, tenant_id_);
    themis::query::registerCrossDomainReadMcpEndpoint(
        *server_, operation_);
    server_->start();
  }

  [[nodiscard]] json call(std::string principal = {}) const {
    const std::string effective_principal =
        principal.empty() ? principal_ : std::move(principal);
    json metadata = {
        {"io.modelcontextprotocol/protocolVersion", "2026-07-28"},
        {"io.modelcontextprotocol/clientCapabilities", json::object()}};
    return themis::server::McpServerTestAccess::dispatchAuthenticated(
        *server_,
        {{"jsonrpc", "2.0"},
         {"id", 1},
         {"method", "tools/call"},
         {"params",
          {{"name", "cross_domain_read"},
           {"arguments",
            {{"collection", collection_}, {"primary_key", "root"}}},
           {"_meta", std::move(metadata)}}}},
        effective_principal, tenant_id_, {}, credential_revision_);
  }

  [[nodiscard]] json body(const json &response) const {
    EXPECT_TRUE(response.contains("result")) << response.dump();
    return json::parse(
        response.at("result").at("content").at(0).at("text").get<std::string>());
  }

  boost::asio::io_context ioc_;
  std::filesystem::path path_;
  themis::TenantManager &tenants_ = themis::TenantManager::instance();
  std::string tenant_id_;
  std::string principal_ = "cross-reader";
  std::string collection_ = "documents";
  std::string credential_revision_;
  bool tenant_created_ = false;
  std::shared_ptr<themis::RocksDBWrapper> database_;
  std::shared_ptr<themis::SecondaryIndexManager> secondary_;
  std::shared_ptr<themis::GraphIndexManager> graph_;
  std::shared_ptr<themis::VectorIndexManager> scoped_vector_;
  std::shared_ptr<themis::TransactionManager> transactions_;
  std::shared_ptr<themis::AuthMiddleware> auth_;
  std::shared_ptr<themis::PolicyEngine> policies_;
  std::shared_ptr<themis::server::ScopedVectorWriterRegistry> registry_;
  std::shared_ptr<themis::server::TenantEntityOperationService>
      entity_operations_;
  std::shared_ptr<themis::graph::GraphTraversalOperation> graph_operation_;
  std::shared_ptr<themis::query::CrossDomainReadOperation> operation_;
  std::shared_ptr<themis::server::McpServer> server_;
};

TEST_F(CrossDomainReadE2ETest, ReadsAllDomainsAndSurvivesRestart) {
  const auto direct = operation_->execute(
      {principal_, tenant_id_, credential_revision_, "direct",
       std::nullopt, std::stop_token{}},
      {collection_, "root", 1, 100});
  ASSERT_TRUE(direct.succeeded())
      << (direct.error ? direct.error->message : std::string{});
  startHost();
  auto result = body(call());
  ASSERT_EQ(result.at("status"), "success") << result.dump();
  EXPECT_EQ(result.at("entity").at("name"), "root");
  EXPECT_EQ(result.at("vector").at("index"), "documents-vectors");
  ASSERT_EQ(result.at("vector").at("embedding").size(), 3u);
  ASSERT_EQ(result.at("graph").at("nodes").size(), 2u);
  EXPECT_EQ(result.at("graph").at("nodes")[0].at("id"), "root");
  EXPECT_EQ(result.at("graph").at("nodes")[1].at("id"), "child");

  reopen();
  startHost();
  result = body(call());
  EXPECT_EQ(result.at("status"), "success");
  EXPECT_EQ(result.at("graph").at("nodes")[1].at("properties").at("name"),
            "child-node");
}

TEST_F(CrossDomainReadE2ETest,
       ConcurrentCommitAfterSnapshotDoesNotProduceMixedGeneration) {
  operation_->setTestAfterSnapshot([&] {
    const auto transaction_id =
        transactions_->beginTransaction(tenant_id_);
    auto transaction = transactions_->getTransaction(transaction_id);
    ASSERT_TRUE(transaction);
    auto updated = themis::BaseEntity::fromJson(
        "root",
        R"({"name":"root-v2","kind":"relational","generation":2})");
    ASSERT_TRUE(transaction->putEntity(collection_, updated).ok);

    themis::BaseEntity updated_node("root");
    updated_node.setField("id", "root");
    updated_node.setField("name", "root-node-v2");
    ASSERT_TRUE(transaction->putNode(updated_node).ok);

    themis::BaseEntity updated_vector =
        ownedVector("root", tenant_id_, collection_);
    updated_vector.setField(
        "embedding", std::vector<float>{0.75F, 0.5F, 0.25F});
    ASSERT_TRUE(transaction->updateVector(updated_vector).ok);
    ASSERT_TRUE(transactions_->commitTransaction(transaction_id).ok);
  });

  startHost();
  const auto coherent_old = body(call());
  ASSERT_EQ(coherent_old.at("status"), "success") << coherent_old.dump();
  EXPECT_EQ(coherent_old.at("entity").at("generation"), 1);
  EXPECT_FLOAT_EQ(
      coherent_old.at("vector").at("embedding")[0].get<float>(), 0.25F);
  EXPECT_EQ(
      coherent_old.at("graph").at("nodes")[0].at("properties").at("name"),
      "root-node");

  operation_->setTestAfterSnapshot({});
  const auto latest = body(call());
  ASSERT_EQ(latest.at("status"), "success") << latest.dump();
  EXPECT_EQ(latest.at("entity").at("generation"), 2);
  EXPECT_FLOAT_EQ(
      latest.at("vector").at("embedding")[0].get<float>(), 0.75F);
  EXPECT_EQ(
      latest.at("graph").at("nodes")[0].at("properties").at("name"),
      "root-node-v2");
}

TEST_F(CrossDomainReadE2ETest, RejectsCrossTenantAndMissingProviderWithoutPartialData) {
  startHost();
  const auto denied_response =
      themis::server::McpServerTestAccess::dispatchAuthenticated(
          *server_,
          {{"jsonrpc", "2.0"},
           {"id", 2},
           {"method", "tools/call"},
           {"params",
            {{"name", "cross_domain_read"},
             {"arguments",
              {{"collection", collection_}, {"primary_key", "root"}}},
             {"_meta",
              {{"io.modelcontextprotocol/protocolVersion", "2026-07-28"},
               {"io.modelcontextprotocol/clientCapabilities",
                json::object()}}}}}},
          principal_, "tenant-b", {}, credential_revision_);
  ASSERT_TRUE(denied_response.contains("error")) << denied_response.dump();
  EXPECT_EQ(
      denied_response.at("error").at("data").at("error_code"),
      "MCP_CREDENTIAL_STALE");
  EXPECT_FALSE(denied_response.contains("entity"));
  EXPECT_FALSE(denied_response.contains("vector"));
  EXPECT_FALSE(denied_response.contains("graph"));

  themis::query::CrossDomainReadOperation missing(
      database_, entity_operations_, nullptr, graph_operation_, tenant_id_);
  const auto unavailable = missing.execute(
      {principal_, tenant_id_, credential_revision_, "trace",
       std::nullopt, std::stop_token{}},
      {collection_, "root", 1, 100});
  ASSERT_TRUE(unavailable.error);
  EXPECT_EQ(unavailable.error->code,
            themis::query::CrossDomainReadErrorCode::provider_unavailable);
  EXPECT_FALSE(unavailable.result);
}

TEST_F(CrossDomainReadE2ETest, CorruptRelationalStorageFailsWithoutPublication) {
  const auto key =
      "rel:tenant:" + tenant_id_ + ":" + collection_ + ":root";
  ASSERT_TRUE(database_->put(
      key, std::vector<std::uint8_t>{0x01, 0x02, 0xff}));
  startHost();
  const auto result = body(call());
  EXPECT_EQ(result.at("status"), "error");
  EXPECT_EQ(result.at("error_code"), "CROSS_DOMAIN_STORAGE_CORRUPTION");
  EXPECT_FALSE(result.contains("entity"));
  EXPECT_FALSE(result.contains("vector"));
  EXPECT_FALSE(result.contains("graph"));
}

TEST_F(CrossDomainReadE2ETest, OversizedRelationalSnapshotReturnsLimitError) {
  startHost();
  themis::query::CrossDomainReadOperation bounded(
      database_, entity_operations_, registry_, graph_operation_, tenant_id_,
      themis::query::CrossDomainReadLimits{1, 100, 1});
  const auto result = bounded.execute(
      {principal_, tenant_id_, credential_revision_, "trace",
       std::nullopt, std::stop_token{}},
      {collection_, "root", 1, 100});
  ASSERT_TRUE(result.error);
  EXPECT_EQ(result.error->code,
            themis::query::CrossDomainReadErrorCode::limit_exceeded);
  EXPECT_FALSE(result.result);
}

TEST_F(CrossDomainReadE2ETest,
       PendingVectorDecisionReturnsTransientNotCorruption) {
  startHost();
  const auto transaction_id =
      transactions_->beginTransaction(tenant_id_);
  auto transaction = transactions_->getTransaction(transaction_id);
  ASSERT_TRUE(transaction);
  const auto vector_status = transaction->addVector(
      ownedVector("pending-vector", tenant_id_, collection_));
  ASSERT_TRUE(vector_status.ok) << vector_status.message;

  const auto pending = body(call());
  EXPECT_EQ(pending.at("status"), "error");
  EXPECT_EQ(pending.at("error_code"),
            "CROSS_DOMAIN_PROVIDER_TEMPORARILY_UNAVAILABLE");
  EXPECT_FALSE(pending.contains("entity"));
  EXPECT_FALSE(pending.contains("vector"));
  EXPECT_FALSE(pending.contains("graph"));
  EXPECT_EQ(pending.dump().find("CORRUPTION"), std::string::npos);

  ASSERT_TRUE(transactions_->rollbackTransaction(transaction_id));
}

TEST_F(CrossDomainReadE2ETest, ClientOwnerFieldsAreRejected) {
  startHost();
  const auto response =
      themis::server::McpServerTestAccess::dispatchAuthenticated(
          *server_,
          {{"jsonrpc", "2.0"},
           {"id", 3},
           {"method", "tools/call"},
           {"params",
            {{"name", "cross_domain_read"},
             {"arguments",
              {{"collection", collection_},
               {"primary_key", "root"},
               {"tenant_id", "tenant-b"}}},
             {"_meta",
              {{"io.modelcontextprotocol/protocolVersion", "2026-07-28"},
               {"io.modelcontextprotocol/clientCapabilities",
                json::object()}}}}}},
          principal_, tenant_id_, {}, credential_revision_);
  const auto result = body(response);
  EXPECT_EQ(result.at("error_code"), "CROSS_DOMAIN_READ_INVALID");
}

} // namespace

int main(int argc, char **argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
