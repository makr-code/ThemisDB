/**
 * @file server_listen_settings.h
 * @brief Resolution of themis_server listener, data-directory and config-file
 *        settings from CLI, environment, config file and built-in defaults.
 *
 * @note Header-only. Used by `src/main_server.cpp` and by container
 *       deployments (Docker/Kubernetes), which configure the server mainly via
 *       environment variables and a mounted config file.
 */

#pragma once

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

namespace themis::server {

/// @brief Built-in defaults used when no CLI/env/config value is present.
struct ServerListenDefaults {
    std::string host = "0.0.0.0";
    std::uint16_t port = 8765;
    std::string data_dir = "./data/themis_server";
    std::size_t worker_threads = 0; ///< 0 = auto (hardware concurrency)
};

/// @brief Values explicitly supplied on the command line (unset = not given).
struct ServerListenCliOverrides {
    std::optional<std::string> host;
    std::optional<std::uint16_t> port;
    std::optional<std::string> data_dir;
    std::optional<std::size_t> worker_threads;
};

/// @brief Effective listener settings plus the source of each value.
struct ServerListenSettings {
    std::string host;
    std::uint16_t port = 0;
    std::string data_dir;
    std::size_t worker_threads = 0;
    std::string host_source;
    std::string port_source;
    std::string data_dir_source;
    std::string worker_threads_source;
};

/// @brief Result of resolveServerListenSettings().
struct ServerListenResolution {
    bool ok = false;
    ServerListenSettings settings;
    std::string error; ///< Non-empty when ok == false.
};

/**
 * @brief Environment lookup callback.
 * @note Returns std::nullopt for unset variables. Empty values are treated as
 *       unset by the resolver so `-e THEMIS_PORT=` does not override config.
 */
using EnvLookupFn = std::function<std::optional<std::string>(std::string_view)>;

/// @brief Default EnvLookupFn backed by std::getenv.
[[nodiscard]] inline std::optional<std::string> processEnvLookup(std::string_view name) {
    const char* value = std::getenv(std::string(name).c_str());
    if (value == nullptr) {
        return std::nullopt;
    }
    return std::string(value);
}

namespace detail {

[[nodiscard]] inline std::optional<std::string> nonEmptyEnv(const EnvLookupFn& env, std::string_view name) {
    if (!env) {
        return std::nullopt;
    }
    auto value = env(name);
    if (!value || value->empty()) {
        return std::nullopt;
    }
    return value;
}

[[nodiscard]] inline std::optional<std::uint64_t> parseUnsigned(const std::string& text) {
    if (text.empty()) {
        return std::nullopt;
    }
    std::uint64_t value = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') {
            return std::nullopt;
        }
        value = value * 10 + static_cast<std::uint64_t>(c - '0');
        if (value > 0xFFFFFFFFull) {
            return std::nullopt;
        }
    }
    return value;
}

[[nodiscard]] inline const nlohmann::json* jsonAt(const std::optional<nlohmann::json>& config,
                                                  std::string_view section,
                                                  std::string_view key) {
    if (!config || !config->is_object()) {
        return nullptr;
    }
    const auto sec = config->find(std::string(section));
    if (sec == config->end() || !sec->is_object()) {
        return nullptr;
    }
    const auto it = sec->find(std::string(key));
    if (it == sec->end() || it->is_null()) {
        return nullptr;
    }
    return &(*it);
}

} // namespace detail

/**
 * @brief Resolve host, port, data directory and worker threads for themis_server.
 *
 * Precedence per value: CLI > environment > config file > built-in default.
 * This lets container images ship a default config file while operators still
 * override individual values with `-e THEMIS_PORT=...` or `--port`.
 *
 * | Value          | CLI            | Environment             | Config key              |
 * |----------------|----------------|-------------------------|-------------------------|
 * | host           | `--host`       | `THEMIS_HOST`           | `server.host`           |
 * | port           | `--port`       | `THEMIS_PORT`           | `server.port`           |
 * | data directory | `--data-dir`   | `THEMIS_DATA_DIR`       | `storage.rocksdb_path`  |
 * | worker threads | `--threads`    | `THEMIS_WORKER_THREADS` | `server.worker_threads` |
 *
 * @param cli Values explicitly provided on the command line.
 * @param env Environment lookup; may be empty to ignore the environment.
 *        Empty variable values are treated as unset.
 * @param config Parsed config file (JSON or YAML converted to JSON), if any.
 * @param defaults Built-in defaults used when no other source supplies a value.
 * @return Resolution with effective settings and per-value source labels
 *         (`cli`, `env.<NAME>`, `config.<path>`, `default`). `ok` is false and
 *         `error` names the offending source when a port is outside 1..65535,
 *         a numeric value is malformed, or a config value has the wrong type.
 * @note Pure function; does not throw for malformed input and is thread-safe as
 *       long as @p env is thread-safe.
 */
