/**
 * @file schema_read_operation.cpp
 * @brief Canonical authorized schema read operation.
 */

// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "metadata/schema_read_operation.h"

#include "metadata/imetadata_security_provider.h"
#include "metadata/schema_manager.h"

#include <utility>

namespace themis::metadata {
namespace {

class SchemaManagerReadSource final : public ISchemaReadSource {
public:
    explicit SchemaManagerReadSource(std::shared_ptr<SchemaManager> manager)
        : manager_(std::move(manager)) {}

    [[nodiscard]] SchemaReadOutcome read(
        const SchemaReadRequest& request) override {
        if (!manager_) {
            return SchemaReadOutcome::failure(
                SchemaReadErrorCode::unavailable,
                "Schema provider is unavailable");
        }

        try {
            if (request.target == SchemaReadTarget::table) {
                const auto table = manager_->getTable(request.collection);
                if (!table) {
                    return SchemaReadOutcome::failure(
                        SchemaReadErrorCode::not_found,
                        "Schema for collection not found");
                }
                return SchemaReadOutcome::success({
                    request.target, request.resource, table->toJSON()});
            }

            return SchemaReadOutcome::success({
                request.target, request.resource, manager_->toJSON()});
        } catch (const std::exception& exception) {
            return SchemaReadOutcome::failure(
                SchemaReadErrorCode::backend_failure, exception.what());
        }
    }

private:
    std::shared_ptr<SchemaManager> manager_;
};

} // namespace

SchemaReadOutcome SchemaReadOutcome::success(SchemaReadResult value) {
    return {std::move(value), std::nullopt};
}

SchemaReadOutcome SchemaReadOutcome::failure(
    SchemaReadErrorCode code, std::string message) {
    return {std::nullopt, SchemaReadError{code, std::move(message)}};
}

bool SchemaReadOutcome::succeeded() const noexcept {
    return result.has_value() && !error.has_value();
}

SchemaReadOperation::SchemaReadOperation(
    std::shared_ptr<ISchemaReadSource> source,
    std::shared_ptr<const IMetadataSecurityProvider> security)
    : source_(std::move(source)), security_(std::move(security)) {}

SchemaReadOutcome SchemaReadOperation::read(
    const SchemaReadRequest& request) const {
    if (request.context.principal.empty() ||
        request.context.tenant_id.empty() ||
        request.resource.empty() ||
        (request.target == SchemaReadTarget::table &&
         request.collection.empty())) {
        return SchemaReadOutcome::failure(
            SchemaReadErrorCode::invalid_request,
            "Trusted schema read context is incomplete");
    }
    if (request.context.cancellation.stop_requested()) {
        return SchemaReadOutcome::failure(
            SchemaReadErrorCode::cancelled, "Schema read was cancelled");
    }
    if (request.context.deadline &&
        std::chrono::steady_clock::now() >= *request.context.deadline) {
        return SchemaReadOutcome::failure(
            SchemaReadErrorCode::deadline_exceeded,
            "Schema read deadline exceeded");
    }
    if (!source_ || !security_) {
        return SchemaReadOutcome::failure(
            SchemaReadErrorCode::unavailable,
            "Schema read provider is unavailable");
    }

    try {
        security_->assertPermission(
            request.context.principal,
            MetadataOperation::READ_SCHEMA,
            request.resource);
    } catch (const MetadataAccessDeniedException&) {
        return SchemaReadOutcome::failure(
            SchemaReadErrorCode::forbidden,
            "Metadata access denied");
    } catch (const std::exception&) {
        return SchemaReadOutcome::failure(
            SchemaReadErrorCode::backend_failure,
            "Metadata authorization provider failed");
    }

    auto outcome = source_->read(request);
    if (request.context.cancellation.stop_requested()) {
        return SchemaReadOutcome::failure(
            SchemaReadErrorCode::cancelled, "Schema read was cancelled");
    }
    if (request.context.deadline &&
        std::chrono::steady_clock::now() >= *request.context.deadline) {
        return SchemaReadOutcome::failure(
            SchemaReadErrorCode::deadline_exceeded,
            "Schema read deadline exceeded");
    }
    return outcome;
}

std::shared_ptr<ISchemaReadSource> makeSchemaManagerReadSource(
    std::shared_ptr<SchemaManager> manager) {
    return std::make_shared<SchemaManagerReadSource>(std::move(manager));
}

std::shared_ptr<SchemaReadOperation> makeSchemaReadOperation(
    std::shared_ptr<SchemaManager> manager,
    std::shared_ptr<const IMetadataSecurityProvider> security) {
    return std::make_shared<SchemaReadOperation>(
        makeSchemaManagerReadSource(std::move(manager)), std::move(security));
}

} // namespace themis::metadata
