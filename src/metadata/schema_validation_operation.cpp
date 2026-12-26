/**
 * @file schema_validation_operation.cpp
 * @brief Canonical authorized document validation against active schema metadata.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "metadata/schema_validation_operation.h"

#include "metadata/schema_read_operation.h"

#include <cmath>
#include <limits>
#include <string_view>
#include <utility>

namespace themis::metadata {
namespace {

enum class DeclaredType {
  string,
  integer,
  number,
  boolean,
  vector,
  binary,
  null
};

[[nodiscard]] std::optional<DeclaredType>
parseDeclaredType(std::string_view type) {
  if (type == "string") {
    return DeclaredType::string;
  }
  if (type == "integer") {
    return DeclaredType::integer;
  }
  if (type == "double") {
    return DeclaredType::number;
  }
  if (type == "boolean") {
    return DeclaredType::boolean;
  }
  if (type == "vector") {
    return DeclaredType::vector;
  }
  if (type == "binary") {
    return DeclaredType::binary;
  }
  if (type == "null") {
    return DeclaredType::null;
  }
  return std::nullopt;
}

[[nodiscard]] bool isFiniteNumber(const nlohmann::json &value) {
  if (!value.is_number()) {
    return false;
  }
  const auto number = value.get<double>();
  return std::isfinite(number);
}

[[nodiscard]] bool isVector(const nlohmann::json &value) {
  if (!value.is_array()) {
    return false;
  }
  constexpr auto float_max =
      static_cast<double>(std::numeric_limits<float>::max());
  for (const auto &item : value) {
    if (!isFiniteNumber(item)) {
      return false;
    }
    const auto number = item.get<double>();
    if (number < -float_max || number > float_max) {
      return false;
    }
  }
  return true;
}

[[nodiscard]] bool isBinary(const nlohmann::json &value) {
  if (value.is_binary()) {
    return true;
  }
  if (!value.is_array()) {
    return false;
  }
  for (const auto &item : value) {
    if (!item.is_number_integer()) {
      return false;
    }
    const auto byte = item.get<long long>();
    if (byte < 0 || byte > 255) {
      return false;
    }
  }
  return true;
}

[[nodiscard]] bool matchesDeclaredType(
    const nlohmann::json &value, DeclaredType type) {
  switch (type) {
  case DeclaredType::string:
    return value.is_string();
  case DeclaredType::integer:
    return value.is_number_integer();
  case DeclaredType::number:
    return value.is_number_float() && isFiniteNumber(value);
  case DeclaredType::boolean:
    return value.is_boolean();
  case DeclaredType::vector:
    return isVector(value);
  case DeclaredType::binary:
    return isBinary(value);
  case DeclaredType::null:
    return value.is_null();
  }
  return false;
}

[[nodiscard]] SchemaValidationErrorCode
mapSchemaReadError(SchemaReadErrorCode code) {
  switch (code) {
  case SchemaReadErrorCode::invalid_request:
    return SchemaValidationErrorCode::invalid_request;
  case SchemaReadErrorCode::unauthorized:
  case SchemaReadErrorCode::forbidden:
    return SchemaValidationErrorCode::forbidden;
  case SchemaReadErrorCode::unavailable:
    return SchemaValidationErrorCode::unavailable;
  case SchemaReadErrorCode::not_found:
    return SchemaValidationErrorCode::not_found;
  case SchemaReadErrorCode::deadline_exceeded:
    return SchemaValidationErrorCode::deadline_exceeded;
  case SchemaReadErrorCode::cancelled:
    return SchemaValidationErrorCode::cancelled;
  case SchemaReadErrorCode::backend_failure:
    return SchemaValidationErrorCode::backend_failure;
  }
  return SchemaValidationErrorCode::backend_failure;
}

} // namespace

SchemaValidationOutcome
SchemaValidationOutcome::success(SchemaValidationResult value) {
  return {std::move(value), std::nullopt};
}

SchemaValidationOutcome
SchemaValidationOutcome::failure(SchemaValidationErrorCode code,
                                 std::string message) {
  return {std::nullopt, SchemaValidationError{code, std::move(message)}};
}

bool SchemaValidationOutcome::succeeded() const noexcept {
  return result.has_value() && !error.has_value();
}

SchemaValidationOperation::SchemaValidationOperation(
    std::shared_ptr<SchemaReadOperation> schema_read)
    : schema_read_(std::move(schema_read)) {}

SchemaValidationOutcome SchemaValidationOperation::validate(
    const SchemaValidationRequest &request) const {
  if (request.context.principal.empty() || request.context.tenant_id.empty() ||
      request.context.credential_revision_handle.empty() ||
      request.collection.empty() || !request.document.is_object()) {
    return SchemaValidationOutcome::failure(
        SchemaValidationErrorCode::invalid_request,
        "Trusted schema validation input is incomplete");
  }
  if (request.context.cancellation.stop_requested()) {
    return SchemaValidationOutcome::failure(
        SchemaValidationErrorCode::cancelled,
        "Schema validation was cancelled");
  }
  if (request.context.deadline &&
      std::chrono::steady_clock::now() >= *request.context.deadline) {
    return SchemaValidationOutcome::failure(
        SchemaValidationErrorCode::deadline_exceeded,
        "Schema validation deadline exceeded");
  }
  if (!schema_read_) {
    return SchemaValidationOutcome::failure(
        SchemaValidationErrorCode::unavailable,
        "Schema validation provider is unavailable");
  }

  auto read = schema_read_->read(
      {request.context, SchemaReadTarget::table, request.collection,
       request.collection});
  if (!read.succeeded()) {
    return SchemaValidationOutcome::failure(
        mapSchemaReadError(read.error->code), read.error->message);
  }

  const auto &schema = read.result->value;
  if (!schema.is_object() || !schema.contains("properties") ||
      !schema["properties"].is_array()) {
    return SchemaValidationOutcome::failure(
        SchemaValidationErrorCode::backend_failure,
        "Active table schema has an invalid property declaration");
  }

  struct Property {
    std::string name;
    std::string type;
    bool nullable;
    DeclaredType declared_type;
  };
  std::vector<Property> properties;
  properties.reserve(schema["properties"].size());
  for (const auto &property : schema["properties"]) {
    if (!property.is_object() || !property.contains("name") ||
        !property["name"].is_string() ||
        !property.contains("type") ||
        !property["type"].is_string() ||
        !property.contains("nullable") ||
        !property["nullable"].is_boolean()) {
      return SchemaValidationOutcome::failure(
          SchemaValidationErrorCode::backend_failure,
          "Active table schema has an invalid property declaration");
    }
    const auto &name = property["name"].get_ref<const std::string &>();
    const auto &type = property["type"].get_ref<const std::string &>();
    const auto declared_type = parseDeclaredType(type);
    if (!declared_type) {
      return SchemaValidationOutcome::failure(
          SchemaValidationErrorCode::unsupported_type,
          "Unsupported declared type '" + type + "' for field '" + name +
              "'");
    }
    properties.push_back(
        {name, type, property["nullable"].get<bool>(), *declared_type});
  }

  std::vector<SchemaValidationFieldError> errors;
  for (const auto &property : properties) {
    const auto field = request.document.find(property.name);
    if (field == request.document.end()) {
      if (!property.nullable) {
        errors.push_back(
            {property.name,
             "Required field '" + property.name + "' is missing or null"});
      }
      continue;
    }
    if (field->is_null()) {
      if (!property.nullable && property.type != "null") {
        errors.push_back(
            {property.name,
             "Required field '" + property.name + "' is missing or null"});
      }
      continue;
    }
    if (!matchesDeclaredType(*field, property.declared_type)) {
      errors.push_back(
          {property.name, "Field '" + property.name +
                              "' must have declared type '" +
                              property.type + "'"});
    }
  }

  if (request.context.cancellation.stop_requested()) {
    return SchemaValidationOutcome::failure(
        SchemaValidationErrorCode::cancelled,
        "Schema validation was cancelled");
  }
  if (request.context.deadline &&
      std::chrono::steady_clock::now() >= *request.context.deadline) {
    return SchemaValidationOutcome::failure(
        SchemaValidationErrorCode::deadline_exceeded,
        "Schema validation deadline exceeded");
  }

  return SchemaValidationOutcome::success(
      {request.collection, errors.empty(), std::move(errors),
       "required_fields"});
}

std::shared_ptr<SchemaValidationOperation> makeSchemaValidationOperation(
    std::shared_ptr<SchemaReadOperation> schema_read) {
  return std::make_shared<SchemaValidationOperation>(std::move(schema_read));
}

} // namespace themis::metadata