[[nodiscard]] inline ServerListenResolution resolveServerListenSettings(
    const ServerListenCliOverrides& cli,
    const EnvLookupFn& env,
    const std::optional<nlohmann::json>& config,
    const ServerListenDefaults& defaults = {}
) {
    ServerListenResolution result;
    auto& s = result.settings;
    auto fail = [&](std::string message) {
        result.ok = false;
        result.error = std::move(message);
        return result;
    };

    // host
    if (cli.host && !cli.host->empty()) {
        s.host = *cli.host;
        s.host_source = "cli";
    } else if (auto v = detail::nonEmptyEnv(env, "THEMIS_HOST")) {
        s.host = *v;
        s.host_source = "env.THEMIS_HOST";
    } else if (const auto* j = detail::jsonAt(config, "server", "host")) {
        if (!j->is_string() || j->get<std::string>().empty()) {
            return fail("config.server.host must be a non-empty string");
        }
        s.host = j->get<std::string>();
        s.host_source = "config.server.host";
    } else {
        s.host = defaults.host;
        s.host_source = "default";
    }

    // port
    auto valid_port = [](std::uint64_t p) { return p >= 1 && p <= 65535; };
    if (cli.port) {
        s.port = *cli.port;
        s.port_source = "cli";
    } else if (auto v = detail::nonEmptyEnv(env, "THEMIS_PORT")) {
        const auto parsed = detail::parseUnsigned(*v);
        if (!parsed || !valid_port(*parsed)) {
            return fail("env.THEMIS_PORT must be an integer in 1..65535, got '" + *v + "'");
        }
        s.port = static_cast<std::uint16_t>(*parsed);
        s.port_source = "env.THEMIS_PORT";
    } else if (const auto* j = detail::jsonAt(config, "server", "port")) {
        if (!j->is_number_integer() || j->get<std::int64_t>() < 1 || j->get<std::int64_t>() > 65535) {
            return fail("config.server.port must be an integer in 1..65535, got " + j->dump());
        }
        s.port = static_cast<std::uint16_t>(j->get<std::int64_t>());
        s.port_source = "config.server.port";
    } else {
        s.port = defaults.port;
        s.port_source = "default";
    }

    // data directory
    if (cli.data_dir && !cli.data_dir->empty()) {
        s.data_dir = *cli.data_dir;
        s.data_dir_source = "cli";
    } else if (auto v = detail::nonEmptyEnv(env, "THEMIS_DATA_DIR")) {
        s.data_dir = *v;
        s.data_dir_source = "env.THEMIS_DATA_DIR";
    } else if (const auto* j = detail::jsonAt(config, "storage", "rocksdb_path")) {
        if (!j->is_string() || j->get<std::string>().empty()) {
            return fail("config.storage.rocksdb_path must be a non-empty string");
        }
        s.data_dir = j->get<std::string>();
        s.data_dir_source = "config.storage.rocksdb_path";
    } else {
        s.data_dir = defaults.data_dir;
        s.data_dir_source = "default";
    }

    // worker threads
    if (cli.worker_threads) {
        s.worker_threads = *cli.worker_threads;
        s.worker_threads_source = "cli";
    } else if (auto v = detail::nonEmptyEnv(env, "THEMIS_WORKER_THREADS")) {
        const auto parsed = detail::parseUnsigned(*v);
        if (!parsed) {
            return fail("env.THEMIS_WORKER_THREADS must be a non-negative integer, got '" + *v + "'");
        }
        s.worker_threads = static_cast<std::size_t>(*parsed);
        s.worker_threads_source = "env.THEMIS_WORKER_THREADS";
    } else if (const auto* j = detail::jsonAt(config, "server", "worker_threads")) {
        if (!j->is_number_integer() || j->get<std::int64_t>() < 0) {
            return fail("config.server.worker_threads must be a non-negative integer, got " + j->dump());
        }
        s.worker_threads = static_cast<std::size_t>(j->get<std::int64_t>());
        s.worker_threads_source = "config.server.worker_threads";
    } else {
        s.worker_threads = defaults.worker_threads;
        s.worker_threads_source = "default";
    }

    result.ok = true;
    return result;
}

