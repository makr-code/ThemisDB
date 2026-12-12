#include "server/http_server.h"
#include "server/auth_middleware.h"
#include "server/policy_engine.h"
#include "storage/rocksdb_wrapper.h"
#include "index/secondary_index.h"
#include "index/graph_index.h"
#include "index/vector_index.h"
#include "transaction/transaction_manager.h"
#include "tensor/tensor_index_manager.h"

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

// This definition is confined to this standalone test executable. The friend
// declaration is already present on origin/develop; no production hook is added.
namespace themis::server {
struct ServerAuthorizationTestAccess {
    static uint16_t boundPort(const HttpServer& server) {
        return server.acceptor_.local_endpoint().port();
    }
};
} // namespace themis::server

namespace {
namespace net = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
using tcp = net::ip::tcp;
using json = nlohmann::json;

class ScopedEnvironment {
public:
    ScopedEnvironment(std::string name, std::string value) : name_(std::move(name)) {
        if (const char* old = std::getenv(name_.c_str())) old_ = old;
        set(value);
    }
    ~ScopedEnvironment() {
#ifdef _WIN32
        _putenv_s(name_.c_str(), old_ ? old_->c_str() : "");
#else
        if (old_) setenv(name_.c_str(), old_->c_str(), 1);
        else unsetenv(name_.c_str());
#endif
    }
private:
    void set(const std::string& value) {
#ifdef _WIN32
        if (_putenv_s(name_.c_str(), value.c_str()) != 0)
#else
        if (setenv(name_.c_str(), value.c_str(), 1) != 0)
#endif
            throw std::runtime_error("cannot set test environment");
    }
    std::string name_;
    std::optional<std::string> old_;
};

class TensorHttpE2e : public ::testing::TestWithParam<size_t> {
protected:
    void SetUp() override {
        original_cwd_ = std::filesystem::current_path();
        static std::atomic<uint64_t> next{0};
        for (;;) {
            const auto candidate = std::filesystem::temp_directory_path() /
                ("themis_tensor_http_e2e_" +
                 std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
                 "_" + std::to_string(next.fetch_add(1)));
            std::error_code ec;
            if (std::filesystem::create_directory(candidate, ec)) {
                root_ = candidate;
                break;
            }
            if (ec) throw std::filesystem::filesystem_error("create test directory", candidate, ec);
        }
        std::filesystem::current_path(root_);
        environment_.push_back(std::make_unique<ScopedEnvironment>(
            "THEMIS_PROVENANCE_DB_PATH", (root_ / "provenance").string()));
        environment_.push_back(std::make_unique<ScopedEnvironment>(
            "THEMIS_POLICIES_PATH", (root_ / "policies.json").string()));
        {
            std::ofstream out(root_ / "policies.json");
            out << "[]";
            ASSERT_TRUE(out.good());
        }
        ASSERT_NO_FATAL_FAILURE(openStorage());
        ASSERT_NO_FATAL_FAILURE(startServer());
    }

    void TearDown() override {
        stopServer();
        manager_.reset();
        closeStorage();
        environment_.clear();
        std::error_code ec;
        if (!original_cwd_.empty()) std::filesystem::current_path(original_cwd_, ec);
        if (ec) {
            ADD_FAILURE() << "restore working directory: " << ec.message();
            return;
        }
        if (!root_.empty()) {
            std::filesystem::remove_all(root_, ec);
            if (ec) ADD_FAILURE() << "remove test directory: " << ec.message();
        }
    }

    void openStorage() {
        themis::RocksDBWrapper::Config config;
        config.db_path = (root_ / "db").string();
        config.memtable_size_mb = 16;
        config.block_cache_size_mb = 16;
        storage_ = std::make_shared<themis::RocksDBWrapper>(config);
        ASSERT_TRUE(storage_->open());
        secondary_ = std::make_shared<themis::SecondaryIndexManager>(*storage_);
        graph_ = std::make_shared<themis::GraphIndexManager>(*storage_);
        vector_ = std::make_shared<themis::VectorIndexManager>(*storage_);
        transactions_ = std::make_shared<themis::TransactionManager>(
            *storage_, *secondary_, *graph_, *vector_);
    }

