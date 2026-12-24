/**
 * @file bench_resp3_gates.cpp
 * @brief Focused RESP3 architecture performance evidence.
 */

#include <benchmark/benchmark.h>

#ifdef THEMIS_ENABLE_RESP3

#include "api/resp_builtin_endpoints.h"
#include "network/resp_protocol.h"
#include "network/resp_server.h"
#include "server/auth_middleware.h"

#include <boost/asio.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <initializer_list>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

namespace api = themis::api;
namespace net = themis::network;
using namespace std::chrono_literals;

std::string command(std::initializer_list<std::string_view> values) {
  std::string output = "*" + std::to_string(values.size()) + "\r\n";
  for (const auto value : values) {
    output += "$" + std::to_string(value.size()) + "\r\n";
    output.append(value);
    output += "\r\n";
  }
  return output;
}

std::shared_ptr<themis::AuthMiddleware> makeAuth() {
  auto auth = std::make_shared<themis::AuthMiddleware>();
  themis::AuthMiddleware::TokenConfig token;
  token.token = "resp3-benchmark-token";
  token.user_id = "resp3-benchmark-user";
  token.tenant_id = "resp3-benchmark-tenant";
  token.scopes = {"data:read"};
  auth->addToken(token);
  return auth;
}

std::shared_ptr<const api::RespEndpointRegistry::Snapshot>
makeSnapshot(std::shared_ptr<themis::AuthMiddleware> auth) {
  api::RespEndpointRegistry registry;
  const auto builtin_error = api::registerRespBuiltinEndpoints(registry, auth);
  if (builtin_error) {
    throw std::runtime_error(*builtin_error);
  }
  const auto get_error = registry.add(api::RespEndpoint{
      "benchmark", "GET", 3, 3, "GET collection key", "data:read", true,
      [](const api::RespCommandInvocation &) { return api::respNull(); }});
  if (get_error) {
    throw std::runtime_error(*get_error);
  }
  std::string error;
  auto snapshot = registry.freeze(error);
  if (!snapshot) {
    throw std::runtime_error(error);
  }
  return snapshot;
}

void benchmarkParser(benchmark::State &state) {
  const auto encoded = command({"GET", "people", "one"});
  for (auto _ : state) {
    net::RespCommandParser parser({256 * 1024, 16, 64 * 1024});
    std::vector<net::RespParsedCommand> parsed;
    const bool ok = parser.feed(
        std::span<const char>(encoded.data(), encoded.size()), parsed);
    benchmark::DoNotOptimize(ok);
    benchmark::DoNotOptimize(parsed);
  }
  state.SetLabel("RESP3-B01: parser <= 50 us");
}

void benchmarkRegistryLookup(benchmark::State &state) {
  auto snapshot = makeSnapshot(makeAuth());
  for (auto _ : state) {
    benchmark::DoNotOptimize(snapshot->find("get"));
  }
  state.SetLabel("RESP3-B02: registry lookup <= 1 us");
}

void benchmarkResponseEncoding(benchmark::State &state) {
  const std::string value(state.range(0), 'x');
  for (auto _ : state) {
    auto encoded = net::RespReplyEncoder::bulk(value);
    benchmark::DoNotOptimize(encoded);
  }
  state.SetLabel("RESP3-B03: bulk encode <= 10 us");
}

struct RoundTripServer {
  RoundTripServer()
      : auth(makeAuth()), snapshot(makeSnapshot(auth)),
        server(std::make_shared<net::RespServer>(
            [] {
              net::RespServer::Config config;
              config.port = 0;
              config.worker_threads = 1;
              config.max_connections = 1;
              config.idle_timeout = 5min;
              config.read_timeout = 1min;
              config.operation_timeout = 10s;
              return config;
            }(),
            snapshot, auth)),
        socket(io) {
    server->start();
    socket.connect(
        {boost::asio::ip::make_address("127.0.0.1"), server->boundPort()});
  }

  ~RoundTripServer() {
    boost::system::error_code ignored;
    socket.close(ignored);
    server->stop();
  }

  void ping() {
    static const std::string request = command({"PING"});
    boost::asio::write(socket, boost::asio::buffer(request));
    std::array<char, 7> response{};
    boost::asio::read(socket, boost::asio::buffer(response));
    benchmark::DoNotOptimize(response[0]);
  }

  std::shared_ptr<themis::AuthMiddleware> auth;
  std::shared_ptr<const api::RespEndpointRegistry::Snapshot> snapshot;
  std::shared_ptr<net::RespServer> server;
  boost::asio::io_context io;
  boost::asio::ip::tcp::socket socket;
};

void benchmarkPingRoundTrip(benchmark::State &state) {
  static RoundTripServer fixture;
  for (auto _ : state) {
    fixture.ping();
  }
  state.SetLabel("RESP3-B04: loopback PING <= 2 ms");
}

BENCHMARK(benchmarkParser)->Iterations(10000);
BENCHMARK(benchmarkRegistryLookup)->Iterations(100000);
BENCHMARK(benchmarkResponseEncoding)->Arg(64)->Arg(4096)->Iterations(10000);
BENCHMARK(benchmarkPingRoundTrip)->UseRealTime()->Iterations(1000);

} // namespace

#else

static void benchmarkResp3Disabled(benchmark::State &state) {
  for (auto _ : state) {
    state.SkipWithError("RESP3 compile-time capability is disabled");
  }
}

BENCHMARK(benchmarkResp3Disabled);

#endif