/**
 * @brief Resolve the explicit config file path.
 *
 * Precedence: `--config` CLI value > `THEMIS_CONFIG` environment variable.
 * When neither is set, the caller falls back to its default search paths.
 *
 * @param cli_config Value of `--config`, if given.
 * @param env Environment lookup; may be empty. Empty values are treated as unset.
 * @return Explicit config path, or std::nullopt when none was requested.
 *         An explicit path that cannot be read must be treated as a startup error
 *         by the caller (fail fast instead of silently using defaults).
 */
[[nodiscard]] inline std::optional<std::string> resolveServerConfigPath(
    const std::optional<std::string>& cli_config,
    const EnvLookupFn& env
) {
    if (cli_config && !cli_config->empty()) {
        return cli_config;
    }
    return detail::nonEmptyEnv(env, "THEMIS_CONFIG");
}

/// @brief Default port of the in-process gRPC server (WAL apply + ThemisDB API).
inline constexpr std::uint16_t kDefaultGrpcPort = 50051;

/// @brief Effective gRPC listener and the loopback address used by in-process clients.
struct GrpcListenSettings {
    std::string host = "0.0.0.0";
    std::uint16_t port = kDefaultGrpcPort;
    std::string listen_address;         ///< host:port passed to grpc::ServerBuilder.
    std::string web_backend_address;    ///< Target of the gRPC-Web proxy on the HTTP port.
};

/// @brief Result of resolveGrpcListenSettings().
struct GrpcListenResolution {
    bool ok = false;
    GrpcListenSettings settings;
    std::string error;
};

/**
 * @brief Resolve the gRPC listener and the gRPC-Web proxy backend from the environment.
 *
 * | Value             | Environment              | Default            |
 * |-------------------|--------------------------|--------------------|
 * | bind host         | `THEMIS_WAL_GRPC_HOST`   | `0.0.0.0`          |
 * | port              | `THEMIS_WAL_GRPC_PORT`   | `50051`            |
 * | gRPC-Web backend  | `THEMIS_GRPC_WEB_BACKEND`| `127.0.0.1:<port>` |
 *
 * The gRPC-Web proxy (`POST /grpc-web/*` on the HTTP port) forwards to the
 * in-process gRPC server, so its default backend follows `THEMIS_WAL_GRPC_PORT`.
 * When the gRPC host is a concrete address (not a wildcard), the proxy targets
 * that address instead of loopback.
 *
 * @param env Environment lookup; may be empty. Empty values are treated as unset.
 * @return `ok == false` with an error naming the variable when the port is not
 *         an integer in 1..65535. Pure function; never throws for bad input.
 */
[[nodiscard]] inline GrpcListenResolution resolveGrpcListenSettings(const EnvLookupFn& env) {
    GrpcListenResolution result;
    auto& s = result.settings;
    if (auto h = detail::nonEmptyEnv(env, "THEMIS_WAL_GRPC_HOST")) {
        s.host = *h;
    }
    if (auto p = detail::nonEmptyEnv(env, "THEMIS_WAL_GRPC_PORT")) {
        const auto parsed = detail::parseUnsigned(*p);
        if (!parsed || *parsed < 1 || *parsed > 65535) {
            result.error = "env.THEMIS_WAL_GRPC_PORT must be an integer in 1..65535, got '" + *p + "'";
            return result;
        }
        s.port = static_cast<std::uint16_t>(*parsed);
    }
    s.listen_address = s.host + ":" + std::to_string(s.port);
    if (auto backend = detail::nonEmptyEnv(env, "THEMIS_GRPC_WEB_BACKEND")) {
        s.web_backend_address = *backend;
    } else {
        const bool wildcard = s.host == "0.0.0.0" || s.host == "::" || s.host == "[::]";
        s.web_backend_address = (wildcard ? std::string("127.0.0.1") : s.host) + ":" + std::to_string(s.port);
    }
    result.ok = true;
    return result;
}

