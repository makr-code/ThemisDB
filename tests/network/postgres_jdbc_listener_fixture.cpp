/**
 * @file postgres_jdbc_listener_fixture.cpp
 * @brief Real Session-backed listener process for the PostgreSQL JDBC smoke.
 */

#include "index/graph_index.h"
#include "index/secondary_index.h"
#include "index/vector_index.h"
#include "query/relational_sql_executor.h"
#include "server/postgres_wire_listener.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/transaction_manager.h"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <system_error>

int main(int argc, char** argv) {
#ifndef THEMIS_ENABLE_POSTGRES_WIRE
    static_cast<void>(argc);
    static_cast<void>(argv);
    std::cerr << "PostgreSQL wire support is disabled at build time\n";
    return 2;
#else
    const auto run_id =
        std::chrono::steady_clock::now().time_since_epoch().count();
    std::filesystem::path data_path =
        std::filesystem::temp_directory_path() /
        ("themis-postgres-jdbc-" + std::to_string(run_id));
    if (argc == 2 && std::string(argv[1]).size() > 0) {
        data_path = argv[1];
    } else if (argc != 1) {
        std::cerr << "usage: postgres_jdbc_listener_fixture [data-path]\n";
        return 2;
    }

    std::error_code error;
    std::filesystem::remove_all(data_path, error);
    error.clear();
    std::filesystem::create_directories(data_path, error);
    if (error) {
        std::cerr << "Cannot create fixture data directory: "
                  << error.message() << '\n';
        return 2;
    }

    themis::RocksDBWrapper::Config database_config;
    database_config.db_path = data_path.string();
    auto database = std::make_shared<themis::RocksDBWrapper>(
        database_config);
    if (!database->open()) {
        std::cerr << "Cannot open fixture RocksDB provider\n";
        return 2;
    }
    auto secondary =
        std::make_shared<themis::SecondaryIndexManager>(*database);
    auto graph =
        std::make_shared<themis::GraphIndexManager>(*database);
    auto vector =
        std::make_shared<themis::VectorIndexManager>(*database);
    auto transactions =
        std::make_shared<themis::TransactionManager>(
            *database, *secondary, *graph, *vector);
    auto sql =
        std::make_shared<themis::query::RelationalSqlExecutor>(
            database, secondary, transactions);

    themis::server::PostgresWireListener::Config config;
    config.host = "127.0.0.1";
    config.port = 0;
    config.worker_threads = 1;
    config.allow_insecure_trust = true;
    auto listener =
        std::make_shared<themis::server::PostgresWireListener>(
            config, sql);
    try {
        listener->start();
    } catch (const std::exception& exception) {
        std::cerr << "Cannot start PostgreSQL JDBC fixture: "
                  << exception.what() << '\n';
        return 2;
    }
    std::cout << "JDBC_FIXTURE_PORT="
              << listener->boundPort() << std::endl;

    std::string command;
    std::getline(std::cin, command);
    listener->stop();
    listener.reset();
    sql.reset();
    transactions.reset();
    vector.reset();
    graph.reset();
    secondary.reset();
    (void)database->close();
    database.reset();
    error.clear();
    std::filesystem::remove_all(data_path, error);
    return command == "stop" || command.empty() ? 0 : 2;
#endif
}
