/**
 * @file http_endpoint_registration.h
 * @brief Explicit narrow registration contract for HTTP endpoints.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#pragma once

#include <functional>
#include <string>
#include <unordered_map>

#include <boost/beast/http.hpp>

namespace themis::api {

using HttpStringRequest =
    boost::beast::http::request<boost::beast::http::string_body>;
using HttpStringResponse =
    boost::beast::http::response<boost::beast::http::string_body>;

/**
 * @brief One immutable HTTP endpoint contribution.
 */
struct HttpEndpointRegistration {
  /** @brief Module that owns the business operation and adapter. */
  std::string owner_module;
  /** @brief Stable capability/feature-gate identity. */
  std::string capability;
  /** @brief Public contract version. */
  std::string version;
  /** @brief Exact admitted HTTP method. */
  boost::beast::http::verb method;
  /** @brief Exact admitted path without query parameters. */
  std::string path;
  /** @brief Scope checked by the endpoint before provider execution. */
  std::string required_scope;
  /** @brief Exact resource or deterministic resource-selection rule. */
  std::string resource_rule;
  /** @brief Protocol adapter callback; owns no provider discovery. */
  std::function<HttpStringResponse(const HttpStringRequest &)> handler;
};

/**
 * @brief Deterministic registry for explicitly contributed HTTP endpoints.
 *
 * Duplicate method/path registrations throw before listener readiness. The
 * registry does not discover, construct, or authorize domain providers.
 */
class HttpEndpointRegistry {
public:
  /**
   * @brief Register one concrete endpoint contribution.
   * @param registration Complete endpoint metadata and callback.
   * @throws std::invalid_argument for an incomplete or colliding entry.
   * @throws std::logic_error after the registry is frozen.
   */
  void registerEndpoint(HttpEndpointRegistration registration);

  /**
   * @brief Freeze registration additions and reject an unfrozen host start.
   */
  void freeze();

  /**
   * @brief Resolve an exact method/path pair.
   * @param method HTTP method.
   * @param path Path without query string.
   * @return Borrowed registration, or nullptr if no exact contribution exists.
   * @warning The returned pointer is invalid after registry destruction.
   */
  [[nodiscard]] const HttpEndpointRegistration *
  find(boost::beast::http::verb method, const std::string &path) const;

  /**
   * @brief Report readiness of the immutable registry.
   * @return true after successful freeze.
   */
  [[nodiscard]] bool frozen() const noexcept;

private:
  std::unordered_map<std::string, HttpEndpointRegistration> endpoints_;
  bool frozen_{false};
};

} // namespace themis::api
