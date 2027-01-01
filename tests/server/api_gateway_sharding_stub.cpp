#include "sharding/shard_router.h"

namespace themis::sharding {

ShardRouter::ShardRouter(
    std::shared_ptr<URNResolver> resolver,
    std::shared_ptr<RemoteExecutor> executor,
    const Config& config,
    std::shared_ptr<PrometheusMetrics> metrics,
    std::shared_ptr<TrueTime> truetime)
    : resolver_(std::move(resolver)),
      executor_(std::move(executor)),
      metrics_(std::move(metrics)),
      truetime_(std::move(truetime)),
      config_(config) {}

std::optional<nlohmann::json> ShardRouter::get(
    const URN&,
    std::optional<std::chrono::nanoseconds>) {
    return std::nullopt;
}

bool ShardRouter::put(const URN&, const nlohmann::json&) {
    return true;
}

bool ShardRouter::del(const URN&) {
    return true;
}

nlohmann::json ShardRouter::executeQuery(const std::string&) {
    return nlohmann::json::array();
}

std::vector<ShardResult> ShardRouter::scatterGather(const std::string&) {
    return {};
}

std::vector<ShardResult> ShardRouter::executeOnShards(
    const std::string&, const std::vector<std::string>&) {
    return {};
}

} // namespace themis::sharding
