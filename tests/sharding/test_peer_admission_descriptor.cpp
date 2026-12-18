/**
 * @file test_peer_admission_descriptor.cpp
 * @brief Focused real Ed25519 tests for the bounded Phase B admission contract.
 */

#include "sharding/peer_admission_descriptor.h"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <openssl/evp.h>

#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace themis::sharding;

struct Ed25519KeyPair {
    std::vector<std::uint8_t> private_key;
    std::vector<std::uint8_t> public_key;
};

Ed25519KeyPair makeEd25519KeyPair() {
    using PKeyPtr = std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)>;
    using CtxPtr = std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)>;
    CtxPtr context(EVP_PKEY_CTX_new_id(EVP_PKEY_ED25519, nullptr),
                   EVP_PKEY_CTX_free);
    EVP_PKEY* generated = nullptr;
    if (!context || EVP_PKEY_keygen_init(context.get()) != 1 ||
        EVP_PKEY_keygen(context.get(), &generated) != 1 || !generated) {
        throw std::runtime_error("failed to generate test Ed25519 key");
    }
    PKeyPtr key(generated, EVP_PKEY_free);
    Ed25519KeyPair result{std::vector<std::uint8_t>(32),
                          std::vector<std::uint8_t>(32)};
    std::size_t private_size = result.private_key.size();
    std::size_t public_size = result.public_key.size();
    if (EVP_PKEY_get_raw_private_key(
            key.get(), result.private_key.data(), &private_size) != 1 ||
        EVP_PKEY_get_raw_public_key(
            key.get(), result.public_key.data(), &public_size) != 1 ||
        private_size != 32 || public_size != 32) {
        throw std::runtime_error("failed to export test Ed25519 key");
    }
    return result;
}

PeerAdmissionDescriptor descriptor(const Ed25519KeyPair& keys) {
    PeerAdmissionDescriptor result{
        kPeerAdmissionDescriptorVersion,
        RaftGroupId{"group-a"},
        RaftStorageNodeId{"node-a"},
        "node-a.example.test:50051",
        "x509_subject_alternative_name",
        "node-a.example.test",
        {TrustPolicyIdentity{"trust-a"}, 7},
        "admission-key-1",
        1700000000000ULL,
        1700000001000ULL,
        std::string(64, '1'),
        {},
    };
    signPeerAdmissionDescriptor(result, keys.private_key);
    return result;
}

PeerAdmissionNodeIdentityPolicySet policy() {
    return {
        RaftGroupId{"group-a"},
        {TrustPolicyIdentity{"trust-a"}, 7},
        {{
            RaftStorageNodeId{"node-a"},
            "x509_subject_alternative_name",
            "node-a.example.test",
        }},
    };
}

PeerAdmissionVerificationContext context() {
    return {
        1700000000500ULL,
        policy(),
        {
            "x509_subject_alternative_name",
            {"node-a.example.test"},
        },
        "node-a",
    };
}

class RecordingNonceAuthority final : public IPeerAdmissionNonceAuthority {
public:
    void validateAndConsumeIssuedNonce(
        const PeerAdmissionDescriptor& candidate,
        const PeerAdmissionVerificationContext&) override {
        ++calls;
        if (!nonces.insert(candidate.nonce_hex).second) {
            throw std::invalid_argument("replayed issued nonce");
        }
    }

    int calls = 0;
    std::set<std::string> nonces;
};

class UnavailableNonceAuthority final : public IPeerAdmissionNonceAuthority {
public:
    void validateAndConsumeIssuedNonce(
        const PeerAdmissionDescriptor&,
        const PeerAdmissionVerificationContext&) override {
        throw std::runtime_error("issued-nonce authority unavailable");
    }
};

TEST(PeerAdmissionDescriptorTests,
     CanonicalEncodingRoundTripsWithRealEd25519Signature) {
    const auto keys = makeEd25519KeyPair();
    const auto signed_descriptor = descriptor(keys);
    const auto encoded =
        encodeCanonicalPeerAdmissionDescriptor(signed_descriptor);
    EXPECT_EQ(encoded.find('\n'), std::string::npos);
    EXPECT_EQ(decodeCanonicalPeerAdmissionDescriptor(encoded),
              signed_descriptor);
}

