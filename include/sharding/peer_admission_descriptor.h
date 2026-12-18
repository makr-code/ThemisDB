/**
 * @file peer_admission_descriptor.h
 * @brief Pure Phase B authenticated Raft peer admission contracts.
 */

#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "sharding/raft_storage_ownership.h"

namespace themis::sharding {

inline constexpr std::uint32_t kPeerAdmissionDescriptorVersion = 1;
inline constexpr std::uint64_t kPeerAdmissionMaximumValidityMs = 5 * 60 * 1000;

/**
 * @brief Explicit X.509 SAN policy binding for one authenticated Raft node.
 *
 * The property must be `x509_subject_alternative_name`. Values are compared
 * byte-for-byte after strict lowercase DNS-SAN validation; no CN or wildcard
 * fallback is permitted.
 */
struct PeerAdmissionNodeIdentityPolicy {
    RaftStorageNodeId node_id;
    std::string certificate_property;
    std::string certificate_value;

    [[nodiscard]] bool operator==(const PeerAdmissionNodeIdentityPolicy&) const =
        default;
};

/** Provisioned trust, time, and authenticated identity policy for verification. */
struct PeerAdmissionNodeIdentityPolicySet {
    RaftGroupId raft_group_id;
    RaftStorageTrustPolicy trust_policy;
    std::vector<PeerAdmissionNodeIdentityPolicy> accepted_nodes;

    [[nodiscard]] bool operator==(
        const PeerAdmissionNodeIdentityPolicySet&) const = default;
};

/**
 * @brief Signed candidate statement for admission to one Raft group.
 *
 * A descriptor is not membership, a voter, a committed configuration, or
 * durable authority. It binds one candidate endpoint and DNS SAN to one node
 * identity, one group, and one versioned trust policy.
 */
struct PeerAdmissionDescriptor {
    std::uint32_t schema_version = kPeerAdmissionDescriptorVersion;
    RaftGroupId raft_group_id;
    RaftStorageNodeId node_id;
    std::string endpoint;
    std::string certificate_property =
        "x509_subject_alternative_name";
    std::string certificate_dns_san;
    RaftStorageTrustPolicy trust_policy;
    std::string issuer_key_id;
    std::uint64_t issued_at_unix_ms = 0;
    std::uint64_t expires_at_unix_ms = 0;
    std::string nonce_hex;
    std::vector<std::uint8_t> ed25519_signature;

    [[nodiscard]] bool operator==(const PeerAdmissionDescriptor&) const =
        default;
};

/**
 * @brief Independently observed mTLS identity presented with an admission request.
 *
 * @note `values` must contain exactly one value to avoid ambiguous certificate
 *       identity resolution.
 */
struct PeerAdmissionAuthenticatedIdentity {
    std::string property_name;
    std::vector<std::string> values;
};

/**
 * @brief Injected verification context; it is never inferred from DNS or discovery.
 */
struct PeerAdmissionVerificationContext {
    std::uint64_t now_unix_ms = 0;
    PeerAdmissionNodeIdentityPolicySet accepted_identity_policy;
    PeerAdmissionAuthenticatedIdentity authenticated_identity;
    std::string authenticated_node_id;
};

/**
 * @brief Externally owned issued-nonce admission seam.
 *
 * Implementations must authenticate their storage authority and atomically
 * validate and claim the issuer-scoped nonce. A missing implementation fails
 * closed. No process-local production fallback is supplied.
 */
class IPeerAdmissionNonceAuthority {
public:
    virtual ~IPeerAdmissionNonceAuthority() = default;

    /**
     * @brief Atomically reject replay or consume one valid issued nonce.
     * @param descriptor Fully validated descriptor whose signature passed.
     * @param context Exact verification policy and authenticated peer context.
     * @throws std::invalid_argument for an unknown, expired, duplicate, or
     *         replayed issued nonce.
     * @throws std::runtime_error when authoritative nonce state is unavailable.
     * @note The implementation owns all durable state and must be thread-safe.
     */
    virtual void validateAndConsumeIssuedNonce(
        const PeerAdmissionDescriptor& descriptor,
        const PeerAdmissionVerificationContext& context) = 0;
};

/**
 * @brief Real Ed25519 verifier with externally owned replay authority.
 *
 * The verifier checks the exact raw public key and issuer key ID, then calls
 * the injected nonce authority. It does not create membership state.
 */
class Ed25519PeerAdmissionVerifier final {
public:
    /**
     * @brief Construct an exact-key verifier.
     * @param raw_public_key Raw 32-byte Ed25519 public key.
     * @param issuer_key_id Exact non-empty identifier represented by the key.
     * @param nonce_authority Borrowed authority that remains alive for calls.
     * @throws std::invalid_argument for malformed key material or identifier.
     */
    Ed25519PeerAdmissionVerifier(
        std::vector<std::uint8_t> raw_public_key,
        std::string issuer_key_id,
        IPeerAdmissionNonceAuthority& nonce_authority);

