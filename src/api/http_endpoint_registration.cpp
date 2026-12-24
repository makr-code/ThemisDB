/**
 * @file http_endpoint_registration.cpp
 * @brief Explicit HTTP endpoint registry implementation.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "api/http_endpoint_registration.h"

#include <stdexcept>
#include <utility>

namespace themis::api {
namespace {

std::string key(
    boost::beast::http::verb method, const std::string& path) {
    return std::to_string(static_cast<unsigned>(method)) + ":" + path;
}

} // namespace

void HttpEndpointRegistry::registerEndpoint(
    HttpEndpointRegistration registration) {
    if (frozen_) {
        throw std::logic_error("HTTP endpoint registry is frozen");
    }
    if (registration.owner_module.empty() ||
        registration.capability.empty() ||
        registration.version.empty() ||
        registration.path.empty() ||
        registration.required_scope.empty() ||
        registration.resource_rule.empty() ||
        !registration.handler) {
        throw std::invalid_argument("HTTP endpoint registration is incomplete");
    }
    const auto registration_key = key(registration.method, registration.path);
    if (!endpoints_.emplace(
            registration_key, std::move(registration)).second) {
        throw std::invalid_argument(
            "Duplicate HTTP endpoint registration: " + registration_key);
    }
}

void HttpEndpointRegistry::freeze() {
    frozen_ = true;
}

const HttpEndpointRegistration* HttpEndpointRegistry::find(
    boost::beast::http::verb method, const std::string& path) const {
    const auto it = endpoints_.find(key(method, path));
    return it == endpoints_.end() ? nullptr : &it->second;
}

bool HttpEndpointRegistry::frozen() const noexcept {
    return frozen_;
}

} // namespace themis::api
