#include <gtest/gtest.h>

#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "index/graph_index.h"
#include "sharding/entity_wal_outbox.h"
#include "storage/base_entity.h"
#include "storage/entity_occ.h"
#include "storage/entity_wal_outbox_schema.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/transaction_manager.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <csignal>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

using json = nlohmann::json;
using themis::BaseEntity;
using themis::GraphIndexManager;
using themis::RocksDBWrapper;
using themis::SecondaryIndexManager;
using themis::TransactionManager;
using themis::VectorIndexManager;
using themis::sharding::EntityWALOutboxRelay;
using themis::sharding::LSN;
using themis::sharding::WALManager;
using themis::sharding::WALManagerConfig;

std::string g_executable_path;

constexpr const char* kCollection = "wal_process_users";
constexpr const char* kPrimaryKey = "process-crash-user";
constexpr const char* kEmail = "process-crash@example.test";

struct ScenarioPaths {
    std::filesystem::path root;
    std::filesystem::path database;
    std::filesystem::path wal;
    std::filesystem::path marker;
};

[[nodiscard]] ScenarioPaths makeScenarioPaths(const std::string& name) {
    const auto nonce =
        std::chrono::steady_clock::now().time_since_epoch().count();
    const auto base = std::filesystem::temp_directory_path();
    for (int attempt = 0; attempt < 100; ++attempt) {
        const auto root =
            base / ("themis_entity_wal_process_" + name + "_" +
                    std::to_string(nonce) + "_" + std::to_string(attempt));
        std::error_code error;
        if (std::filesystem::create_directory(root, error)) {
            return ScenarioPaths{
                root,
                root / "rocksdb",
                root / "logical-wal",
                root / "crash-marker",
            };
        }
    }
    throw std::runtime_error("could not allocate process crash directory");
}

[[nodiscard]] RocksDBWrapper::Config databaseConfig(
    const ScenarioPaths& paths) {
    RocksDBWrapper::Config config;
    config.db_path = paths.database.string();
    config.enable_wal = true;
    config.enable_blobdb = false;
    config.enable_statistics = false;
    return config;
}

[[nodiscard]] WALManagerConfig walConfig(const ScenarioPaths& paths) {
    WALManagerConfig config;
    config.wal_directory = paths.wal.string();
    config.sync_on_write = true;
    return config;
}

[[nodiscard]] BaseEntity makeEntity() {
    BaseEntity entity;
    entity.setPrimaryKey(kPrimaryKey);
    entity.setField("email", kEmail);
    return entity;
}

[[nodiscard]] json makePayload(const BaseEntity& entity) {
    return {
        {"representation", "entity-v1"},
        {"collection", kCollection},
        {"primary_key", entity.getPrimaryKey()},
        {"entity", json::parse(entity.toJson())},
    };
}

[[nodiscard]] BaseEntity makeGraphEdge() {
    BaseEntity edge("process-crash-edge");
    edge.setField("id", std::string("process-crash-edge"));
    edge.setField("_from", std::string("process-crash-a"));
    edge.setField("_to", std::string("process-crash-b"));
    edge.setField("_graph", std::string("default"));
    return edge;
}

[[nodiscard]] json makeGraphPayload(const BaseEntity& edge) {
    return {
        {"representation", "graph-v1"},
        {"graph_id", "default"},
        {"object_type", "edge"},
        {"object_id", edge.getFieldAsString("id").value()},
        {"entity", json::parse(edge.toJson())},
    };
}

void writeMarker(const std::filesystem::path& path) {
    std::ofstream marker(path, std::ios::binary | std::ios::trunc);
    marker << "transaction-committed";
    marker.flush();
    if (!marker) {
        throw std::runtime_error("could not publish child crash marker");
    }
    marker.close();
}

void setEnvironment(const char* name, const std::string& value) {
#if defined(_WIN32)
    if (::_putenv_s(name, value.c_str()) != 0) {
        throw std::runtime_error("could not set process crash environment");
    }
#else
    if (::setenv(name, value.c_str(), 1) != 0) {
        throw std::runtime_error("could not set process crash environment");
    }
#endif
}