    /**
     * @brief Verify descriptor authenticity, policy, time, identity and replay.
     * @param descriptor Canonical-valid candidate descriptor to authenticate.
     * @param context Exact wall-clock, accepted policy, and observed mTLS identity.
     * @throws std::invalid_argument on any descriptor, policy, SAN/certificate,
     *         signature, or replay violation.
     * @throws std::runtime_error on crypto-provider or authority failure.
     * @note The injected nonce authority owns durable replay state; this object
     *       stores no replay cache.
     */
    void verifyAndConsume(
        const PeerAdmissionDescriptor& descriptor,
        const PeerAdmissionVerificationContext& context) const;

private:
    std::vector<std::uint8_t> raw_public_key_;
    std::string issuer_key_id_;
    IPeerAdmissionNonceAuthority& nonce_authority_;
};

/**
 * @brief Independently resolved leader destination for one admission request.
 *
 * The term and current-leader assertion are caller-owned election evidence;
 * this contract does not elect a leader or prove quorum.
 */
struct PeerAdmissionLeaderTarget {
    RaftGroupId raft_group_id;
    RaftStorageNodeId node_id;
    std::string endpoint;
    std::string certificate_dns_san;
    std::uint64_t leader_term = 0;

    [[nodiscard]] bool operator==(const PeerAdmissionLeaderTarget&) const =
        default;
};

/**
 * @brief Request envelope directed at a caller-resolved elected leader.
 *
 * Constructing or transmitting this value cannot add a voter, mutate Raft
 * configuration/quorum, or make the descriptor durable authority.
 */
struct PeerAdmissionRequest {
    PeerAdmissionDescriptor candidate;
    PeerAdmissionLeaderTarget leader;
};

/**
 * @brief Validate descriptor structure without authentication, replay, or time checks.
 * @param descriptor Candidate to validate structurally.
 * @throws std::invalid_argument for an unsupported version, malformed identity,
 *         endpoint/SAN ambiguity, excessive validity, invalid nonce, or invalid
 *         detached-signature shape.
 * @note This function is pure and does not prove authenticity or current time.
 */
void validatePeerAdmissionDescriptor(
    const PeerAdmissionDescriptor& descriptor);

/**
 * @brief Return canonical compact JSON including the detached Ed25519 signature.
 * @param descriptor Structurally valid candidate descriptor.
 * @return Exact deterministic UTF-8 canonical encoding.
 * @throws std::invalid_argument when @p descriptor fails structural validation.
 * @note Encoding performs no signing, authentication, or I/O.
 */
[[nodiscard]] std::string encodeCanonicalPeerAdmissionDescriptor(
    const PeerAdmissionDescriptor& descriptor);

/**
 * @brief Strictly decode one exact canonical descriptor encoding.
 * @param encoded Exact compact JSON produced by
 *        `encodeCanonicalPeerAdmissionDescriptor`.
 * @return Fully structurally validated descriptor.
 * @throws std::invalid_argument for malformed, duplicate, unknown, unsupported,
 *         noncanonical, or invalid descriptor input.
 * @note Decoding does not verify the signature, trust policy, time, or replay.
 */
[[nodiscard]] PeerAdmissionDescriptor decodeCanonicalPeerAdmissionDescriptor(
    std::string_view encoded);

/**
 * @brief Return the exact versioned bytes covered by the Ed25519 signature.
 * @param descriptor Structurally valid descriptor; its signature field is not
 *        included in the returned bytes.
 * @return Domain-separated deterministic signing bytes.
 * @throws std::invalid_argument when @p descriptor is structurally invalid.
 * @note The detached signature field is excluded. The descriptor otherwise
 *       must be structurally valid.
 */
[[nodiscard]] std::string peerAdmissionDescriptorSigningBytes(
    const PeerAdmissionDescriptor& descriptor);

/**
 * @brief Sign one validated descriptor in memory with raw Ed25519 key material.
 * @param descriptor Descriptor whose existing signature is replaced.
 * @param raw_private_key Raw 32-byte Ed25519 private key.
 * @throws std::invalid_argument for invalid descriptor or key size.
 * @throws std::runtime_error if OpenSSL signing fails.
 * @note This pure helper does not read key material from a file or create
 *       durable authority. Production key custody remains an injected concern.
 */
void signPeerAdmissionDescriptor(
    PeerAdmissionDescriptor& descriptor,
    const std::vector<std::uint8_t>& raw_private_key);

/**
 * @brief Produce a request for a caller-identified current leader only.
 * @param descriptor Candidate signed descriptor.
 * @param leader Exact destination established from independent election and
 *        transport policy.
 * @return Request value containing no voter, quorum, or membership mutation.
 * @throws std::invalid_argument for invalid/mismatched group, endpoint, SAN,
 *         or zero term.
 * @note This function performs no I/O and no membership/configuration effect.
 */
[[nodiscard]] PeerAdmissionRequest makePeerAdmissionRequest(
    const PeerAdmissionDescriptor& descriptor,
    const PeerAdmissionLeaderTarget& leader);

}  // namespace themis::sharding
