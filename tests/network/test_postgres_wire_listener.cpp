/**
 * @file test_postgres_wire_listener.cpp
 * @brief Focused socket tests for PostgreSQL listener and frontend framing.
 */

#include <gtest/gtest.h>

#ifdef THEMIS_ENABLE_POSTGRES_WIRE

#include "index/secondary_index.h"
#include "index/graph_index.h"
#include "index/vector_index.h"
#include "query/relational_sql_executor.h"
#include "query/sql_parser.h"
#include "server/postgres_session.h"
#include "server/postgres_wire_listener.h"
#include "server/server_activation_profile.h"
#include "server/server_listen_settings.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/transaction_manager.h"

#include <boost/asio.hpp>

#include <array>
#include <algorithm>
#include <bit>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <type_traits>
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

void appendU64(std::vector<std::uint8_t>& bytes, std::uint64_t value) {
    appendU32(
        bytes,
        static_cast<std::uint32_t>(value >> 32));
    appendU32(
        bytes,
        static_cast<std::uint32_t>(value));
}

template <typename T>
std::vector<std::uint8_t> binaryValue(T value) {
    if constexpr (std::is_same_v<T, float>) {
        std::vector<std::uint8_t> bytes;
        appendU32(bytes, std::bit_cast<std::uint32_t>(value));
        return bytes;
    } else if constexpr (std::is_same_v<T, double>) {
        std::vector<std::uint8_t> bytes;
        appendU64(bytes, std::bit_cast<std::uint64_t>(value));
        return bytes;
    } else {
        static_assert(sizeof(T) <= 8);
        const auto width = sizeof(T);
        std::uint64_t encoded = 0;
        std::memcpy(&encoded, &value, sizeof(value));
        std::vector<std::uint8_t> bytes;
        for (std::size_t index = width; index > 0; --index) {
            bytes.push_back(
                static_cast<std::uint8_t>(
                    (encoded >> ((index - 1) * 8)) & 0xFFU));
        }
        return bytes;
    }
}

std::vector<std::uint8_t> binaryNumeric(
    std::int16_t digit_count,
    std::int16_t weight,
    std::uint16_t sign,
    std::uint16_t scale,
    std::vector<std::uint16_t> digits) {
    std::vector<std::uint8_t> bytes;
    appendU16(bytes, static_cast<std::uint16_t>(digit_count));
    appendU16(bytes, static_cast<std::uint16_t>(weight));
    appendU16(bytes, sign);
    appendU16(bytes, scale);
    for (const auto digit : digits) {
        appendU16(bytes, digit);
    }
    return bytes;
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

std::vector<std::uint8_t> extendedSequence(
    const std::string& statement,
    const std::string& query,
    const std::vector<std::int32_t>& parameter_types,
    const std::vector<std::optional<std::string>>& parameter_values,
    const std::string& portal = "portal",
    std::int32_t max_rows = 0,
    bool describe_portal = false) {
    std::vector<std::uint8_t> parse_payload(
        statement.begin(), statement.end());
    parse_payload.push_back(0);
    parse_payload.insert(parse_payload.end(), query.begin(), query.end());
    parse_payload.push_back(0);
    appendU16(parse_payload, static_cast<std::uint16_t>(parameter_types.size()));
    for (const auto oid : parameter_types) {
        appendU32(
            parse_payload, static_cast<std::uint32_t>(oid));
    }
    auto frames = frontendMessage('P', std::move(parse_payload));

    std::vector<std::uint8_t> bind_payload(portal.begin(), portal.end());
    bind_payload.push_back(0);
    bind_payload.insert(
        bind_payload.end(), statement.begin(), statement.end());
    bind_payload.push_back(0);
    appendU16(bind_payload, 0);
    appendU16(
        bind_payload,
        static_cast<std::uint16_t>(parameter_values.size()));
    for (const auto& value : parameter_values) {
        if (!value) {
            appendU32(bind_payload, 0xFFFFFFFFU);
            continue;
        }
        appendU32(
            bind_payload,
            static_cast<std::uint32_t>(value->size()));
        bind_payload.insert(
            bind_payload.end(), value->begin(), value->end());
    }
    appendU16(bind_payload, 0);
    const auto bind = frontendMessage('B', std::move(bind_payload));
    frames.insert(frames.end(), bind.begin(), bind.end());

    if (describe_portal) {
        std::vector<std::uint8_t> describe_payload;
        describe_payload.push_back('P');
        describe_payload.insert(
            describe_payload.end(), portal.begin(), portal.end());
        describe_payload.push_back(0);
        const auto describe =
            frontendMessage('D', std::move(describe_payload));
        frames.insert(frames.end(), describe.begin(), describe.end());
    }

    std::vector<std::uint8_t> execute_payload(portal.begin(), portal.end());
    execute_payload.push_back(0);
    appendU32(
        execute_payload, static_cast<std::uint32_t>(max_rows));
    const auto execute = frontendMessage('E', std::move(execute_payload));
    frames.insert(frames.end(), execute.begin(), execute.end());

    const auto sync = frontendMessage('S', {});
    frames.insert(frames.end(), sync.begin(), sync.end());
    return frames;
}

std::vector<std::uint8_t> parseDescribeSequence(
    const std::string& statement,
    const std::string& query,
    const std::vector<std::int32_t>& parameter_types) {
    std::vector<std::uint8_t> parse_payload(
        statement.begin(), statement.end());
    parse_payload.push_back(0);
    parse_payload.insert(parse_payload.end(), query.begin(), query.end());
    parse_payload.push_back(0);
    appendU16(
        parse_payload,
        static_cast<std::uint16_t>(parameter_types.size()));
    for (const auto oid : parameter_types) {
        appendU32(
            parse_payload, static_cast<std::uint32_t>(oid));
    }
    auto frames = frontendMessage('P', std::move(parse_payload));

    std::vector<std::uint8_t> describe_payload{'S'};
    describe_payload.insert(
        describe_payload.end(), statement.begin(), statement.end());
    describe_payload.push_back(0);
    const auto describe =
        frontendMessage('D', std::move(describe_payload));
    frames.insert(frames.end(), describe.begin(), describe.end());
    const auto sync = frontendMessage('S', {});
    frames.insert(frames.end(), sync.begin(), sync.end());
    return frames;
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

std::vector<BackendMessage> readUntilReady(tcp::socket& socket) {
    std::vector<BackendMessage> messages;
    for (int attempt = 0; attempt < 128; ++attempt) {
        messages.push_back(readBackendMessage(socket));
        if (messages.back().type == 'Z') {
            break;
        }
    }
    return messages;
}

std::vector<std::optional<std::string>> decodeDataRow(
    const BackendMessage& message) {
    if (message.type != 'D' || message.payload.size() < 2) {
        return {};
    }
    std::size_t offset = 2;
    const auto count =
        (static_cast<std::uint16_t>(message.payload[0]) << 8) |
        static_cast<std::uint16_t>(message.payload[1]);
    std::vector<std::optional<std::string>> values;
    values.reserve(count);
    for (std::uint16_t index = 0; index < count; ++index) {
        EXPECT_LE(offset + 4, message.payload.size());
        const auto encoded =
            (static_cast<std::uint32_t>(message.payload[offset]) << 24) |
            (static_cast<std::uint32_t>(message.payload[offset + 1]) << 16) |
            (static_cast<std::uint32_t>(message.payload[offset + 2]) << 8) |
            static_cast<std::uint32_t>(message.payload[offset + 3]);
        offset += 4;
        if (encoded == 0xFFFFFFFFU) {
            values.emplace_back(std::nullopt);
            continue;
        }
        EXPECT_LE(offset + encoded, message.payload.size());
        values.emplace_back(std::string(
            reinterpret_cast<const char*>(
                message.payload.data() + offset),
            encoded));
        offset += encoded;
    }
    return values;
}

std::vector<std::optional<std::vector<std::uint8_t>>> decodeRawDataRow(
    const BackendMessage& message) {
    if (message.type != 'D' || message.payload.size() < 2) {
        return {};
    }
    std::size_t offset = 2;
    const auto count =
        (static_cast<std::uint16_t>(message.payload[0]) << 8) |
        static_cast<std::uint16_t>(message.payload[1]);
    std::vector<std::optional<std::vector<std::uint8_t>>> values;
    values.reserve(count);
    for (std::uint16_t index = 0; index < count; ++index) {
        EXPECT_LE(offset + 4, message.payload.size());
        const auto encoded =
            (static_cast<std::uint32_t>(message.payload[offset]) << 24) |
            (static_cast<std::uint32_t>(message.payload[offset + 1]) << 16) |
            (static_cast<std::uint32_t>(message.payload[offset + 2]) << 8) |
            static_cast<std::uint32_t>(message.payload[offset + 3]);
        offset += 4;
        if (encoded == 0xFFFFFFFFU) {
            values.emplace_back(std::nullopt);
            continue;
        }
        EXPECT_LE(offset + encoded, message.payload.size());
        values.emplace_back(
            std::vector<std::uint8_t>(
                message.payload.begin() +
                    static_cast<std::ptrdiff_t>(offset),
                message.payload.begin() +
                    static_cast<std::ptrdiff_t>(
                        offset + encoded)));
        offset += encoded;
    }
    return values;
}

std::vector<std::int16_t> rowDescriptionFormats(
    const BackendMessage& message) {
    if (message.type != 'T' || message.payload.size() < 2) {
        return {};
    }
    const auto count =
        (static_cast<std::uint16_t>(message.payload[0]) << 8) |
        static_cast<std::uint16_t>(message.payload[1]);
    std::size_t offset = 2;
    std::vector<std::int16_t> formats;
    formats.reserve(count);
    for (std::uint16_t index = 0; index < count; ++index) {
        const auto terminator =
            std::find(
                message.payload.begin() +
                    static_cast<std::ptrdiff_t>(offset),
                message.payload.end(),
                std::uint8_t{0});
        EXPECT_NE(terminator, message.payload.end());
        offset =
            static_cast<std::size_t>(
                terminator - message.payload.begin()) +
            1;
        EXPECT_LE(offset + 18, message.payload.size());
        formats.push_back(
            static_cast<std::int16_t>(
                (static_cast<std::uint16_t>(
                     message.payload[offset + 16]) << 8) |
                static_cast<std::uint16_t>(
                    message.payload[offset + 17])));
        offset += 18;
    }
    return formats;
}

std::string commandTag(const BackendMessage& message) {
    if (message.type != 'C' || message.payload.empty()) {
        return {};
    }
    return std::string(
        message.payload.begin(),
        std::find(
            message.payload.begin(),
            message.payload.end(),
            std::uint8_t{0}));
}

void expectCommandTag(
    const std::vector<BackendMessage>& messages,
    const std::string& expected) {
    const auto complete = std::find_if(
        messages.begin(), messages.end(),
        [](const BackendMessage& message) {
            return message.type == 'C';
        });
    ASSERT_NE(complete, messages.end());
    EXPECT_EQ(commandTag(*complete), expected);
}

std::optional<std::string> errorResponseField(
    const BackendMessage& message,
    char field) {
    if (message.type != 'E') {
        return std::nullopt;
    }
    std::size_t offset = 0;
    while (offset < message.payload.size() &&
           message.payload[offset] != 0) {
        const auto tag = static_cast<char>(message.payload[offset++]);
        const auto end =
            std::find(
                message.payload.begin() +
                    static_cast<std::ptrdiff_t>(offset),
                message.payload.end(),
                std::uint8_t{0});
        if (end == message.payload.end()) {
            return std::nullopt;
        }
        std::string value(
            message.payload.begin() +
                static_cast<std::ptrdiff_t>(offset),
            end);
        if (tag == field) {
            return value;
        }
        offset =
            static_cast<std::size_t>(
                end - message.payload.begin()) +
            1;
    }
    return std::nullopt;
}

char readyStatus(const std::vector<BackendMessage>& messages) {
    if (messages.empty() ||
        messages.back().type != 'Z' ||
        messages.back().payload.empty()) {
        return 0;
    }
    return static_cast<char>(messages.back().payload.front());
}

std::vector<std::int32_t> parameterOids(
    const BackendMessage& message) {
    if (message.type != 't' || message.payload.size() < 2) {
        return {};
    }
    const auto count =
        (static_cast<std::uint16_t>(message.payload[0]) << 8) |
        static_cast<std::uint16_t>(message.payload[1]);
    std::vector<std::int32_t> result;
    std::size_t offset = 2;
    result.reserve(count);
    for (std::uint16_t index = 0; index < count; ++index) {
        EXPECT_LE(offset + 4, message.payload.size());
        const auto encoded =
            (static_cast<std::uint32_t>(message.payload[offset]) << 24) |
            (static_cast<std::uint32_t>(message.payload[offset + 1]) << 16) |
            (static_cast<std::uint32_t>(message.payload[offset + 2]) << 8) |
            static_cast<std::uint32_t>(message.payload[offset + 3]);
        result.push_back(static_cast<std::int32_t>(encoded));
        offset += 4;
    }
    return result;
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
        graph_index_ =
            std::make_shared<themis::GraphIndexManager>(*database_);
        vector_index_ =
            std::make_shared<themis::VectorIndexManager>(*database_);
        transaction_manager_ =
            std::make_shared<themis::TransactionManager>(
                *database_, *secondary_index_,
                *graph_index_, *vector_index_);
        sql_executor_ =
            std::make_shared<themis::query::RelationalSqlExecutor>(
                database_, secondary_index_, transaction_manager_);
    }

    void TearDown() override {
        if (listener_) {
            listener_->stop();
            listener_.reset();
        }
        sql_executor_.reset();
        transaction_manager_.reset();
        vector_index_.reset();
        graph_index_.reset();
        secondary_index_.reset();
        if (database_) {
            (void)database_->close();
            database_.reset();
        }
        std::error_code ignored;
        std::filesystem::remove_all(database_path_, ignored);
    }

    std::shared_ptr<themis::server::PostgresWireListener> startListener(
        std::size_t worker_threads = 1) {
        themis::server::PostgresWireListener::Config config;
        config.host = "127.0.0.1";
        config.port = 0;
        config.worker_threads = worker_threads;
        config.allow_insecure_trust = true;
        listener_ =
            std::make_shared<themis::server::PostgresWireListener>(
                config, sql_executor_);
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
    std::shared_ptr<themis::GraphIndexManager> graph_index_;
    std::shared_ptr<themis::VectorIndexManager> vector_index_;
    std::shared_ptr<themis::TransactionManager> transaction_manager_;
    std::shared_ptr<themis::query::RelationalSqlExecutor> sql_executor_;
    std::shared_ptr<themis::server::PostgresWireListener> listener_;
};

TEST(RelationalSqlParserTest, ParsesBenchBaseDdlPreparedDmlAndJoinSubset) {
    themis::query::SQLParser parser;
    const auto ddl = parser.parse(
        "CREATE TABLE account ("
        "id BIGINT PRIMARY KEY, name VARCHAR(32) NOT NULL, "
        "balance NUMERIC(12,2) NOT NULL)");
    ASSERT_TRUE(ddl) << (ddl ? "" : ddl.error().message());
    ASSERT_TRUE(ddl->create_table);
    EXPECT_EQ(ddl->create_table->columns.at(2).type_name, "NUMERIC(12,2)");

    const auto mutation = parser.parse(
        "UPDATE account SET balance = balance + $1 WHERE id = $2");
    ASSERT_TRUE(mutation) << (mutation ? "" : mutation.error().message());
    ASSERT_TRUE(mutation->update->assignments.front().expression);

    const auto joined = parser.parse(
        "SELECT a.id, COUNT(*) AS c FROM account a "
        "JOIN balance b ON a.id = b.account_id WHERE a.id = $1");
    ASSERT_TRUE(joined) << (joined ? "" : joined.error().message());
    ASSERT_EQ(joined->select->joins.size(), 1u);
    EXPECT_EQ(joined->select->items.at(1).aggregate, "COUNT");

    const auto distinct = parser.parse(
        "SELECT DISTINCT active FROM account");
    ASSERT_TRUE(distinct)
        << (distinct ? "" : distinct.error().message());
    EXPECT_TRUE(distinct->select->distinct);
}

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
            sql_executor_),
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
            config, sql_executor_);
    EXPECT_THROW(listener_->start(), boost::system::system_error);
    EXPECT_FALSE(listener_->isRunning());
}

