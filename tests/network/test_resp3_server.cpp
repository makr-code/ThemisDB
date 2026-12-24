/**
 * @file test_resp3_server.cpp
 * @brief Focused production RESP3 parser, registry, service and listener tests.
 */

#include <gtest/gtest.h>

#ifdef THEMIS_ENABLE_RESP3

#include "api/resp_builtin_endpoints.h"
#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "network/resp_protocol.h"
#include "network/resp_server.h"
#include "server/resp_entity_read_endpoint.h"
#include "server/server_listen_settings.h"
#include "server/tenant_entity_operation_service.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/transaction_manager.h"

#include <boost/asio.hpp>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <future>
#include <optional>
#include <span>
#include <string>
#include <thread>

namespace {

using namespace std::chrono_literals;
namespace net = themis::network;
namespace api = themis::api;
using themis::server::TenantEntityOperationService;

std::string command(std::initializer_list<std::string_view> values) {
  std::string output = "*" + std::to_string(values.size()) + "\r\n";
  for (const auto value : values) {
    output += "$" + std::to_string(value.size()) + "\r\n";
    output.append(value);
    output += "\r\n";
  }
  return output;
}

class ReplyReader {
public:
  explicit ReplyReader(boost::asio::ip::tcp::socket &socket)
      : socket_(socket) {}

  std::string line() {
    boost::asio::read_until(socket_, buffer_, "\r\n");
    std::istream input(&buffer_);
    std::string result;
    std::getline(input, result);
    if (!result.empty() && result.back() == '\r') {
      result.pop_back();
    }
    return result;
  }

  std::string bulkOrLine() {
    const auto header = line();
    if (header.empty() || header[0] != '$') {
      return header;
    }
    const auto length = std::stoull(header.substr(1));
    if (buffer_.size() < length + 2) {
      boost::asio::read(
          socket_, buffer_,
          boost::asio::transfer_exactly(length + 2 - buffer_.size()));
    }
    std::istream input(&buffer_);
    std::string value(length, '\0');
    input.read(value.data(), static_cast<std::streamsize>(length));
    char terminator[2]{};
    input.read(terminator, 2);
    EXPECT_EQ(terminator[0], '\r');
    EXPECT_EQ(terminator[1], '\n');
    return "$" + value;
  }

private:
  boost::asio::ip::tcp::socket &socket_;
  boost::asio::streambuf buffer_;
};

std::shared_ptr<themis::AuthMiddleware>
makeAuth(std::string_view token,
         std::string_view tenant = "resp3-test-tenant") {
  auto auth = std::make_shared<themis::AuthMiddleware>();
  themis::AuthMiddleware::TokenConfig config;
  config.token = std::string(token);
  config.user_id = "resp3-user";
  config.tenant_id = std::string(tenant);
  config.scopes = {"data:read", "data:write"};
  auth->addToken(config);
  return auth;
}

std::shared_ptr<const api::RespEndpointRegistry::Snapshot> makeSnapshot(
    std::shared_ptr<themis::AuthMiddleware> auth,
    api::RespEndpointRegistry &registry,
    std::shared_ptr<TenantEntityOperationService> operations = nullptr) {
  EXPECT_FALSE(api::registerRespBuiltinEndpoints(registry, auth));
  if (operations) {
    EXPECT_FALSE(themis::server::registerRespEntityReadEndpoint(
        registry, std::move(operations), 1024 * 1024));
  } else {
    EXPECT_FALSE(registry.add(api::RespEndpoint{
        "test", "GET", 3, 3, "GET <collection> <key>", "data:read", true,
        [](const api::RespCommandInvocation &) {
          return api::respBulk("{}");
        }}));
  }
  std::string error;
  auto snapshot = registry.freeze(error);
  EXPECT_TRUE(snapshot) << error;
  return snapshot;
}

} // namespace

