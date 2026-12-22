/**
 * @file test_group_protected_read_authorization.cpp
 * @brief Focused authorization regressions for group-protected decrypted reads.
 */

#include <gtest/gtest.h>

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <nlohmann/json.hpp>

#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "auth/api_key_authenticator.h"
#include "security/pki_key_provider.h"
#include "server/auth_middleware.h"
#include "server/http_server.h"
#include "server/policy_engine.h"
#include "server/query_api_handler.h"
#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/transaction_manager.h"
#include "utils/hkdf_helper.h"

#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {

namespace beast = boost::beast;
namespace http = beast::http;
namespace net = boost::asio;
using tcp = net::ip::tcp;

struct GroupReadCase {
    std::string name;
    std::vector<std::string> principal_groups;
    std::string persisted_group;
    std::vector<std::string> allowed_groups;
    bool provision_group_key{true};
    http::status expected;
};

class GroupProtectedReadAuthorizationTest
    : public ::testing::TestWithParam<GroupReadCase> {
protected:
    void SetUp() override {
        const auto suffix =
            std::chrono::steady_clock::now().time_since_epoch().count();
        db_path_ = std::filesystem::temp_directory_path() /
                   ("themis-group-read-" + std::to_string(suffix));
        std::filesystem::create_directories(db_path_);

        themis::RocksDBWrapper::Config config;
        config.db_path = db_path_.string();
        db_ = std::make_shared<themis::RocksDBWrapper>(config);
        ASSERT_TRUE(db_->open());

        secondary_index_ =
            std::make_shared<themis::SecondaryIndexManager>(*db_);
        graph_index_ = std::make_shared<themis::GraphIndexManager>(*db_);
        vector_index_ = std::make_shared<themis::VectorIndexManager>(*db_);
        transaction_manager_ =
            std::make_shared<themis::TransactionManager>(
                *db_, *secondary_index_, *graph_index_, *vector_index_);

        const auto& test_case = GetParam();
        port_ = 18000 + static_cast<uint16_t>(suffix % 1000);
        themis::server::HttpServer::Config server_config;
        server_config.host = "127.0.0.1";
        server_config.port = port_;
        server_config.num_threads = 2;
        server_config.entity_tenant_id = "tenant-a";
        server_ = std::make_unique<themis::server::HttpServer>(
            server_config, db_, secondary_index_, graph_index_, vector_index_,
            transaction_manager_);

        auth_ = server_->getAuthMiddleware();
        themis::AuthMiddleware::ApiKeyConfig api_key_config;
        api_key_config.check_expiry = false;
        auth_->enableApiKeyAuth(api_key_config);
        auto credential = themis::auth::ApiKeyAuthenticator::createCredential(
            "sk_group", "secret-group", "reader", {"data:read"},
            test_case.principal_groups, "tenant-a");
        auth_->addApiKeyCredential(std::move(credential));

        policy_engine_ = server_->getPolicyEngine();
        ASSERT_NE(policy_engine_, nullptr);
        themis::PolicyEngine::Policy policy;
        policy.id = "group-read-policy";
        policy.subjects = {"reader"};
        policy.actions = {"read"};
        policy.resources = {"collection:records"};
        policy.effect_allow = true;
        policy_engine_->setPolicies({policy});

        key_provider_ =
            std::dynamic_pointer_cast<themis::security::PKIKeyProvider>(
                server_->getKeyProvider());
        ASSERT_NE(key_provider_, nullptr);
        field_encryption_ =
            std::make_shared<themis::FieldEncryption>(key_provider_);

        if (test_case.provision_group_key && !test_case.persisted_group.empty()) {
            (void)key_provider_->getGroupDEK(test_case.persisted_group);
        }
        storeProtectedEntity();
        server_->start();
        std::this_thread::sleep_for(std::chrono::milliseconds{50});
    }

    void TearDown() override {
        if (server_) {
            server_->stop();
        }
        server_.reset();
        transaction_manager_.reset();
        vector_index_.reset();
        graph_index_.reset();
        secondary_index_.reset();
        field_encryption_.reset();
        key_provider_.reset();
        auth_.reset();
        db_.reset();
        std::error_code error;
        std::filesystem::remove_all(db_path_, error);
    }

    void storeProtectedEntity() {
        const auto& test_case = GetParam();
        nlohmann::json encryption = {
            {"enabled", true},
            {"fields", nlohmann::json::array({"secret"})},
            {"context_type", "group"},
            {"allowed_groups", test_case.allowed_groups},
        };
        nlohmann::json schema = {
            {"collections",
             {{"records", {{"encryption", encryption}}}}},
        };
        const auto schema_bytes = schema.dump();
        ASSERT_TRUE(db_->put(
            "config:encryption_schema",
            std::vector<uint8_t>(schema_bytes.begin(), schema_bytes.end())));

        themis::BaseEntity entity("protected-1");
        entity.setField("category", "known");
        entity.setField("secret_enc", true);

        if (!test_case.persisted_group.empty()) {
            const auto group_dek =
                key_provider_->getExistingGroupDEK(
                    test_case.persisted_group);
            std::vector<uint8_t> field_key;
            if (group_dek) {
                field_key = themis::utils::HKDFHelper::derive(
                    *group_dek, {}, "field:secret", 32);
            } else {
                field_key.assign(32, 0x5a);
            }
            const auto encrypted = field_encryption_->encryptWithKey(
                "classified", "group:secret", 1, field_key);
            entity.setField("secret_encrypted", encrypted.toJson().dump());
            entity.setField("secret_group", test_case.persisted_group);
        }

        ASSERT_TRUE(
            secondary_index_->createIndex("records", "category").ok);
        const auto put = secondary_index_->put("records", entity);
        ASSERT_TRUE(put.ok) << put.message;
        const auto stored_json = entity.toJson();
        ASSERT_TRUE(db_->put(
            themis::KeySchema::makeRelationalKey("records", "protected-1"),
            std::vector<uint8_t>(stored_json.begin(), stored_json.end())));
    }

    http::response<http::string_body> entityGet() {
        net::io_context context;
        tcp::socket socket(context);
        tcp::resolver resolver(context);
        auto const endpoints =
            resolver.resolve("127.0.0.1", std::to_string(port_));
        net::connect(socket, endpoints);

        http::request<http::string_body> request{
            http::verb::get,
            "/entities/records:protected-1?decrypt=true",
            11};
        request.set(
            http::field::authorization,
            "Bearer sk_group.secret-group");
        request.set(http::field::host, "127.0.0.1");
        request.prepare_payload();
        http::write(socket, request);

        beast::flat_buffer buffer;
        http::response<http::string_body> response;
        http::read(socket, buffer, response);
        beast::error_code error;
        socket.shutdown(tcp::socket::shutdown_both, error);
        return response;
    }

    http::response<http::string_body> queryGet() {
        themis::server::QueryApiHandler handler(
            db_, secondary_index_, graph_index_, field_encryption_,
            key_provider_, nullptr, nullptr, nullptr, auth_, false, false,
            0, 0, 0, "tenant-a", false, policy_engine_);

        http::request<http::string_body> request{
            http::verb::post, "/query?decrypt=true", 11};
        request.set(
            http::field::authorization,
            "Bearer sk_group.secret-group");
        request.body() = nlohmann::json{
            {"table", "records"},
            {"decrypt", true},
            {"predicates",
             nlohmann::json::array(
                 {{{"column", "category"}, {"value", "known"}}})},
            {"return", "entities"},
        }.dump();
        request.prepare_payload();
        return handler.handleQuery(request);
    }

    std::filesystem::path db_path_;
    uint16_t port_{};
    std::shared_ptr<themis::RocksDBWrapper> db_;
    std::shared_ptr<themis::SecondaryIndexManager> secondary_index_;
    std::shared_ptr<themis::GraphIndexManager> graph_index_;
    std::shared_ptr<themis::VectorIndexManager> vector_index_;
    std::shared_ptr<themis::TransactionManager> transaction_manager_;
    std::shared_ptr<themis::security::PKIKeyProvider> key_provider_;
    std::shared_ptr<themis::FieldEncryption> field_encryption_;
    std::shared_ptr<themis::AuthMiddleware> auth_;
    themis::PolicyEngine* policy_engine_{nullptr};
    std::unique_ptr<themis::server::HttpServer> server_;
};