TEST_F(PostgresWireListenerTest, EnforcesRelationalReviewFindings) {
    const auto executeOk = [&](const std::string& sql) {
        const auto result = sql_executor_->execute(sql, {});
        EXPECT_TRUE(result)
            << (result ? "" : result.error().context());
        return result;
    };

    const auto unknown_prepare =
        sql_executor_->prepare(
            "SELECT absent FROM missing_prepare_table", {});
    EXPECT_FALSE(unknown_prepare);

    ASSERT_TRUE(executeOk(
        "CREATE TABLE review_parent ("
        "id BIGINT PRIMARY KEY, code VARCHAR(16) UNIQUE, "
        "nonunique_name VARCHAR(16))"));
    EXPECT_FALSE(sql_executor_->prepare(
        "SELECT absent FROM review_parent", {}));
    const auto invalid_table_fk = sql_executor_->execute(
        "CREATE TABLE invalid_fk_table (id BIGINT PRIMARY KEY, "
        "parent_id BIGINT, "
        "FOREIGN KEY (parent_id) REFERENCES missing_parent(id))",
        {});
    EXPECT_FALSE(invalid_table_fk);
    const auto invalid_column_fk = sql_executor_->execute(
        "CREATE TABLE invalid_fk_column (id BIGINT PRIMARY KEY, "
        "parent_id BIGINT, "
        "FOREIGN KEY (parent_id) REFERENCES review_parent(absent))",
        {});
    EXPECT_FALSE(invalid_column_fk);
    const auto invalid_unique_fk = sql_executor_->execute(
        "CREATE TABLE invalid_fk_unique (id BIGINT PRIMARY KEY, "
        "parent_name VARCHAR(16), "
        "FOREIGN KEY (parent_name) "
        "REFERENCES review_parent(nonunique_name))",
        {});
    EXPECT_FALSE(invalid_unique_fk);
    themis::query::SQLParser parser;
    const auto invalid_arity = parser.parse(
        "CREATE TABLE invalid_fk_arity (id BIGINT PRIMARY KEY, "
        "left_id BIGINT, right_id BIGINT, "
        "FOREIGN KEY (left_id, right_id) "
        "REFERENCES review_parent(id))");
    EXPECT_FALSE(invalid_arity);

    ASSERT_TRUE(executeOk(
        "CREATE TABLE review_child (id BIGINT PRIMARY KEY, "
        "parent_code VARCHAR(16), "
        "FOREIGN KEY (parent_code) REFERENCES review_parent(code))"));
    ASSERT_TRUE(executeOk(
        "INSERT INTO review_parent "
        "(id, code, nonunique_name) VALUES (1, 'parent-a', 'shared')"));
    ASSERT_TRUE(executeOk(
        "INSERT INTO review_child "
        "(id, parent_code) VALUES (10, 'parent-a')"));
    const auto referenced_update = sql_executor_->execute(
        "UPDATE review_parent SET code = 'parent-b' WHERE id = 1",
        {});
    EXPECT_FALSE(referenced_update);
    const auto parent_after_rejected_update = executeOk(
        "SELECT code FROM review_parent WHERE id = 1");
    ASSERT_EQ(parent_after_rejected_update->rows.size(), 1U);
    EXPECT_EQ(
        parent_after_rejected_update->rows.front().front(),
        "parent-a");

    ASSERT_TRUE(executeOk(
        "CREATE TABLE review_indexed (id BIGINT PRIMARY KEY, "
        "value VARCHAR(16))"));
    ASSERT_TRUE(executeOk(
        "CREATE INDEX review_nonunique ON review_indexed (value)"));
    ASSERT_TRUE(executeOk(
        "INSERT INTO review_indexed (id, value) VALUES (1, 'duplicate')"));
    ASSERT_TRUE(executeOk(
        "INSERT INTO review_indexed (id, value) VALUES (2, 'duplicate')"));
    const auto conflicting_unique = sql_executor_->execute(
        "CREATE UNIQUE INDEX review_unique_same_columns "
        "ON review_indexed (value)",
        {});
    EXPECT_FALSE(conflicting_unique);

    ASSERT_TRUE(executeOk(
        "CREATE TABLE review_projection (id BIGINT PRIMARY KEY, "
        "category VARCHAR(16))"));
    ASSERT_TRUE(executeOk(
        "INSERT INTO review_projection (id, category) VALUES (1, 'x')"));
    ASSERT_TRUE(executeOk(
        "INSERT INTO review_projection (id, category) VALUES (2, 'x')"));
    ASSERT_TRUE(executeOk(
        "INSERT INTO review_projection (id, category) VALUES (3, NULL)"));
    const auto distinct = executeOk(
        "SELECT DISTINCT category FROM review_projection "
        "ORDER BY category");
    ASSERT_EQ(distinct->rows.size(), 2U);
    EXPECT_NE(distinct->rows.front(), distinct->rows.back());
    const auto count_column = executeOk(
        "SELECT COUNT(category) AS total FROM review_projection");
    ASSERT_EQ(count_column->rows.size(), 1U);
    EXPECT_EQ(count_column->rows.front().front(), "2");
    const auto count_star = executeOk(
        "SELECT COUNT(*) AS total FROM review_projection");
    ASSERT_EQ(count_star->rows.size(), 1U);
    EXPECT_EQ(count_star->rows.front().front(), "3");

    ASSERT_TRUE(executeOk(
        "CREATE TABLE review_counter ("
        "id BIGINT PRIMARY KEY, amount INTEGER NOT NULL)"));
    ASSERT_TRUE(executeOk(
        "INSERT INTO review_counter (id, amount) VALUES (1, 5)"));
    const auto decrement = sql_executor_->execute(
        "UPDATE review_counter SET amount = amount - $1 WHERE id = 1",
        {{23, std::string{"2"}}});
    ASSERT_TRUE(decrement)
        << (decrement ? "" : decrement.error().context());
    const auto counter = executeOk(
        "SELECT amount FROM review_counter WHERE id = 1");
    ASSERT_EQ(counter->rows.size(), 1U);
    EXPECT_EQ(counter->rows.front().front(), "3");
    ASSERT_EQ(counter->columns.size(), 1U);
    EXPECT_EQ(counter->columns.front().type_oid, 23);
    ASSERT_TRUE(executeOk(
        "INSERT INTO review_counter (id, amount) "
        "VALUES (2, 2147483647)"));
    const auto underflow = sql_executor_->execute(
        "UPDATE review_counter SET amount = amount - $1 WHERE id = 2",
        {{23, std::string{"-1"}}});
    EXPECT_FALSE(underflow);

    ASSERT_TRUE(executeOk(
        "CREATE TABLE review_temporal (id BIGINT PRIMARY KEY, "
        "event_date DATE NOT NULL, event_ts TIMESTAMP NOT NULL)"));
    const auto valid_temporal = sql_executor_->execute(
        "INSERT INTO review_temporal (id, event_date, event_ts) "
        "VALUES ($1, $2, $3)",
        {{20, std::string{"1"}},
         {1082, std::string{"2024-02-29"}},
         {1114, std::string{"2024-02-29 23:59:59.123"}}});
    ASSERT_TRUE(valid_temporal)
        << (valid_temporal ? "" : valid_temporal.error().context());
    const auto invalid_date = sql_executor_->execute(
        "INSERT INTO review_temporal (id, event_date, event_ts) "
        "VALUES ($1, $2, $3)",
        {{20, std::string{"2"}},
         {1082, std::string{"2023-02-29"}},
         {1114, std::string{"2023-02-28 12:00:00"}}});
    EXPECT_FALSE(invalid_date);
    const auto invalid_timestamp = sql_executor_->execute(
        "INSERT INTO review_temporal (id, event_date, event_ts) "
        "VALUES ($1, $2, $3)",
        {{20, std::string{"3"}},
         {1082, std::string{"2024-01-01"}},
         {1114, std::string{"2024-01-01 24:00:00"}}});
    EXPECT_FALSE(invalid_timestamp);
    const auto temporal = executeOk(
        "SELECT event_date, event_ts FROM review_temporal WHERE id = 1");
    ASSERT_EQ(temporal->rows.size(), 1U);
    ASSERT_EQ(temporal->columns.size(), 2U);
    EXPECT_EQ(temporal->columns[0].type_oid, 1082);
    EXPECT_EQ(temporal->columns[1].type_oid, 1114);
    EXPECT_EQ(temporal->rows[0][0], "2024-02-29");
    EXPECT_EQ(
        temporal->rows[0][1], "2024-02-29 23:59:59.123");
}

