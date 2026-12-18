#include <gtest/gtest.h>

#include "server/rocksdb_startup_config.h"
#include "server/server_listen_settings.h"

#include <map>
#include <string>

using json = nlohmann::json;
using themis::server::EnvLookupFn;
using themis::server::ServerListenCliOverrides;
using themis::server::resolveServerConfigPath;
using themis::server::resolveServerListenSettings;
using themis::server::resolveRocksDBStartupConfig;

namespace {

EnvLookupFn envFrom(std::map<std::string, std::string> vars) {
    return [vars = std::move(vars)](std::string_view name) -> std::optional<std::string> {
        const auto it = vars.find(std::string(name));
        if (it == vars.end()) {
            return std::nullopt;
        }
        return it->second;
    };
}

const json kConfig = json::parse(R"({
    "server":  {"host": "10.0.0.1", "port": 8080, "worker_threads": 4},
    "storage": {"rocksdb_path": "/var/lib/themis/data"}
})");

TEST(ServerListenSettings, DefaultsWhenNothingSet) {
    const auto r = resolveServerListenSettings({}, envFrom({}), std::nullopt);
    ASSERT_TRUE(r.ok) << r.error;
    EXPECT_EQ(r.settings.host, "0.0.0.0");
    EXPECT_EQ(r.settings.port, 8765);
    EXPECT_EQ(r.settings.data_dir, "./data/themis_server");
    EXPECT_EQ(r.settings.worker_threads, 0u);
    EXPECT_EQ(r.settings.port_source, "default");
}

TEST(ServerListenSettings, ConfigAppliesWhenNoCliOrEnv) {
    const auto r = resolveServerListenSettings({}, envFrom({}), kConfig);
    ASSERT_TRUE(r.ok) << r.error;
    EXPECT_EQ(r.settings.host, "10.0.0.1");
    EXPECT_EQ(r.settings.port, 8080);
    EXPECT_EQ(r.settings.data_dir, "/var/lib/themis/data");
    EXPECT_EQ(r.settings.worker_threads, 4u);
    EXPECT_EQ(r.settings.data_dir_source, "config.storage.rocksdb_path");
}

TEST(ServerListenSettings, EnvOverridesConfig) {
    const auto r = resolveServerListenSettings(
        {}, envFrom({{"THEMIS_PORT", "9000"}, {"THEMIS_DATA_DIR", "/data"},
                     {"THEMIS_HOST", "127.0.0.1"}, {"THEMIS_WORKER_THREADS", "2"}}),
        kConfig);
    ASSERT_TRUE(r.ok) << r.error;
    EXPECT_EQ(r.settings.port, 9000);
    EXPECT_EQ(r.settings.port_source, "env.THEMIS_PORT");
    EXPECT_EQ(r.settings.data_dir, "/data");
    EXPECT_EQ(r.settings.host, "127.0.0.1");
    EXPECT_EQ(r.settings.worker_threads, 2u);
}

TEST(ServerListenSettings, CliOverridesEnvAndConfig) {
    ServerListenCliOverrides cli;
    cli.port = 7000;
    cli.data_dir = "/cli/data";
    const auto r = resolveServerListenSettings(
        cli, envFrom({{"THEMIS_PORT", "9000"}, {"THEMIS_DATA_DIR", "/data"}}), kConfig);
    ASSERT_TRUE(r.ok) << r.error;
    EXPECT_EQ(r.settings.port, 7000);
    EXPECT_EQ(r.settings.port_source, "cli");
    EXPECT_EQ(r.settings.data_dir, "/cli/data");
    EXPECT_EQ(r.settings.host, "10.0.0.1");
}

TEST(ServerListenSettings, EmptyEnvValueIsIgnored) {
    const auto r = resolveServerListenSettings({}, envFrom({{"THEMIS_PORT", ""}}), kConfig);
    ASSERT_TRUE(r.ok) << r.error;
    EXPECT_EQ(r.settings.port, 8080);
}

TEST(ServerListenSettings, RejectsInvalidEnvPort) {
    for (const char* bad : {"0", "65536", "80a", "-1"}) {
        const auto r = resolveServerListenSettings({}, envFrom({{"THEMIS_PORT", bad}}), std::nullopt);
        EXPECT_FALSE(r.ok) << bad;
        EXPECT_NE(r.error.find("THEMIS_PORT"), std::string::npos);
    }
}

TEST(ServerListenSettings, RejectsInvalidConfigValues) {
    EXPECT_FALSE(resolveServerListenSettings({}, envFrom({}), json::parse(R"({"server":{"port":70000}})")).ok);
    EXPECT_FALSE(resolveServerListenSettings({}, envFrom({}), json::parse(R"({"server":{"port":"8080"}})")).ok);
    EXPECT_FALSE(resolveServerListenSettings({}, envFrom({}), json::parse(R"({"storage":{"rocksdb_path":""}})")).ok);
    EXPECT_FALSE(resolveServerListenSettings({}, envFrom({}), json::parse(R"({"server":{"worker_threads":-1}})")).ok);
}

TEST(ServerListenSettings, ConfigPathPrefersCliOverEnv) {
    const auto env = envFrom({{"THEMIS_CONFIG", "/etc/themis/config.yaml"}});
    EXPECT_EQ(resolveServerConfigPath(std::string("/tmp/cli.yaml"), env), "/tmp/cli.yaml");
    EXPECT_EQ(resolveServerConfigPath(std::nullopt, env), "/etc/themis/config.yaml");
    EXPECT_FALSE(resolveServerConfigPath(std::nullopt, envFrom({{"THEMIS_CONFIG", ""}})).has_value());
}

