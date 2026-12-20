/**
 * @file test_postgres_wire_listener.cpp
 * @brief Focused socket tests for PostgreSQL listener and frontend framing.
 */

#include <gtest/gtest.h>

#ifdef THEMIS_ENABLE_POSTGRES_WIRE

#include "index/secondary_index.h"
#include "query/query_engine.h"
#include "server/postgres_session.h"
#include "server/postgres_wire_listener.h"
#include "server/server_activation_profile.h"
#include "server/server_listen_settings.h"
#include "storage/rocksdb_wrapper.h"

#include <boost/asio.hpp>

#include <array>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {

namespace asio = boost::asio;
using tcp = asio::ip::tcp;

void appendU16(std::vector<std::uint8_t>& bytes, std::uint16_t value) {
    bytes.push_back(static_cast<std::uint8_t>(value >> 8));
    bytes.push_back(static_cast<std::uint8_t>(value));
}

void appendU32(std::vector<std::uint8_t>& bytes, std::uint32_t value) {
    bytes.push_back(static_cast<std::uint8_t>(value >> 24));
    bytes.push_back(static_cast<std::uint8_t>(value >> 16));
    bytes.push_back(static_cast<std::uint8_t>(value >> 8));
    bytes.push_back(static_cast<std::uint8_t>(value));
}

std::vector<std::uint8_t> makeStartupMessage() {
    std::vector<std::uint8_t> payload;
    appendU32(payload, 196608);
    for (const auto& text : {"user", "bench", "database", "bench"}) {
        payload.insert(payload.end(), text, text + std::strlen(text));
        payload.push_back(0);
    }
    payload.push_back(0);

    std::vector<std::uint8_t> message;
    appendU32(message, static_cast<std::uint32_t>(payload.size() + 4));
    message.insert(message.end(), payload.begin(), payload.end());
    return message;
}

std::vector<std::uint8_t> frontendMessage(
    char type,
    std::vector<std::uint8_t> payload) {
    std::vector<std::uint8_t> message;
    message.push_back(static_cast<std::uint8_t>(type));
    appendU32(
        message,
        static_cast<std::uint32_t>(payload.size() + 4));
    message.insert(message.end(), payload.begin(), payload.end());
    return message;
}

std::vector<std::uint8_t> simpleQuery(const std::string& query) {
    std::vector<std::uint8_t> payload(query.begin(), query.end());
    payload.push_back(0);
    return frontendMessage('Q', std::move(payload));
}

struct BackendMessage {
    char type;
    std::vector<std::uint8_t> payload;
};

BackendMessage readBackendMessage(tcp::socket& socket) {
    std::vector<std::uint8_t> header(5);
    asio::read(socket, asio::buffer(header));
    const auto length =
        (static_cast<std::uint32_t>(header[1]) << 24) |
        (static_cast<std::uint32_t>(header[2]) << 16) |
        (static_cast<std::uint32_t>(header[3]) << 8) |
        static_cast<std::uint32_t>(header[4]);
    EXPECT_GE(length, 4U);
    BackendMessage message{
        static_cast<char>(header[0]),
        std::vector<std::uint8_t>(length - 4)};
    if (!message.payload.empty()) {
        asio::read(socket, asio::buffer(message.payload));
    }
    return message;
}

void waitForReady(tcp::socket& socket) {
    for (int attempt = 0; attempt < 32; ++attempt) {
        if (readBackendMessage(socket).type == 'Z') {
            return;
        }
    }
    FAIL() << "server did not emit ReadyForQuery";
}