    void closeStorage() {
        transactions_.reset();
        vector_.reset();
        graph_.reset();
        secondary_.reset();
        if (storage_) storage_->close();
        storage_.reset();
    }

    void startServer() {
        manager_ = themis::tensor::TensorIndexManager::create(storage_);
        manager_->setDataDir((root_ / "indexes").string());
        ASSERT_NE(manager_->createIndex("tenant-alpha", "tensor_api", "embedding",
                                        GetParam()), nullptr);

        themis::server::HttpServer::Config config;
        config.host = "127.0.0.1";
        config.port = 0;
        config.num_threads = 2;
        config.entity_tenant_id = "tenant-alpha";
        config.health_error_service_enabled = false;
        server_ = std::make_unique<themis::server::HttpServer>(
            config, storage_, secondary_, graph_, vector_, transactions_);
        auto auth = server_->getAuthMiddleware();
        ASSERT_NE(auth, nullptr);
        auth->clearTokens();
        auth->addToken({"writer-token", "writer", "tenant-alpha", {"data:read", "data:write"}});
        auth->addToken({"other-token", "other", "tenant-beta", {"data:read"}});
        auth->addToken({"denied-token", "denied", "tenant-alpha", {"data:read"}});
        auth->enableApiKeyAuth();
        ASSERT_TRUE(auth->authorize("denied-token", "data:read").authorized);
        themis::PolicyEngine::Policy policy;
        policy.id = "tensor-test";
        policy.name = policy.id;
        policy.subjects = {"writer", "other"};
        policy.actions = {"data.read", "data.write"};
        policy.resources = {"collection:tensor_api"};
        ASSERT_NE(server_->getPolicyEngine(), nullptr);
        server_->getPolicyEngine()->setPolicies({policy});
        server_->setTensorIndexManager(manager_);
        server_->start();
        port_ = themis::server::ServerAuthorizationTestAccess::boundPort(*server_);
        ASSERT_NE(port_, 0);
    }

    void stopServer() {
        if (server_) {
            server_->stop(themis::server::HttpServer::StorageShutdownPolicy::DeferToHost);
            server_.reset();
        }
        port_ = 0;
    }

    void restart() {
        stopServer();
        ASSERT_EQ(manager_->flushAll(), 1u);
        manager_.reset();
        closeStorage();
        ASSERT_NO_FATAL_FAILURE(openStorage());
        ASSERT_NO_FATAL_FAILURE(startServer());
    }

    json vector(size_t dimension) const {
        json result = json::array();
        for (size_t i = 0; i < dimension; ++i) result.push_back(static_cast<float>((i % 31) + 1));
        return result;
    }

    json request(size_t dimension) const {
        return {{"collection", "tensor_api"}, {"field", "embedding"},
                {"vector", vector(dimension)}};
    }

