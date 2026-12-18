/**
 * @file peer_admission_descriptor.cpp
 * @brief Strict canonical and authenticated Phase B peer admission handling.
 */

#include "sharding/peer_admission_descriptor.h"

#include <openssl/evp.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

namespace themis::sharding {
namespace {

using Json = nlohmann::json;
using OrderedJson = nlohmann::ordered_json;

constexpr std::string_view kIdentityProperty =
    "x509_subject_alternative_name";
constexpr std::size_t kMaxIdentifierBytes = 128;

[[nodiscard]] bool isIdentifier(std::string_view value) {
    if (value.empty() || value.size() > kMaxIdentifierBytes) {
        return false;
    }
    return std::all_of(value.begin(), value.end(), [](const char raw) {
        const auto byte = static_cast<unsigned char>(raw);
        return (byte >= 'A' && byte <= 'Z') ||
               (byte >= 'a' && byte <= 'z') ||
               (byte >= '0' && byte <= '9') ||
               byte == '_' || byte == '-' || byte == '.' || byte == ':';
    });
}

void requireIdentifier(std::string_view value, std::string_view name) {
    const auto is_ascii_alphanumeric = [](const unsigned char byte) {
        return (byte >= 'A' && byte <= 'Z') ||
               (byte >= 'a' && byte <= 'z') ||
               (byte >= '0' && byte <= '9');
    };
    if (!isIdentifier(value) ||
        !is_ascii_alphanumeric(
            static_cast<unsigned char>(value.front()))) {
        throw std::invalid_argument(
            std::string(name) + " must be a canonical 1-128 byte identifier");
    }
}

[[nodiscard]] bool isLowercaseHex(std::string_view value,
                                 std::size_t exact_size) {
    return value.size() == exact_size &&
           std::all_of(value.begin(), value.end(), [](const char ch) {
               return (ch >= '0' && ch <= '9') ||
                      (ch >= 'a' && ch <= 'f');
           });
}

[[nodiscard]] bool isDnsSan(std::string_view value) {
    if (value.empty() || value.size() > 253 || value.front() == '.' ||
        value.back() == '.') {
        return false;
    }
    std::size_t label_start = 0;
    while (label_start < value.size()) {
        const auto dot = value.find('.', label_start);
        const auto end = dot == std::string_view::npos ? value.size() : dot;
        const auto label = value.substr(label_start, end - label_start);
        if (label.empty() || label.size() > 63 || label.front() == '-' ||
            label.back() == '-' ||
            !std::all_of(label.begin(), label.end(), [](const char ch) {
                return (ch >= 'a' && ch <= 'z') ||
                       (ch >= '0' && ch <= '9') || ch == '-';
            })) {
            return false;
        }
        if (dot == std::string_view::npos) {
            return true;
        }
        label_start = dot + 1;
    }
    return false;
}

[[nodiscard]] std::pair<std::string_view, std::uint16_t>
parseEndpoint(std::string_view endpoint) {
    const auto colon = endpoint.rfind(':');
    if (colon == std::string_view::npos || endpoint.find(':') != colon ||
        colon == 0 || colon + 1 == endpoint.size()) {
        throw std::invalid_argument(
            "peer endpoint must be exactly lowercase-dns-san:port");
    }
    const auto host = endpoint.substr(0, colon);
    if (!isDnsSan(host)) {
        throw std::invalid_argument(
            "peer endpoint host must be a canonical lowercase DNS SAN");
    }
    const auto port_text = endpoint.substr(colon + 1);
    if (port_text.size() > 5 ||
        !std::all_of(port_text.begin(), port_text.end(), [](const char ch) {
            return ch >= '0' && ch <= '9';
        })) {
        throw std::invalid_argument("peer endpoint port must be decimal");
    }
    std::uint32_t port = 0;
    for (const char digit : port_text) {
        port = port * 10 + static_cast<unsigned>(digit - '0');
        if (port > 65535) {
            throw std::invalid_argument("peer endpoint port is out of range");
        }
    }
    if (port == 0 || (port_text.size() > 1 && port_text.front() == '0')) {
        throw std::invalid_argument("peer endpoint port is not canonical");
    }
    return {host, static_cast<std::uint16_t>(port)};
}

[[nodiscard]] bool exactFields(
    const Json& value, std::initializer_list<std::string_view> fields) {
    if (!value.is_object() || value.size() != fields.size()) {
        return false;
    }
    return std::all_of(fields.begin(), fields.end(), [&](std::string_view field) {
        return value.contains(std::string(field));
    });
}

[[nodiscard]] Json parseStrictJson(std::string_view text) {
    std::vector<std::set<std::string>> keys;
    bool duplicate = false;
    const auto callback = [&keys, &duplicate](
                              int, Json::parse_event_t event, Json& parsed) {
        if (event == Json::parse_event_t::object_start) {
            keys.emplace_back();
        } else if (event == Json::parse_event_t::key) {
            if (keys.empty() ||
                !keys.back().insert(parsed.get<std::string>()).second) {
                duplicate = true;
            }
        } else if (event == Json::parse_event_t::object_end &&
                   !keys.empty()) {
            keys.pop_back();
        }
        return true;
    };
    Json parsed;
    try {
        parsed = Json::parse(text.begin(), text.end(), callback, true, false);
    } catch (const Json::exception& error) {
        throw std::invalid_argument(
            std::string("invalid peer admission JSON: ") + error.what());
    }
    if (duplicate) {
        throw std::invalid_argument(
            "peer admission descriptor contains a duplicate object key");
    }
    return parsed;
}

[[nodiscard]] OrderedJson payloadJson(
    const PeerAdmissionDescriptor& descriptor) {
    OrderedJson root = OrderedJson::object();
    root["schema_version"] = descriptor.schema_version;
    root["raft_group_id"] = descriptor.raft_group_id.value();
    root["node_id"] = descriptor.node_id.value();
    root["endpoint"] = descriptor.endpoint;
    root["certificate_property"] = descriptor.certificate_property;
    root["certificate_dns_san"] = descriptor.certificate_dns_san;
    OrderedJson trust = OrderedJson::object();
    trust["identity"] = descriptor.trust_policy.identity.value();
    trust["version"] = descriptor.trust_policy.version;
    root["trust_policy"] = std::move(trust);
    root["issuer_key_id"] = descriptor.issuer_key_id;
    root["issued_at_unix_ms"] = descriptor.issued_at_unix_ms;
    root["expires_at_unix_ms"] = descriptor.expires_at_unix_ms;
    root["nonce_hex"] = descriptor.nonce_hex;
    return root;
}

[[nodiscard]] std::string byteHex(const std::vector<std::uint8_t>& bytes) {
    constexpr char digits[] = "0123456789abcdef";
    std::string encoded;
    encoded.reserve(bytes.size() * 2);
    for (const auto byte : bytes) {
        encoded.push_back(digits[byte >> 4]);
        encoded.push_back(digits[byte & 0x0f]);
    }
    return encoded;
}

[[nodiscard]] std::vector<std::uint8_t> parseHex(std::string_view encoded) {
    if (encoded.empty() || encoded.size() % 2 != 0 ||
        !isLowercaseHex(encoded, encoded.size())) {
        throw std::invalid_argument("signature must be lowercase hexadecimal");
    }
    std::vector<std::uint8_t> bytes;
    bytes.reserve(encoded.size() / 2);
    for (std::size_t index = 0; index < encoded.size(); index += 2) {
        const auto nibble = [](const char value) {
            return static_cast<std::uint8_t>(
                value <= '9' ? value - '0' : value - 'a' + 10);
        };
        bytes.push_back(static_cast<std::uint8_t>(
            (nibble(encoded[index]) << 4) | nibble(encoded[index + 1])));
    }
    return bytes;
}

[[nodiscard]] std::string requireString(const Json& value,
                                        std::string_view field) {
    if (!value.is_string()) {
        throw std::invalid_argument(std::string(field) + " must be a string");
    }
    return value.get<std::string>();
}

[[nodiscard]] std::uint64_t requireUnsigned(const Json& value,
                                            std::string_view field) {
    if (value.is_number_unsigned()) {
        return value.get<std::uint64_t>();
    }
    if (value.is_number_integer() && value.get<std::int64_t>() > 0) {
        return static_cast<std::uint64_t>(value.get<std::int64_t>());
    }
    throw std::invalid_argument(
        std::string(field) + " must be a positive integer");
}

void validatePolicySet(
    const PeerAdmissionNodeIdentityPolicySet& policy) {
    if (policy.accepted_nodes.empty()) {
        throw std::invalid_argument(
            "accepted peer identity policy must not be empty");
    }
    if (policy.accepted_nodes.size() > 4096) {
        throw std::invalid_argument("accepted peer identity policy is too large");
    }
    requireIdentifier(policy.raft_group_id.value(), "policy.raft_group_id");
    requireIdentifier(policy.trust_policy.identity.value(),
                      "policy.trust_policy.identity");
    if (policy.trust_policy.version == 0) {
        throw std::invalid_argument("policy trust version must be positive");
    }
    std::set<std::string> nodes;
    std::set<std::pair<std::string, std::string>> identities;
    for (const auto& binding : policy.accepted_nodes) {
        requireIdentifier(binding.node_id.value(), "policy.node_id");
        if (binding.certificate_property != kIdentityProperty ||
            !isDnsSan(binding.certificate_value)) {
            throw std::invalid_argument(
                "accepted peer identity must be one lowercase DNS SAN");
        }
        if (!nodes.insert(binding.node_id.value()).second) {
            throw std::invalid_argument(
                "accepted peer identity policy contains a duplicate node");
        }
        if (!identities
                 .emplace(binding.certificate_property,
                          binding.certificate_value)
                 .second) {
            throw std::invalid_argument(
                "accepted peer identity policy contains an ambiguous certificate identity");
        }
    }
}

}  // namespace

void validatePeerAdmissionDescriptor(
    const PeerAdmissionDescriptor& descriptor) {
    if (descriptor.schema_version != kPeerAdmissionDescriptorVersion) {
        throw std::invalid_argument(
            "peer admission descriptor version is unsupported");
    }
    requireIdentifier(descriptor.raft_group_id.value(), "raft_group_id");
    requireIdentifier(descriptor.node_id.value(), "node_id");
    const auto [host, port] = parseEndpoint(descriptor.endpoint);
    (void)port;
    if (descriptor.certificate_property != kIdentityProperty ||
        !isDnsSan(descriptor.certificate_dns_san) ||
        host != descriptor.certificate_dns_san) {
        throw std::invalid_argument(
            "peer endpoint must bind unambiguously to its certificate DNS SAN");
    }
    requireIdentifier(descriptor.trust_policy.identity.value(),
                      "trust_policy.identity");
    if (descriptor.trust_policy.version == 0) {
        throw std::invalid_argument("trust_policy.version must be positive");
    }
    requireIdentifier(descriptor.issuer_key_id, "issuer_key_id");
    if (descriptor.issued_at_unix_ms == 0 ||
        descriptor.expires_at_unix_ms <= descriptor.issued_at_unix_ms ||
        descriptor.expires_at_unix_ms - descriptor.issued_at_unix_ms >
            kPeerAdmissionMaximumValidityMs) {
        throw std::invalid_argument(
            "peer admission validity window must be positive and bounded");
    }
    if (!isLowercaseHex(descriptor.nonce_hex, 64)) {
        throw std::invalid_argument(
            "peer admission nonce must be 32-byte lowercase hex");
    }
    if (descriptor.ed25519_signature.size() != 64) {
        throw std::invalid_argument(
            "peer admission descriptor requires a 64-byte Ed25519 signature");
    }
}

std::string encodeCanonicalPeerAdmissionDescriptor(
    const PeerAdmissionDescriptor& descriptor) {
    validatePeerAdmissionDescriptor(descriptor);
    auto root = payloadJson(descriptor);
    root["ed25519_signature"] = byteHex(descriptor.ed25519_signature);
    return root.dump();
}

PeerAdmissionDescriptor decodeCanonicalPeerAdmissionDescriptor(
    std::string_view encoded) {
    const auto root = parseStrictJson(encoded);
    if (!root.is_object() ||
        !exactFields(root,
                     {"schema_version", "raft_group_id", "node_id", "endpoint",
                      "certificate_property", "certificate_dns_san",
                      "trust_policy", "issuer_key_id", "issued_at_unix_ms",
                      "expires_at_unix_ms", "nonce_hex",
                      "ed25519_signature"}) ||
        !exactFields(root["trust_policy"], {"identity", "version"})) {
        throw std::invalid_argument(
            "peer admission descriptor has missing or unexpected fields");
    }
    if (!root["schema_version"].is_number_integer() &&
        !root["schema_version"].is_number_unsigned()) {
        throw std::invalid_argument("schema_version must be an integer");
    }
    if (root["schema_version"].get<std::uint64_t>() !=
        kPeerAdmissionDescriptorVersion) {
        throw std::invalid_argument(
            "peer admission descriptor version is unsupported");
    }
    PeerAdmissionDescriptor descriptor{
        kPeerAdmissionDescriptorVersion,
        RaftGroupId(requireString(root["raft_group_id"], "raft_group_id")),
        RaftStorageNodeId(requireString(root["node_id"], "node_id")),
        requireString(root["endpoint"], "endpoint"),
        requireString(root["certificate_property"], "certificate_property"),
        requireString(root["certificate_dns_san"], "certificate_dns_san"),
        {
            TrustPolicyIdentity(
                requireString(root["trust_policy"]["identity"],
                              "trust_policy.identity")),
            requireUnsigned(root["trust_policy"]["version"],
                            "trust_policy.version"),
        },
        requireString(root["issuer_key_id"], "issuer_key_id"),
        requireUnsigned(root["issued_at_unix_ms"], "issued_at_unix_ms"),
        requireUnsigned(root["expires_at_unix_ms"], "expires_at_unix_ms"),
        requireString(root["nonce_hex"], "nonce_hex"),
        parseHex(requireString(root["ed25519_signature"],
                               "ed25519_signature")),
    };
    validatePeerAdmissionDescriptor(descriptor);
    if (encodeCanonicalPeerAdmissionDescriptor(descriptor) != encoded) {
        throw std::invalid_argument(
            "peer admission descriptor encoding is not canonical");
    }
    return descriptor;
}

std::string peerAdmissionDescriptorSigningBytes(
    const PeerAdmissionDescriptor& descriptor) {
    validatePeerAdmissionDescriptor(descriptor);
    return std::string("THEMISDB-RAFT-PEER-ADMISSION") + '\0' +
           payloadJson(descriptor).dump();
}

void signPeerAdmissionDescriptor(
    PeerAdmissionDescriptor& descriptor,
    const std::vector<std::uint8_t>& raw_private_key) {
    if (raw_private_key.size() != 32) {
        throw std::invalid_argument(
            "Ed25519 raw private key must be exactly 32 bytes");
    }
    auto unsigned_descriptor = descriptor;
    unsigned_descriptor.ed25519_signature.assign(64, 0);
    validatePeerAdmissionDescriptor(unsigned_descriptor);
    const auto bytes = peerAdmissionDescriptorSigningBytes(unsigned_descriptor);
    std::vector<std::uint8_t> signature(64);
    using KeyPtr = std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)>;
    using ContextPtr =
        std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)>;
    KeyPtr key(
        EVP_PKEY_new_raw_private_key(
            EVP_PKEY_ED25519, nullptr, raw_private_key.data(),
            static_cast<int>(raw_private_key.size())),
        EVP_PKEY_free);
    if (!key) {
        throw std::runtime_error("failed to create Ed25519 private key");
    }
    ContextPtr context(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    std::size_t size = signature.size();
    if (!context ||
        EVP_DigestSignInit(context.get(), nullptr, nullptr, nullptr,
                           key.get()) != 1 ||
        EVP_DigestSign(context.get(), signature.data(), &size,
                       reinterpret_cast<const unsigned char*>(bytes.data()),
                       bytes.size()) != 1 ||
        size != signature.size()) {
        throw std::runtime_error("Ed25519 peer admission signing failed");
    }
    descriptor.ed25519_signature = std::move(signature);
}