TEST(PeerAdmissionDescriptorTests, RejectsMalformedUnknownAndDuplicateFields) {
    const auto keys = makeEd25519KeyPair();
    const auto encoded =
        encodeCanonicalPeerAdmissionDescriptor(descriptor(keys));

    auto json = nlohmann::json::parse(encoded);
    json["schema_version"] = 2;
    EXPECT_THROW(
        (void)decodeCanonicalPeerAdmissionDescriptor(json.dump()),
        std::invalid_argument);

    json = nlohmann::json::parse(encoded);
    json["unexpected"] = true;
    EXPECT_THROW(
        (void)decodeCanonicalPeerAdmissionDescriptor(json.dump()),
        std::invalid_argument);

    auto duplicate = encoded;
    const auto position = duplicate.find(R"("node_id":"node-a")");
    ASSERT_NE(position, std::string::npos);
    duplicate.insert(position + std::string(R"("node_id":"node-a")").size(),
                     R"(,"node_id":"node-a")");
    EXPECT_THROW((void)decodeCanonicalPeerAdmissionDescriptor(duplicate),
                 std::invalid_argument);

    const auto pretty = nlohmann::json::parse(encoded).dump(2);
    EXPECT_THROW((void)decodeCanonicalPeerAdmissionDescriptor(pretty),
                 std::invalid_argument);
}

TEST(PeerAdmissionDescriptorTests, RejectsInvalidEndpointAndSanAmbiguity) {
    const auto keys = makeEd25519KeyPair();
    auto candidate = descriptor(keys);
    candidate.endpoint = "https://node-a.example.test:50051";
    EXPECT_THROW(validatePeerAdmissionDescriptor(candidate),
                 std::invalid_argument);
    candidate = descriptor(keys);
    candidate.endpoint = "node-a.example.test:50051";
    candidate.certificate_dns_san = "other.example.test";
    EXPECT_THROW(validatePeerAdmissionDescriptor(candidate),
                 std::invalid_argument);
    candidate = descriptor(keys);
    candidate.endpoint = "Node-A.example.test:50051";
    EXPECT_THROW(validatePeerAdmissionDescriptor(candidate),
                 std::invalid_argument);
}

TEST(PeerAdmissionDescriptorTests, RejectsSpoofingAndCertificateMismatch) {
    const auto keys = makeEd25519KeyPair();
    const auto candidate = descriptor(keys);
    RecordingNonceAuthority nonces;
    const Ed25519PeerAdmissionVerifier verifier(
        keys.public_key, "admission-key-1", nonces);

    auto verification = context();
    verification.authenticated_node_id = "node-b";
    EXPECT_THROW(verifier.verifyAndConsume(candidate, verification),
                 std::invalid_argument);
    verification = context();
    verification.authenticated_identity.values = {
        "node-a.example.test", "other.example.test"};
    EXPECT_THROW(verifier.verifyAndConsume(candidate, verification),
                 std::invalid_argument);

    auto tampered = candidate;
    tampered.ed25519_signature.front() ^=
        static_cast<std::uint8_t>(1);
    EXPECT_THROW(verifier.verifyAndConsume(tampered, context()),
                 std::invalid_argument);
    EXPECT_EQ(nonces.calls, 0);
}

TEST(PeerAdmissionDescriptorTests, RejectsIssuerGroupTrustAndPolicyMismatch) {
    const auto keys = makeEd25519KeyPair();
    auto candidate = descriptor(keys);
    RecordingNonceAuthority nonces;
    const Ed25519PeerAdmissionVerifier verifier(
        keys.public_key, "admission-key-1", nonces);

    auto verification = context();
    verification.accepted_identity_policy.raft_group_id =
        RaftGroupId{"group-b"};
    EXPECT_THROW(verifier.verifyAndConsume(candidate, verification),
                 std::invalid_argument);

    verification = context();
    verification.accepted_identity_policy.trust_policy.version = 8;
    EXPECT_THROW(verifier.verifyAndConsume(candidate, verification),
                 std::invalid_argument);

    verification = context();
    verification.accepted_identity_policy.accepted_nodes.front().node_id =
        RaftStorageNodeId{"node-b"};
    EXPECT_THROW(verifier.verifyAndConsume(candidate, verification),
                 std::invalid_argument);

    candidate.issuer_key_id = "other-key";
    EXPECT_THROW(verifier.verifyAndConsume(candidate, context()),
                 std::invalid_argument);
    EXPECT_EQ(nonces.calls, 0);
}

