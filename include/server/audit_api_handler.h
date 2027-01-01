/**
 * @file audit_api_handler.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include <string>
#include <memory>
#include <vector>
#include <climits>
#include <nlohmann/json.hpp>
#include "utils/audit_logger.h"
#include "security/encryption.h"
#include "utils/pki_client.h"

namespace themis {
namespace server {

struct AuditLogEntry {
    int64_t id;
    int64_t timestamp_ms;
    std::string user;
    std::string action;
    std::string entity_type;
    std::string entity_id;
    std::string old_value;
    std::string new_value;
    bool success;
    bool has_success = false;
    std::string ip_address;
    std::string session_id;
    std::string error_message;
    std::string payload_type;
    std::string verification_state = "unverified";
    std::string verification_error;
    
    /**
     * @brief To Json.
     * @return Return value.
     */
    nlohmann::json toJson() const;
};

struct AuditQueryFilter {
    int64_t start_ts_ms = 0;
    int64_t end_ts_ms = LLONG_MAX;
    std::string user;
    std::string action;
    std::string entity_type;
    std::string entity_id;
    bool success_only = false;
    int page = 1;
    int page_size = 100;
};

struct AuditVerificationSummary {
    std::size_t verified = 0;
    std::size_t failed = 0;

    [[nodiscard]] std::string status() const {
        return failed == 0 ? "verified" : (verified == 0 ? "failed" : "degraded");
    }
};


class AuditApiHandler {
public:
    /**
     * @brief Construct a strict audit reader bound to an external trust anchor.
     * @param enc Optional field decryption provider; encrypted records fail
     *        qualification when it is unavailable.
     * @param pki Provider used to verify record and checkpoint signatures.
     * @param log_path JSONL audit file to snapshot and qualify.
     * @param checkpoint_anchor_path Operator-provisioned signed checkpoint.
     * @throws No constructor I/O is performed; query/export operations report
     *         missing, corrupt, or mismatched evidence as failed qualification.
     */
    AuditApiHandler(std::shared_ptr<themis::FieldEncryption> enc,
                    std::shared_ptr<themis::utils::VCCPKIClient> pki,
                    const std::string& log_path,
                    const std::string& checkpoint_anchor_path);

    /**
     * @brief Query Audit Logs.
     * @param[in] filter Input parameter.
     * @return Return value.
     */
    nlohmann::json queryAuditLogs(const AuditQueryFilter& filter);
    
    /**
     * @brief Export Audit Logs Csv.
     * @param[in] filter Input parameter.
     * @return Return value.
     */
    std::string exportAuditLogsCsv(
        const AuditQueryFilter& filter,
        AuditVerificationSummary* verification = nullptr);

private:
    std::shared_ptr<themis::FieldEncryption> enc_;
    std::shared_ptr<themis::utils::VCCPKIClient> pki_;
    std::string log_path_;
    std::string checkpoint_anchor_path_;

    /**
     * @brief Read Audit Logs.
     * @param[in] filter Input parameter.
     * @return Return value.
     */
    std::vector<AuditLogEntry> readAuditLogs(
        const AuditQueryFilter& filter,
        std::size_t* verified_count = nullptr,
        std::size_t* failed_count = nullptr);
    
    /**
     * @brief Parse Log Line.
     * @param[in] j Input parameter.
     * @param[in] line_id Identifier of the line.
     * @return Return value.
     */
    AuditLogEntry parseLogLine(const nlohmann::json& j, int64_t line_id);
    
    static AuditLogEntry failedEntry(
        int64_t line_id, std::string state, std::string detail);
};

} // namespace server
} // namespace themis
