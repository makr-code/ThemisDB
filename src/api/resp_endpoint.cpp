/**
 * @file resp_endpoint.cpp
 * @brief RESP command result constructors.
 */

#include "api/resp_endpoint.h"

#include <utility>

namespace themis::api {

RespCommandResult respSimple(std::string value) {
  return {RespCommandResult::Kind::SimpleString,
          std::move(value),
          {},
          std::nullopt};
}

RespCommandResult respBulk(std::string value) {
  return {
      RespCommandResult::Kind::BulkString, std::move(value), {}, std::nullopt};
}

RespCommandResult respNull() {
  return {RespCommandResult::Kind::Null, {}, {}, std::nullopt};
}

RespCommandResult respError(std::string error_code, std::string message) {
  return {RespCommandResult::Kind::Error, std::move(message),
          std::move(error_code), std::nullopt};
}

} // namespace themis::api