bool waitForSessionCount(
    themis::server::PostgresWireListener& listener,
    std::size_t expected) {
    for (int attempt = 0; attempt < 100; ++attempt) {
        if (listener.activeSessionCount() == expected) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return false;
}

class PostgresWireListenerTest : public ::testing::Test {
protected:
    void SetUp() override {
        database_path_ =
            (std::filesystem::temp_directory_path() /
             ("themis-postgres-listener-" +
              std::to_string(
                  std::chrono::steady_clock::now()
                      .time_since_epoch()
                      .count())))
                .string();
        themis::RocksDBWrapper::Config database_config;
        database_config.db_path = database_path_;
        database_ =
            std::make_shared<themis::RocksDBWrapper>(database_config);
        ASSERT_TRUE(database_->open());
        secondary_index_ =
            std::make_shared<themis::SecondaryIndexManager>(*database_);
        query_engine_ =
            std::make_shared<themis::query::QueryEngine>(
                *database_, *secondary_index_);
    }

    void TearDown() override {
        if (listener_) {
            listener_->stop();
            listener_.reset();
        }
        query_engine_.reset();
        secondary_index_.reset();
        if (database_) {
            (void)database_->close();
            database_.reset();
        }
        std::error_code ignored;
        std::filesystem::remove_all(database_path_, ignored);
    }

    std::shared_ptr<themis::server::PostgresWireListener> startListener() {
        themis::server::PostgresWireListener::Config config;
        config.host = "127.0.0.1";
        config.port = 0;
        config.worker_threads = 1;
        config.allow_insecure_trust = true;
        listener_ =
            std::make_shared<themis::server::PostgresWireListener>(
                config, query_engine_);
        listener_->start();
        return listener_;
    }

    tcp::socket connectClient() {
        tcp::socket socket(client_context_);
        socket.connect(
            tcp::endpoint(
                asio::ip::make_address("127.0.0.1"),
                listener_->boundPort()));
        return socket;
    }

    asio::io_context client_context_;
    std::string database_path_;
    std::shared_ptr<themis::RocksDBWrapper> database_;
    std::shared_ptr<themis::SecondaryIndexManager> secondary_index_;
    std::shared_ptr<themis::query::QueryEngine> query_engine_;
    std::shared_ptr<themis::server::PostgresWireListener> listener_;
};

TEST(PostgresWireConfigurationTest, ListenerIsDisabledByDefault) {
    const auto disabled =
        themis::server::resolvePostgresListenSettings(
            {}, std::nullopt);
    ASSERT_TRUE(disabled.ok);
    EXPECT_FALSE(disabled.settings.enabled);
    EXPECT_EQ(disabled.settings.host, "127.0.0.1");
    EXPECT_EQ(disabled.settings.port, 5432);
}

TEST(PostgresWireConfigurationTest, EnabledAndInvalidBindSettingsAreExplicit) {
    const nlohmann::json enabled{
        {"protocols",
         {{"postgres_wire",
           {{"enabled", true},
            {"host", "127.0.0.1"},
            {"port", 6543},
            {"allow_insecure_trust", true}}}}}};
    const auto enabled_resolution =
        themis::server::resolvePostgresListenSettings({}, enabled);
    ASSERT_TRUE(enabled_resolution.ok);
    EXPECT_TRUE(enabled_resolution.settings.enabled);
    EXPECT_EQ(enabled_resolution.settings.port, 6543);

    const nlohmann::json invalid{
        {"protocols",
         {{"postgres_wire",
           {{"enabled", true},
            {"host", ""},
            {"port", 0},
            {"allow_insecure_trust", true}}}}}};
    const auto invalid_resolution =
        themis::server::resolvePostgresListenSettings({}, invalid);
    EXPECT_FALSE(invalid_resolution.ok);
    EXPECT_FALSE(invalid_resolution.error.empty());

    const nlohmann::json enabled_without_trust{
        {"protocols",
         {{"postgres_wire",
           {{"enabled", true},
            {"host", "127.0.0.1"},
            {"port", 6543}}}}}};
    const auto trust_required =
        themis::server::resolvePostgresListenSettings(
            {}, enabled_without_trust);
    EXPECT_FALSE(trust_required.ok);
    EXPECT_NE(
        trust_required.error.find("allow_insecure_trust"),
        std::string::npos);

    themis::server::ServerBuildCapabilities capabilities;
    capabilities.http_server = true;
    auto runtime_requests = themis::server::ServerRuntimeFeatureRequests{};
    runtime_requests.postgres_wire_enabled = true;
    const auto activation = themis::server::validateServerActivationProfile(
        themis::server::ServerActivationProfile::Standard,
        capabilities,
        runtime_requests,
        true);
    EXPECT_FALSE(activation.ok());
    ASSERT_FALSE(activation.errors.empty());
    EXPECT_NE(
        activation.errors.front().find("postgres_wire"),
        std::string::npos);
}

TEST_F(PostgresWireListenerTest, EnabledListenerStartsAndRejectsNullProvider) {
    EXPECT_THROW(
        themis::server::PostgresWireListener(
            themis::server::PostgresWireListener::Config{},
            nullptr),
        std::invalid_argument);
    EXPECT_THROW(
        themis::server::PostgresWireListener(
            themis::server::PostgresWireListener::Config{},
            query_engine_),
        std::invalid_argument);

    startListener();
    EXPECT_TRUE(listener_->isRunning());
    EXPECT_NE(listener_->boundPort(), 0);
}

TEST_F(PostgresWireListenerTest, BindFailureRejectsStartup) {
    asio::io_context occupied_context;
    tcp::acceptor occupied(occupied_context);
    occupied.open(tcp::v4());
    occupied.bind(tcp::endpoint(asio::ip::make_address("127.0.0.1"), 0));
    occupied.listen();
    const auto occupied_port = occupied.local_endpoint().port();

    themis::server::PostgresWireListener::Config config;
    config.host = "127.0.0.1";
    config.port = occupied_port;
    config.allow_insecure_trust = true;
    listener_ =
        std::make_shared<themis::server::PostgresWireListener>(
            config, query_engine_);
    EXPECT_THROW(listener_->start(), boost::system::system_error);
    EXPECT_FALSE(listener_->isRunning());
}

TEST_F(PostgresWireListenerTest, FragmentedStartupAndSimpleQueryAreFramed) {
    startListener();
    auto socket = connectClient();

    const auto startup = makeStartupMessage();
    asio::write(socket, asio::buffer(startup.data(), 3));
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    asio::write(
        socket,
        asio::buffer(startup.data() + 3, startup.size() - 3));
    waitForReady(socket);

    const auto query = simpleQuery("SELECT version()");
    asio::write(socket, asio::buffer(query.data(), 2));
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    asio::write(
        socket,
        asio::buffer(query.data() + 2, query.size() - 2));

    bool saw_row = false;
    bool saw_complete = false;
    for (int attempt = 0; attempt < 16; ++attempt) {
        const auto message = readBackendMessage(socket);
        saw_row = saw_row || message.type == 'D';
        saw_complete = saw_complete || message.type == 'C';
        if (message.type == 'Z') {
            break;
        }
    }
    EXPECT_TRUE(saw_row);
    EXPECT_TRUE(saw_complete);
}

TEST_F(PostgresWireListenerTest, CoalescedStartupSimpleAndExtendedMessagesAreFramed) {
    startListener();
    auto socket = connectClient();

    auto first_batch = makeStartupMessage();
    const auto first_query = simpleQuery("SELECT version()");
    first_batch.insert(
        first_batch.end(), first_query.begin(), first_query.end());
    asio::write(socket, asio::buffer(first_batch));

    int ready_count = 0;
    bool saw_simple_complete = false;
    for (int attempt = 0; attempt < 32; ++attempt) {
        const auto message = readBackendMessage(socket);
        saw_simple_complete =
            saw_simple_complete || message.type == 'C';
        if (message.type == 'Z') {
            ++ready_count;
            if (ready_count == 2) {
                break;
            }
        }
    }
    EXPECT_EQ(ready_count, 2);
    EXPECT_TRUE(saw_simple_complete);

    std::vector<std::uint8_t> parse_payload;
    parse_payload.push_back(0);
    parse_payload.insert(parse_payload.end(), {'S', 'E', 'L', 'E', 'C', 'T', ' ',
                                               'v', 'e', 'r', 's', 'i', 'o', 'n',
                                               '(', ')', 0});
    appendU16(parse_payload, 0);
    auto extended = frontendMessage('P', std::move(parse_payload));

    std::vector<std::uint8_t> bind_payload;
    bind_payload.push_back(0);
    bind_payload.push_back(0);
    appendU16(bind_payload, 0);
    appendU16(bind_payload, 0);
    appendU16(bind_payload, 0);
    const auto bind = frontendMessage('B', std::move(bind_payload));
    extended.insert(extended.end(), bind.begin(), bind.end());

    std::vector<std::uint8_t> execute_payload(1, 0);
    appendU32(execute_payload, 0);
    const auto execute = frontendMessage('E', std::move(execute_payload));
    extended.insert(extended.end(), execute.begin(), execute.end());
    const auto sync = frontendMessage('S', {});
    extended.insert(extended.end(), sync.begin(), sync.end());
    asio::write(socket, asio::buffer(extended));

    bool parse_complete = false;
    bool bind_complete = false;
    bool extended_ready = false;
    for (int attempt = 0; attempt < 32; ++attempt) {
        const auto message = readBackendMessage(socket);
        parse_complete = parse_complete || message.type == '1';
        bind_complete = bind_complete || message.type == '2';
        if (message.type == 'Z') {
            extended_ready = true;
            break;
        }
    }
    EXPECT_TRUE(parse_complete);
    EXPECT_TRUE(bind_complete);
    EXPECT_TRUE(extended_ready);
}

TEST_F(PostgresWireListenerTest, MalformedAndOversizedFramesAreRejected) {
    startListener();
    auto malformed_socket = connectClient();
    asio::write(malformed_socket, asio::buffer(makeStartupMessage()));
    waitForReady(malformed_socket);

    std::vector<std::uint8_t> malformed{static_cast<std::uint8_t>('Q')};
    appendU32(malformed, 3);
    asio::write(malformed_socket, asio::buffer(malformed));
    const auto malformed_error = readBackendMessage(malformed_socket);
    EXPECT_EQ(malformed_error.type, 'E');

    auto oversized_socket = connectClient();
    asio::write(oversized_socket, asio::buffer(makeStartupMessage()));
    waitForReady(oversized_socket);

    std::vector<std::uint8_t> oversized{static_cast<std::uint8_t>('Q')};
    appendU32(
        oversized,
        PostgresSession::kMaxFrontendMessageLength + 1);
    asio::write(oversized_socket, asio::buffer(oversized));
    const auto oversized_error = readBackendMessage(oversized_socket);
    EXPECT_EQ(oversized_error.type, 'E');
}

TEST_F(PostgresWireListenerTest, ExtendedErrorSkipsToSyncAndBinaryBindIsRejected) {
    startListener();
    auto socket = connectClient();
    asio::write(socket, asio::buffer(makeStartupMessage()));
    waitForReady(socket);

    std::vector<std::uint8_t> parse_payload(1, 0);
    parse_payload.insert(
        parse_payload.end(),
        {'S', 'E', 'L', 'E', 'C', 'T', ' ', 'v', 'e', 'r',
         's', 'i', 'o', 'n', '(', ')', 0});
    appendU16(parse_payload, 0);
    asio::write(
        socket, asio::buffer(frontendMessage('P', std::move(parse_payload))));

    std::vector<std::uint8_t> invalid_bind;
    invalid_bind.insert(invalid_bind.end(), {0, 0});
    appendU16(invalid_bind, 1);
    appendU16(invalid_bind, 1);
    appendU16(invalid_bind, 1);
    appendU32(invalid_bind, 4);
    invalid_bind.insert(invalid_bind.end(), {0, 0, 0, 1});
    appendU16(invalid_bind, 0);

    auto batch = frontendMessage('B', std::move(invalid_bind));
    const auto execute = [&] {
        std::vector<std::uint8_t> payload(1, 0);
        appendU32(payload, 0);
        return frontendMessage('E', std::move(payload));
    }();
    batch.insert(batch.end(), execute.begin(), execute.end());
    const auto sync = frontendMessage('S', {});
    batch.insert(batch.end(), sync.begin(), sync.end());
    asio::write(socket, asio::buffer(batch));

    bool saw_error = false;
    bool saw_bind_complete = false;
    bool saw_command_complete = false;
    bool saw_ready = false;
    for (int attempt = 0; attempt < 16; ++attempt) {
        const auto message = readBackendMessage(socket);
        saw_error = saw_error || message.type == 'E';
        saw_bind_complete = saw_bind_complete || message.type == '2';
        saw_command_complete = saw_command_complete || message.type == 'C';
        if (message.type == 'Z') {
            saw_ready = true;
            break;
        }
    }
    EXPECT_TRUE(saw_error);
    EXPECT_FALSE(saw_bind_complete);
    EXPECT_FALSE(saw_command_complete);
    EXPECT_TRUE(saw_ready);
}

TEST_F(PostgresWireListenerTest, ListenerCanRestartAfterStop) {
    startListener();
    auto socket = connectClient();
    ASSERT_TRUE(waitForSessionCount(*listener_, 1));
    listener_->stop();
    EXPECT_FALSE(listener_->isRunning());
    listener_->start();
    EXPECT_TRUE(listener_->isRunning());
    EXPECT_NE(listener_->boundPort(), 0);
    socket = connectClient();
    asio::write(socket, asio::buffer(makeStartupMessage()));
    waitForReady(socket);
    listener_->stop();
}

TEST_F(PostgresWireListenerTest, StopClosesSessionsAndClearsOwnership) {
    startListener();
    auto first = connectClient();
    auto second = connectClient();
    ASSERT_TRUE(waitForSessionCount(*listener_, 2));

    listener_->stop();
    EXPECT_FALSE(listener_->isRunning());
    EXPECT_EQ(listener_->activeSessionCount(), 0);

    boost::system::error_code first_error;
    std::array<char, 1> first_buffer{};
    first.read_some(asio::buffer(first_buffer), first_error);
    EXPECT_TRUE(first_error);
    boost::system::error_code second_error;
    std::array<char, 1> second_buffer{};
    second.read_some(asio::buffer(second_buffer), second_error);
    EXPECT_TRUE(second_error);
}

}  // namespace

#else

TEST(PostgresWireListenerTest, DisabledAtBuildTime) {
    GTEST_SKIP()
        << "Build with THEMIS_ENABLE_POSTGRES_WIRE=ON for listener socket tests.";
}

#endif  // THEMIS_ENABLE_POSTGRES_WIRE