TEST(Resp3Parser, FragmentationCoalescingPipeliningAndOversize) {
  net::RespCommandParser parser({1024, 4, 64});
  std::vector<net::RespParsedCommand> parsed;
  const auto ping = command({"PING"});
  ASSERT_TRUE(parser.feed(std::span<const char>(ping.data(), 7), parsed));
  ASSERT_TRUE(parsed.empty());
  ASSERT_TRUE(parser.feed(
      std::span<const char>(ping.data() + 7, ping.size() - 7), parsed));
  ASSERT_EQ(parsed.size(), 1U);
  EXPECT_EQ(parsed[0].values.at(0), "PING");

  const auto pipeline =
      command({"GET", "people", "one"}) + command({"PING", "x"});
  ASSERT_TRUE(parser.feed(
      std::span<const char>(pipeline.data(), pipeline.size()), parsed));
  ASSERT_EQ(parsed.size(), 3U);
  EXPECT_EQ(parsed[1].values.at(2), "one");
  EXPECT_EQ(parsed[2].values.at(1), "x");

  net::RespCommandParser coalesced({32, 4, 16});
  std::vector<net::RespParsedCommand> small_frames;
  const auto many_frames =
      command({"PING"}) + command({"PING"}) + command({"PING"});
  ASSERT_GT(many_frames.size(), 32U);
  ASSERT_TRUE(coalesced.feed(
      std::span<const char>(many_frames.data(), many_frames.size()),
      small_frames));
  EXPECT_EQ(small_frames.size(), 3U);

  net::RespCommandParser invalid({1024, 4, 8});
  ASSERT_FALSE(invalid.feed(std::span<const char>(":1\r\n", 4), parsed));
  EXPECT_NE(invalid.error().find("array"), std::string::npos);

  net::RespCommandParser oversized({32, 4, 31});
  const auto too_large = command({"PING", std::string(40, 'x')});
  ASSERT_FALSE(oversized.feed(
      std::span<const char>(too_large.data(), too_large.size()), parsed));
  EXPECT_FALSE(oversized.error().empty());
}

TEST(Resp3Config, AllowsLoopbackAndRejectsRemotePlaintext) {
  nlohmann::json loopback = {
      {"protocols", {{"resp3", {{"enabled", true}, {"host", "127.0.0.1"}}}}}};
  const auto local =
      themis::server::resolveResp3ListenSettings(std::optional(loopback));
  ASSERT_TRUE(local.ok) << local.error;

  nlohmann::json remote = {
      {"protocols", {{"resp3", {{"enabled", true}, {"host", "0.0.0.0"}}}}}};
  const auto rejected =
      themis::server::resolveResp3ListenSettings(std::optional(remote));
  EXPECT_FALSE(rejected.ok);
  EXPECT_NE(rejected.error.find("loopback"), std::string::npos);
}

TEST(Resp3Registry, RejectsDuplicatesAndArityAndFreezesExactSet) {
  api::RespEndpointRegistry registry;
  auto auth = makeAuth("registry-token");
  ASSERT_FALSE(api::registerRespBuiltinEndpoints(registry, auth));
  EXPECT_TRUE(registry.add(api::RespEndpoint{
      "duplicate",
      "ping",
      1,
      1,
      "PING",
      {},
      false,
      [](const api::RespCommandInvocation &) { return api::respNull(); }}));
  ASSERT_FALSE(registry.add(api::RespEndpoint{
      "test", "GET", 3, 3, "GET collection key", "data:read", true,
      [](const api::RespCommandInvocation &) { return api::respNull(); }}));
  std::string error;
  auto snapshot = registry.freeze(error);
  ASSERT_TRUE(snapshot) << error;
  EXPECT_EQ(snapshot->commands().size(), 5U);
  EXPECT_TRUE(registry.add(api::RespEndpoint{
      "late", "PUT", 3, 3, "PUT", "data:write", true,
      [](const api::RespCommandInvocation &) { return api::respNull(); }}));

  EXPECT_EQ(snapshot->find("HELLO")
                ->handler({"HELLO", {"2"}, std::nullopt, 1024})
                .kind,
            api::RespCommandResult::Kind::Error);
  EXPECT_EQ(snapshot->find("HELLO")
                ->handler({"HELLO", {"3"}, std::nullopt, 1024})
                .kind,
            api::RespCommandResult::Kind::Hello);
  EXPECT_EQ(snapshot->find("AUTH")
                ->handler({"AUTH", {"wrong"}, std::nullopt, 1024})
                .kind,
            api::RespCommandResult::Kind::Error);
  const auto accepted = snapshot->find("AUTH")->handler(
      {"AUTH", {"default", "registry-token"}, std::nullopt, 1024});
  ASSERT_TRUE(accepted.authenticated);
  EXPECT_EQ(accepted.authenticated->tenant_id, "resp3-test-tenant");
  EXPECT_EQ(
      snapshot->find("AUTH")
          ->handler(
              {"AUTH", {"selected-user", "registry-token"}, std::nullopt, 1024})
          .kind,
      api::RespCommandResult::Kind::Error);
}