TEST_F(PostgresWireListenerTest,
       DdlVisibilityAndCreateIndexRetryAreRecoverable) {
    ASSERT_TRUE(database_->put(
        themis::KeySchema::makeRelationalKey(
            "failed_constraint_table", "orphan"),
        "malformed relational row"));
    EXPECT_FALSE(sql_executor_->execute(
        "CREATE TABLE failed_constraint_table ("
        "id BIGINT PRIMARY KEY, code VARCHAR(16) UNIQUE)",
        {}));

    ASSERT_TRUE(sql_executor_->execute(
        "CREATE TABLE retry_unique ("
        "id BIGINT PRIMARY KEY, value INTEGER)",
        {}));
    ASSERT_TRUE(sql_executor_->execute(
        "INSERT INTO retry_unique (id, value) VALUES (1, 7)",
        {}));
    ASSERT_TRUE(sql_executor_->execute(
        "INSERT INTO retry_unique (id, value) VALUES (2, 7)",
        {}));
    EXPECT_FALSE(sql_executor_->execute(
        "CREATE UNIQUE INDEX retry_unique_value "
        "ON retry_unique (value)",
        {}));
    ASSERT_TRUE(sql_executor_->execute(
        "INSERT INTO retry_unique (id, value) VALUES (3, 7)",
        {}));
    ASSERT_TRUE(sql_executor_->execute(
        "DELETE FROM retry_unique WHERE id = 2",
        {}));
    ASSERT_TRUE(sql_executor_->execute(
        "DELETE FROM retry_unique WHERE id = 3",
        {}));
    ASSERT_TRUE(sql_executor_->execute(
        "CREATE UNIQUE INDEX retry_unique_value "
        "ON retry_unique (value)",
        {}));

    sql_executor_.reset();
    transaction_manager_.reset();
    vector_index_.reset();
    graph_index_.reset();
    secondary_index_.reset();
    ASSERT_TRUE(database_->close());
    ASSERT_TRUE(database_->open());
    secondary_index_ =
        std::make_shared<themis::SecondaryIndexManager>(*database_);
    graph_index_ =
        std::make_shared<themis::GraphIndexManager>(*database_);
    vector_index_ =
        std::make_shared<themis::VectorIndexManager>(*database_);
    transaction_manager_ =
        std::make_shared<themis::TransactionManager>(
            *database_, *secondary_index_,
            *graph_index_, *vector_index_);
    sql_executor_ =
        std::make_shared<themis::query::RelationalSqlExecutor>(
            database_, secondary_index_, transaction_manager_);

    EXPECT_FALSE(sql_executor_->execute(
        "SELECT id FROM failed_constraint_table", {}));
    EXPECT_FALSE(sql_executor_->execute(
        "INSERT INTO retry_unique (id, value) VALUES (4, 7)",
        {}));
    EXPECT_TRUE(sql_executor_->execute(
        "INSERT INTO retry_unique (id, value) VALUES (4, 8)",
        {}));
}

TEST_F(PostgresWireListenerTest,
       InfersOidZeroParametersBeforeConversionAndRejectsInvalidValues) {
    ASSERT_TRUE(sql_executor_->execute(
        "CREATE TABLE oid_inference ("
        "id BIGINT PRIMARY KEY, small INTEGER NOT NULL)",
        {}));
    ASSERT_TRUE(sql_executor_->execute(
        "INSERT INTO oid_inference (id, small) VALUES (10, 2)",
        {}));

    const auto described = sql_executor_->describeParameterTypes(
        "SELECT id FROM oid_inference WHERE id >= $1", {0});
    ASSERT_TRUE(described)
        << (described ? "" : described.error().context());
    ASSERT_EQ(described->size(), 1U);
    EXPECT_EQ(described->front(), 20);

    const auto bound = sql_executor_->bind(
        "SELECT id FROM oid_inference WHERE id >= $1",
        {0},
        {std::string{"2"}});
    ASSERT_TRUE(bound) << (bound ? "" : bound.error().context());
    ASSERT_EQ(bound->size(), 1U);
    EXPECT_EQ(bound->front().type_oid, 20);
    const auto selected = sql_executor_->execute(
        "SELECT id FROM oid_inference WHERE id >= $1", *bound);
    ASSERT_TRUE(selected)
        << (selected ? "" : selected.error().context());
    ASSERT_EQ(selected->rows.size(), 1U);
    EXPECT_EQ(selected->rows.front().front(), "10");

    const auto invalid = sql_executor_->bind(
        "SELECT id FROM oid_inference WHERE small = $1",
        {0},
        {std::string{"not-an-integer"}});
    EXPECT_FALSE(invalid);
}

TEST_F(PostgresWireListenerTest,
       RejectsMixedAggregatesAndChecksBigintArithmetic) {
    ASSERT_TRUE(sql_executor_->execute(
        "CREATE TABLE arithmetic_review ("
        "id BIGINT PRIMARY KEY, value BIGINT NOT NULL)",
        {}));
    EXPECT_FALSE(sql_executor_->execute(
        "SELECT id, COUNT(*) FROM arithmetic_review", {}));
    EXPECT_FALSE(sql_executor_->execute(
        "SELECT id FROM arithmetic_review GROUP BY id", {}));

    ASSERT_TRUE(sql_executor_->execute(
        "INSERT INTO arithmetic_review (id, value) VALUES ($1, $2)",
        {{20, std::string{"1"}},
         {20, std::string{"9223372036854775807"}}}));
    ASSERT_TRUE(sql_executor_->execute(
        "INSERT INTO arithmetic_review (id, value) VALUES ($1, $2)",
        {{20, std::string{"2"}},
         {20, std::string{"-9223372036854775808"}}}));
    ASSERT_TRUE(sql_executor_->execute(
        "UPDATE arithmetic_review SET value = value + $1 WHERE id = 1",
        {{20, std::string{"0"}}}));

    EXPECT_FALSE(sql_executor_->execute(
        "UPDATE arithmetic_review SET value = value + $1 WHERE id = 1",
        {{20, std::string{"1"}}}));
    EXPECT_FALSE(sql_executor_->execute(
        "UPDATE arithmetic_review SET value = value - $1 WHERE id = 2",
        {{20, std::string{"1"}}}));

    const auto values = sql_executor_->execute(
        "SELECT value FROM arithmetic_review ORDER BY id", {});
    ASSERT_TRUE(values)
        << (values ? "" : values.error().context());
    ASSERT_EQ(values->rows.size(), 2U);
    ASSERT_EQ(values->columns.size(), 1U);
    EXPECT_EQ(values->columns.front().type_oid, 20);
    EXPECT_EQ(
        values->rows[0][0],
        std::optional<std::string>{"9223372036854775807"});
    EXPECT_EQ(
        values->rows[1][0],
        std::optional<std::string>{"-9223372036854775808"});
}

