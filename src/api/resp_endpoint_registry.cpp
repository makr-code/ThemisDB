/**
 * @file resp_endpoint_registry.cpp
 * @brief RESP3 command registry validation and immutable publication.
 */

#include "api/resp_endpoint_registry.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <utility>

namespace themis::api {
namespace {

std::string normalize(std::string_view text) {
  std::string normalized(text);
  std::transform(
      normalized.begin(), normalized.end(), normalized.begin(),
      [](unsigned char ch) { return static_cast<char>(std::toupper(ch)); });
  return normalized;
}

} // namespace

std::optional<std::string> RespEndpointRegistry::add(RespEndpoint endpoint) {
  if (frozen_) {
    return "RESP registry is immutable after freeze";
  }
  if (endpoint.owner_module.empty() || endpoint.command.empty() ||
      endpoint.minimum_arity == 0 ||
      endpoint.maximum_arity < endpoint.minimum_arity ||
      endpoint.argument_schema.empty() || !endpoint.handler) {
    return "invalid RESP endpoint registration";
  }
  endpoint.command = normalize(endpoint.command);
  const auto duplicate =
      std::find_if(pending_.begin(), pending_.end(), [&](const auto &existing) {
        return existing.command == endpoint.command;
      });
  if (duplicate != pending_.end()) {
    return "duplicate RESP command registration: " + endpoint.command;
  }
  pending_.push_back(std::move(endpoint));
  return std::nullopt;
}

std::shared_ptr<const RespEndpointRegistry::Snapshot>
RespEndpointRegistry::freeze(std::string &error) {
  if (snapshot_) {
    error.clear();
    return snapshot_;
  }

  constexpr std::array<std::string_view, 5> required{"HELLO", "AUTH", "PING",
                                                     "GET", "QUIT"};
  for (const auto command : required) {
    if (std::none_of(pending_.begin(), pending_.end(),
                     [&](const auto &endpoint) {
                       return endpoint.command == command;
                     })) {
      error =
          "missing required RESP command registration: " + std::string(command);
      return nullptr;
    }
  }
  if (pending_.size() != required.size()) {
    error = "RESP3 pilot registry must contain exactly HELLO, AUTH, PING, GET "
            "and QUIT";
    return nullptr;
  }

  std::sort(pending_.begin(), pending_.end(),
            [](const auto &left, const auto &right) {
              return left.command < right.command;
            });
  snapshot_ = Snapshot::create(std::move(pending_));
  frozen_ = true;
  error.clear();
  return snapshot_;
}

RespEndpointRegistry::Snapshot::Snapshot(ConstructionToken,
                                         std::vector<RespEndpoint> commands)
    : commands_(std::move(commands)) {
  for (const auto &endpoint : commands_) {
    by_command_.emplace(endpoint.command, &endpoint);
  }
}

std::shared_ptr<const RespEndpointRegistry::Snapshot>
RespEndpointRegistry::Snapshot::create(std::vector<RespEndpoint> commands) {
  return std::make_shared<Snapshot>(ConstructionToken{}, std::move(commands));
}

const RespEndpoint *
RespEndpointRegistry::Snapshot::find(std::string_view command) const {
  const auto found = by_command_.find(normalize(command));
  return found == by_command_.end() ? nullptr : found->second;
}

const std::vector<RespEndpoint> &
RespEndpointRegistry::Snapshot::commands() const noexcept {
  return commands_;
}

} // namespace themis::api