[[noreturn]] void waitForParentTermination() {
    for (;;) {
#if defined(_WIN32)
        ::Sleep(INFINITE);
#else
        ::pause();
#endif
    }
}

int runChild(
    const std::string& boundary,
    const std::filesystem::path& root) {
    ScenarioPaths paths{root, root / "rocksdb", root / "logical-wal",
                        root / "crash-marker"};

    auto storage = std::make_shared<RocksDBWrapper>(databaseConfig(paths));
    if (!storage->open()) {
        return 10;
    }
    auto secondary =
        std::make_shared<SecondaryIndexManager>(*storage);
    if (!secondary->createIndex(kCollection, "email").ok) {
        return 11;
    }
    auto graph = std::make_shared<GraphIndexManager>(*storage);
    auto vector = std::make_shared<VectorIndexManager>(*storage);
    auto transactions = std::make_shared<TransactionManager>(
        *storage, *secondary, *graph, *vector);

    const bool graph_domain = boundary.starts_with("graph-");
    const std::string phase =
        graph_domain ? boundary.substr(6) : boundary;
    const auto transaction_id = transactions->beginTransaction();
    auto transaction = transactions->getTransaction(transaction_id);
    if (!transaction) {
        return 12;
    }
    uint64_t operation_id = 0;
    if (graph_domain) {
        const auto edge = makeGraphEdge();
        if (!transaction->addEdge(edge).ok ||
            !transaction->stageGraphWALOutbox(
                "INSERT", makeGraphPayload(edge).dump(),
                operation_id).ok ||
            operation_id != 1) {
            return 13;
        }
    } else {
        const auto entity = makeEntity();
        if (!transaction->putEntity(kCollection, entity).ok ||
            !transaction->stageEntityWALOutbox(
                "INSERT", makePayload(entity).dump(),
                operation_id).ok ||
            operation_id != 1) {
            return 13;
        }
    }
    if (!transactions->commitTransaction(transaction_id).ok) {
        return 14;
    }

    if (phase == "after-transaction-commit") {
        writeMarker(paths.marker);
        waitForParentTermination();
    }
    if (phase != "after-wal-durable") {
        return 15;
    }

    auto wal = std::make_shared<WALManager>(walConfig(paths));
    EntityWALOutboxRelay relay(storage, wal);
    setEnvironment(
        "THEMIS_TEST_ENTITY_WAL_PAUSE_AFTER_DURABLE",
        paths.marker.string());
    (void)relay.publishPending();
    return 16;
}

#if defined(_WIN32)
std::wstring wideFromUtf8(const std::string& value) {
    const int length = ::MultiByteToWideChar(
        CP_UTF8, 0, value.data(), static_cast<int>(value.size()),
        nullptr, 0);
    if (length <= 0) {
        throw std::runtime_error("could not convert process argument");
    }
    std::wstring converted(static_cast<size_t>(length), L'\0');
    if (::MultiByteToWideChar(
            CP_UTF8, 0, value.data(), static_cast<int>(value.size()),
            converted.data(), length) != length) {
        throw std::runtime_error("could not convert process argument");
    }
    return converted;
}

std::wstring quoteCommandLineArgument(const std::string& value) {
    const auto wide = wideFromUtf8(value);
    if (wide.find_first_of(L" \t\r\n\v\"") == std::wstring::npos) {
        return wide;
    }
    std::wstring quoted = L"\"";
    size_t slashes = 0;
    for (const wchar_t ch : wide) {
        if (ch == L'\\') {
            ++slashes;
        } else if (ch == L'"') {
            quoted.append(slashes * 2 + 1, L'\\');
            quoted.push_back(L'"');
            slashes = 0;
        } else {
            quoted.append(slashes, L'\\');
            quoted.push_back(ch);
            slashes = 0;
        }
    }
    quoted.append(slashes * 2, L'\\');
    quoted.push_back(L'"');
    return quoted;
}
#endif