TEST_F(PostgresWireListenerTest,
       ValidatesMultirowSelfReferencesAgainstFinalRows) {
    ASSERT_TRUE(sql_executor_->execute(
        "CREATE TABLE self_ref_review ("
        "id BIGINT PRIMARY KEY, code BIGINT UNIQUE, "
        "parent_code BIGINT, "
        "FOREIGN KEY (parent_code) REFERENCES self_ref_review(code))",
        {}));
    ASSERT_TRUE(sql_executor_->execute(
        "INSERT INTO self_ref_review (id, code, parent_code) "
        "VALUES (1, 1, NULL)",
        {}));
    ASSERT_TRUE(sql_executor_->execute(
        "INSERT INTO self_ref_review (id, code, parent_code) "
        "VALUES (2, 2, 1)",
        {}));
    ASSERT_TRUE(sql_executor_->execute(
        "INSERT INTO self_ref_review (id, code, parent_code) "
        "VALUES (3, 3, 1)",
        {}));

    const auto valid = sql_executor_->execute(
        "UPDATE self_ref_review "
        "SET code = code + 10, parent_code = 11 WHERE id >= 1",
        {});
    ASSERT_TRUE(valid) << (valid ? "" : valid.error().context());
    EXPECT_EQ(valid->command_tag, "UPDATE 3");

    EXPECT_FALSE(sql_executor_->execute(
        "UPDATE self_ref_review "
        "SET code = code + 10, parent_code = 999 WHERE id >= 1",
        {}));
    const auto unchanged = sql_executor_->execute(
        "SELECT code, parent_code FROM self_ref_review ORDER BY id",
        {});
    ASSERT_TRUE(unchanged)
        << (unchanged ? "" : unchanged.error().context());
    ASSERT_EQ(unchanged->rows.size(), 3U);
    EXPECT_EQ(
        unchanged->rows[0],
        (std::vector<std::optional<std::string>>{"11", "11"}));
    EXPECT_EQ(
        unchanged->rows[1],
        (std::vector<std::optional<std::string>>{"12", "11"}));
    EXPECT_EQ(
        unchanged->rows[2],
        (std::vector<std::optional<std::string>>{"13", "11"}));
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

TEST_F(PostgresWireListenerTest,
       SslRequestIsRejectedWithoutTlsAndStartupContinues) {
    startListener();
    auto socket = connectClient();
    std::vector<std::uint8_t> request;
    appendU32(request, 8);
    appendU32(request, 80877103U);
    asio::write(socket, asio::buffer(request));
    std::array<char, 1> response{};
    asio::read(socket, asio::buffer(response));
    EXPECT_EQ(response[0], 'N');

    asio::write(socket, asio::buffer(makeStartupMessage()));
    bool saw_required_parameters = false;
    bool saw_ready = false;
    for (int attempt = 0; attempt < 32; ++attempt) {
        const auto message = readBackendMessage(socket);
        if (message.type == 'S' &&
            std::search(
                message.payload.begin(),
                message.payload.end(),
                std::string_view("integer_datetimes").begin(),
                std::string_view("integer_datetimes").end()) !=
                    message.payload.end()) {
            saw_required_parameters = true;
        }
        if (message.type == 'Z') {
            saw_ready = true;
            break;
        }
    }
    EXPECT_TRUE(saw_required_parameters);
    EXPECT_TRUE(saw_ready);
}

TEST_F(PostgresWireListenerTest,
       GssEncryptionRequestIsRejectedAndStartupContinues) {
    startListener();
    auto socket = connectClient();
    std::vector<std::uint8_t> request;
    appendU32(request, 8);
    appendU32(request, 80877104U);
    asio::write(socket, asio::buffer(request));
    std::array<char, 1> response{};
    asio::read(socket, asio::buffer(response));
    EXPECT_EQ(response[0], 'N');

    asio::write(socket, asio::buffer(makeStartupMessage()));
    waitForReady(socket);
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
    parse_payload.insert(
        parse_payload.end(),
        {'C', 'R', 'E', 'A', 'T', 'E', ' ', 'T', 'A', 'B', 'L', 'E', ' ',
         'f', 'r', 'a', 'm', 'e', '_', 't', 'a', 'b', 'l', 'e', ' ',
         '(', 'i', 'd', ' ', 'B', 'I', 'G', 'I', 'N', 'T', ' ', 'P',
         'R', 'I', 'M', 'A', 'R', 'Y', ' ', 'K', 'E', 'Y', ')', 0});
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

TEST_F(PostgresWireListenerTest, ExtendedSelectVersionReturnsThemisIdentity) {
    startListener();
    auto socket = connectClient();
    asio::write(socket, asio::buffer(makeStartupMessage()));
    waitForReady(socket);

    const auto sequence = extendedSequence(
        "version_statement",
        "SELECT version()",
        {},
        {});
    asio::write(socket, asio::buffer(sequence));
    const auto messages = readUntilReady(socket);
    for (const auto& message : messages) {
        if (message.type == 'E') {
            ADD_FAILURE() << "Extended version error: "
                          << errorResponseField(message, 'M').value_or(
                                 "missing message");
        }
    }
    const auto row = std::find_if(
        messages.begin(),
        messages.end(),
        [](const BackendMessage& message) {
            return message.type == 'D';
        });
    ASSERT_NE(row, messages.end());
    const auto values = decodeDataRow(*row);
    ASSERT_EQ(values.size(), 1U);
    ASSERT_TRUE(values[0]);
    EXPECT_NE(values[0]->find("ThemisDB"), std::string::npos);
}

TEST_F(PostgresWireListenerTest,
       PortalDescribeProducesExactlyOneRowDescription) {
    ASSERT_TRUE(sql_executor_->execute(
        "CREATE TABLE describe_once (id BIGINT PRIMARY KEY, value TEXT)",
        {}));
    ASSERT_TRUE(sql_executor_->execute(
        "INSERT INTO describe_once (id, value) VALUES (1, 'one')",
        {}));

    startListener();
    auto socket = connectClient();
    asio::write(socket, asio::buffer(makeStartupMessage()));
    waitForReady(socket);

    const auto sequence = extendedSequence(
        "describe_once_statement",
        "SELECT id, value FROM describe_once WHERE id = $1",
        {20},
        {std::string{"1"}},
        "describe_once_portal",
        0,
        true);
    asio::write(socket, asio::buffer(sequence));
    const auto messages = readUntilReady(socket);
    EXPECT_EQ(
        std::count_if(
            messages.begin(), messages.end(),
            [](const BackendMessage& message) {
                return message.type == 'T';
            }),
        1);
    EXPECT_TRUE(std::any_of(
        messages.begin(), messages.end(),
        [](const BackendMessage& message) {
            return message.type == '1';
        }));
    EXPECT_TRUE(std::any_of(
        messages.begin(), messages.end(),
        [](const BackendMessage& message) {
            return message.type == '2';
        }));
    EXPECT_TRUE(std::any_of(
        messages.begin(), messages.end(),
        [](const BackendMessage& message) {
            return message.type == 'D';
        }));
}

TEST_F(PostgresWireListenerTest,
        BinaryBindAndResultFormatsCoverAllAdmittedJdbcTypes) {
    startListener();
    auto socket = connectClient();
    asio::write(socket, asio::buffer(makeStartupMessage()));
    waitForReady(socket);

    asio::write(
         socket,
         asio::buffer(simpleQuery(
             "CREATE TABLE binary_wire_types ("
             "id BIGINT PRIMARY KEY, enabled BOOLEAN NOT NULL, "
             "small_value SMALLINT NOT NULL, medium_value INTEGER NOT NULL, "
             "large_value BIGINT NOT NULL, real_value REAL NOT NULL, "
             "double_value DOUBLE PRECISION NOT NULL, "
             "decimal_value NUMERIC(23,3) NOT NULL, text_value TEXT NOT NULL, "
             "varchar_value VARCHAR(32) NOT NULL, date_value DATE NOT NULL, "
             "timestamp_value TIMESTAMP NOT NULL, nullable_value TEXT)")));
    const auto create_messages = readUntilReady(socket);
    expectCommandTag(create_messages, "CREATE TABLE");

    const std::vector<std::int32_t> insert_oids{
         20, 16, 21, 23, 20, 700, 701, 1700, 25, 1043,
         1082, 1114, 25};
    const std::vector<std::vector<std::uint8_t>> insert_values{
         binaryValue(std::int64_t{1}),
         {1},
         binaryValue(std::int16_t{-123}),
         binaryValue(std::int32_t{123456}),
         binaryValue(std::int64_t{-9223372036854775800LL}),
         binaryValue(1.25F),
         binaryValue(-9.5),
         binaryNumeric(
             6, 4, 0, 3, {1234, 5678, 9012, 3456, 7890, 1230}),
         {'b', 'i', 'n', 'a', 'r', 'y'},
         {'j', 'd', 'b', 'c'},
         binaryValue(std::int32_t{8825}),
         binaryValue(std::int64_t{762566399123456LL}),
         {}};

    const std::string insert_statement = "binary_insert";
    const std::string insert_sql =
         "INSERT INTO binary_wire_types "
         "(id, enabled, small_value, medium_value, large_value, "
         "real_value, double_value, decimal_value, text_value, "
         "varchar_value, date_value, timestamp_value, nullable_value) "
         "VALUES ($1,$2,$3,$4,$5,$6,$7,$8,$9,$10,$11,$12,$13)";
    std::vector<std::uint8_t> parse_insert(
         insert_statement.begin(), insert_statement.end());
    parse_insert.push_back(0);
    parse_insert.insert(
         parse_insert.end(),
         insert_sql.begin(),
         insert_sql.end());
    parse_insert.push_back(0);
    appendU16(
         parse_insert,
         static_cast<std::uint16_t>(insert_oids.size()));
    for (const auto oid : insert_oids) {
         appendU32(
             parse_insert,
             static_cast<std::uint32_t>(oid));
    }
    auto insert_frames = frontendMessage(
         'P', std::move(parse_insert));

    std::vector<std::uint8_t> bind_insert{0};
    bind_insert.insert(
         bind_insert.end(),
         insert_statement.begin(),
         insert_statement.end());
    bind_insert.push_back(0);
    appendU16(bind_insert, 1);
    appendU16(bind_insert, 1);
    appendU16(
         bind_insert,
         static_cast<std::uint16_t>(insert_values.size()));
    for (std::size_t index = 0;
          index < insert_values.size();
          ++index) {
         if (index + 1 == insert_values.size()) {
             appendU32(bind_insert, 0xFFFFFFFFU);
             continue;
         }
         appendU32(
             bind_insert,
             static_cast<std::uint32_t>(insert_values[index].size()));
         bind_insert.insert(
             bind_insert.end(),
             insert_values[index].begin(),
             insert_values[index].end());
    }
    appendU16(bind_insert, 1);
    appendU16(bind_insert, 1);
    const auto bound_insert =
         frontendMessage('B', std::move(bind_insert));
    insert_frames.insert(
         insert_frames.end(),
         bound_insert.begin(),
         bound_insert.end());
    std::vector<std::uint8_t> describe_insert_payload{
         'P', 0};
    const auto described_insert =
         frontendMessage('D', std::move(describe_insert_payload));
    insert_frames.insert(
         insert_frames.end(),
         described_insert.begin(),
         described_insert.end());
    std::vector<std::uint8_t> execute_insert(1, 0);
    appendU32(execute_insert, 0);
    const auto executed_insert =
         frontendMessage('E', std::move(execute_insert));
    insert_frames.insert(
         insert_frames.end(),
         executed_insert.begin(),
         executed_insert.end());
    const auto insert_sync = frontendMessage('S', {});
    insert_frames.insert(
         insert_frames.end(),
         insert_sync.begin(),
         insert_sync.end());
    asio::write(socket, asio::buffer(insert_frames));
    const auto insert_messages = readUntilReady(socket);
    EXPECT_TRUE(std::any_of(
         insert_messages.begin(), insert_messages.end(),
         [](const BackendMessage& message) {
             return message.type == '1';
         }));
    EXPECT_TRUE(std::any_of(
         insert_messages.begin(), insert_messages.end(),
         [](const BackendMessage& message) {
             return message.type == '2';
         }));
    EXPECT_TRUE(std::any_of(
         insert_messages.begin(), insert_messages.end(),
         [](const BackendMessage& message) {
             return message.type == 'n';
         }));
    expectCommandTag(insert_messages, "INSERT 0 1");

    const std::string select_statement = "binary_select";
    const std::string select_sql =
         "SELECT id, enabled, small_value, medium_value, large_value, "
         "real_value, double_value, decimal_value, text_value, "
         "varchar_value, date_value, timestamp_value, nullable_value "
         "FROM binary_wire_types WHERE id = $1";
    std::vector<std::uint8_t> parse_select(
         select_statement.begin(), select_statement.end());
    parse_select.push_back(0);
    parse_select.insert(
         parse_select.end(),
         select_sql.begin(),
         select_sql.end());
    parse_select.push_back(0);
    appendU16(parse_select, 1);
    appendU32(parse_select, 20);
    auto select_frames =
         frontendMessage('P', std::move(parse_select));
    std::vector<std::uint8_t> bind_select{
         0};
    bind_select.insert(
         bind_select.end(),
         select_statement.begin(),
         select_statement.end());
    bind_select.push_back(0);
    appendU16(bind_select, 1);
    appendU16(bind_select, 1);
    appendU16(bind_select, 1);
    appendU32(bind_select, 8);
    const auto id_bytes = binaryValue(std::int64_t{1});
    bind_select.insert(
         bind_select.end(), id_bytes.begin(), id_bytes.end());
    appendU16(bind_select, 1);
    appendU16(bind_select, 1);
    const auto bound_select =
         frontendMessage('B', std::move(bind_select));
    select_frames.insert(
         select_frames.end(),
         bound_select.begin(),
         bound_select.end());
    std::vector<std::uint8_t> describe_select_payload{'P', 0};
    const auto described_select =
         frontendMessage('D', std::move(describe_select_payload));
    select_frames.insert(
         select_frames.end(),
         described_select.begin(),
         described_select.end());
    std::vector<std::uint8_t> execute_select(1, 0);
    appendU32(execute_select, 0);
    const auto executed_select =
         frontendMessage('E', std::move(execute_select));
    select_frames.insert(
         select_frames.end(),
         executed_select.begin(),
         executed_select.end());
    const auto select_sync = frontendMessage('S', {});
    select_frames.insert(
         select_frames.end(),
         select_sync.begin(),
         select_sync.end());
    asio::write(socket, asio::buffer(select_frames));
    const auto select_messages = readUntilReady(socket);

    const auto row_description = std::find_if(
         select_messages.begin(),
         select_messages.end(),
         [](const BackendMessage& message) {
             return message.type == 'T';
         });
    ASSERT_NE(row_description, select_messages.end());
    EXPECT_EQ(
         rowDescriptionFormats(*row_description),
         (std::vector<std::int16_t>(
             13, 1)));
    EXPECT_EQ(
         std::count_if(
             select_messages.begin(),
             select_messages.end(),
             [](const BackendMessage& message) {
                 return message.type == 'T';
             }),
         1);
    const auto data_row = std::find_if(
         select_messages.begin(),
         select_messages.end(),
         [](const BackendMessage& message) {
             return message.type == 'D';
         });
    ASSERT_NE(data_row, select_messages.end());
    const auto values = decodeRawDataRow(*data_row);
    ASSERT_EQ(values.size(), 13U);
    EXPECT_EQ(values[0], insert_values[0]);
    EXPECT_EQ(values[1], insert_values[1]);
    EXPECT_EQ(values[2], insert_values[2]);
    EXPECT_EQ(values[3], insert_values[3]);
    EXPECT_EQ(values[4], insert_values[4]);
    EXPECT_EQ(values[5], insert_values[5]);
    EXPECT_EQ(values[6], insert_values[6]);
    EXPECT_EQ(
         values[7],
         binaryNumeric(
             6, 4, 0, 3, {1234, 5678, 9012, 3456, 7890, 1230}));
    EXPECT_EQ(values[8], insert_values[8]);
    EXPECT_EQ(values[9], insert_values[9]);
    EXPECT_EQ(values[10], insert_values[10]);
    EXPECT_EQ(values[11], insert_values[11]);
    EXPECT_FALSE(values[12]);
    expectCommandTag(select_messages, "SELECT 1");
}

TEST_F(PostgresWireListenerTest,
       InvalidTypedBindErrorsWithoutBindCompleteAndWaitsForSync) {
    ASSERT_TRUE(sql_executor_->execute(
        "CREATE TABLE bind_validation (id INTEGER PRIMARY KEY)",
        {}));

    startListener();
    auto socket = connectClient();
    asio::write(socket, asio::buffer(makeStartupMessage()));
    waitForReady(socket);

    const auto sequence = extendedSequence(
        "invalid_integer_bind",
        "INSERT INTO bind_validation (id) VALUES ($1)",
        {23},
        {std::string{"not-an-integer"}},
        "invalid_bind_portal");
    asio::write(socket, asio::buffer(sequence));
    const auto messages = readUntilReady(socket);
    EXPECT_TRUE(std::any_of(
        messages.begin(), messages.end(),
        [](const BackendMessage& message) {
            return message.type == '1';
        }));
    EXPECT_TRUE(std::any_of(
        messages.begin(), messages.end(),
        [](const BackendMessage& message) {
            return message.type == 'E';
        }));
    EXPECT_FALSE(std::any_of(
        messages.begin(), messages.end(),
        [](const BackendMessage& message) {
            return message.type == '2';
        }));
    EXPECT_FALSE(std::any_of(
        messages.begin(), messages.end(),
        [](const BackendMessage& message) {
            return message.type == 'C';
        }));
    EXPECT_EQ(messages.back().type, 'Z');
}

TEST_F(PostgresWireListenerTest,
       OidZeroDescribeAndBindUseInferredBigintSemantics) {
    ASSERT_TRUE(sql_executor_->execute(
        "CREATE TABLE protocol_oid_inference ("
        "id BIGINT PRIMARY KEY, small INTEGER NOT NULL)",
        {}));
    ASSERT_TRUE(sql_executor_->execute(
        "INSERT INTO protocol_oid_inference (id, small) VALUES (10, 2)",
        {}));

    startListener();
    auto socket = connectClient();
    asio::write(socket, asio::buffer(makeStartupMessage()));
    waitForReady(socket);

    const auto describe_query =
        "SELECT id FROM protocol_oid_inference WHERE id >= $1";
    asio::write(
        socket,
        asio::buffer(parseDescribeSequence(
            "inferred_bigint", describe_query, {0})));
    const auto description = readUntilReady(socket);
    const auto parameter_description = std::find_if(
        description.begin(), description.end(),
        [](const BackendMessage& message) {
            return message.type == 't';
        });
    ASSERT_NE(parameter_description, description.end());
    EXPECT_EQ(
        parameterOids(*parameter_description),
        (std::vector<std::int32_t>{20}));

    const auto valid_bind = extendedSequence(
        "inferred_bigint_bind",
        describe_query,
        {0},
        {std::string{"2"}},
        "inferred_bigint_portal");
    asio::write(socket, asio::buffer(valid_bind));
    const auto valid_messages = readUntilReady(socket);
    EXPECT_TRUE(std::any_of(
        valid_messages.begin(),
        valid_messages.end(),
        [](const BackendMessage& message) {
            return message.type == '2';
        }));
    const auto valid_row = std::find_if(
        valid_messages.begin(),
        valid_messages.end(),
        [](const BackendMessage& message) {
            return message.type == 'D';
        });
    ASSERT_NE(valid_row, valid_messages.end());
    EXPECT_EQ(decodeDataRow(*valid_row).front(), "10");

    const auto invalid_bind = extendedSequence(
        "invalid_inferred_integer",
        "SELECT id FROM protocol_oid_inference WHERE small = $1",
        {0},
        {std::string{"not-an-integer"}},
        "invalid_inferred_portal");
    asio::write(socket, asio::buffer(invalid_bind));
    const auto invalid_messages = readUntilReady(socket);
    EXPECT_TRUE(std::any_of(
        invalid_messages.begin(),
        invalid_messages.end(),
        [](const BackendMessage& message) {
            return message.type == 'E';
        }));
    EXPECT_FALSE(std::any_of(
        invalid_messages.begin(),
        invalid_messages.end(),
        [](const BackendMessage& message) {
            return message.type == '2';
        }));
    EXPECT_EQ(invalid_messages.back().type, 'Z');
}

TEST_F(PostgresWireListenerTest, PersistsDdlAndPreparedDmlThroughSimpleAndExtendedPaths) {
    startListener();
    auto socket = connectClient();
    asio::write(socket, asio::buffer(makeStartupMessage()));
    waitForReady(socket);

    const auto executeSimple = [&](const std::string& sql) {
        asio::write(
            socket,
            asio::buffer(simpleQuery(sql)));
        return readUntilReady(socket);
    };
    const auto expectCommand = [&](
        const std::vector<BackendMessage>& messages,
        const std::string& expected) {
        const auto error = std::find_if(
            messages.begin(), messages.end(),
            [](const BackendMessage& message) {
                return message.type == 'E';
            });
        EXPECT_EQ(error, messages.end());
        const auto complete = std::find_if(
            messages.begin(), messages.end(),
            [](const BackendMessage& message) {
                return message.type == 'C';
            });
        ASSERT_NE(complete, messages.end());
        EXPECT_EQ(commandTag(*complete), expected);
    };

    expectCommand(
        executeSimple(
            "CREATE TABLE accounts ("
            "id BIGINT PRIMARY KEY, "
            "name VARCHAR(32) NOT NULL UNIQUE, "
            "active BOOLEAN NOT NULL, "
            "balance NUMERIC(12,2) NOT NULL)"),
        "CREATE TABLE");
    expectCommand(
        executeSimple(
            "CREATE TABLE balances ("
            "id BIGINT PRIMARY KEY, "
            "owner_id BIGINT NOT NULL, "
            "amount NUMERIC(12,2) NOT NULL, "
            "FOREIGN KEY (owner_id) REFERENCES accounts(id))"),
        "CREATE TABLE");
    expectCommand(
        executeSimple(
            "CREATE INDEX balances_owner_idx ON balances (owner_id)"),
        "CREATE INDEX");

    const auto insertAccount = extendedSequence(
        "insert_account",
        "INSERT INTO accounts (id, name, active, balance) "
        "VALUES ($1, $2, $3, $4)",
        {20, 1043, 16, 1700},
        {std::string{"1"}, std::string{"alpha"},
         std::string{"true"}, std::string{"10.50"}});
    asio::write(socket, asio::buffer(insertAccount));
    expectCommand(
        readUntilReady(socket),
        "INSERT 0 1");

    const auto insertBalance = extendedSequence(
        "insert_balance",
        "INSERT INTO balances (id, owner_id, amount) VALUES ($1, $2, $3)",
        {20, 20, 1700},
        {std::string{"11"}, std::string{"1"}, std::string{"3.25"}});
    asio::write(socket, asio::buffer(insertBalance));
    expectCommand(readUntilReady(socket), "INSERT 0 1");

    const auto invalidForeignKey = extendedSequence(
        "invalid_foreign_key",
        "INSERT INTO balances (id, owner_id, amount) VALUES ($1, $2, $3)",
        {20, 20, 1700},
        {std::string{"12"}, std::string{"999"}, std::string{"1.0"}});
    asio::write(socket, asio::buffer(invalidForeignKey));
    const auto foreign_key_messages = readUntilReady(socket);
    EXPECT_TRUE(std::any_of(
        foreign_key_messages.begin(), foreign_key_messages.end(),
        [](const BackendMessage& message) {
            return message.type == 'E';
        }));
    EXPECT_FALSE(std::any_of(
        foreign_key_messages.begin(), foreign_key_messages.end(),
        [](const BackendMessage& message) {
            return message.type == 'C';
        }));

    const auto updateAccount = extendedSequence(
        "update_account",
        "UPDATE accounts SET balance = balance + $1 WHERE id = $2",
        {1700, 20},
        {std::string{"2.50"}, std::string{"1"}});
    asio::write(socket, asio::buffer(updateAccount));
    expectCommand(readUntilReady(socket), "UPDATE 1");

    const auto joined = executeSimple(
        "SELECT a.id, a.name, b.amount "
        "FROM accounts a JOIN balances b ON a.id = b.owner_id "
        "WHERE a.active = TRUE AND a.id >= 1 "
        "ORDER BY a.id DESC LIMIT 1 OFFSET 0");
    expectCommand(joined, "SELECT 1");
    ASSERT_TRUE(std::any_of(
        joined.begin(), joined.end(),
        [](const BackendMessage& message) { return message.type == 'T'; }));
    const auto joined_row = std::find_if(
        joined.begin(), joined.end(),
        [](const BackendMessage& message) { return message.type == 'D'; });
    ASSERT_NE(joined_row, joined.end());
    const auto joined_values = decodeDataRow(*joined_row);
    ASSERT_EQ(joined_values.size(), 3U);
    EXPECT_EQ(joined_values[0], "1");
    EXPECT_EQ(joined_values[1], "alpha");
    EXPECT_EQ(joined_values[2], "3.25");

    const auto aggregate = executeSimple(
        "SELECT COUNT(*) AS total FROM accounts");
    expectCommand(aggregate, "SELECT 1");
    const auto aggregate_row = std::find_if(
        aggregate.begin(), aggregate.end(),
        [](const BackendMessage& message) { return message.type == 'D'; });
    ASSERT_NE(aggregate_row, aggregate.end());
    EXPECT_EQ(decodeDataRow(*aggregate_row).front(), "1");

    const auto sum = executeSimple(
        "SELECT SUM(amount) AS amount FROM balances");
    expectCommand(sum, "SELECT 1");
    const auto sum_row = std::find_if(
        sum.begin(), sum.end(),
        [](const BackendMessage& message) { return message.type == 'D'; });
    ASSERT_NE(sum_row, sum.end());
    EXPECT_EQ(decodeDataRow(*sum_row).front(), "3.25");

    const auto preparedRead = extendedSequence(
        "read_account",
        "SELECT name, balance FROM accounts WHERE id = $1 ORDER BY id",
        {20},
        {std::string{"1"}},
        "read_portal");
    asio::write(socket, asio::buffer(preparedRead));
    const auto read_messages = readUntilReady(socket);
    expectCommand(read_messages, "SELECT 1");
    const auto read_row = std::find_if(
        read_messages.begin(), read_messages.end(),
        [](const BackendMessage& message) { return message.type == 'D'; });
    ASSERT_NE(read_row, read_messages.end());
    const auto read_values = decodeDataRow(*read_row);
    ASSERT_EQ(read_values.size(), 2U);
    EXPECT_EQ(read_values[0], "alpha");
    EXPECT_EQ(read_values[1], "13.00");

    socket.close();
    auto reconnect = connectClient();
    asio::write(reconnect, asio::buffer(makeStartupMessage()));
    waitForReady(reconnect);
    asio::write(
        reconnect,
        asio::buffer(simpleQuery(
            "SELECT id, balance FROM accounts WHERE id = 1")));
    const auto after_reconnect = readUntilReady(reconnect);
    expectCommand(after_reconnect, "SELECT 1");
    const auto persisted_row = std::find_if(
        after_reconnect.begin(), after_reconnect.end(),
        [](const BackendMessage& message) { return message.type == 'D'; });
    ASSERT_NE(persisted_row, after_reconnect.end());
    EXPECT_EQ(
        decodeDataRow(*persisted_row)[1],
        "13.00");

    const auto insertDeleteCandidate = extendedSequence(
        "insert_delete_candidate",
        "INSERT INTO accounts (id, name, active, balance) "
        "VALUES ($1, $2, $3, $4)",
        {20, 1043, 16, 1700},
        {std::string{"2"}, std::string{"temporary"},
         std::string{"false"}, std::string{"0.0"}});
    asio::write(reconnect, asio::buffer(insertDeleteCandidate));
    expectCommand(readUntilReady(reconnect), "INSERT 0 1");

    const auto pagedRead = extendedSequence(
        "paged_read",
        "SELECT name FROM accounts ORDER BY id",
        {},
        {},
        "paged_portal",
        1);
    asio::write(reconnect, asio::buffer(pagedRead));
    const auto first_page = readUntilReady(reconnect);
    EXPECT_TRUE(std::any_of(
        first_page.begin(), first_page.end(),
        [](const BackendMessage& message) {
            return message.type == 's';
        }));
    EXPECT_FALSE(std::any_of(
        first_page.begin(), first_page.end(),
        [](const BackendMessage& message) {
            return message.type == 'C';
        }));

    std::vector<std::uint8_t> continue_payload{
        'p', 'a', 'g', 'e', 'd', '_', 'p', 'o', 'r', 't', 'a', 'l', 0};
    appendU32(continue_payload, 0);
    auto continuation =
        frontendMessage('E', std::move(continue_payload));
    const auto sync = frontendMessage('S', {});
    continuation.insert(
        continuation.end(), sync.begin(), sync.end());
    asio::write(reconnect, asio::buffer(continuation));
    expectCommand(readUntilReady(reconnect), "SELECT 2");

    const auto deleteCandidate = extendedSequence(
        "delete_candidate",
        "DELETE FROM accounts WHERE id = $1",
        {20},
        {std::string{"2"}});
    asio::write(reconnect, asio::buffer(deleteCandidate));
    expectCommand(readUntilReady(reconnect), "DELETE 1");

    const auto provider_read = sql_executor_->execute(
        "SELECT id, name, balance FROM accounts WHERE id = 1", {});
    ASSERT_TRUE(provider_read)
        << (provider_read ? "" : provider_read.error().context());
    ASSERT_EQ(provider_read->rows.size(), 1U);
    EXPECT_EQ(provider_read->rows.front()[1], "alpha");

    for (const auto& unsupported : {
             "BEGIN ISOLATION LEVEL READ COMMITTED",
             "SELECT * FROM accounts LEFT JOIN balances "
             "ON accounts.id = balances.owner_id",
             "SELECT COUNT(*) AS total FROM accounts GROUP BY id",
             "SELECT unsupported_function(accounts.id) FROM accounts"}) {
        asio::write(
            reconnect,
            asio::buffer(simpleQuery(unsupported)));
        const auto error_messages = readUntilReady(reconnect);
        EXPECT_TRUE(std::any_of(
            error_messages.begin(), error_messages.end(),
            [](const BackendMessage& message) {
                return message.type == 'E';
            }));
        EXPECT_FALSE(std::any_of(
            error_messages.begin(), error_messages.end(),
            [](const BackendMessage& message) {
                return message.type == 'C';
            }));
    }

    const auto binary_parse = extendedSequence(
        "unsupported_parameter",
        "SELECT * FROM accounts WHERE id = $1",
        {17},
        {std::string{"1"}});
    asio::write(reconnect, asio::buffer(binary_parse));
    const auto unsupported_parameter = readUntilReady(reconnect);
    EXPECT_TRUE(std::any_of(
        unsupported_parameter.begin(), unsupported_parameter.end(),
        [](const BackendMessage& message) {
            return message.type == 'E';
        }));
    EXPECT_FALSE(std::any_of(
        unsupported_parameter.begin(), unsupported_parameter.end(),
        [](const BackendMessage& message) {
            return message.type == 'C';
        }));

    reconnect.close();
    listener_->stop();
    listener_.reset();
    sql_executor_.reset();
    transaction_manager_.reset();
    vector_index_.reset();
    graph_index_.reset();
    secondary_index_.reset();
    ASSERT_TRUE(database_->close());
    ASSERT_TRUE(database_->open());
    secondary_index_ =
        std::make_shared<themis::SecondaryIndexManager>(*database_);
    graph_index_ =
        std::make_shared<themis::GraphIndexManager>(*database_);
    vector_index_ =
        std::make_shared<themis::VectorIndexManager>(*database_);
    transaction_manager_ =
        std::make_shared<themis::TransactionManager>(
            *database_, *secondary_index_,
            *graph_index_, *vector_index_);
    sql_executor_ =
        std::make_shared<themis::query::RelationalSqlExecutor>(
            database_, secondary_index_, transaction_manager_);
    const auto after_restart = sql_executor_->execute(
        "SELECT id, name, balance FROM accounts WHERE id = 1", {});
    ASSERT_TRUE(after_restart)
        << (after_restart ? "" : after_restart.error().context());
    ASSERT_EQ(after_restart->rows.size(), 1U);
    EXPECT_EQ(after_restart->rows.front()[1], "alpha");
}

TEST_F(PostgresWireListenerTest,
       ExplicitTransactionHasOwnWritesAndCommitsAcrossReconnect) {
    ASSERT_TRUE(sql_executor_->execute(
        "CREATE TABLE txn_commit (id BIGINT PRIMARY KEY, value TEXT)",
        {}));
    ASSERT_TRUE(sql_executor_->execute(
        "INSERT INTO txn_commit (id, value) VALUES (3, 'delete-me')",
        {}));
    startListener();
    auto owner = connectClient();
    asio::write(owner, asio::buffer(makeStartupMessage()));
    waitForReady(owner);
    auto observer = connectClient();
    asio::write(observer, asio::buffer(makeStartupMessage()));
    waitForReady(observer);

    asio::write(
        owner,
        asio::buffer(simpleQuery(
            "SET SESSION CHARACTERISTICS AS TRANSACTION "
            "ISOLATION LEVEL SERIALIZABLE")));
    EXPECT_EQ(readyStatus(readUntilReady(owner)), 'I');

    asio::write(
        owner,
        asio::buffer(simpleQuery(
            "BEGIN ISOLATION LEVEL SERIALIZABLE")));
    const auto begin = readUntilReady(owner);
    EXPECT_EQ(readyStatus(begin), 'T');
    EXPECT_EQ(
        commandTag(*std::find_if(
            begin.begin(), begin.end(),
            [](const BackendMessage& message) {
                return message.type == 'C';
            })),
        "BEGIN");

    asio::write(
        owner,
        asio::buffer(simpleQuery(
            "INSERT INTO txn_commit (id, value) "
            "VALUES (1, 'pending')")));
    EXPECT_EQ(readyStatus(readUntilReady(owner)), 'T');
    asio::write(
        owner,
        asio::buffer(simpleQuery(
            "UPDATE txn_commit SET value = 'committed' "
            "WHERE id = 1")));
    EXPECT_EQ(readyStatus(readUntilReady(owner)), 'T');
    asio::write(
        owner,
        asio::buffer(simpleQuery(
            "DELETE FROM txn_commit WHERE id = 3")));
    EXPECT_EQ(readyStatus(readUntilReady(owner)), 'T');

    asio::write(
        owner,
        asio::buffer(simpleQuery(
            "SELECT id, value FROM txn_commit WHERE id = 1")));
    const auto own_read = readUntilReady(owner);
    EXPECT_EQ(readyStatus(own_read), 'T');
    const auto own_row = std::find_if(
        own_read.begin(), own_read.end(),
        [](const BackendMessage& message) {
            return message.type == 'D';
        });
    ASSERT_NE(own_row, own_read.end());
    EXPECT_EQ(decodeDataRow(*own_row)[1], "committed");

    asio::write(
        observer,
        asio::buffer(simpleQuery(
            "SELECT id FROM txn_commit WHERE id = 1")));
    const auto before_commit = readUntilReady(observer);
    EXPECT_EQ(readyStatus(before_commit), 'I');
    EXPECT_FALSE(std::any_of(
        before_commit.begin(), before_commit.end(),
        [](const BackendMessage& message) {
            return message.type == 'D';
        }));
    asio::write(
        observer,
        asio::buffer(simpleQuery(
            "SELECT id FROM txn_commit WHERE id = 3")));
    const auto observer_delete =
        readUntilReady(observer);
    EXPECT_TRUE(std::any_of(
        observer_delete.begin(), observer_delete.end(),
        [](const BackendMessage& message) {
            return message.type == 'D';
        }));

    asio::write(owner, asio::buffer(simpleQuery("COMMIT")));
    EXPECT_EQ(readyStatus(readUntilReady(owner)), 'I');
    asio::write(
        observer,
        asio::buffer(simpleQuery(
            "SELECT value FROM txn_commit WHERE id = 1")));
    const auto after_commit = readUntilReady(observer);
    const auto committed_row = std::find_if(
        after_commit.begin(), after_commit.end(),
        [](const BackendMessage& message) {
            return message.type == 'D';
        });
    ASSERT_NE(committed_row, after_commit.end());
    EXPECT_EQ(
        decodeDataRow(*committed_row).front(),
        "committed");
    asio::write(
        observer,
        asio::buffer(simpleQuery(
            "SELECT id FROM txn_commit WHERE id = 3")));
    const auto after_delete = readUntilReady(observer);
    EXPECT_FALSE(std::any_of(
        after_delete.begin(), after_delete.end(),
        [](const BackendMessage& message) {
            return message.type == 'D';
        }));

    owner.close();
    auto reconnect = connectClient();
    asio::write(reconnect, asio::buffer(makeStartupMessage()));
    waitForReady(reconnect);
    asio::write(
        reconnect,
        asio::buffer(simpleQuery(
            "SELECT value FROM txn_commit WHERE id = 1")));
    const auto after_reconnect = readUntilReady(reconnect);
    const auto reconnect_row = std::find_if(
        after_reconnect.begin(), after_reconnect.end(),
        [](const BackendMessage& message) {
            return message.type == 'D';
        });
    ASSERT_NE(reconnect_row, after_reconnect.end());
    EXPECT_EQ(
        decodeDataRow(*reconnect_row).front(),
        "committed");

    reconnect.close();
    observer.close();
    listener_->stop();
    listener_.reset();
    sql_executor_.reset();
    transaction_manager_.reset();
    vector_index_.reset();
    graph_index_.reset();
    secondary_index_.reset();
    ASSERT_TRUE(database_->close());
    ASSERT_TRUE(database_->open());
    secondary_index_ =
        std::make_shared<themis::SecondaryIndexManager>(*database_);
    graph_index_ =
        std::make_shared<themis::GraphIndexManager>(*database_);
    vector_index_ =
        std::make_shared<themis::VectorIndexManager>(*database_);
    transaction_manager_ =
        std::make_shared<themis::TransactionManager>(
            *database_, *secondary_index_,
            *graph_index_, *vector_index_);
    sql_executor_ =
        std::make_shared<themis::query::RelationalSqlExecutor>(
            database_, secondary_index_, transaction_manager_);
    const auto after_process_reopen =
        sql_executor_->execute(
            "SELECT id, value FROM txn_commit ORDER BY id", {});
    ASSERT_TRUE(after_process_reopen)
        << (after_process_reopen
                ? ""
                : after_process_reopen.error().context());
    ASSERT_EQ(after_process_reopen->rows.size(), 1U);
    EXPECT_EQ(after_process_reopen->rows.front()[0], "1");
    EXPECT_EQ(after_process_reopen->rows.front()[1], "committed");
}

TEST_F(PostgresWireListenerTest,
       ExplicitTransactionRollsBackOwnWritesAndRejectsDdl) {
    ASSERT_TRUE(sql_executor_->execute(
        "CREATE TABLE txn_rollback (id BIGINT PRIMARY KEY, value TEXT)",
        {}));
    startListener();
    auto socket = connectClient();
    asio::write(socket, asio::buffer(makeStartupMessage()));
    waitForReady(socket);

    asio::write(socket, asio::buffer(simpleQuery("BEGIN")));
    EXPECT_EQ(readyStatus(readUntilReady(socket)), 'T');
    asio::write(
        socket,
        asio::buffer(simpleQuery(
            "INSERT INTO txn_rollback (id, value) VALUES (1, 'gone')")));
    EXPECT_EQ(readyStatus(readUntilReady(socket)), 'T');
    asio::write(
        socket,
        asio::buffer(simpleQuery(
            "CREATE TABLE forbidden_in_txn (id BIGINT PRIMARY KEY)")));
    const auto ddl_error = readUntilReady(socket);
    EXPECT_EQ(readyStatus(ddl_error), 'E');
    EXPECT_TRUE(std::any_of(
        ddl_error.begin(), ddl_error.end(),
        [](const BackendMessage& message) {
            return message.type == 'E';
        }));
    asio::write(socket, asio::buffer(simpleQuery("ROLLBACK")));
    EXPECT_EQ(readyStatus(readUntilReady(socket)), 'I');
    socket.close();
    auto reconnect = connectClient();
    asio::write(reconnect, asio::buffer(makeStartupMessage()));
    waitForReady(reconnect);

    asio::write(
        reconnect,
        asio::buffer(simpleQuery(
            "SELECT id FROM txn_rollback WHERE id = 1")));
    const auto rolled_back = readUntilReady(reconnect);
    EXPECT_FALSE(std::any_of(
        rolled_back.begin(), rolled_back.end(),
        [](const BackendMessage& message) {
            return message.type == 'D';
        }));
    EXPECT_FALSE(sql_executor_->execute(
        "SELECT id FROM forbidden_in_txn", {}));
}

TEST_F(PostgresWireListenerTest,
       TransactionErrorIgnoresStatementsUntilRollback) {
    ASSERT_TRUE(sql_executor_->execute(
        "CREATE TABLE txn_error (id BIGINT PRIMARY KEY)",
        {}));
    startListener();
    auto socket = connectClient();
    asio::write(socket, asio::buffer(makeStartupMessage()));
    waitForReady(socket);

    asio::write(socket, asio::buffer(simpleQuery("BEGIN")));
    EXPECT_EQ(readyStatus(readUntilReady(socket)), 'T');
    asio::write(
        socket,
        asio::buffer(simpleQuery(
            "INSERT INTO txn_error (id) VALUES ('invalid')")));
    const auto first_error = readUntilReady(socket);
    EXPECT_EQ(readyStatus(first_error), 'E');
    EXPECT_TRUE(std::any_of(
        first_error.begin(), first_error.end(),
        [](const BackendMessage& message) {
            return message.type == 'E';
        }));

    asio::write(
        socket,
        asio::buffer(simpleQuery(
            "INSERT INTO txn_error (id) VALUES (1)")));
    const auto ignored = readUntilReady(socket);
    EXPECT_EQ(readyStatus(ignored), 'E');
    EXPECT_TRUE(std::any_of(
        ignored.begin(), ignored.end(),
        [](const BackendMessage& message) {
            return message.type == 'E';
        }));
    EXPECT_FALSE(std::any_of(
        ignored.begin(), ignored.end(),
        [](const BackendMessage& message) {
            return message.type == 'C';
        }));

    asio::write(socket, asio::buffer(simpleQuery("ROLLBACK")));
    EXPECT_EQ(readyStatus(readUntilReady(socket)), 'I');
    const auto after = sql_executor_->execute(
        "SELECT id FROM txn_error", {});
    ASSERT_TRUE(after)
        << (after ? "" : after.error().context());
    EXPECT_TRUE(after->rows.empty());
}

TEST_F(PostgresWireListenerTest,
       ActiveDisconnectRollsBackWithoutLeakingWrites) {
    ASSERT_TRUE(sql_executor_->execute(
        "CREATE TABLE txn_disconnect (id BIGINT PRIMARY KEY)",
        {}));
    startListener();
    auto socket = connectClient();
    asio::write(socket, asio::buffer(makeStartupMessage()));
    waitForReady(socket);
    asio::write(socket, asio::buffer(simpleQuery("BEGIN")));
    EXPECT_EQ(readyStatus(readUntilReady(socket)), 'T');
    asio::write(
        socket,
        asio::buffer(simpleQuery(
            "INSERT INTO txn_disconnect (id) VALUES (1)")));
    EXPECT_EQ(readyStatus(readUntilReady(socket)), 'T');
    socket.close();
    ASSERT_TRUE(waitForSessionCount(*listener_, 0));

    auto observer = connectClient();
    asio::write(observer, asio::buffer(makeStartupMessage()));
    waitForReady(observer);
    asio::write(
        observer,
        asio::buffer(simpleQuery("SELECT id FROM txn_disconnect")));
    const auto readback = readUntilReady(observer);
    EXPECT_FALSE(std::any_of(
        readback.begin(), readback.end(),
        [](const BackendMessage& message) {
            return message.type == 'D';
        }));
}

TEST_F(PostgresWireListenerTest,
       ListenerStopRollsBackActiveTransaction) {
    ASSERT_TRUE(sql_executor_->execute(
        "CREATE TABLE txn_listener_stop (id BIGINT PRIMARY KEY)",
        {}));
    startListener();
    auto socket = connectClient();
    asio::write(socket, asio::buffer(makeStartupMessage()));
    waitForReady(socket);
    asio::write(socket, asio::buffer(simpleQuery("BEGIN")));
    EXPECT_EQ(readyStatus(readUntilReady(socket)), 'T');
    asio::write(
        socket,
        asio::buffer(simpleQuery(
            "INSERT INTO txn_listener_stop (id) VALUES (1)")));
    EXPECT_EQ(readyStatus(readUntilReady(socket)), 'T');

    listener_->stop();
    EXPECT_EQ(listener_->activeSessionCount(), 0);
    listener_->start();
    auto observer = connectClient();
    asio::write(observer, asio::buffer(makeStartupMessage()));
    waitForReady(observer);
    asio::write(
        observer,
        asio::buffer(simpleQuery(
            "SELECT id FROM txn_listener_stop")));
    const auto readback = readUntilReady(observer);
    EXPECT_FALSE(std::any_of(
        readback.begin(), readback.end(),
        [](const BackendMessage& message) {
            return message.type == 'D';
        }));
}

TEST_F(PostgresWireListenerTest,
       ExplicitTransactionsMaintainAllSecondaryIndexKinds) {
    ASSERT_TRUE(sql_executor_->execute(
        "CREATE TABLE txn_indexes ("
        "id BIGINT PRIMARY KEY, nonunique_value TEXT, "
        "unique_value TEXT, part_left TEXT, part_right TEXT)",
        {}));
    ASSERT_TRUE(sql_executor_->execute(
        "CREATE INDEX txn_indexes_nonunique "
        "ON txn_indexes (nonunique_value)",
        {}));
    ASSERT_TRUE(sql_executor_->execute(
        "CREATE UNIQUE INDEX txn_indexes_unique "
        "ON txn_indexes (unique_value)",
        {}));
    ASSERT_TRUE(sql_executor_->execute(
        "CREATE INDEX txn_indexes_composite "
        "ON txn_indexes (part_left, part_right)",
        {}));
    ASSERT_TRUE(sql_executor_->execute(
        "INSERT INTO txn_indexes "
        "(id, nonunique_value, unique_value, part_left, part_right) "
        "VALUES (2, 'old-group', 'old-unique', "
        "'old-left', 'old-right')",
        {}));
    ASSERT_TRUE(sql_executor_->execute(
        "INSERT INTO txn_indexes "
        "(id, nonunique_value, unique_value, part_left, part_right) "
        "VALUES (3, 'delete-group', 'delete-unique', "
        "'delete-left', 'delete-right')",
        {}));

    startListener();
    auto owner = connectClient();
    asio::write(owner, asio::buffer(makeStartupMessage()));
    waitForReady(owner);
    auto observer = connectClient();
    asio::write(observer, asio::buffer(makeStartupMessage()));
    waitForReady(observer);

    const auto expectIndex = [&](
        std::string_view column,
        std::string_view value,
        const std::vector<std::string>& expected) {
        const auto [status, actual] =
            secondary_index_->scanKeysEqual(
                "txn_indexes", column, value);
        ASSERT_TRUE(status.ok) << status.message;
        auto actual_sorted = actual;
        auto expected_sorted = expected;
        std::sort(actual_sorted.begin(), actual_sorted.end());
        std::sort(expected_sorted.begin(), expected_sorted.end());
        EXPECT_EQ(actual_sorted, expected_sorted);
    };
    const auto expectCompositeIndex = [&](
        std::string_view left,
        std::string_view right,
        const std::vector<std::string>& expected) {
        const auto [status, actual] =
            secondary_index_->scanKeysEqualComposite(
                "txn_indexes",
                {"part_left", "part_right"},
                {std::string(left), std::string(right)});
        ASSERT_TRUE(status.ok) << status.message;
        auto actual_sorted = actual;
        auto expected_sorted = expected;
        std::sort(actual_sorted.begin(), actual_sorted.end());
        std::sort(expected_sorted.begin(), expected_sorted.end());
        EXPECT_EQ(actual_sorted, expected_sorted);
    };

    asio::write(owner, asio::buffer(simpleQuery("BEGIN")));
    EXPECT_EQ(readyStatus(readUntilReady(owner)), 'T');
    asio::write(
        owner,
        asio::buffer(simpleQuery(
            "INSERT INTO txn_indexes "
            "(id, nonunique_value, unique_value, part_left, part_right) "
            "VALUES (1, 'insert-group', 'insert-unique', "
            "'insert-left', 'insert-right')")));
    EXPECT_EQ(readyStatus(readUntilReady(owner)), 'T');
    asio::write(
        owner,
        asio::buffer(simpleQuery(
            "UPDATE txn_indexes SET "
            "nonunique_value = 'updated-group', "
            "unique_value = 'updated-unique', "
            "part_left = 'updated-left', part_right = 'updated-right' "
            "WHERE id = 2")));
    EXPECT_EQ(readyStatus(readUntilReady(owner)), 'T');
    asio::write(
        owner,
        asio::buffer(simpleQuery(
            "DELETE FROM txn_indexes WHERE id = 3")));
    EXPECT_EQ(readyStatus(readUntilReady(owner)), 'T');

    asio::write(
        owner,
        asio::buffer(simpleQuery(
            "SELECT id, nonunique_value, unique_value, "
            "part_left, part_right FROM txn_indexes "
            "WHERE id <= 3 ORDER BY id")));
    const auto own_read = readUntilReady(owner);
    EXPECT_EQ(readyStatus(own_read), 'T');
    std::vector<std::vector<std::optional<std::string>>> own_rows;
    for (const auto& message : own_read) {
        if (message.type == 'D') {
            own_rows.push_back(decodeDataRow(message));
        }
    }
    ASSERT_EQ(own_rows.size(), 2U);
    EXPECT_EQ(own_rows[0][0], "1");
    EXPECT_EQ(own_rows[0][1], "insert-group");
    EXPECT_EQ(own_rows[1][0], "2");
    EXPECT_EQ(own_rows[1][1], "updated-group");

    expectIndex("nonunique_value", "old-group", {"2"});
    expectIndex("nonunique_value", "insert-group", {});
    expectIndex("nonunique_value", "updated-group", {});
    expectIndex("unique_value", "old-unique", {"2"});
    expectIndex("unique_value", "insert-unique", {});
    expectIndex("unique_value", "updated-unique", {});
    expectCompositeIndex("old-left", "old-right", {"2"});
    expectCompositeIndex("insert-left", "insert-right", {});
    expectCompositeIndex("delete-left", "delete-right", {"3"});

    asio::write(owner, asio::buffer(simpleQuery("COMMIT")));
    EXPECT_EQ(readyStatus(readUntilReady(owner)), 'I');

    expectIndex("nonunique_value", "old-group", {});
    expectIndex("nonunique_value", "insert-group", {"1"});
    expectIndex("nonunique_value", "updated-group", {"2"});
    expectIndex("nonunique_value", "delete-group", {});
    expectIndex("unique_value", "old-unique", {});
    expectIndex("unique_value", "insert-unique", {"1"});
    expectIndex("unique_value", "updated-unique", {"2"});
    expectIndex("unique_value", "delete-unique", {});
    expectCompositeIndex("old-left", "old-right", {});
    expectCompositeIndex("insert-left", "insert-right", {"1"});
    expectCompositeIndex("updated-left", "updated-right", {"2"});
    expectCompositeIndex("delete-left", "delete-right", {});

    asio::write(
        observer,
        asio::buffer(simpleQuery(
            "SELECT id, unique_value FROM txn_indexes ORDER BY id")));
    const auto committed_visibility = readUntilReady(observer);
    std::vector<std::string> committed_ids;
    for (const auto& message : committed_visibility) {
        if (message.type == 'D') {
            committed_ids.push_back(*decodeDataRow(message).front());
        }
    }
    EXPECT_EQ(
        committed_ids,
        (std::vector<std::string>{"1", "2"}));

    asio::write(owner, asio::buffer(simpleQuery("BEGIN")));
    EXPECT_EQ(readyStatus(readUntilReady(owner)), 'T');
    asio::write(
        owner,
        asio::buffer(simpleQuery(
            "UPDATE txn_indexes SET "
            "nonunique_value = 'rollback-group', "
            "unique_value = 'rollback-unique', "
            "part_left = 'rollback-left', part_right = 'rollback-right' "
            "WHERE id = 1")));
    EXPECT_EQ(readyStatus(readUntilReady(owner)), 'T');
    asio::write(
        owner,
        asio::buffer(simpleQuery(
            "DELETE FROM txn_indexes WHERE id = 2")));
    EXPECT_EQ(readyStatus(readUntilReady(owner)), 'T');
    asio::write(
        owner,
        asio::buffer(simpleQuery(
            "INSERT INTO txn_indexes "
            "(id, nonunique_value, unique_value, part_left, part_right) "
            "VALUES (4, 'rollback-insert-group', "
            "'rollback-insert-unique', "
            "'rollback-insert-left', 'rollback-insert-right')")));
    EXPECT_EQ(readyStatus(readUntilReady(owner)), 'T');
    asio::write(
        owner,
        asio::buffer(simpleQuery(
            "SELECT id FROM txn_indexes ORDER BY id")));
    const auto rollback_own_read = readUntilReady(owner);
    std::vector<std::string> rollback_own_ids;
    for (const auto& message : rollback_own_read) {
        if (message.type == 'D') {
            rollback_own_ids.push_back(
                *decodeDataRow(message).front());
        }
    }
    EXPECT_EQ(
        rollback_own_ids,
        (std::vector<std::string>{"1", "4"}));
    asio::write(owner, asio::buffer(simpleQuery("ROLLBACK")));
    EXPECT_EQ(readyStatus(readUntilReady(owner)), 'I');

    expectIndex("nonunique_value", "insert-group", {"1"});
    expectIndex("nonunique_value", "updated-group", {"2"});
    expectIndex("nonunique_value", "rollback-group", {});
    expectIndex("nonunique_value", "rollback-insert-group", {});
    expectIndex("unique_value", "insert-unique", {"1"});
    expectIndex("unique_value", "updated-unique", {"2"});
    expectIndex("unique_value", "rollback-unique", {});
    expectIndex("unique_value", "rollback-insert-unique", {});
    expectCompositeIndex("insert-left", "insert-right", {"1"});
    expectCompositeIndex("updated-left", "updated-right", {"2"});
    expectCompositeIndex("rollback-left", "rollback-right", {});
    expectCompositeIndex(
        "rollback-insert-left", "rollback-insert-right", {});

    asio::write(owner, asio::buffer(simpleQuery("BEGIN")));
    EXPECT_EQ(readyStatus(readUntilReady(owner)), 'T');
    asio::write(
        owner,
        asio::buffer(simpleQuery(
            "INSERT INTO txn_indexes "
            "(id, nonunique_value, unique_value, part_left, part_right) "
            "VALUES (5, 'duplicate-group', 'insert-unique', "
            "'duplicate-left', 'duplicate-right')")));
    const auto unique_rejection = readUntilReady(owner);
    EXPECT_EQ(readyStatus(unique_rejection), 'E');
    EXPECT_TRUE(std::any_of(
        unique_rejection.begin(), unique_rejection.end(),
        [](const BackendMessage& message) {
            return message.type == 'E';
        }));
    asio::write(owner, asio::buffer(simpleQuery("ROLLBACK")));
    EXPECT_EQ(readyStatus(readUntilReady(owner)), 'I');

    expectIndex("unique_value", "insert-unique", {"1"});
    expectIndex("nonunique_value", "duplicate-group", {});
    expectCompositeIndex("duplicate-left", "duplicate-right", {});
    const auto base_rows = sql_executor_->execute(
        "SELECT id FROM txn_indexes ORDER BY id", {});
    ASSERT_TRUE(base_rows)
        << (base_rows ? "" : base_rows.error().context());
    ASSERT_EQ(base_rows->rows.size(), 2U);
    EXPECT_EQ(base_rows->rows[0][0], "1");
    EXPECT_EQ(base_rows->rows[1][0], "2");
}

TEST_F(PostgresWireListenerTest,
       DelayedWriteSkewAutocommitUpdateIsRejected) {
    ASSERT_TRUE(sql_executor_->execute(
        "CREATE TABLE txn_duty "
        "(id BIGINT PRIMARY KEY, on_duty BOOLEAN)",
        {}));
    ASSERT_TRUE(sql_executor_->execute(
        "INSERT INTO txn_duty (id, on_duty) VALUES (1, TRUE)", {}));
    ASSERT_TRUE(sql_executor_->execute(
        "INSERT INTO txn_duty (id, on_duty) VALUES (2, TRUE)", {}));
    startListener();
    auto first = connectClient();
    asio::write(first, asio::buffer(makeStartupMessage()));
    waitForReady(first);
    auto delayed = connectClient();
    asio::write(delayed, asio::buffer(makeStartupMessage()));
    waitForReady(delayed);

    asio::write(first, asio::buffer(simpleQuery("BEGIN")));
    EXPECT_EQ(readyStatus(readUntilReady(first)), 'T');
    asio::write(
        first,
        asio::buffer(simpleQuery(
            "SELECT id FROM txn_duty WHERE on_duty = TRUE")));
    EXPECT_EQ(readyStatus(readUntilReady(first)), 'T');

    asio::write(
        delayed,
        asio::buffer(simpleQuery(
            "UPDATE txn_duty SET on_duty = FALSE WHERE id = 2")));
    const auto overlap = readUntilReady(delayed);
    EXPECT_EQ(readyStatus(overlap), 'I');
    const auto overlap_error = std::find_if(
        overlap.begin(), overlap.end(),
        [](const BackendMessage& message) {
            return message.type == 'E';
        });
    ASSERT_NE(overlap_error, overlap.end());
    EXPECT_EQ(errorResponseField(*overlap_error, 'C'), "40001");
    EXPECT_FALSE(std::any_of(
        overlap.begin(), overlap.end(),
        [](const BackendMessage& message) {
            return message.type == 'C';
        }));

    asio::write(
        first,
        asio::buffer(simpleQuery(
            "UPDATE txn_duty SET on_duty = FALSE WHERE id = 1")));
    EXPECT_EQ(readyStatus(readUntilReady(first)), 'T');
    asio::write(first, asio::buffer(simpleQuery("COMMIT")));
    EXPECT_EQ(readyStatus(readUntilReady(first)), 'I');

    asio::write(
        delayed,
        asio::buffer(simpleQuery(
            "UPDATE txn_duty SET on_duty = FALSE WHERE id = 2")));
    const auto retry = readUntilReady(delayed);
    EXPECT_EQ(readyStatus(retry), 'I');
    expectCommandTag(retry, "UPDATE 1");

    asio::write(
        delayed,
        asio::buffer(simpleQuery(
            "SELECT id, on_duty FROM txn_duty ORDER BY id")));
    const auto after_first_commit = readUntilReady(delayed);
    EXPECT_EQ(readyStatus(after_first_commit), 'I');
    std::vector<std::string> first_values;
    for (const auto& message : after_first_commit) {
        if (message.type == 'D') {
            first_values.push_back(
                *decodeDataRow(message).at(1));
        }
    }
    EXPECT_EQ(
        first_values,
        (std::vector<std::string>{"f", "f"}));
}

TEST_F(PostgresWireListenerTest,
       ActiveSerializableBlocksAutocommitDmlWithoutMutation) {
    ASSERT_TRUE(sql_executor_->execute(
        "CREATE TABLE txn_autocommit_gate "
        "(id BIGINT PRIMARY KEY, value TEXT)",
        {}));
    ASSERT_TRUE(sql_executor_->execute(
        "INSERT INTO txn_autocommit_gate (id, value) "
        "VALUES (1, 'locked-range')",
        {}));
    ASSERT_TRUE(sql_executor_->execute(
        "INSERT INTO txn_autocommit_gate (id, value) "
        "VALUES (2, 'unchanged')",
        {}));
    startListener();
    auto owner = connectClient();
    asio::write(owner, asio::buffer(makeStartupMessage()));
    waitForReady(owner);
    auto other = connectClient();
    asio::write(other, asio::buffer(makeStartupMessage()));
    waitForReady(other);

    asio::write(owner, asio::buffer(simpleQuery("BEGIN")));
    EXPECT_EQ(readyStatus(readUntilReady(owner)), 'T');
    asio::write(
        owner,
        asio::buffer(simpleQuery(
            "SELECT id FROM txn_autocommit_gate WHERE id >= 1 ORDER BY id")));
    EXPECT_EQ(readyStatus(readUntilReady(owner)), 'T');

    asio::write(
        other,
        asio::buffer(simpleQuery(
            "SELECT value FROM txn_autocommit_gate WHERE id = 2")));
    const auto read_while_active = readUntilReady(other);
    EXPECT_EQ(readyStatus(read_while_active), 'I');
    const auto read_row = std::find_if(
        read_while_active.begin(), read_while_active.end(),
        [](const BackendMessage& message) {
            return message.type == 'D';
        });
    ASSERT_NE(read_row, read_while_active.end());
    EXPECT_EQ(decodeDataRow(*read_row).front(), "unchanged");

    asio::write(
        other,
        asio::buffer(simpleQuery(
            "UPDATE txn_autocommit_gate SET value = 'mutated' "
            "WHERE id = 2")));
    const auto blocked = readUntilReady(other);
    EXPECT_EQ(readyStatus(blocked), 'I');
    const auto blocked_error = std::find_if(
        blocked.begin(), blocked.end(),
        [](const BackendMessage& message) {
            return message.type == 'E';
        });
    ASSERT_NE(blocked_error, blocked.end());
    EXPECT_EQ(errorResponseField(*blocked_error, 'C'), "40001");
    EXPECT_FALSE(std::any_of(
        blocked.begin(), blocked.end(),
        [](const BackendMessage& message) {
            return message.type == 'C';
        }));

    const auto unchanged = sql_executor_->execute(
        "SELECT value FROM txn_autocommit_gate WHERE id = 2", {});
    ASSERT_TRUE(unchanged)
        << (unchanged ? "" : unchanged.error().context());
    ASSERT_EQ(unchanged->rows.size(), 1U);
    EXPECT_EQ(unchanged->rows.front()[0], "unchanged");

    asio::write(owner, asio::buffer(simpleQuery("ROLLBACK")));
    EXPECT_EQ(readyStatus(readUntilReady(owner)), 'I');

    asio::write(
        other,
        asio::buffer(simpleQuery(
            "UPDATE txn_autocommit_gate SET value = 'mutated' "
            "WHERE id = 2")));
    const auto retry = readUntilReady(other);
    EXPECT_EQ(readyStatus(retry), 'I');
    expectCommandTag(retry, "UPDATE 1");

    const auto after_retry = sql_executor_->execute(
        "SELECT value FROM txn_autocommit_gate WHERE id = 2", {});
    ASSERT_TRUE(after_retry)
        << (after_retry ? "" : after_retry.error().context());
    ASSERT_EQ(after_retry->rows.size(), 1U);
    EXPECT_EQ(after_retry->rows.front()[0], "mutated");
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

TEST_F(PostgresWireListenerTest,
       ExtendedErrorSkipsToSyncAndUnsupportedBindFormatIsRejected) {
    startListener();
    auto socket = connectClient();
    asio::write(socket, asio::buffer(makeStartupMessage()));
    waitForReady(socket);

    std::vector<std::uint8_t> parse_payload(1, 0);
    parse_payload.insert(
        parse_payload.end(),
        {'C', 'R', 'E', 'A', 'T', 'E', ' ', 'T', 'A', 'B', 'L', 'E', ' ',
         'f', 'r', 'a', 'm', 'e', '_', 'e', 'r', 'r', 'o', 'r', ' ',
         '(', 'i', 'd', ' ', 'B', 'I', 'G', 'I', 'N', 'T', ' ', 'P',
         'R', 'I', 'M', 'A', 'R', 'Y', ' ', 'K', 'E', 'Y', ')', 0});
    appendU16(parse_payload, 0);
    asio::write(
        socket, asio::buffer(frontendMessage('P', std::move(parse_payload))));

    std::vector<std::uint8_t> invalid_bind;
    invalid_bind.insert(invalid_bind.end(), {0, 0});
    appendU16(invalid_bind, 1);
    appendU16(invalid_bind, 2);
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

TEST_F(PostgresWireListenerTest,
       TwoWorkerBeginStopRaceRollsBackAndReleasesAdmission) {
    ASSERT_TRUE(sql_executor_->execute(
        "CREATE TABLE txn_two_worker_race "
        "(id BIGINT PRIMARY KEY, value TEXT)",
        {}));
    startListener(2);
    auto socket = connectClient();
    asio::write(socket, asio::buffer(makeStartupMessage()));
    waitForReady(socket);

    asio::write(socket, asio::buffer(simpleQuery("BEGIN")));
    EXPECT_EQ(readyStatus(readUntilReady(socket)), 'T');
    const auto insert = simpleQuery(
        "INSERT INTO txn_two_worker_race (id, value) "
        "VALUES (1, 'must-rollback')");
    std::atomic<bool> writer_started{false};
    std::thread writer([&] {
        boost::system::error_code ignored;
        writer_started.store(true, std::memory_order_release);
        asio::write(socket, asio::buffer(insert), ignored);
    });
    while (!writer_started.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }
    listener_->stop();
    writer.join();

    EXPECT_FALSE(listener_->isRunning());
    EXPECT_EQ(listener_->activeSessionCount(), 0);
    const auto persisted = sql_executor_->execute(
        "SELECT id, value FROM txn_two_worker_race", {});
    ASSERT_TRUE(persisted)
        << (persisted ? "" : persisted.error().context());
    EXPECT_TRUE(persisted->rows.empty());

    const auto after_stop = sql_executor_->beginTransaction(
        themis::IsolationLevel::SERIALIZABLE);
    ASSERT_TRUE(after_stop)
        << (after_stop ? "" : after_stop.error().context());
    ASSERT_TRUE(sql_executor_->rollbackTransaction(*after_stop))
        << "the conservative SERIALIZABLE admission lease was retained";
}

}  // namespace

#else

TEST(PostgresWireListenerTest, DisabledAtBuildTime) {
    GTEST_SKIP()
        << "Build with THEMIS_ENABLE_POSTGRES_WIRE=ON for listener socket tests.";
}

#endif  // THEMIS_ENABLE_POSTGRES_WIRE
