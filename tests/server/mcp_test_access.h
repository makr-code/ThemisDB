#pragma once

#include "server/mcp_server.h"
#include "security/ai_operation_guard.h"

namespace themis::server {

struct McpServerTestAccess {
    static constexpr std::size_t maxPendingApprovals() {
        return McpServer::kMaxPendingApprovals;
    }

    static json handleAiRollback(McpServer& server, const std::string& snapshot_id,
                                 const std::string& principal = "test-operator") {
        return server.handleAiRollback(snapshot_id, principal);
    }

    static json approve(McpServer& server, const std::string& operation_id,
                        const std::string& principal = "test-operator") {
        return server.handleAiApprove(operation_id, principal);
    }

    static json approveAuthorized(
        McpServer& server,
        const std::string& operation_id,
        const std::string& principal,
        const std::string& tenant_id,
        const std::string& credential_revision_handle) {
        return server.handleAiApprove(
            operation_id,
            McpServer::ApprovalIdentity{
                principal, tenant_id, credential_revision_handle});
    }

    static json deny(McpServer& server, const std::string& operation_id,
                     const std::string& principal = "test-operator") {
        return server.handleAiDeny(operation_id, principal);
    }

    static json pending(McpServer& server) {
        return server.handleAiPendingApprovals();
    }

    static json requesterContext(McpServer& server, const std::string& operation_id) {
        std::lock_guard lock(server.pending_approvals_mutex_);
        const auto it = server.pending_approvals_.find(operation_id);
        if (it == server.pending_approvals_.end()) {
            return json{{"found", false}};
        }
        const auto& approval = *it->second.binding;
        return {
            {"found", true},
            {"principal_id", approval.requester_id},
            {"tenant_id", approval.requester_tenant_id},
            {"groups", approval.requester_groups},
            {"credential_revision_handle",
             approval.requester_credential_revision_handle},
            {"operation", approval.operation},
            {"resource", approval.resource},
            {"handler_identity", approval.handler_identity}
        };
    }

    static json dispatchAuthenticated(
        McpServer& server, const json& request, const std::string& principal_id,
        const std::string& tenant_id, const std::vector<std::string>& groups,
        const std::string& credential_revision_handle = {}) {
        return server.handleProtocolRequest(
            request, principal_id, tenant_id, groups,
            credential_revision_handle);
    }

    static json dispatchAuthenticatedLocal(
        McpServer& server,
        const json& request,
        const std::string& principal_id,
        const std::string& tenant_id,
        const std::vector<std::string>& groups,
        const std::string& credential_revision_handle) {
        return server.handleProtocolRequestImpl(
            request, principal_id, tenant_id, groups,
            credential_revision_handle, false);
    }

    static bool alterPendingBinding(
        McpServer& server,
        const std::string& operation_id,
        bool alter_resource) {
        std::lock_guard lock(server.pending_approvals_mutex_);
        const auto it = server.pending_approvals_.find(operation_id);
        if (it == server.pending_approvals_.end()) {
            return false;
        }
        auto altered = *it->second.binding;
        if (alter_resource) {
            altered.resource += ":changed";
        } else if (altered.operation_args.contains("collection")) {
            altered.operation_args["collection"] = "changed";
        } else {
            altered.operation_args["key"] = "changed";
        }
        it->second.binding =
            std::make_shared<const McpServer::PendingApproval>(std::move(altered));
        return true;
    }

    static bool approvalMutexAvailable(McpServer& server) {
        std::unique_lock lock(server.pending_approvals_mutex_, std::try_to_lock);
        return lock.owns_lock();
    }

    static std::string clientInfo(McpServer& server) {
        std::lock_guard lock(server.registry_mutex_);
        return server.client_info_;
    }

    static std::optional<json> guard(McpServer& server, const std::string& tool, const json& args) {
        return server.checkOperationGuard(tool, args);
    }

    static json query(McpServer& server, const json& args) {
        return server.toolQuery(args);
    }

    static void setGuard(McpServer& server, const security::AiOperationGuard::Config& config) {
        server.operation_guard_ = std::make_unique<security::AiOperationGuard>(config);
    }

    static void clearGuard(McpServer& server) {
        server.operation_guard_.reset();
    }

    static void clearAuthorizationProviders(McpServer& server) {
        server.metadata_security_provider_.reset();
        server.policy_engine_ = nullptr;
        server.database_tenant_id_.clear();
    }

    static void clearCredentialProvider(McpServer& server) {
        server.auth_middleware_.reset();
    }

    static SchemaManager* schemaManager(const McpServer& server) {
        return server.schema_mgr_.get();
    }

    static SecondaryIndexManager* secondaryIndexManager(
        const McpServer& server) {
        return server.index_mgr_.get();
    }
};

} // namespace themis::server