Ed25519PeerAdmissionVerifier::Ed25519PeerAdmissionVerifier(
    std::vector<std::uint8_t> raw_public_key,
    std::string issuer_key_id,
    IPeerAdmissionNonceAuthority& nonce_authority)
    : raw_public_key_(std::move(raw_public_key)),
      issuer_key_id_(std::move(issuer_key_id)),
      nonce_authority_(nonce_authority) {
    if (raw_public_key_.size() != 32) {
        throw std::invalid_argument(
            "Ed25519 raw public key must be exactly 32 bytes");
    }
    requireIdentifier(issuer_key_id_, "issuer_key_id");
}

void Ed25519PeerAdmissionVerifier::verifyAndConsume(
    const PeerAdmissionDescriptor& descriptor,
    const PeerAdmissionVerificationContext& context) const {
    validatePeerAdmissionDescriptor(descriptor);
    validatePolicySet(context.accepted_identity_policy);
    if (descriptor.issuer_key_id != issuer_key_id_) {
        throw std::invalid_argument(
            "peer admission issuer key is not accepted");
    }
    if (descriptor.raft_group_id !=
            context.accepted_identity_policy.raft_group_id ||
        descriptor.trust_policy !=
            context.accepted_identity_policy.trust_policy) {
        throw std::invalid_argument(
            "peer admission group or trust policy binding mismatch");
    }
    if (context.now_unix_ms == 0 ||
        context.now_unix_ms < descriptor.issued_at_unix_ms ||
        context.now_unix_ms >= descriptor.expires_at_unix_ms) {
        throw std::invalid_argument(
            "peer admission descriptor is expired or not yet valid");
    }
    if (context.authenticated_node_id != descriptor.node_id.value() ||
        context.authenticated_identity.property_name !=
            kIdentityProperty ||
        context.authenticated_identity.values.size() != 1 ||
        context.authenticated_identity.values.front() !=
            descriptor.certificate_dns_san) {
        throw std::invalid_argument(
            "authenticated mTLS certificate identity does not match descriptor");
    }
    std::size_t matches = 0;
    for (const auto& binding :
         context.accepted_identity_policy.accepted_nodes) {
        if (binding.node_id == descriptor.node_id &&
            binding.certificate_property ==
                descriptor.certificate_property &&
            binding.certificate_value ==
                descriptor.certificate_dns_san) {
            ++matches;
        }
    }
    if (matches != 1) {
        throw std::invalid_argument(
            "descriptor node identity is not accepted exactly once");
    }

    using KeyPtr = std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)>;
    using ContextPtr =
        std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)>;
    KeyPtr key(
        EVP_PKEY_new_raw_public_key(
            EVP_PKEY_ED25519, nullptr, raw_public_key_.data(),
            static_cast<int>(raw_public_key_.size())),
        EVP_PKEY_free);
    ContextPtr crypto(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    const auto bytes = peerAdmissionDescriptorSigningBytes(descriptor);
    if (!key || !crypto ||
        EVP_DigestVerifyInit(crypto.get(), nullptr, nullptr, nullptr,
                              key.get()) != 1 ||
        EVP_DigestVerify(
            crypto.get(), descriptor.ed25519_signature.data(),
            descriptor.ed25519_signature.size(),
            reinterpret_cast<const unsigned char*>(bytes.data()),
            bytes.size()) != 1) {
        throw std::invalid_argument(
            "peer admission Ed25519 signature is invalid");
    }

    nonce_authority_.validateAndConsumeIssuedNonce(descriptor, context);
}

PeerAdmissionRequest makePeerAdmissionRequest(
    const PeerAdmissionDescriptor& descriptor,
    const PeerAdmissionLeaderTarget& leader) {
    validatePeerAdmissionDescriptor(descriptor);
    requireIdentifier(leader.raft_group_id.value(), "leader.raft_group_id");
    requireIdentifier(leader.node_id.value(), "leader.node_id");
    const auto [leader_host, leader_port] = parseEndpoint(leader.endpoint);
    (void)leader_port;
    if (leader.raft_group_id != descriptor.raft_group_id ||
        leader_host != leader.certificate_dns_san ||
        !isDnsSan(leader.certificate_dns_san) ||
        leader.leader_term == 0) {
        throw std::invalid_argument(
            "leader target is not an exact nonzero-term target for the descriptor group");
    }
    return {descriptor, leader};
}

}  // namespace themis::sharding