TEST(PeerAdmissionDescriptorTests, RejectsExpiredNotYetValidAndExcessiveWindow) {
    const auto keys = makeEd25519KeyPair();
    auto candidate = descriptor(keys);
    RecordingNonceAuthority nonces;
    const Ed25519PeerAdmissionVerifier verifier(
        keys.public_key, "admission-key-1", nonces);

    auto verification = context();
    verification.now_unix_ms = candidate.expires_at_unix_ms;
    EXPECT_THROW(verifier.verifyAndConsume(candidate, verification),
                 std::invalid_argument);
    verification.now_unix_ms = candidate.issued_at_unix_ms - 1;
    EXPECT_THROW(verifier.verifyAndConsume(candidate, verification),
                 std::invalid_argument);

    candidate.expires_at_unix_ms =
        candidate.issued_at_unix_ms + kPeerAdmissionMaximumValidityMs + 1;
    EXPECT_THROW(validatePeerAdmissionDescriptor(candidate),
                 std::invalid_argument);
}

TEST(PeerAdmissionDescriptorTests, RejectsDuplicateNodeAndAmbiguousPolicy) {
    const auto keys = makeEd25519KeyPair();
    const auto candidate = descriptor(keys);
    RecordingNonceAuthority nonces;
    const Ed25519PeerAdmissionVerifier verifier(
        keys.public_key, "admission-key-1", nonces);

    auto verification = context();
    verification.accepted_identity_policy.accepted_nodes.push_back(
        verification.accepted_identity_policy.accepted_nodes.front());
    EXPECT_THROW(verifier.verifyAndConsume(candidate, verification),
                 std::invalid_argument);

    verification = context();
    verification.accepted_identity_policy.accepted_nodes.push_back({
        RaftStorageNodeId{"node-b"},
        "x509_subject_alternative_name",
        "node-a.example.test",
    });
    EXPECT_THROW(verifier.verifyAndConsume(candidate, verification),
                 std::invalid_argument);
}

TEST(PeerAdmissionDescriptorTests, RequiresInjectedIssuedNonceAuthorityAndRejectsReplay) {
    const auto keys = makeEd25519KeyPair();
    const auto candidate = descriptor(keys);
    RecordingNonceAuthority nonces;
    const Ed25519PeerAdmissionVerifier verifier(
        keys.public_key, "admission-key-1", nonces);

    EXPECT_NO_THROW(verifier.verifyAndConsume(candidate, context()));
    EXPECT_THROW(verifier.verifyAndConsume(candidate, context()),
                 std::invalid_argument);
    EXPECT_EQ(nonces.calls, 2);
}

TEST(PeerAdmissionDescriptorTests,
     UnavailableIssuedNonceAuthorityFailsClosedWithoutFallback) {
    const auto keys = makeEd25519KeyPair();
    const auto candidate = descriptor(keys);
    UnavailableNonceAuthority unavailable;
    const Ed25519PeerAdmissionVerifier verifier(
        keys.public_key, "admission-key-1", unavailable);
    EXPECT_THROW(verifier.verifyAndConsume(candidate, context()),
                 std::runtime_error);
}

TEST(PeerAdmissionDescriptorTests,
     LeaderRequestContractCreatesEnvelopeWithoutMembershipMutation) {
    const auto keys = makeEd25519KeyPair();
    const auto candidate = descriptor(keys);
    const PeerAdmissionLeaderTarget leader{
        RaftGroupId{"group-a"},
        RaftStorageNodeId{"leader-a"},
        "leader-a.example.test:50051",
        "leader-a.example.test",
        42,
    };
    const auto request = makePeerAdmissionRequest(candidate, leader);
    EXPECT_EQ(request.candidate, candidate);
    EXPECT_EQ(request.leader, leader);

    auto wrong_group = leader;
    wrong_group.raft_group_id = RaftGroupId{"group-b"};
    EXPECT_THROW((void)makePeerAdmissionRequest(candidate, wrong_group),
                 std::invalid_argument);
    auto zero_term = leader;
    zero_term.leader_term = 0;
    EXPECT_THROW((void)makePeerAdmissionRequest(candidate, zero_term),
                 std::invalid_argument);
}

}  // namespace