class ChildProcess {
public:
    ChildProcess(std::string boundary, std::filesystem::path root)
        : root_(std::move(root)) {
#if defined(_WIN32)
        std::wstring command = quoteCommandLineArgument(g_executable_path) +
            L" --entity-wal-outbox-crash-child " +
            quoteCommandLineArgument(boundary) + L" " +
            quoteCommandLineArgument(root_.string());
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION process{};
        auto executable = wideFromUtf8(g_executable_path);
        if (!::CreateProcessW(
                executable.c_str(), command.data(), nullptr, nullptr, FALSE,
                CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process)) {
            throw std::runtime_error(
                "could not create entity WAL crash child; error " +
                std::to_string(::GetLastError()));
        }
        process_ = process.hProcess;
        ::CloseHandle(process.hThread);
#else
        pid_ = ::fork();
        if (pid_ < 0) {
            throw std::runtime_error("could not fork entity WAL crash child");
        }
        if (pid_ == 0) {
            const auto root = root_.string();
            char* const arguments[] = {
                const_cast<char*>(g_executable_path.c_str()),
                const_cast<char*>("--entity-wal-outbox-crash-child"),
                const_cast<char*>(boundary.c_str()),
                const_cast<char*>(root.c_str()),
                nullptr,
            };
            ::execv(g_executable_path.c_str(), arguments);
            ::_exit(127);
        }
#endif
    }

    ChildProcess(const ChildProcess&) = delete;
    ChildProcess& operator=(const ChildProcess&) = delete;

    ChildProcess(ChildProcess&& other) noexcept
#if defined(_WIN32)
        : process_(std::exchange(
              other.process_, static_cast<HANDLE>(nullptr))),
          root_(std::move(other.root_)) {}
#else
        : pid_(std::exchange(other.pid_, -1)),
          root_(std::move(other.root_)) {}
#endif

    ~ChildProcess() {
        (void)terminateAndReap();
    }