/// @brief Effective settings for the opt-in PostgreSQL wire listener.
struct PostgresListenSettings {
    bool enabled = false;
    std::string host = "127.0.0.1";
    std::uint16_t port = 5432;
    bool allow_insecure_trust = false;
    std::string enabled_source;
    std::string host_source;
    std::string port_source;
    std::string trust_source;
};

/// @brief Result of resolvePostgresListenSettings().
struct PostgresListenResolution {
    bool ok = false;
    PostgresListenSettings settings;
    std::string error;
};

/**
 * @brief Resolve the opt-in PostgreSQL wire listener configuration.
 * @param env Environment lookup; may be empty to ignore environment values.
 * @param config Parsed server configuration, if any.
 * @return `ok == false` for malformed booleans, ports, or bind addresses.
 * @note The listener is disabled unless `enabled` is explicitly true.
 *       Environment values override `protocols.postgres_wire`.
 */
[[nodiscard]] inline PostgresListenResolution resolvePostgresListenSettings(
    const EnvLookupFn& env,
    const std::optional<nlohmann::json>& config
) {
    PostgresListenResolution result;
    auto& settings = result.settings;

    auto fail = [&](std::string message) {
        result.ok = false;
        result.error = std::move(message);
        return result;
    };
    auto parse_bool = [](const std::string& text)
        -> std::optional<bool> {
        std::string normalized = text;
        std::transform(normalized.begin(), normalized.end(), normalized.begin(),
                       [](unsigned char c) {
                           return static_cast<char>(std::tolower(c));
                       });
        if (normalized == "1" || normalized == "true" ||
            normalized == "yes" || normalized == "on") {
            return true;
        }
        if (normalized == "0" || normalized == "false" ||
            normalized == "no" || normalized == "off") {
            return false;
        }
        return std::nullopt;
    };

    if (auto value = detail::nonEmptyEnv(env, "THEMIS_POSTGRES_WIRE_ENABLED")) {
        const auto parsed = parse_bool(*value);
        if (!parsed) {
            return fail(
                "env.THEMIS_POSTGRES_WIRE_ENABLED must be boolean, got '" +
                *value + "'");
        }
        settings.enabled = *parsed;
        settings.enabled_source = "env.THEMIS_POSTGRES_WIRE_ENABLED";
    } else if (const auto* node =
                   detail::jsonAt(config, "protocols", "postgres_wire")) {
        if (!node->is_object() || !node->contains("enabled") ||
            !(*node)["enabled"].is_boolean()) {
            return fail(
                "config.protocols.postgres_wire.enabled must be boolean");
        }
        settings.enabled = (*node)["enabled"].get<bool>();
        settings.enabled_source =
            "config.protocols.postgres_wire.enabled";
    } else {
        settings.enabled_source = "default";
    }

    if (auto value = detail::nonEmptyEnv(env, "THEMIS_POSTGRES_WIRE_HOST")) {
        settings.host = *value;
        settings.host_source = "env.THEMIS_POSTGRES_WIRE_HOST";
    } else if (const auto* node =
                   detail::jsonAt(config, "protocols", "postgres_wire")) {
        if (!node->is_object()) {
            return fail("config.protocols.postgres_wire must be an object");
        }
        if (const auto host = node->find("host"); host != node->end()) {
            if (!host->is_string() || host->get<std::string>().empty()) {
                return fail(
                    "config.protocols.postgres_wire.host must be a non-empty string");
            }
            settings.host = host->get<std::string>();
            settings.host_source = "config.protocols.postgres_wire.host";
        } else {
            settings.host_source = "default";
        }
    } else {
        settings.host_source = "default";
    }

    const auto valid_port = [](std::uint64_t value) {
        return value >= 1 && value <= 65535;
    };
    if (auto value = detail::nonEmptyEnv(env, "THEMIS_POSTGRES_WIRE_PORT")) {
        const auto parsed = detail::parseUnsigned(*value);
        if (!parsed || !valid_port(*parsed)) {
            return fail(
                "env.THEMIS_POSTGRES_WIRE_PORT must be an integer in 1..65535, got '" +
                *value + "'");
        }
        settings.port = static_cast<std::uint16_t>(*parsed);
        settings.port_source = "env.THEMIS_POSTGRES_WIRE_PORT";
    } else if (const auto* node =
                   detail::jsonAt(config, "protocols", "postgres_wire")) {
        if (!node->is_object()) {
            return fail("config.protocols.postgres_wire must be an object");
        }
        if (const auto port = node->find("port"); port != node->end()) {
            if (!port->is_number_integer() ||
                port->get<std::int64_t>() < 1 ||
                port->get<std::int64_t>() > 65535) {
                return fail(
                    "config.protocols.postgres_wire.port must be an integer in 1..65535");
            }
            settings.port =
                static_cast<std::uint16_t>(port->get<std::int64_t>());
            settings.port_source = "config.protocols.postgres_wire.port";
        } else {
            settings.port_source = "default";
        }
    } else {
        settings.port_source = "default";
    }

    if (auto value =
            detail::nonEmptyEnv(env, "THEMIS_POSTGRES_WIRE_ALLOW_INSECURE_TRUST")) {
        const auto parsed = parse_bool(*value);
        if (!parsed) {
            return fail(
                "env.THEMIS_POSTGRES_WIRE_ALLOW_INSECURE_TRUST must be boolean, got '" +
                *value + "'");
        }
        settings.allow_insecure_trust = *parsed;
        settings.trust_source =
            "env.THEMIS_POSTGRES_WIRE_ALLOW_INSECURE_TRUST";
    } else if (const auto* node =
                   detail::jsonAt(config, "protocols", "postgres_wire")) {
        if (!node->is_object()) {
            return fail("config.protocols.postgres_wire must be an object");
        }
        if (const auto trust = node->find("allow_insecure_trust");
            trust != node->end()) {
            if (!trust->is_boolean()) {
                return fail(
                    "config.protocols.postgres_wire.allow_insecure_trust must be boolean");
            }
            settings.allow_insecure_trust = trust->get<bool>();
            settings.trust_source =
                "config.protocols.postgres_wire.allow_insecure_trust";
        } else {
            settings.trust_source = "default";
        }
    } else {
        settings.trust_source = "default";
    }

    if (settings.enabled && !settings.allow_insecure_trust) {
        return fail(
            "enabled PostgreSQL wire listener requires explicit "
            "allow_insecure_trust=true until principal authentication is wired");
    }

    result.ok = true;
    return result;
}