class Resp3ServiceTest : public ::testing::Test {
protected:
  void SetUp() override {
    const auto suffix = std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count());
    tenant_ = "resp3-service-" + suffix;
    path_ = std::filesystem::temp_directory_path() / ("themis-" + tenant_);
    ASSERT_TRUE(std::filesystem::create_directories(path_));
    themis::TenantConfig tenant;
    tenant.tenant_id = tenant_;
    tenant.display_name = tenant_;
    ASSERT_EQ(themis::TenantManager::instance().createTenant(tenant),
              themis::TenantManager::CreateResult::Success);

    auth_ = makeAuth("resp3-service-token", tenant_);
    authorization_ = auth_->authorize("resp3-service-token", "data:read");
    ASSERT_TRUE(authorization_.authorized);

    themis::RocksDBWrapper::Config config;
    config.db_path = (path_ / "db").string();
    db_ = std::make_shared<themis::RocksDBWrapper>(config);
    ASSERT_TRUE(db_->open());
    secondary_ = std::make_shared<themis::SecondaryIndexManager>(*db_);
    graph_ = std::make_shared<themis::GraphIndexManager>(*db_);
    vector_ = std::make_shared<themis::VectorIndexManager>(*db_);
    transactions_ = std::make_shared<themis::TransactionManager>(
        *db_, *secondary_, *graph_, *vector_);
    operations_ = std::make_shared<TenantEntityOperationService>(
        transactions_, auth_, &policies_, &themis::TenantManager::instance());

    const auto resource =
        themis::PolicyEngine::canonicalTenantCollectionResource(tenant_,
                                                                "people");
    ASSERT_TRUE(resource);
    themis::PolicyEngine::Policy policy;
    policy.id = "resp3-policy";
    policy.name = policy.id;
    policy.subjects = {"resp3-user"};
    policy.actions = {"read", "write"};
    policy.resources = {*resource};
    policies_.setPolicies({std::move(policy)});
    identity_ = {authorization_.user_id, authorization_.tenant_id,
                 authorization_.credential_revision_handle};
    ASSERT_TRUE(
        operations_->put(identity_, "people", "one", R"({"name":"Ada"})").ok());
  }

  void TearDown() override {
    operations_.reset();
    transactions_.reset();
    vector_.reset();
    graph_.reset();
    secondary_.reset();
    if (db_) {
      (void)db_->close();
    }
    db_.reset();
    (void)themis::TenantManager::instance().deleteTenant(tenant_);
    std::error_code ignored;
    std::filesystem::remove_all(path_, ignored);
  }

  std::filesystem::path path_;
  std::string tenant_;
  std::shared_ptr<themis::AuthMiddleware> auth_;
  themis::AuthMiddleware::AuthResult authorization_;
  std::shared_ptr<themis::RocksDBWrapper> db_;
  std::shared_ptr<themis::SecondaryIndexManager> secondary_;
  std::shared_ptr<themis::GraphIndexManager> graph_;
  std::shared_ptr<themis::VectorIndexManager> vector_;
  std::shared_ptr<themis::TransactionManager> transactions_;
  themis::PolicyEngine policies_;
  std::shared_ptr<TenantEntityOperationService> operations_;
  TenantEntityOperationService::Identity identity_;
};