    [[nodiscard]] bool waitForMarker(
        const std::filesystem::path& marker,
        std::chrono::seconds timeout = std::chrono::seconds(30)) {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (std::chrono::steady_clock::now() < deadline) {
            std::error_code error;
            if (std::filesystem::exists(marker, error)) {
                return true;
            }
            if (!isRunning()) {
                return false;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return false;
    }

    [[nodiscard]] bool terminateAndReap() {
#if defined(_WIN32)
        if (!process_) {
            return true;
        }
        DWORD exit_code = STILL_ACTIVE;
        if (::GetExitCodeProcess(process_, &exit_code) &&
            exit_code == STILL_ACTIVE &&
            !::TerminateProcess(process_, 0xDEADBEEF)) {
            return false;
        }
        if (::WaitForSingleObject(process_, 10'000) != WAIT_OBJECT_0) {
            return false;
        }
        const bool terminated =
            ::GetExitCodeProcess(process_, &exit_code) &&
            exit_code == static_cast<DWORD>(0xDEADBEEF);
        ::CloseHandle(process_);
        process_ = nullptr;
        return terminated;
#else
        if (pid_ <= 0) {
            return true;
        }
        const bool signalled = ::kill(pid_, SIGKILL) == 0;
        int status = 0;
        while (::waitpid(pid_, &status, 0) < 0 && errno == EINTR) {
        }
        pid_ = -1;
        return signalled && WIFSIGNALED(status) &&
               WTERMSIG(status) == SIGKILL;
#endif
    }

private:
    [[nodiscard]] bool isRunning() const {
#if defined(_WIN32)
        DWORD exit_code = STILL_ACTIVE;
        return process_ &&
               ::GetExitCodeProcess(process_, &exit_code) &&
               exit_code == STILL_ACTIVE;
#else
        int status = 0;
        const auto result = ::waitpid(pid_, &status, WNOHANG);
        return result == 0;
#endif
    }

#if defined(_WIN32)
    HANDLE process_ = nullptr;
#else
    pid_t pid_ = -1;
#endif
    std::filesystem::path root_;
};

struct ReopenedState {
    std::shared_ptr<RocksDBWrapper> storage;
    std::shared_ptr<SecondaryIndexManager> secondary;
    std::shared_ptr<WALManager> wal;
    json pending;
};

struct ReopenedGraphState {
    std::shared_ptr<RocksDBWrapper> storage;
    std::shared_ptr<GraphIndexManager> graph;
    std::shared_ptr<WALManager> wal;
    json pending;
};

[[nodiscard]] ReopenedState reopenAndVerifyAtomicCommit(
    const ScenarioPaths& paths) {
    auto storage = std::make_shared<RocksDBWrapper>(databaseConfig(paths));
    if (!storage->open()) {
        throw std::runtime_error("could not reopen RocksDB");
    }

    auto secondary =
        std::make_shared<SecondaryIndexManager>(*storage);

    std::string entity_bytes;
    const auto entity_read = storage->get(
        themis::KeySchema::makeRelationalKey(kCollection, kPrimaryKey));
    EXPECT_TRUE(entity_read);
    EXPECT_TRUE(entity_read.value());
    if (entity_read && entity_read.value()) {
        entity_bytes.assign(
            entity_read.value()->begin(), entity_read.value()->end());
    }
    if (!entity_bytes.empty()) {
        const auto recovered = BaseEntity::deserialize(
            kPrimaryKey,
            std::vector<uint8_t>(entity_bytes.begin(), entity_bytes.end()));
        EXPECT_EQ(json::parse(recovered.toJson()).at("email"), kEmail);
    }

    const auto [index_status, keys] =
        secondary->scanKeysEqual(kCollection, "email", kEmail);
    EXPECT_TRUE(index_status.ok);
    EXPECT_EQ(keys, (std::vector<std::string>{kPrimaryKey}));

    std::string occ_bytes;
    const auto occ_read = storage->get(
        themis::storage::makeEntityOCCVersionKey(
            kCollection, kPrimaryKey));
    EXPECT_TRUE(occ_read);
    EXPECT_TRUE(occ_read.value());
    if (occ_read && occ_read.value()) {
        occ_bytes.assign(occ_read.value()->begin(), occ_read.value()->end());
    }
    EXPECT_EQ(
        themis::storage::decodeEntityOCCVersion(
            std::vector<uint8_t>(occ_bytes.begin(), occ_bytes.end())),
        std::optional<uint64_t>(1));

    std::string sequence;
    const auto sequence_read = storage->get(
        std::string(themis::storage::kEntityWALOutboxSequenceKey));
    EXPECT_TRUE(sequence_read);
    EXPECT_TRUE(sequence_read.value());
    if (sequence_read && sequence_read.value()) {
        sequence.assign(
            sequence_read.value()->begin(), sequence_read.value()->end());
    }
    EXPECT_EQ(sequence, "1");

    const auto pending_key =
        themis::storage::entityWALOutboxPendingKey(1);
    std::string pending_bytes;
    const auto pending_read = storage->get(pending_key);
    EXPECT_TRUE(pending_read);
    EXPECT_TRUE(pending_read.value());
    if (pending_read && pending_read.value()) {
        pending_bytes.assign(
            pending_read.value()->begin(), pending_read.value()->end());
    }
    auto pending = json::parse(pending_bytes);
    EXPECT_EQ(pending.at("operation_id"), 1u);
    EXPECT_EQ(pending.at("state"), "pending");
    EXPECT_EQ(
        pending.at("wal_entry").at("transaction_id"),
        themis::storage::entityWALOutboxTransactionId(1));
    EXPECT_EQ(pending.at("wal_entry").at("data").at("entity_version"), 1u);

    auto wal = std::make_shared<WALManager>(walConfig(paths));
    return ReopenedState{
        std::move(storage), std::move(secondary), std::move(wal),
        std::move(pending)};
}

[[nodiscard]] ReopenedGraphState reopenAndVerifyGraphAtomicCommit(
    const ScenarioPaths& paths) {
    auto storage =
        std::make_shared<RocksDBWrapper>(databaseConfig(paths));
    if (!storage->open()) {
        throw std::runtime_error("could not reopen graph RocksDB");
    }
    auto graph =
        std::make_shared<GraphIndexManager>(*storage);
    const auto edge =
        storage->get("edge:process-crash-edge");
    const auto outgoing =
        storage->get("graph:out:process-crash-a:process-crash-edge");
    const auto incoming =
        storage->get("graph:in:process-crash-b:process-crash-edge");
    EXPECT_TRUE(edge);
    EXPECT_TRUE(edge.value());
    EXPECT_TRUE(outgoing);
    EXPECT_TRUE(outgoing.value());
    EXPECT_TRUE(incoming);
    EXPECT_TRUE(incoming.value());

    const auto pending_read = storage->get(
        themis::storage::entityWALOutboxPendingKey(1));
    EXPECT_TRUE(pending_read);
    EXPECT_TRUE(pending_read.value());
    std::string pending_bytes;
    if (pending_read && pending_read.value()) {
        pending_bytes.assign(
            pending_read.value()->begin(),
            pending_read.value()->end());
    }
    auto pending = json::parse(pending_bytes);
    EXPECT_EQ(
        pending.at("wal_entry").at("data").at("representation"),
        "graph-v1");
    auto wal = std::make_shared<WALManager>(walConfig(paths));
    return ReopenedGraphState{
        std::move(storage), std::move(graph), std::move(wal),
        std::move(pending)};
}

void verifyPublished(
    const std::shared_ptr<RocksDBWrapper>& storage,
    const LSN& expected_lsn) {
    const auto pending = storage->get(
        themis::storage::entityWALOutboxPendingKey(1));
    EXPECT_TRUE(pending);
    EXPECT_FALSE(pending.value());
    std::string bytes;
    const auto published_read = storage->get(
        themis::storage::entityWALOutboxPublishedKey(1));
    ASSERT_TRUE(published_read);
    ASSERT_TRUE(published_read.value());
    bytes.assign(
        published_read.value()->begin(), published_read.value()->end());
    const auto published = json::parse(bytes);
    EXPECT_EQ(published.at("state"), "published");
    EXPECT_EQ(published.at("operation_id"), 1u);
    EXPECT_EQ(published.at("wal_lsn"), expected_lsn.toString());
    EXPECT_EQ(
        published.at("wal_entry").at("transaction_id"),
        themis::storage::entityWALOutboxTransactionId(1));
}

TEST(EntityWALOutboxProcessCrashTest,
     RecoversAfterAtomicEntityCommitBeforeWalAppend) {
    auto paths = makeScenarioPaths("before-append");
    {
        ChildProcess child("after-transaction-commit", paths.root);
        ASSERT_TRUE(child.waitForMarker(paths.marker));
        ASSERT_TRUE(child.terminateAndReap());
    }

    auto state = reopenAndVerifyAtomicCommit(paths);
    EXPECT_TRUE(state.wal->readRange(state.wal->getOldestLSN()).empty());

    LSN stable_lsn;
    {
        EntityWALOutboxRelay relay(state.storage, state.wal);
        const auto publication = relay.publishPending();
        ASSERT_EQ(publication.records_published, 1u);
        ASSERT_TRUE(publication.tail_lsn.has_value());
        stable_lsn = *publication.tail_lsn;

        const auto entries =
            state.wal->readRange(state.wal->getOldestLSN());
        ASSERT_EQ(entries.size(), 1u);
        EXPECT_EQ(entries.front().lsn, stable_lsn);
        EXPECT_EQ(
            entries.front().transaction_id,
            themis::storage::entityWALOutboxTransactionId(1));
        verifyPublished(state.storage, stable_lsn);

        const auto already_published = relay.publishThrough(1);
        EXPECT_EQ(already_published.records_published, 0u);
        ASSERT_TRUE(already_published.tail_lsn.has_value());
        EXPECT_EQ(*already_published.tail_lsn, stable_lsn);
        EXPECT_EQ(
            state.wal->readRange(state.wal->getOldestLSN()).size(),
            1u);
    }

    state.wal.reset();
    state.secondary.reset();
    state.storage.reset();
    std::filesystem::remove_all(paths.root);
}

TEST(EntityWALOutboxProcessCrashTest,
     RecoversAfterDurableWalAppendBeforePublishedTransition) {
    auto paths = makeScenarioPaths("after-append");
    {
        ChildProcess child("after-wal-durable", paths.root);
        ASSERT_TRUE(child.waitForMarker(paths.marker));
        ASSERT_TRUE(child.terminateAndReap());
    }

    auto state = reopenAndVerifyAtomicCommit(paths);
    const auto durable_entries =
        state.wal->readRange(state.wal->getOldestLSN());
    ASSERT_EQ(durable_entries.size(), 1u);
    const auto stable_lsn = durable_entries.front().lsn;
    EXPECT_EQ(
        durable_entries.front().transaction_id,
        themis::storage::entityWALOutboxTransactionId(1));

    {
        EntityWALOutboxRelay relay(state.storage, state.wal);
        const auto publication = relay.publishPending();
        ASSERT_EQ(publication.records_published, 1u);
        ASSERT_TRUE(publication.tail_lsn.has_value());
        EXPECT_EQ(*publication.tail_lsn, stable_lsn);
        EXPECT_EQ(
            state.wal->readRange(state.wal->getOldestLSN()).size(),
            1u);
        verifyPublished(state.storage, stable_lsn);

        const auto repeated = relay.publishPending();
        EXPECT_EQ(repeated.records_published, 0u);
        EXPECT_EQ(
            state.wal->readRange(state.wal->getOldestLSN()).size(),
            1u);
    }

    state.wal.reset();
    state.secondary.reset();
    state.storage.reset();
    std::filesystem::remove_all(paths.root);
}

TEST(EntityWALOutboxProcessCrashTest,
     GraphRecoversAfterAtomicCommitBeforeWalAppend) {
    auto paths = makeScenarioPaths("graph-before-append");
    {
        ChildProcess child(
            "graph-after-transaction-commit", paths.root);
        ASSERT_TRUE(child.waitForMarker(paths.marker));
        ASSERT_TRUE(child.terminateAndReap());
    }
    auto state = reopenAndVerifyGraphAtomicCommit(paths);
    {
        EntityWALOutboxRelay relay(state.storage, state.wal);
        const auto publication = relay.publishPending();
        ASSERT_EQ(publication.records_published, 1u);
        ASSERT_TRUE(publication.tail_lsn.has_value());
        const auto entries =
            state.wal->readRange(state.wal->getOldestLSN());
        ASSERT_EQ(entries.size(), 1u);
        EXPECT_EQ(
            entries.front().data.at("representation"), "graph-v1");
        const auto edge_read =
            state.storage->get("edge:process-crash-edge");
        ASSERT_TRUE(edge_read);
        EXPECT_TRUE(edge_read.value());
        verifyPublished(state.storage, *publication.tail_lsn);
    }
    state.wal.reset();
    state.graph.reset();
    state.storage.reset();
    std::filesystem::remove_all(paths.root);
}

TEST(EntityWALOutboxProcessCrashTest,
     GraphRecoversDurableWalAppendBeforePublishedTransition) {
    auto paths = makeScenarioPaths("graph-after-append");
    {
        ChildProcess child(
            "graph-after-wal-durable", paths.root);
        ASSERT_TRUE(child.waitForMarker(paths.marker));
        ASSERT_TRUE(child.terminateAndReap());
    }
    auto state = reopenAndVerifyGraphAtomicCommit(paths);
    const auto entries =
        state.wal->readRange(state.wal->getOldestLSN());
    ASSERT_EQ(entries.size(), 1u);
    const auto stable_lsn = entries.front().lsn;
    {
        EntityWALOutboxRelay relay(state.storage, state.wal);
        const auto publication = relay.publishPending();
        ASSERT_EQ(publication.records_published, 1u);
        ASSERT_TRUE(publication.tail_lsn.has_value());
        EXPECT_EQ(*publication.tail_lsn, stable_lsn);
        verifyPublished(state.storage, stable_lsn);
    }
    state.wal.reset();
    state.graph.reset();
    state.storage.reset();
    std::filesystem::remove_all(paths.root);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc == 4 &&
        std::string(argv[1]) == "--entity-wal-outbox-crash-child") {
        try {
            return runChild(argv[2], argv[3]);
        } catch (const std::exception& error) {
            std::cerr << "entity WAL outbox crash child: "
                      << error.what() << '\n';
            return 90;
        }
    }

    g_executable_path =
        std::filesystem::absolute(argv[0]).string();
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