/// @brief Effective bounded settings for the opt-in RESP3 listener.
struct Resp3ListenSettings {
    bool enabled = false;
    std::string host = "127.0.0.1";
    std::uint16_t port = 6380;
    std::size_t worker_threads = 2;
    std::size_t max_connections = 256;
    std::size_t max_frame_bytes = 256 * 1024;
    std::size_t max_commands_per_connection = 64;
    std::size_t max_arguments = 16;
    std::size_t max_argument_bytes = 64 * 1024;
    std::size_t max_result_bytes = 1024 * 1024;
    std::size_t max_write_queue_bytes = 2 * 1024 * 1024;
    std::chrono::milliseconds idle_timeout{std::chrono::minutes(5)};
    std::chrono::milliseconds read_timeout{std::chrono::seconds(30)};
    std::chrono::milliseconds operation_timeout{std::chrono::seconds(10)};
};

/// @brief Result of @ref resolveResp3ListenSettings.
struct Resp3ListenResolution {
    bool ok = false;
    Resp3ListenSettings settings;
    std::string error;
};

/**
 * @brief Resolve the explicitly opt-in `protocols.resp3` listener.
 * @param config Parsed runtime configuration, if any.
 * @return False for malformed values or limits outside production bounds.
 * @note Missing runtime configuration is an explicit disabled state. RESP3
 *       credentials are never accepted from environment variables by this
 *       resolver.
 */