TEST_P(GroupProtectedReadAuthorizationTest, EntityReadEnforcesGroupAuthorization) {
    const auto response = entityGet();
    EXPECT_EQ(response.result(), GetParam().expected) << response.body();
    if (GetParam().expected == http::status::ok) {
        const auto body = nlohmann::json::parse(response.body());
        EXPECT_EQ(body.at("entity").at("secret"), "classified");
    } else {
        EXPECT_EQ(response.body().find("classified"), std::string::npos);
    }
}

TEST_P(GroupProtectedReadAuthorizationTest, QueryResultsEnforceGroupAuthorization) {
    const auto response = queryGet();
    EXPECT_EQ(response.result(), GetParam().expected) << response.body();
    if (GetParam().expected == http::status::ok) {
        const auto body = nlohmann::json::parse(response.body());
        ASSERT_EQ(body.at("entities").size(), 1u);
        EXPECT_EQ(body.at("entities").at(0).at("secret"), "classified");
    } else {
        EXPECT_EQ(response.body().find("classified"), std::string::npos);
    }
}

INSTANTIATE_TEST_SUITE_P(
    GroupReadCases,
    GroupProtectedReadAuthorizationTest,
    ::testing::Values(
        GroupReadCase{"allowed", {"team-a"}, "team-a", {"team-a"}, true,
                      http::status::ok},
        GroupReadCase{"missing_principal_group", {}, "team-a", {"team-a"}, true,
                      http::status::forbidden},
        GroupReadCase{"wrong_group", {"team-b"}, "team-a", {"team-a"}, true,
                      http::status::forbidden},
        GroupReadCase{"schema_disallowed", {"team-b"}, "team-b", {"team-a"},
                      false, http::status::forbidden},
        GroupReadCase{"missing_persisted_group", {"team-a"}, {}, {"team-a"},
                      false, http::status::not_found},
        GroupReadCase{"missing_key", {"team-a"}, "team-a", {"team-a"}, false,
                      http::status::not_found}),
    [](const ::testing::TestParamInfo<GroupReadCase>& info) {
        return info.param.name;
    });

}  // namespace
