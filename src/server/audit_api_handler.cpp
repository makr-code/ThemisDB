/**
 * @file audit_api_handler.cpp
 * @brief Strict audit envelope reader for the HTTP audit API.
 */

#include "server/audit_api_handler.h"

#include "utils/audit_logger.h"
#include "utils/hash_util.h"
#include "utils/logger.h"
#include "utils/tracing.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <openssl/sha.h>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace themis {
namespace server {
namespace {

bool containsCaseInsensitive(const std::string& haystack, const std::string& needle) {
    if (needle.empty()) {
        return true;
    }
    return std::search(
               haystack.begin(), haystack.end(), needle.begin(), needle.end(),
               [](char left, char right) {
                   return std::tolower(static_cast<unsigned char>(left)) ==
                          std::tolower(static_cast<unsigned char>(right));
               }) != haystack.end();
}

std::vector<std::uint8_t> decodeBase64Strict(const std::string& encoded) {
    constexpr std::string_view alphabet =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    if (encoded.empty() || encoded.size() % 4 != 0) {
        throw std::runtime_error("Audit payload has invalid base64 length");
    }

    std::vector<std::uint8_t> decoded;
    decoded.reserve((encoded.size() / 4) * 3);
    for (std::size_t offset = 0; offset < encoded.size(); offset += 4) {
        const bool last = offset + 4 == encoded.size();
        std::array<std::uint32_t, 4> values{};
        std::uint8_t padding = 0;
        for (std::size_t index = 0; index < 4; ++index) {
            const char ch = encoded[offset + index];
            if (ch == '=') {
                if (!last || index < 2) {
                    throw std::runtime_error(
                        "Audit payload has invalid base64 padding");
                }
                ++padding;
            } else {
                if (padding != 0) {
                    throw std::runtime_error(
                        "Audit payload has data after base64 padding");
                }
                const auto position = alphabet.find(ch);
                if (position == std::string_view::npos) {
                    throw std::runtime_error(
                        "Audit payload has invalid base64 data");
                }
                values[index] = static_cast<std::uint32_t>(position);
            }
        }
        if (padding > 2 ||
            (padding == 2 && values[1] & 0x0fU) ||
            (padding == 1 && values[2] & 0x03U)) {
            throw std::runtime_error(
                "Audit payload has non-canonical base64 padding");
        }
        const std::uint32_t combined =
            (values[0] << 18) | (values[1] << 12) |
            (values[2] << 6) | values[3];
        decoded.push_back(static_cast<std::uint8_t>(combined >> 16));
        if (padding < 2) {
            decoded.push_back(static_cast<std::uint8_t>(combined >> 8));
        }
        if (padding == 0) {
            decoded.push_back(static_cast<std::uint8_t>(combined));
        }
    }
    return decoded;
}

std::string sha256Hex(const std::string& value) {
    std::array<unsigned char, SHA256_DIGEST_LENGTH> digest{};
    SHA256(reinterpret_cast<const unsigned char*>(value.data()), value.size(),
           digest.data());
    return themis::hash::bytes_to_hex(digest.data(), digest.size());
}

struct DecodedEnvelope {
    std::vector<std::uint8_t> payload_bytes;
    nlohmann::json event;
};

} // namespace

AuditApiHandler::AuditApiHandler(
    std::shared_ptr<themis::FieldEncryption> enc,
    std::shared_ptr<themis::utils::VCCPKIClient> pki,
    const std::string& log_path,
    const std::string& checkpoint_anchor_path)
    : enc_(std::move(enc)),
      pki_(std::move(pki)),
      log_path_(log_path),
      checkpoint_anchor_path_(checkpoint_anchor_path) {}

nlohmann::json AuditLogEntry::toJson() const {
    nlohmann::json j;
    j["id"] = id;
    if (timestamp_ms >= 0) {
        const auto tp = std::chrono::system_clock::time_point(
            std::chrono::milliseconds(timestamp_ms));
        const auto time = std::chrono::system_clock::to_time_t(tp);
        std::tm tm{};
#ifdef _WIN32
        gmtime_s(&tm, &time);
#else
        gmtime_r(&time, &tm);
#endif
        char buffer[32];
        std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%S", &tm);
        j["timestamp"] = std::string(buffer) + "Z";
    } else {
        j["timestamp"] = nullptr;
    }
    j["user"] = user;
    j["action"] = action;
    j["entityType"] = entity_type;
    j["entityId"] = entity_id;
    j["oldValue"] = old_value;
    j["newValue"] = new_value;
    j["success"] = has_success ? nlohmann::json(success) : nlohmann::json();
    j["ipAddress"] = ip_address;
    j["sessionId"] = session_id;
    j["errorMessage"] = error_message;
    j["payloadType"] = payload_type;
    j["verificationState"] = verification_state;
    j["trusted"] = verification_state == "verified";
    if (!verification_error.empty()) {
        j["verificationError"] = verification_error;
    }
    return j;
}

AuditLogEntry AuditApiHandler::failedEntry(
    int64_t line_id, std::string state, std::string detail) {
    AuditLogEntry entry;
    entry.id = line_id;
    entry.timestamp_ms = -1;
    entry.verification_state = std::move(state);
    entry.verification_error = std::move(detail);
    return entry;
}

AuditLogEntry AuditApiHandler::parseLogLine(
    const nlohmann::json& record, int64_t line_id) {
    if (!record.is_object() || !record.contains("ts") ||
        !record.at("ts").is_number_integer()) {
        return failedEntry(line_id, "malformed", "missing numeric ts");
    }
    if (!record.contains("payload") || !record.at("payload").is_object()) {
        return failedEntry(line_id, "malformed", "missing payload envelope");
    }

    DecodedEnvelope decoded;
    const auto& payload = record.at("payload");
    try {
        if (!payload.contains("type") || !payload.at("type").is_string()) {
            return failedEntry(line_id, "malformed", "missing payload type");
        }
        const auto type = payload.at("type").get<std::string>();
        if (type == "plaintext") {
            if (!payload.contains("data_b64") || !payload.at("data_b64").is_string()) {
                return failedEntry(line_id, "malformed", "plaintext payload missing data_b64");
            }
            decoded.payload_bytes =
                decodeBase64Strict(payload.at("data_b64").get<std::string>());
        } else if (type == "ciphertext") {
            if (!enc_) {
                auto failure = failedEntry(
                    line_id, "decryption_failed",
                    "encryption provider unavailable");
                failure.payload_type = "ciphertext";
                return failure;
            }
            for (const char* field :
                 {"key_id", "iv_b64", "ciphertext_b64", "tag_b64"}) {
                if (!payload.contains(field) || !payload.at(field).is_string()) {
                    return failedEntry(
                        line_id, "malformed",
                        std::string("ciphertext payload missing ") + field);
                }
            }
            if (!payload.contains("key_version") ||
                !payload.at("key_version").is_number_integer()) {
                return failedEntry(
                    line_id, "malformed", "ciphertext payload missing key_version");
            }
            try {
                auto blob = themis::EncryptedBlob::fromJson({
                    {"key_id", payload.at("key_id")},
                    {"key_version", payload.at("key_version")},
                    {"iv", payload.at("iv_b64")},
                    {"ciphertext", payload.at("ciphertext_b64")},
                    {"tag", payload.at("tag_b64")}});
                const auto plaintext = enc_->decrypt(blob);
                decoded.payload_bytes.assign(plaintext.begin(), plaintext.end());
            } catch (const std::exception& error) {
                auto failure = failedEntry(
                    line_id, "decryption_failed", error.what());
                failure.payload_type = "ciphertext";
                return failure;
            }
        } else {
            return failedEntry(line_id, "malformed", "unknown payload type");
        }
        decoded.event = nlohmann::json::parse(
            std::string(decoded.payload_bytes.begin(),
                        decoded.payload_bytes.end()));
        if (!decoded.event.is_object()) {
            return failedEntry(
                line_id, "malformed", "decoded event must be an object");
        }
    } catch (const std::exception& error) {
        return failedEntry(line_id, "malformed", error.what());
    }

    std::string verification_error;
    const std::string state = "signature_failed";
    try {
        if (!pki_ || !record.contains("signature") ||
            !record.at("signature").is_object()) {
            throw std::runtime_error("signature envelope unavailable");
        }
        const auto& signature = record.at("signature");
        themis::utils::SignatureResult result;
        if (!signature.value("ok", false)) {
            throw std::runtime_error("record was persisted without a valid signature");
        }
        result.ok = true;
        result.signature_id = signature.at("id").get<std::string>();
        result.algorithm = signature.at("algorithm").get<std::string>();
        result.signature_b64 = signature.at("sig_b64").get<std::string>();
        result.cert_serial = signature.at("cert_serial").get<std::string>();
        std::vector<std::uint8_t> hash_bytes;
        if (payload.at("type") == "ciphertext") {
            hash_bytes.reserve(
                decoded.payload_bytes.size() + payload.at("iv_b64").get<std::string>().size() +
                payload.at("tag_b64").get<std::string>().size());
            auto append_decoded = [&](const std::string& value) {
                const auto bytes = decodeBase64Strict(value);
                hash_bytes.insert(hash_bytes.end(), bytes.begin(), bytes.end());
            };
            append_decoded(payload.at("iv_b64").get<std::string>());
            append_decoded(payload.at("ciphertext_b64").get<std::string>());
            append_decoded(payload.at("tag_b64").get<std::string>());
        } else {
            hash_bytes.assign(
                decoded.payload_bytes.begin(), decoded.payload_bytes.end());
        }
        std::array<unsigned char, SHA256_DIGEST_LENGTH> digest{};
        SHA256(hash_bytes.data(), hash_bytes.size(), digest.data());
        std::vector<std::uint8_t> hash(
            digest.begin(), digest.end());
        if (!pki_->verifyHash(hash, result)) {
            throw std::runtime_error("PKI verification rejected the signature");
        }
    } catch (const std::exception& error) {
        verification_error = error.what();
    }

    AuditLogEntry entry;
    entry.id = line_id;
    entry.timestamp_ms = record.at("ts").get<int64_t>();
    entry.payload_type = payload.at("type").get<std::string>();
    entry.verification_state =
        verification_error.empty() ? "verified" : state;
    entry.verification_error = verification_error;
    const auto& event = decoded.event;
    entry.user = event.value("user", event.value("user_id", std::string()));
    entry.action = event.value(
        "action", event.value("event_type", std::string()));
    entry.entity_type = event.value("entity_type", std::string());
    entry.entity_id = event.value("entity_id", std::string());
    entry.old_value = event.value("old_value", std::string());
    entry.new_value = event.value("new_value", std::string());
    if (event.contains("success") && event.at("success").is_boolean()) {
        entry.success = event.at("success").get<bool>();
        entry.has_success = true;
    }
    entry.ip_address = event.value("ip_address", std::string());
    entry.session_id = event.value("session_id", std::string());
    entry.error_message = event.value("error", std::string());
    return entry;
}

std::vector<AuditLogEntry> AuditApiHandler::readAuditLogs(
    const AuditQueryFilter& filter,
    std::size_t* verified_count,
    std::size_t* failed_count) {
    std::ifstream log_input(log_path_, std::ios::binary);
    if (!log_input.is_open()) {
        throw std::runtime_error("Audit log is unavailable");
    }
    const std::string log_snapshot{
        std::istreambuf_iterator<char>(log_input),
        std::istreambuf_iterator<char>()};
    bool anchor_verified = true;
    try {
        themis::utils::AuditLogger::verifyAuditLogSnapshotAgainstCheckpointAnchor(
            pki_, log_snapshot, checkpoint_anchor_path_);
    } catch (const std::exception&) {
        anchor_verified = false;
    }
    std::size_t qualified_records = 0;
    const auto qualify = [&](AuditLogEntry& entry) {
        ++qualified_records;
        if (!anchor_verified && entry.verification_state == "verified") {
            entry.verification_state = "anchor_failed";
            entry.verification_error =
                "audit log does not match the external checkpoint anchor";
        }
        if (entry.verification_state == "verified") {
            if (verified_count) {
                ++*verified_count;
            }
        } else if (failed_count) {
            ++*failed_count;
        }
    };
    if (verified_count) {
        *verified_count = 0;
    }
    if (failed_count) {
        *failed_count = 0;
    }
    std::istringstream input(log_snapshot);

    std::vector<AuditLogEntry> entries;
    std::string line;
    int64_t line_id = 0;
    std::string expected_hash(64, '0');
    while (std::getline(input, line)) {
        ++line_id;
        if (line.empty()) {
            auto failure =
                failedEntry(line_id, "malformed", "empty audit record");
            qualify(failure);
            entries.push_back(std::move(failure));
            continue;
        }

        AuditLogEntry entry;
        nlohmann::json record;
        try {
            record = nlohmann::json::parse(line);
        } catch (const std::exception& error) {
            entry = failedEntry(line_id, "malformed", error.what());
            qualify(entry);
            entries.push_back(std::move(entry));
            continue;
        }

        const bool has_chain_fields =
            record.is_object() && record.contains("prev_hash") &&
            record.at("prev_hash").is_string() &&
            record.contains("chain_entry") &&
            record.at("chain_entry").is_number_unsigned();
        if (!has_chain_fields || record.at("prev_hash").get<std::string>() != expected_hash ||
            record.at("chain_entry").get<std::uint64_t>() !=
                static_cast<std::uint64_t>(line_id - 1)) {
            entry = parseLogLine(record, line_id);
            if (entry.verification_state == "verified") {
                entry.verification_state = "chain_failed";
                entry.verification_error =
                    "audit hash chain qualification failed";
            }
        } else {
            expected_hash = sha256Hex(
                expected_hash + record.dump());
            entry = parseLogLine(record, line_id);
        }

        // A record that cannot be decoded cannot be proven outside the filter
        // selection. Retain and qualify it so filters cannot manufacture a
        // verified aggregate.
        if (entry.timestamp_ms < 0) {
            qualify(entry);
            entries.push_back(std::move(entry));
            continue;
        }

        // Qualification is global evidence over the complete retained file.
        // Selection only controls which qualified payloads are returned.
        qualify(entry);
        if (entry.timestamp_ms >= 0 &&
            (entry.timestamp_ms < filter.start_ts_ms ||
             entry.timestamp_ms > filter.end_ts_ms)) {
            continue;
        }
        if ((!filter.user.empty() &&
             !containsCaseInsensitive(entry.user, filter.user)) ||
            (!filter.action.empty() &&
             !containsCaseInsensitive(entry.action, filter.action)) ||
            (!filter.entity_type.empty() &&
             !containsCaseInsensitive(entry.entity_type, filter.entity_type)) ||
            (!filter.entity_id.empty() &&
             !containsCaseInsensitive(entry.entity_id, filter.entity_id)) ||
            (filter.success_only && (!entry.has_success || !entry.success))) {
            continue;
        }
        entries.push_back(std::move(entry));
    }

    std::sort(entries.begin(), entries.end(),
              [](const AuditLogEntry& left, const AuditLogEntry& right) {
                  return left.timestamp_ms > right.timestamp_ms;
              });
    if (!anchor_verified && qualified_records == 0 && failed_count) {
        ++*failed_count;
    }
    return entries;
}

nlohmann::json AuditApiHandler::queryAuditLogs(const AuditQueryFilter& filter) {
    std::size_t verified = 0;
    std::size_t failed = 0;
    const auto all_entries = readAuditLogs(filter, &verified, &failed);
    const auto start = static_cast<std::size_t>(
        std::max(1, filter.page) - 1) * static_cast<std::size_t>(filter.page_size);
    const auto end = std::min(
        start + static_cast<std::size_t>(filter.page_size), all_entries.size());

    nlohmann::json result;
    result["entries"] = nlohmann::json::array();
    if (start < all_entries.size()) {
        auto span = Tracer::startSpan("queryAuditLogs");
        for (std::size_t index = start; index < end; ++index) {
            result["entries"].push_back(all_entries[index].toJson());
        }
    }
    result["verificationStatus"] =
        AuditVerificationSummary{verified, failed}.status();
    result["verification"] = {
        {"verified", verified},
        {"failed", failed}};
    result["totalCount"] = all_entries.size();
    result["page"] = filter.page;
    result["pageSize"] = filter.page_size;
    result["hasMore"] = end < all_entries.size();
    return result;
}

std::string AuditApiHandler::exportAuditLogsCsv(
    const AuditQueryFilter& filter,
    AuditVerificationSummary* verification) {
    std::size_t verified = 0;
    std::size_t failed = 0;
    const auto entries = readAuditLogs(filter, &verified, &failed);
    if (verification) {
        verification->verified = verified;
        verification->failed = failed;
    }
    std::ostringstream csv;
    csv << "Id,Timestamp,User,Action,EntityType,EntityId,OldValue,NewValue,"
           "Success,IpAddress,SessionId,ErrorMessage,PayloadType,"
           "VerificationState,VerificationError\n";
    const auto escape = [](const std::string& value) {
        std::string safe_value = value;
        const auto formula_at =
            safe_value.find_first_not_of(" \t\r\n");
        const bool formula_leading =
            formula_at != std::string::npos &&
            (safe_value[formula_at] == '=' ||
             safe_value[formula_at] == '+' ||
             safe_value[formula_at] == '-' ||
             safe_value[formula_at] == '@');
        if (formula_leading ||
            (!safe_value.empty() &&
             (safe_value.front() == '\t' || safe_value.front() == '\r'))) {
            safe_value.insert(safe_value.begin(), '\'');
        }
        if (safe_value.find_first_of(",\"\n") == std::string::npos) {
            return safe_value;
        }
        std::string escaped = "\"";
        for (const char ch : safe_value) {
            escaped += ch == '"' ? "\"\"" : std::string(1, ch);
        }
        return escaped + "\"";
    };
    for (const auto& entry : entries) {
        auto timestamp = entry.timestamp_ms >= 0
            ? std::to_string(entry.timestamp_ms)
            : std::string();
        csv << entry.id << ','
            << escape(timestamp) << ','
            << escape(entry.user) << ','
            << escape(entry.action) << ','
            << escape(entry.entity_type) << ','
            << escape(entry.entity_id) << ','
            << escape(entry.old_value) << ','
            << escape(entry.new_value) << ','
            << (entry.has_success ? (entry.success ? "true" : "false") : "") << ','
            << escape(entry.ip_address) << ','
            << escape(entry.session_id) << ','
            << escape(entry.error_message) << ','
            << escape(entry.payload_type) << ','
            << escape(entry.verification_state) << ','
            << escape(entry.verification_error) << '\n';
    }
    return csv.str();
}

} // namespace server
} // namespace themis