[[nodiscard]] inline Resp3ListenResolution resolveResp3ListenSettings(
    const std::optional<nlohmann::json>& config) {
    Resp3ListenResolution result;
    auto& settings = result.settings;
    const auto* node = detail::jsonAt(config, "protocols", "resp3");
    if (!node) {
        result.ok = true;
        return result;
    }
    if (!node->is_object()) {
        result.error = "config.protocols.resp3 must be an object";
        return result;
    }
    const auto boolean = [&](const char* name, bool& destination) {
        const auto it = node->find(name);
        if (it == node->end()) {
            return true;
        }
        if (!it->is_boolean()) {
            result.error =
                std::string("config.protocols.resp3.") + name +
                " must be boolean";
            return false;
        }
        destination = it->get<bool>();
        return true;
    };
    if (!boolean("enabled", settings.enabled)) {
        return result;
    }
    if (const auto it = node->find("host"); it != node->end()) {
        if (!it->is_string() || it->get<std::string>().empty()) {
            result.error =
                "config.protocols.resp3.host must be a non-empty string";
            return result;
        }
        settings.host = it->get<std::string>();
    }

    const auto bounded = [&](const char* name, std::size_t low,
                             std::size_t high, std::size_t& destination) {
        const auto it = node->find(name);
        if (it == node->end()) {
            return true;
        }
        if (!it->is_number_integer() && !it->is_number_unsigned()) {
            result.error =
                std::string("config.protocols.resp3.") + name +
                " must be a non-negative integer";
            return false;
        }
        if (!it->is_number_unsigned() && it->get<std::int64_t>() < 0) {
            result.error =
                std::string("config.protocols.resp3.") + name +
                " must be a non-negative integer";
            return false;
        }
        const auto value = it->is_number_unsigned()
            ? it->get<std::uint64_t>()
            : static_cast<std::uint64_t>(it->get<std::int64_t>());
        if (value < low || value > high) {
            result.error =
                std::string("config.protocols.resp3.") + name +
                " is outside " + std::to_string(low) + ".." +
                std::to_string(high);
            return false;
        }
        destination = static_cast<std::size_t>(value);
        return true;
    };

    std::size_t port = settings.port;
    std::size_t idle_ms = 300000;
    std::size_t read_ms = 30000;
    std::size_t operation_ms = 10000;
    if (!bounded("port", 1, 65535, port) ||
        !bounded("worker_threads", 1, 16, settings.worker_threads) ||
        !bounded("max_connections", 1, 4096, settings.max_connections) ||
        !bounded("max_frame_bytes", 1024, 16 * 1024 * 1024,
                 settings.max_frame_bytes) ||
        !bounded("max_commands_per_connection", 1, 1024,
                 settings.max_commands_per_connection) ||
        !bounded("max_arguments", 1, 64, settings.max_arguments) ||
        !bounded("max_argument_bytes", 1, 1024 * 1024,
                 settings.max_argument_bytes) ||
        !bounded("max_result_bytes", 1, 16 * 1024 * 1024,
                 settings.max_result_bytes) ||
        !bounded("max_write_queue_bytes", 1024, 64 * 1024 * 1024,
                 settings.max_write_queue_bytes) ||
        !bounded("idle_timeout_ms", 100, 3600000, idle_ms) ||
        !bounded("read_timeout_ms", 100, 300000, read_ms) ||
        !bounded("operation_timeout_ms", 100, 300000, operation_ms)) {
        return result;
    }
    if (settings.max_argument_bytes > settings.max_frame_bytes) {
        result.error =
            "config.protocols.resp3.max_argument_bytes must not exceed max_frame_bytes";
        return result;
    }
    if (settings.enabled && settings.host != "127.0.0.1" &&
        settings.host != "::1") {
        result.error =
            "enabled RESP3 listener currently requires loopback host 127.0.0.1 or ::1";
        return result;
    }
    settings.port = static_cast<std::uint16_t>(port);
    settings.idle_timeout = std::chrono::milliseconds(idle_ms);
    settings.read_timeout = std::chrono::milliseconds(read_ms);
    settings.operation_timeout = std::chrono::milliseconds(operation_ms);
    result.ok = true;
    return result;
}

} // namespace themis::server