TEST_F(Resp3ServiceTest, RealNetworkAuthorizedGetMissingAndDenied) {
  api::RespEndpointRegistry registry;
  auto snapshot = makeSnapshot(auth_, registry, operations_);
  net::RespServer::Config config;
  config.port = 0;
  config.operation_timeout = 5s;
  config.idle_timeout = 5s;
  config.read_timeout = 5s;
  auto server = std::make_shared<net::RespServer>(config, snapshot, auth_);
  server->start();

  boost::asio::io_context io;
  boost::asio::ip::tcp::socket socket(io);
  socket.connect(
      {boost::asio::ip::make_address("127.0.0.1"), server->boundPort()});
  ReplyReader reader(socket);
  boost::asio::write(
      socket, boost::asio::buffer(command({"HELLO", "3"}) + command({"PING"}) +
                                  command({"AUTH", "resp3-service-token"}) +
                                  command({"GET", "people", "one"}) +
                                  command({"GET", "people", "missing"}) +
                                  command({"GET", "secrets", "one"}) +
                                  command({"QUIT"})));
  EXPECT_EQ(reader.line(), "%7");
  EXPECT_EQ(reader.line(), "+server");
  EXPECT_EQ(reader.line(), "+themisdb");
  EXPECT_EQ(reader.line(), "+version");
  EXPECT_EQ(reader.bulkOrLine().substr(0, 1), "$");
  EXPECT_EQ(reader.line(), "+proto");
  EXPECT_EQ(reader.line(), ":3");
  EXPECT_EQ(reader.line(), "+id");
  EXPECT_EQ(reader.line(), ":0");
  EXPECT_EQ(reader.line(), "+mode");
  EXPECT_EQ(reader.line(), "+standalone");
  EXPECT_EQ(reader.line(), "+role");
  EXPECT_EQ(reader.line(), "+primary");
  EXPECT_EQ(reader.line(), "+modules");
  EXPECT_EQ(reader.line(), "*0");
  EXPECT_EQ(reader.line(), "+PONG");
  EXPECT_EQ(reader.line(), "+OK");
  EXPECT_EQ(reader.bulkOrLine(), std::string("$") + R"({"name":"Ada"})");
  EXPECT_EQ(reader.line(), "_");
  EXPECT_EQ(reader.line().rfind("-NOPERM ", 0), 0U);
  EXPECT_EQ(reader.line(), "+OK");
  EXPECT_EQ(server->metrics().auth_failures, 0U);

  server->stop();
  EXPECT_FALSE(server->isRunning());
}