    http::response<http::string_body> post(const std::string& target,
                                            const json& body,
                                            const std::string& token = "writer-token") {
        net::io_context ioc;
        beast::tcp_stream stream(ioc);
        stream.expires_after(std::chrono::seconds(15));
        stream.connect(tcp::endpoint(net::ip::make_address("127.0.0.1"), port_));
        http::request<http::string_body> req{http::verb::post, target, 11};
        req.set(http::field::host, "127.0.0.1");
        req.set(http::field::content_type, "application/json");
        req.set(http::field::authorization, "Bearer " + token);
        req.set(http::field::connection, "close");
        req.body() = body.dump();
        req.prepare_payload();
        http::write(stream, req);
        beast::flat_buffer buffer;
        http::response<http::string_body> response;
        http::read(stream, buffer, response);
        beast::error_code ec;
        stream.socket().shutdown(tcp::socket::shutdown_both, ec);
        return response;
    }

private:
    std::filesystem::path original_cwd_;
    std::filesystem::path root_;
    std::vector<std::unique_ptr<ScopedEnvironment>> environment_;
    uint16_t port_ = 0;
    std::shared_ptr<themis::RocksDBWrapper> storage_;
    std::shared_ptr<themis::SecondaryIndexManager> secondary_;
    std::shared_ptr<themis::GraphIndexManager> graph_;
    std::shared_ptr<themis::VectorIndexManager> vector_;
    std::shared_ptr<themis::TransactionManager> transactions_;
    std::shared_ptr<themis::tensor::TensorIndexManager> manager_;
    std::unique_ptr<themis::server::HttpServer> server_;
};

TEST_P(TensorHttpE2e, AddSearchAndPopulatedReopen) {
    auto add = request(GetParam());
    add["id"] = 42;
    const auto write = post("/api/v1/tensor/index/add", add);
    ASSERT_EQ(write.result(), http::status::created) << write.body();
    const auto before = post("/api/v1/tensor/index/search", request(GetParam()));
    ASSERT_EQ(before.result(), http::status::ok) << before.body();
    EXPECT_EQ(json::parse(before.body()).at("results").at(0).at("id"), 42);
    ASSERT_NO_FATAL_FAILURE(restart());
    const auto after = post("/api/v1/tensor/index/search", request(GetParam()));
    ASSERT_EQ(after.result(), http::status::ok) << after.body();
    EXPECT_EQ(json::parse(after.body()).at("results").at(0).at("id"), 42);
}

TEST_P(TensorHttpE2e, EmptyReopenAndDimensionValidation) {
    ASSERT_NO_FATAL_FAILURE(restart());
    auto wrong = request(GetParam() - 1);
    wrong["id"] = 41;
    const auto bad_add = post("/api/v1/tensor/index/add", wrong);
    EXPECT_EQ(bad_add.result(), http::status::bad_request) << bad_add.body();
    const auto bad_search = post("/api/v1/tensor/index/search", request(GetParam() - 1));
    EXPECT_EQ(bad_search.result(), http::status::bad_request) << bad_search.body();
    auto add = request(GetParam());
    add["id"] = 42;
    const auto write = post("/api/v1/tensor/index/add", add);
    ASSERT_EQ(write.result(), http::status::created) << write.body();
    const auto search = post("/api/v1/tensor/index/search", request(GetParam()));
    ASSERT_EQ(search.result(), http::status::ok) << search.body();
    EXPECT_EQ(json::parse(search.body()).at("results").at(0).at("id"), 42);
}

TEST_P(TensorHttpE2e, TenantAndIndependentPolicyDenial) {
    auto add = request(GetParam());
    add["id"] = 42;
    const auto write = post("/api/v1/tensor/index/add", add);
    ASSERT_EQ(write.result(), http::status::created) << write.body();
    const auto allowed = post("/api/v1/tensor/index/search", request(GetParam()));
    ASSERT_EQ(allowed.result(), http::status::ok) << allowed.body();
    const auto tenant = post("/api/v1/tensor/index/search", request(GetParam()), "other-token");
    EXPECT_EQ(tenant.result(), http::status::forbidden) << tenant.body();
    EXPECT_NE(tenant.body().find("Authenticated tenant does not match"), std::string::npos);
    const auto policy = post("/api/v1/tensor/index/search", request(GetParam()), "denied-token");
    EXPECT_EQ(policy.result(), http::status::forbidden) << policy.body();
    EXPECT_EQ(json::parse(policy.body()).value("error", ""), "policy_denied");
}

INSTANTIATE_TEST_SUITE_P(Routes, TensorHttpE2e, ::testing::Values(size_t{128}, size_t{4096}));
} // namespace