TEST(GrpcListenSettings, DefaultsTargetLoopbackOn50051) {
    const auto r = themis::server::resolveGrpcListenSettings(envFrom({}));
    ASSERT_TRUE(r.ok) << r.error;
    EXPECT_EQ(r.settings.listen_address, "0.0.0.0:50051");
    EXPECT_EQ(r.settings.web_backend_address, "127.0.0.1:50051");
}

TEST(GrpcListenSettings, WebBackendFollowsGrpcPortAndHost) {
    auto r = themis::server::resolveGrpcListenSettings(envFrom({{"THEMIS_WAL_GRPC_PORT", "6000"}}));
    ASSERT_TRUE(r.ok) << r.error;
    EXPECT_EQ(r.settings.web_backend_address, "127.0.0.1:6000");

    r = themis::server::resolveGrpcListenSettings(
        envFrom({{"THEMIS_WAL_GRPC_HOST", "10.1.2.3"}, {"THEMIS_WAL_GRPC_PORT", "6000"}}));
    ASSERT_TRUE(r.ok) << r.error;
    EXPECT_EQ(r.settings.listen_address, "10.1.2.3:6000");
    EXPECT_EQ(r.settings.web_backend_address, "10.1.2.3:6000");

    r = themis::server::resolveGrpcListenSettings(envFrom({{"THEMIS_GRPC_WEB_BACKEND", "grpc:7000"}}));
    ASSERT_TRUE(r.ok) << r.error;
    EXPECT_EQ(r.settings.web_backend_address, "grpc:7000");
}

TEST(GrpcListenSettings, RejectsInvalidPort) {
    for (const char* bad : {"0", "70000", "abc"}) {
        const auto r = themis::server::resolveGrpcListenSettings(envFrom({{"THEMIS_WAL_GRPC_PORT", bad}}));
        EXPECT_FALSE(r.ok) << bad;
        EXPECT_NE(r.error.find("THEMIS_WAL_GRPC_PORT"), std::string::npos);
    }
}

TEST(RocksDBStartupConfig, DefaultsReachWrapperUnchanged) {
    const auto resolved =
        resolveRocksDBStartupConfig("./data", 4, std::nullopt, {});
    ASSERT_TRUE(resolved.ok) << resolved.error;

    const themis::RocksDBWrapper wrapper(resolved.config);
    const auto& effective = wrapper.getConfig();
    EXPECT_EQ(effective.db_path, "./data");
    EXPECT_FALSE(effective.force_sync_on_write);
    EXPECT_EQ(effective.wal_bytes_per_sync, 0U);
    EXPECT_EQ(resolved.force_sync_source, "default");
    EXPECT_EQ(resolved.wal_bytes_per_sync_source, "default");
}

TEST(RocksDBStartupConfig, AcceptsYamlStyleSignedDurabilityIntegers) {
    const json config = {
        {"storage",
         {{"force_sync_on_write", true}, {"wal_bytes_per_sync", 1048576}}}};

    const auto resolved =
        resolveRocksDBStartupConfig("./edition-data", 4, config, {});
    ASSERT_TRUE(resolved.ok) << resolved.error;
    const themis::RocksDBWrapper wrapper(resolved.config);
    EXPECT_TRUE(wrapper.getConfig().force_sync_on_write);
    EXPECT_EQ(wrapper.getConfig().wal_bytes_per_sync, 1048576U);
}

TEST(RocksDBStartupConfig, EnvironmentOverridesConfigDurability) {
    const json config = {
        {"storage", {{"force_sync_on_write", false}}}};
    const auto env = envFrom({{"THEMIS_ROCKSDB_SYNC", "yes"}});

    const auto resolved =
        resolveRocksDBStartupConfig("./data", 4, config, env);
    ASSERT_TRUE(resolved.ok) << resolved.error;
    EXPECT_TRUE(resolved.config.force_sync_on_write);
    EXPECT_EQ(resolved.force_sync_source, "env.THEMIS_ROCKSDB_SYNC");
}

TEST(RocksDBStartupConfig, RejectsMalformedForceSyncValue) {
    for (const auto value : {json(1), json("true"), json(nullptr)}) {
        const json config = {
            {"storage", {{"force_sync_on_write", value}}}};
        const auto resolved =
            resolveRocksDBStartupConfig("./data", 4, config, {});
        EXPECT_FALSE(resolved.ok);
        EXPECT_NE(resolved.error.find("force_sync_on_write"),
                  std::string::npos);
    }
}

TEST(RocksDBStartupConfig, RejectsInvalidWalSyncIntegers) {
    for (const auto value :
         {json(-1), json(1.5), json("1048576"), json(true)}) {
        const json config = {
            {"storage", {{"wal_bytes_per_sync", value}}}};
        const auto resolved =
            resolveRocksDBStartupConfig("./data", 4, config, {});
        EXPECT_FALSE(resolved.ok);
        EXPECT_NE(resolved.error.find("wal_bytes_per_sync"),
                  std::string::npos);
    }
}

TEST(RocksDBStartupConfig, RejectsMalformedEnvironmentOverride) {
    const auto env = envFrom({{"THEMIS_ROCKSDB_SYNC", "sometimes"}});
    const auto resolved =
        resolveRocksDBStartupConfig("./data", 4, std::nullopt, env);
    EXPECT_FALSE(resolved.ok);
    EXPECT_NE(resolved.error.find("THEMIS_ROCKSDB_SYNC"),
              std::string::npos);
}

TEST(RocksDBStartupConfig, RejectsMalformedStorageSection) {
    const json config = {{"storage", json::array()}};
    const auto resolved =
        resolveRocksDBStartupConfig("./data", 4, config, {});
    EXPECT_FALSE(resolved.ok);
    EXPECT_EQ(resolved.error, "config.storage must be an object");
}

} // namespace