TEST(Resp3Listener, DenialSkipsHandlerBackpressureAndStopsActiveSession) {
  auto auth = makeAuth("listener-token");
  api::RespEndpointRegistry registry;
  ASSERT_FALSE(api::registerRespBuiltinEndpoints(registry, auth));
  std::atomic<int> calls{0};
  ASSERT_FALSE(registry.add(
      api::RespEndpoint{"test", "GET", 3, 3, "GET collection key", "data:read",
                        true, [&](const api::RespCommandInvocation &) {
                          ++calls;
                          std::this_thread::sleep_for(150ms);
                          return api::respBulk(std::string(2048, 'x'));
                        }}));
  std::string error;
  auto snapshot = registry.freeze(error);
  ASSERT_TRUE(snapshot) << error;

  net::RespServer::Config config;
  config.port = 0;
  config.max_write_queue_bytes = 1024;
  config.operation_timeout = 2s;
  auto server = std::make_shared<net::RespServer>(config, snapshot, auth);
  server->start();
  boost::asio::io_context io;
  boost::asio::ip::tcp::socket socket(io);
  socket.connect(
      {boost::asio::ip::make_address("127.0.0.1"), server->boundPort()});
  ReplyReader reader(socket);
  boost::asio::write(socket,
                     boost::asio::buffer(command({"GET", "people", "one"})));
  EXPECT_TRUE(reader.line().starts_with("-NOAUTH "));
  EXPECT_EQ(calls.load(), 0);
  boost::asio::write(socket, boost::asio::buffer(command({"GET", "people"})));
  EXPECT_TRUE(reader.line().starts_with("-WRONGARG "));
  EXPECT_EQ(calls.load(), 0);

  const auto begin = std::chrono::steady_clock::now();
  boost::asio::write(socket,
                     boost::asio::buffer(command({"AUTH", "listener-token"}) +
                                         command({"GET", "people", "one"})));
  EXPECT_EQ(reader.line(), "+OK");
  std::this_thread::sleep_for(300ms);
  EXPECT_GE(server->metrics().slow_reader_disconnects, 1U);
  server->stop();
  EXPECT_LT(std::chrono::steady_clock::now() - begin, 2s);
  EXPECT_EQ(calls.load(), 1);

  net::RespServer::Config shutdown_config;
  shutdown_config.port = 0;
  shutdown_config.max_write_queue_bytes = 4096;
  shutdown_config.operation_timeout = 2s;
  auto shutdown_server =
      std::make_shared<net::RespServer>(shutdown_config, snapshot, auth);
  shutdown_server->start();
  boost::asio::io_context shutdown_io;
  boost::asio::ip::tcp::socket shutdown_socket(shutdown_io);
  shutdown_socket.connect({boost::asio::ip::make_address("127.0.0.1"),
                           shutdown_server->boundPort()});
  ReplyReader shutdown_reader(shutdown_socket);
  boost::asio::write(shutdown_socket,
                     boost::asio::buffer(command({"AUTH", "listener-token"}) +
                                         command({"GET", "people", "two"})));
  EXPECT_EQ(shutdown_reader.line(), "+OK");
  std::this_thread::sleep_for(30ms);
  shutdown_server->stop();
  EXPECT_EQ(calls.load(), 2);
}

TEST(Resp3Listener, CredentialRevocationPreventsProviderInvocation) {
  auto auth = makeAuth("revoked-listener-token");
  api::RespEndpointRegistry registry;
  ASSERT_FALSE(api::registerRespBuiltinEndpoints(registry, auth));
  std::atomic<int> calls{0};
  ASSERT_FALSE(registry.add(
      api::RespEndpoint{"test", "GET", 3, 3, "GET collection key", "data:read",
                        true, [&](const api::RespCommandInvocation &) {
                          ++calls;
                          return api::respBulk("{}");
                        }}));
  std::string error;
  auto snapshot = registry.freeze(error);
  ASSERT_TRUE(snapshot) << error;

  net::RespServer::Config config;
  config.port = 0;
  config.operation_timeout = 2s;
  auto server = std::make_shared<net::RespServer>(config, snapshot, auth);
  server->start();

  boost::asio::io_context io;
  boost::asio::ip::tcp::socket socket(io);
  socket.connect(
      {boost::asio::ip::make_address("127.0.0.1"), server->boundPort()});
  ReplyReader reader(socket);
  boost::asio::write(
      socket, boost::asio::buffer(command({"AUTH", "revoked-listener-token"})));
  EXPECT_EQ(reader.line(), "+OK");

  auth->removeToken("revoked-listener-token");
  boost::asio::write(socket,
                     boost::asio::buffer(command({"GET", "people", "one"})));
  EXPECT_TRUE(reader.line().starts_with("-NOPERM "));
  EXPECT_EQ(calls.load(), 0);
  server->stop();
}

#else

TEST(Resp3FeatureGate, CompileTimeOptIn) { SUCCEED(); }

#endif
