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

    static json deny(McpServer& server, const std::string& operation_id,
                     const std::string& principal = "test-operator") {
        return server.handleAiDeny(operation_id, principal);
    }

    static json pending(McpServer& server) {
        return server.handleAiPendingApprovals();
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
};

} // namespace themis::server
