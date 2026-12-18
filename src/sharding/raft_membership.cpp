/**
 * @file raft_membership.cpp
 * @brief Strict committed Raft membership protocol v1 implementation.
 */

#include "sharding/raft_membership.h"

#include "sharding/raft_log.h"

#include <openssl/sha.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <iomanip>
#include <iterator>
#include <limits>
#include <set>
#include <sstream>
#include <stdexcept>

namespace themis::sharding {
namespace {

using Json = nlohmann::ordered_json;
using OrderedJson = nlohmann::ordered_json;

constexpr std::size_t kMaxIdentifierBytes = 128;
constexpr std::size_t kMaxMembers = 4096;
constexpr std::uint64_t kCatchUpProofMaximumAgeMs = 30 * 1000;

[[nodiscard]] std::string sha256(std::string_view bytes) {
    std::array<unsigned char, SHA256_DIGEST_LENGTH> digest{};
    SHA256(reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size(),
           digest.data());
    std::ostringstream encoded;
    encoded << std::hex << std::setfill('0');
    for (const auto byte : digest) {
        encoded << std::setw(2) << static_cast<unsigned>(byte);
    }
    return encoded.str();
}

[[nodiscard]] bool isIdentifier(std::string_view value) {
    if (value.empty() || value.size() > kMaxIdentifierBytes) {
        return false;
    }
    const auto alphanumeric = [](unsigned char ch) {
        return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
               (ch >= '0' && ch <= '9');
    };
    return alphanumeric(static_cast<unsigned char>(value.front())) &&
           std::all_of(value.begin(), value.end(), [](char raw) {
               const auto ch = static_cast<unsigned char>(raw);
               return (ch >= 'a' && ch <= 'z') ||
                      (ch >= 'A' && ch <= 'Z') ||
                      (ch >= '0' && ch <= '9') ||
                      ch == '_' || ch == '-' || ch == '.' || ch == ':';
           });
}

void requireIdentifier(std::string_view value, std::string_view field) {
    if (!isIdentifier(value)) {
        throw std::invalid_argument(
            std::string(field) + " must be a canonical 1-128 byte identifier");
    }
}

[[nodiscard]] bool isLowercaseDigest(std::string_view value) {
    return value.size() == 64 &&
           std::all_of(value.begin(), value.end(), [](char ch) {
               return (ch >= '0' && ch <= '9') ||
                      (ch >= 'a' && ch <= 'f');
           });
}

[[nodiscard]] bool isDnsSan(std::string_view value) {
    if (value.empty() || value.size() > 253 || value.front() == '.' ||
        value.back() == '.') {
        return false;
    }
    std::size_t start = 0;
    while (start < value.size()) {
        const auto dot = value.find('.', start);
        const auto end = dot == std::string_view::npos ? value.size() : dot;
        const auto label = value.substr(start, end - start);
        if (label.empty() || label.size() > 63 || label.front() == '-' ||
            label.back() == '-' ||
            !std::all_of(label.begin(), label.end(), [](char ch) {
                return (ch >= 'a' && ch <= 'z') ||
                       (ch >= '0' && ch <= '9') || ch == '-';
            })) {
            return false;
        }
        if (dot == std::string_view::npos) {
            return true;
        }
        start = dot + 1;
    }
    return false;
}

void requireEndpoint(std::string_view endpoint, std::string_view san) {
    const auto colon = endpoint.rfind(':');
    if (colon == std::string_view::npos || endpoint.find(':') != colon ||
        endpoint.substr(0, colon) != san || colon + 1 == endpoint.size()) {
        throw std::invalid_argument(
            "member endpoint must be exactly certificate-dns-san:port");
    }
    const auto port = endpoint.substr(colon + 1);
    if (port.size() > 5 || port.empty() ||
        !std::all_of(port.begin(), port.end(), [](char ch) {
            return ch >= '0' && ch <= '9';
        }) ||
        (port.size() > 1 && port.front() == '0')) {
        throw std::invalid_argument("member endpoint port is not canonical");
    }
    std::uint64_t value = 0;
    for (const auto digit : port) {
        value = value * 10 + static_cast<unsigned>(digit - '0');
    }
    if (value == 0 || value > 65535) {
        throw std::invalid_argument("member endpoint port is out of range");
    }
}

[[nodiscard]] std::string_view transitionName(
    RaftMembershipTransition transition) {
    switch (transition) {
        case RaftMembershipTransition::Stable:
            return "stable";
        case RaftMembershipTransition::EnterJoint:
            return "enter_joint";
        case RaftMembershipTransition::FinalizeJoint:
            return "finalize_joint";
    }
    throw std::invalid_argument("unknown membership transition");
}

[[nodiscard]] RaftMembershipTransition parseTransition(
    const Json& value) {
    if (!value.is_string()) {
        throw std::invalid_argument("transition must be a string");
    }
    const auto text = value.get<std::string>();
    if (text == "stable") {
        return RaftMembershipTransition::Stable;
    }
    if (text == "enter_joint") {
        return RaftMembershipTransition::EnterJoint;
    }
    if (text == "finalize_joint") {
        return RaftMembershipTransition::FinalizeJoint;
    }
    throw std::invalid_argument("membership transition is unknown");
}

[[nodiscard]] OrderedJson memberJson(const RaftMembershipMember& member) {
    OrderedJson value = OrderedJson::object();
    value["node_id"] = member.node_id.value();
    value["endpoint"] = member.endpoint;
    value["certificate_property"] = member.certificate_property;
    value["certificate_dns_san"] = member.certificate_dns_san;
    value["identity_binding_digest"] = member.identity_binding_digest;
    return value;
}

[[nodiscard]] OrderedJson retiredJson(const RaftMembershipRetiredNode& retired) {
    OrderedJson value = OrderedJson::object();
    value["node_id"] = retired.node_id.value();
    value["identity_binding_digest"] = retired.identity_binding_digest;
    value["retired_epoch"] = retired.retired_epoch;
    return value;
}

[[nodiscard]] OrderedJson recordJson(const RaftMembershipRecord& record) {
    OrderedJson value = OrderedJson::object();
    value["schema_version"] = record.schema_version;
    value["record_type"] = "raft_membership_configuration";
    value["raft_group_id"] = record.raft_group_id.value();
    value["database_generation"] = record.database_generation.value();
    value["epoch"] = record.epoch;
    value["previous_epoch"] = record.previous_epoch;
    value["previous_config_digest"] = record.previous_config_digest;
    value["change_id"] = record.change_id;
    value["transition"] = transitionName(record.transition);
    OrderedJson trust = OrderedJson::object();
    trust["identity"] = record.trust_policy.identity.value();
    trust["version"] = record.trust_policy.version;
    value["trust_policy"] = std::move(trust);
    value["members"] = OrderedJson::array();
    for (const auto& member : record.members) {
        value["members"].push_back(memberJson(member));
    }
    value["c_old_voters"] = record.c_old_voters;
    value["c_new_voters"] = record.c_new_voters;
    value["learners"] = record.learners;
    value["retired_nodes"] = OrderedJson::array();
    for (const auto& retired : record.retired_nodes) {
        value["retired_nodes"].push_back(retiredJson(retired));
    }
    return value;
}

[[nodiscard]] Json parseStrictJson(std::string_view text,
                                  std::string_view description) {
    std::vector<std::set<std::string>> object_keys;
    bool duplicate = false;
    const auto callback = [&object_keys, &duplicate](
                              int, Json::parse_event_t event, Json& parsed) {
        if (event == Json::parse_event_t::object_start) {
            object_keys.emplace_back();
        } else if (event == Json::parse_event_t::key) {
            if (object_keys.empty() ||
                !object_keys.back().insert(parsed.get<std::string>()).second) {
                duplicate = true;
            }

        } else if (event == Json::parse_event_t::object_end &&
                   !object_keys.empty()) {
            object_keys.pop_back();
        }
        return true;
    };
    Json parsed;
    try {
        parsed = Json::parse(text.begin(), text.end(), callback, true, false);
    } catch (const Json::exception& error) {
        throw std::invalid_argument(
            std::string(description) + " JSON is invalid: " + error.what());
    }
    if (duplicate) {
        throw std::invalid_argument(
            std::string(description) + " contains a duplicate object key");
    }
    return parsed;
}

[[nodiscard]] std::string encodeDurableStateValue(
    const RaftMembershipAppliedState& state) {
    OrderedJson value = OrderedJson::object();
    value["schema_version"] = kRaftMembershipProtocolVersion;
    value["state_type"] = "raft_membership_durable_state";
    value["configuration"] =
        encodeCanonicalRaftMembershipRecord(state.configuration);
    value["retained_change_ids"] = state.retained_change_ids;
    return value.dump();
}

[[nodiscard]] bool exactFields(
    const Json& value, std::initializer_list<std::string_view> fields) {
    return value.is_object() && value.size() == fields.size() &&
           std::all_of(fields.begin(), fields.end(),
                       [&value](std::string_view field) {
                           return value.contains(std::string(field));
                       });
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
    throw std::invalid_argument(
        std::string(field) + " must be an unsigned integer");
}

[[nodiscard]] std::set<std::string> requireStringSet(
    const Json& value, std::string_view field) {
    if (!value.is_array()) {
        throw std::invalid_argument(std::string(field) + " must be an array");
    }
    std::set<std::string> result;
    std::string previous;
    for (const auto& item : value) {
        auto text = requireString(item, field);
        if (!result.insert(text).second || (!previous.empty() && text <= previous)) {
            throw std::invalid_argument(
                std::string(field) + " must be sorted and unique");
        }
        previous = std::move(text);
    }
    return result;
}

void validateRecord(const RaftMembershipRecord& record) {
    if (record.schema_version != kRaftMembershipProtocolVersion) {
        throw std::invalid_argument("unsupported Raft membership version");
    }
    requireIdentifier(record.raft_group_id.value(), "raft_group_id");
    requireIdentifier(record.database_generation.value(),
                      "database_generation");
    requireIdentifier(record.trust_policy.identity.value(),
                      "trust_policy.identity");
    if (record.trust_policy.version == 0) {
        throw std::invalid_argument("trust policy version must be positive");
    }
    if (record.epoch == 0 || record.previous_epoch >= record.epoch) {
        throw std::invalid_argument("membership epochs must increase");
    }
    if (!isLowercaseDigest(record.previous_config_digest) ||
        !isLowercaseDigest(record.change_id)) {
        throw std::invalid_argument(
            "membership digests must be lowercase SHA-256");
    }
    if (record.members.empty() || record.members.size() > kMaxMembers ||
        record.c_new_voters.empty()) {
        throw std::invalid_argument(
            "membership requires members and a non-empty target voter set");
    }
    if (record.transition == RaftMembershipTransition::EnterJoint) {
        if (record.c_old_voters.empty() ||
            record.c_old_voters == record.c_new_voters) {
            throw std::invalid_argument(
                "enter_joint requires distinct non-empty old and new voters");
        }
    } else if (!record.c_old_voters.empty()) {
        throw std::invalid_argument(
            "stable/final membership must not contain C_old voters");
    }

    std::set<std::string> nodes;
    std::set<std::string> endpoints;
    std::set<std::string> sans;
    std::string previous_node;
    for (const auto& member : record.members) {
        requireIdentifier(member.node_id.value(), "member.node_id");
        if (previous_node.empty() || member.node_id.value() > previous_node) {
            previous_node = member.node_id.value();
        } else {
            throw std::invalid_argument("members must be sorted by node ID");
        }
        if (!nodes.insert(member.node_id.value()).second) {
            throw std::invalid_argument("membership contains a duplicate node");
        }
        if (member.certificate_property !=
                "x509_subject_alternative_name" ||
            !isDnsSan(member.certificate_dns_san) ||
            !endpoints.insert(member.endpoint).second ||
            !sans.insert(member.certificate_dns_san).second) {
            throw std::invalid_argument(
                "member certificate identity or endpoint is ambiguous");
        }
        requireEndpoint(member.endpoint, member.certificate_dns_san);
        if (!isLowercaseDigest(member.identity_binding_digest)) {
            throw std::invalid_argument(
                "member identity binding digest must be lowercase SHA-256");
        }
    }
    for (const auto& voter : record.c_new_voters) {
        requireIdentifier(voter, "c_new_voters node");
        if (!nodes.contains(voter) || record.learners.contains(voter)) {
            throw std::invalid_argument(
                "every C_new voter needs exactly one non-learner descriptor");
        }
    }
    for (const auto& voter : record.c_old_voters) {
        requireIdentifier(voter, "c_old_voters node");
        if (!nodes.contains(voter) || record.learners.contains(voter)) {
            throw std::invalid_argument(
                "every C_old voter needs exactly one non-learner descriptor");
        }
    }
    for (const auto& learner : record.learners) {
        requireIdentifier(learner, "learner node");
        if (!nodes.contains(learner)) {
            throw std::invalid_argument(
                "every learner needs exactly one member descriptor");
        }
    }
    std::set<std::string> active_nodes = record.c_new_voters;
    active_nodes.insert(record.c_old_voters.begin(),
                        record.c_old_voters.end());
    active_nodes.insert(record.learners.begin(), record.learners.end());
    if (active_nodes.size() != nodes.size() ||
        !std::all_of(nodes.begin(), nodes.end(),
                     [&active_nodes](const auto& node) {
                         return active_nodes.contains(node);
                     })) {
        throw std::invalid_argument(
            "all descriptors must have exactly one active role");
    }

    std::string previous_retired;
    std::set<std::string> retired;
    for (const auto& node : record.retired_nodes) {
        requireIdentifier(node.node_id.value(), "retired node");
        if (node.retired_epoch == 0 || node.retired_epoch > record.epoch ||
            !isLowercaseDigest(node.identity_binding_digest) ||
            (!previous_retired.empty() &&
             node.node_id.value() <= previous_retired) ||
            nodes.contains(node.node_id.value()) ||
            !retired.insert(node.node_id.value()).second) {
            throw std::invalid_argument(
                "retired nodes must be sorted permanent tombstones");
        }
        previous_retired = node.node_id.value();
    }
}

[[nodiscard]] RaftMembershipRecord decodeRecordJson(const Json& root) {
    if (!exactFields(root, {"schema_version", "record_type", "raft_group_id",
                            "database_generation", "epoch", "previous_epoch",
                            "previous_config_digest", "change_id",
                            "transition", "trust_policy", "members",
                            "c_old_voters", "c_new_voters", "learners",
                            "retired_nodes"}) ||
        root.at("record_type") != "raft_membership_configuration") {
        throw std::invalid_argument(
            "membership record has unknown fields or record type");
    }
    const auto& trust = root.at("trust_policy");
    if (!exactFields(trust, {"identity", "version"})) {
        throw std::invalid_argument("membership trust policy has unknown fields");
    }
    const auto schema_version =
        requireUnsigned(root.at("schema_version"), "schema_version");
    if (schema_version > std::numeric_limits<std::uint32_t>::max()) {
        throw std::invalid_argument("schema_version exceeds uint32");
    }
    RaftMembershipRecord record{
        static_cast<std::uint32_t>(schema_version),
        RaftGroupId{requireString(root.at("raft_group_id"), "raft_group_id")},
        DatabaseGeneration{requireString(
            root.at("database_generation"), "database_generation")},
        requireUnsigned(root.at("epoch"), "epoch"),
        requireUnsigned(root.at("previous_epoch"), "previous_epoch"),
        requireString(root.at("previous_config_digest"),
                      "previous_config_digest"),
        requireString(root.at("change_id"), "change_id"),
        parseTransition(root.at("transition")),
        {TrustPolicyIdentity{
             requireString(trust.at("identity"), "trust_policy.identity")},
         requireUnsigned(trust.at("version"), "trust_policy.version")},
        {},
        requireStringSet(root.at("c_old_voters"), "c_old_voters"),
        requireStringSet(root.at("c_new_voters"), "c_new_voters"),
        requireStringSet(root.at("learners"), "learners"),
        {}};
    if (!root.at("members").is_array() ||
        !root.at("retired_nodes").is_array()) {
        throw std::invalid_argument("membership arrays are malformed");
    }
    for (const auto& value : root.at("members")) {
        if (!exactFields(value, {"node_id", "endpoint", "certificate_property",
                                 "certificate_dns_san",
                                 "identity_binding_digest"})) {
            throw std::invalid_argument("membership member has unknown fields");
        }
        record.members.push_back({
            RaftStorageNodeId{requireString(value.at("node_id"), "node_id")},
            requireString(value.at("endpoint"), "endpoint"),
            requireString(value.at("certificate_property"),
                          "certificate_property"),
            requireString(value.at("certificate_dns_san"),
                          "certificate_dns_san"),
            requireString(value.at("identity_binding_digest"),
                          "identity_binding_digest")});
    }
    for (const auto& value : root.at("retired_nodes")) {
        if (!exactFields(value, {"node_id", "identity_binding_digest",
                                 "retired_epoch"})) {
            throw std::invalid_argument(
                "membership retired node has unknown fields");
        }
        record.retired_nodes.push_back({
            RaftStorageNodeId{
                requireString(value.at("node_id"), "retired node_id")},
            requireString(value.at("identity_binding_digest"),
                          "retired identity_binding_digest"),
            requireUnsigned(value.at("retired_epoch"), "retired_epoch")});
    }
    validateRecord(record);
    return record;
}

[[nodiscard]] std::vector<std::uint8_t> toBytes(std::string_view text) {
    return {text.begin(), text.end()};
}

[[nodiscard]] std::string fromBytes(
    const std::vector<std::uint8_t>& bytes) {
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

void requireBinding(const RaftMembershipProtocolConfig& protocol,
                    const RaftMembershipRecord& record) {
    if (record.raft_group_id != protocol.raft_group_id ||
        record.database_generation != protocol.database_generation ||
        record.trust_policy != protocol.trust_policy) {
        throw std::invalid_argument(
            "membership record conflicts with the provisioned group binding");
    }
}

}  // namespace

std::string encodeCanonicalRaftMembershipRecord(
    const RaftMembershipRecord& record) {
    validateRecord(record);
    return recordJson(record).dump();
}

RaftMembershipRecord decodeCanonicalRaftMembershipRecord(
    std::string_view encoded) {
    auto record = decodeRecordJson(
        parseStrictJson(encoded, "Raft membership record"));
    if (encodeCanonicalRaftMembershipRecord(record) != encoded) {
        throw std::invalid_argument(
            "Raft membership record is not its canonical encoding");
    }
    return record;
}

std::string raftMembershipRecordDigest(
    const RaftMembershipRecord& record) {
    return sha256(encodeCanonicalRaftMembershipRecord(record));
}

std::string encodeRaftMembershipCommand(
    const RaftMembershipRecord& record) {
    return std::string(kRaftMembershipCommandPrefix) +
           encodeCanonicalRaftMembershipRecord(record);
}

RaftMembershipRecord decodeRaftMembershipCommand(std::string_view command) {
    if (!command.starts_with(kRaftMembershipCommandPrefix)) {
        throw std::invalid_argument("Raft membership command prefix is invalid");
    }
    return decodeCanonicalRaftMembershipRecord(
        command.substr(kRaftMembershipCommandPrefix.size()));
}

std::string encodeRaftCatchUpBarrierCommand(
    const RaftCatchUpBarrier& barrier) {
    requireIdentifier(barrier.raft_group_id.value(), "raft_group_id");
    requireIdentifier(
        barrier.database_generation.value(), "database_generation");
    if (!isLowercaseDigest(barrier.state_sha256) ||
        !isLowercaseDigest(barrier.configuration_sha256) ||
        barrier.committed_config_epoch == 0) {
        throw std::invalid_argument("Raft catch-up barrier is malformed");
    }
    OrderedJson value = OrderedJson::object();
    value["schema_version"] = kRaftMembershipProtocolVersion;
    value["raft_group_id"] = barrier.raft_group_id.value();
    value["database_generation"] = barrier.database_generation.value();
    value["state_sha256"] = barrier.state_sha256;
    value["committed_config_epoch"] = barrier.committed_config_epoch;
    value["configuration_sha256"] = barrier.configuration_sha256;
    return std::string(kRaftCatchUpBarrierPrefix) + value.dump();
}

RaftCatchUpBarrier decodeRaftCatchUpBarrierCommand(
    std::string_view command) {
    if (!command.starts_with(kRaftCatchUpBarrierPrefix)) {
        throw std::invalid_argument("Raft catch-up barrier prefix is invalid");
    }
    const auto root = parseStrictJson(
        command.substr(kRaftCatchUpBarrierPrefix.size()),
        "Raft catch-up barrier");
    if (!exactFields(root, {"schema_version", "raft_group_id",
                            "database_generation", "state_sha256",
                            "committed_config_epoch",
                            "configuration_sha256"}) ||
        requireUnsigned(root.at("schema_version"), "schema_version") !=
            kRaftMembershipProtocolVersion) {
        throw std::invalid_argument(
            "Raft catch-up barrier has unknown fields or version");
    }
    const RaftCatchUpBarrier barrier{
        RaftGroupId{requireString(root.at("raft_group_id"), "raft_group_id")},
        DatabaseGeneration{requireString(
            root.at("database_generation"), "database_generation")},
        requireString(root.at("state_sha256"), "state_sha256"),
        requireUnsigned(root.at("committed_config_epoch"),
                        "committed_config_epoch"),
        requireString(root.at("configuration_sha256"),
                      "configuration_sha256")};
    if (encodeRaftCatchUpBarrierCommand(barrier) != command) {
        throw std::invalid_argument(
            "Raft catch-up barrier is not canonical");
    }
    return barrier;
}

RaftMembershipStateMachine::RaftMembershipStateMachine(
    const RaftMembershipProtocolConfig& config)
    : protocol_(config),
      state_{config.initial_configuration, 0, 0, {}, {}} {
    validateRecord(protocol_.initial_configuration);
    requireBinding(protocol_, protocol_.initial_configuration);
    const auto& initial = protocol_.initial_configuration;
    if (initial.transition != RaftMembershipTransition::Stable ||
        initial.previous_epoch != 0 ||
        initial.previous_config_digest != std::string(64, '0') ||
        !initial.c_old_voters.empty()) {
        throw std::invalid_argument(
            "protocol genesis configuration must be one stable rooted record");
    }
    state_.configuration = initial;
    state_.configuration_sha256 = raftMembershipRecordDigest(initial);
    state_.retained_change_ids.insert(initial.change_id);
}

RaftMemberRole RaftMembershipStateMachine::roleOf(
    std::string_view node_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto& config = state_.configuration;
    if (config.c_new_voters.contains(std::string(node_id)) ||
        (config.transition == RaftMembershipTransition::EnterJoint &&
         config.c_old_voters.contains(std::string(node_id)))) {
        return RaftMemberRole::Voter;
    }
    if (config.learners.contains(std::string(node_id))) {
        return RaftMemberRole::Learner;
    }
    return RaftMemberRole::Removed;
}

bool RaftMembershipStateMachine::isVoter(std::string_view node_id) const {
    return roleOf(node_id) == RaftMemberRole::Voter;
}

bool RaftMembershipStateMachine::isReplicationMember(
    std::string_view node_id) const {
    return roleOf(node_id) != RaftMemberRole::Removed;
}

std::set<std::string> RaftMembershipStateMachine::voters() const {
    std::lock_guard<std::mutex> lock(mutex_);
    auto result = state_.configuration.c_new_voters;
    if (state_.configuration.transition ==
        RaftMembershipTransition::EnterJoint) {
        result.insert(state_.configuration.c_old_voters.begin(),
                      state_.configuration.c_old_voters.end());
    }
    return result;
}

std::set<std::string> RaftMembershipStateMachine::replicationMembers() const {
    std::lock_guard<std::mutex> lock(mutex_);
    auto result = state_.configuration.c_new_voters;
    if (state_.configuration.transition ==
        RaftMembershipTransition::EnterJoint) {
        result.insert(state_.configuration.c_old_voters.begin(),
                      state_.configuration.c_old_voters.end());
    }
    result.insert(state_.configuration.learners.begin(),
                  state_.configuration.learners.end());
    return result;
}

bool RaftMembershipStateMachine::hasQuorum(
    const std::set<std::string>& acknowledgements) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto count_in = [&](const std::set<std::string>& side) {
        std::size_t count = 0;
        for (const auto& node : acknowledgements) {
            count += side.contains(node) ? 1 : 0;
        }
        return count;
    };
    const auto& config = state_.configuration;
    if (config.transition == RaftMembershipTransition::EnterJoint) {
        return count_in(config.c_old_voters) >=
                   config.c_old_voters.size() / 2 + 1 &&
               count_in(config.c_new_voters) >=
                   config.c_new_voters.size() / 2 + 1;
    }
    return count_in(config.c_new_voters) >=
           config.c_new_voters.size() / 2 + 1;
}

RaftConfigurationFence
RaftMembershipStateMachine::configurationFence() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return {kRaftMembershipProtocolVersion,
            protocol_.raft_group_id.value(),
            protocol_.database_generation.value(),
            state_.configuration.epoch,
            state_.configuration_sha256,
            state_.applied_index,
            state_.applied_term,
            protocol_.trust_policy.version,
            protocol_.revocation_generation};
}

RaftMembershipAppliedState
RaftMembershipStateMachine::appliedState() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return state_;
}

std::string RaftMembershipStateMachine::encodeDurableState() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return encodeDurableStateValue(state_);
}

bool RaftMembershipStateMachine::isJoint() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return state_.configuration.transition ==
           RaftMembershipTransition::EnterJoint;
}

void RaftMembershipStateMachine::requireFence(
    const RaftConfigurationFence& fence) const {
    if (fence != configurationFence()) {
        throw std::invalid_argument(
            "Raft configuration fence is stale, future, or conflicting");
    }
}

bool RaftMembershipStateMachine::validateAppendProvisionalFence(
    const RaftConfigurationFence& fence,
    std::uint64_t leader_commit,
    const std::optional<themisdb::sharding::LogEntry>& retained_exact_entry,
    const std::vector<themisdb::sharding::LogEntry>& requested_entries) const {
        if (leader_commit < fence.committed_config_index) {
            return false;
        }
        const auto exact_entry = [&]() -> std::optional<themisdb::sharding::LogEntry> {
            if (retained_exact_entry &&
                retained_exact_entry->index ==
                    fence.committed_config_index) {
                return retained_exact_entry;
            }
            for (const auto& entry : requested_entries) {
                if (entry.index == fence.committed_config_index) {
                    return entry;
                }
            }
            return std::nullopt;
        }();
        if (!exact_entry ||
            exact_entry->term != fence.committed_config_term ||
            !exact_entry->command.starts_with(kRaftMembershipCommandPrefix)) {
            return false;
        }
        try {
            const auto record = decodeRaftMembershipCommand(exact_entry->command);
            std::lock_guard<std::mutex> lock(mutex_);
            const auto next =
                planApplication(record, exact_entry->index, exact_entry->term);
            const RaftConfigurationFence expected{
                kRaftMembershipProtocolVersion,
                protocol_.raft_group_id.value(),
                protocol_.database_generation.value(),
                next.configuration.epoch,
                next.configuration_sha256,
                next.applied_index,
                next.applied_term,
                protocol_.trust_policy.version,
                protocol_.revocation_generation};
            return fence == expected;
        } catch (const std::exception&) {
            return false;
        }
}

bool RaftMembershipStateMachine::validateProspectiveJointQuorum(
    const RaftMembershipRecord& record,
    const std::set<std::string>& acknowledgements) const {
        validateRecord(record);
        if (record.transition != RaftMembershipTransition::EnterJoint) {
            return false;
        }
        const auto count_in = [&acknowledgements](const std::set<std::string>& side) {
            return static_cast<std::size_t>(std::count_if(
                acknowledgements.begin(), acknowledgements.end(),
                [&side](const auto& node) { return side.contains(node); }));
        };
        return count_in(record.c_old_voters) >=
                   record.c_old_voters.size() / 2 + 1 &&
               count_in(record.c_new_voters) >=
                   record.c_new_voters.size() / 2 + 1;
}

void RaftMembershipStateMachine::validateTransition(
    const RaftMembershipRecord& record,
    std::uint64_t index,
    std::uint64_t term) const {
        std::lock_guard<std::mutex> lock(mutex_);
        (void)planApplication(record, index, term);
}

void RaftMembershipStateMachine::requireCatchUpProof(
    const RaftLearnerCatchUpProof& proof,
    std::uint64_t now_unix_ms,
    std::string_view leader_id,
    std::uint64_t leader_term,
    std::uint64_t replica_match_index,
    const themisdb::sharding::RaftLog& log) const {
        if (!isLowercaseDigest(proof.admission_id) ||
            !isLowercaseDigest(proof.identity_binding_digest) ||
            !isLowercaseDigest(proof.prefix_digest_sha256) ||
            !isLowercaseDigest(proof.state_sha256) ||
            !isLowercaseDigest(proof.configuration_sha256)) {
            throw std::invalid_argument(
                "learner catch-up proof contains missing or malformed evidence");
        }
        if (proof.issued_at_unix_ms > now_unix_ms ||
            proof.expires_at_unix_ms <= now_unix_ms ||
            proof.expires_at_unix_ms <= proof.issued_at_unix_ms ||
            proof.admission_expires_at_unix_ms < proof.expires_at_unix_ms ||
            proof.expires_at_unix_ms - proof.issued_at_unix_ms >
                kCatchUpProofMaximumAgeMs ||
            now_unix_ms - proof.issued_at_unix_ms >
                kCatchUpProofMaximumAgeMs) {
            throw std::invalid_argument(
                "learner catch-up proof is stale or has invalid freshness");
        }
        if (proof.leader_id.value() != leader_id ||
            proof.leader_term == 0 || proof.leader_term != leader_term ||
            proof.barrier_index == 0 || proof.barrier_term != leader_term ||
            replica_match_index < proof.barrier_index) {
            throw std::invalid_argument(
                "learner catch-up proof does not match current leadership or lag");
        }
        const auto fence = configurationFence();
        if (proof.raft_group_id != fence.raft_group_id ||
            proof.database_generation != fence.database_generation ||
            proof.applied_config_epoch != fence.committed_epoch ||
            proof.configuration_sha256 != fence.configuration_sha256) {
            throw std::invalid_argument(
                "learner catch-up proof configuration binding conflicts");
        }
        std::optional<RaftMembershipMember> learner;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (state_.configuration.transition ==
                    RaftMembershipTransition::EnterJoint ||
                !state_.configuration.learners.contains(
                    proof.learner_id.value())) {
                throw std::invalid_argument(
                    "catch-up proof learner is not committed in stable state");
            }
            const auto found = std::find_if(
                state_.configuration.members.begin(),
                state_.configuration.members.end(),
                [&proof](const auto& member) {
                    return member.node_id == proof.learner_id;
                });
            if (found == state_.configuration.members.end()) {
                throw std::runtime_error("committed learner descriptor is missing");
            }
            learner = *found;
        }
        if (learner->certificate_dns_san !=
                proof.authenticated_certificate_dns_san ||
            learner->identity_binding_digest != proof.identity_binding_digest ||
            proof.admission_id != learner->identity_binding_digest) {
            throw std::invalid_argument(
                "catch-up proof admission identity does not match committed learner");
        }
        const auto commit = log.getCommitIndexChecked();
        const auto barrier = log.getEntry(proof.barrier_index);
        if (!commit || *commit < proof.barrier_index || !barrier ||
            barrier->term != proof.barrier_term ||
            !barrier->command.starts_with(kRaftCatchUpBarrierPrefix)) {
            throw std::invalid_argument(
                "catch-up barrier is missing or is not committed in the current term");
        }
        try {
            const auto barrier_value =
                decodeRaftCatchUpBarrierCommand(barrier->command);
            if (barrier_value.raft_group_id.value() != fence.raft_group_id ||
                barrier_value.database_generation.value() !=
                    fence.database_generation ||
                barrier_value.state_sha256 != proof.state_sha256 ||
                barrier_value.committed_config_epoch != fence.committed_epoch ||
                barrier_value.configuration_sha256 !=
                    proof.configuration_sha256) {
                throw std::invalid_argument(
                    "catch-up barrier state/configuration evidence conflicts");
            }
        } catch (const std::invalid_argument&) {
            throw;
        } catch (const Json::exception& error) {
            throw std::invalid_argument(
                std::string("catch-up barrier is malformed: ") + error.what());
        }
        const auto prefix = log.prefixDigestThrough(
            proof.barrier_index, fence.raft_group_id,
            fence.database_generation);
        if (prefix != proof.prefix_digest_sha256) {
            throw std::invalid_argument(
                "learner catch-up proof prefix digest conflicts");
    }
}

RaftMembershipAppliedState RaftMembershipStateMachine::planApplication(
    const RaftMembershipRecord& record,
    std::uint64_t index,
    std::uint64_t term) const {
    validateRecord(record);
    requireBinding(protocol_, record);
    if (index == 0 || term == 0) {
        throw std::invalid_argument(
            "committed membership application requires an index and term");
    }
    if (record.previous_epoch != state_.configuration.epoch ||
        record.epoch != state_.configuration.epoch + 1 ||
        record.previous_config_digest != state_.configuration_sha256) {
        throw std::invalid_argument(
            "membership epoch or previous configuration digest conflicts");
    }
    if (state_.retained_change_ids.contains(record.change_id)) {
        throw std::invalid_argument(
            "membership change_id was already used");
    }

    const auto& current = state_.configuration;
    if (current.transition == RaftMembershipTransition::EnterJoint) {
        std::set<std::string> final_nodes = current.c_new_voters;
        final_nodes.insert(current.learners.begin(), current.learners.end());
        auto expected_members = current.members;
        expected_members.erase(
            std::remove_if(expected_members.begin(), expected_members.end(),
                           [&final_nodes](const auto& member) {
                               return !final_nodes.contains(member.node_id.value());
                           }),
            expected_members.end());
        auto expected_retired = current.retired_nodes;
        for (const auto& old_only : current.c_old_voters) {
            if (current.c_new_voters.contains(old_only)) {
                continue;
            }
            const auto member = std::find_if(
                current.members.begin(), current.members.end(),
                [&](const auto& candidate) {
                    return candidate.node_id.value() == old_only;
                });
            if (member == current.members.end()) {
                throw std::runtime_error(
                    "joint state lost an old voter descriptor");
            }
            expected_retired.push_back({RaftStorageNodeId{old_only},
                                        member->identity_binding_digest,
                                        record.epoch});
        }
        std::sort(expected_retired.begin(), expected_retired.end(),
                  [](const auto& lhs, const auto& rhs) {
                      return lhs.node_id.value() < rhs.node_id.value();
                  });
        if (record.transition != RaftMembershipTransition::FinalizeJoint ||
            record.c_new_voters != current.c_new_voters ||
            record.learners != current.learners ||
            record.members != expected_members ||
            record.retired_nodes != expected_retired) {
            throw std::invalid_argument(
                "joint membership can only finalize its exact target");
        }
    } else if (record.transition ==
               RaftMembershipTransition::FinalizeJoint) {
        throw std::invalid_argument(
            "finalize_joint requires an active joint transition");
    } else if (record.transition == RaftMembershipTransition::Stable) {
        std::set<std::string> added;
        std::set_difference(
            record.learners.begin(), record.learners.end(),
            current.learners.begin(), current.learners.end(),
            std::inserter(added, added.end()));
        std::set<std::string> removed;
        std::set_difference(
            current.learners.begin(), current.learners.end(),
            record.learners.begin(), record.learners.end(),
            std::inserter(removed, removed.end()));
        auto expected_members = current.members;
        for (const auto& member : record.members) {
            if (!std::any_of(expected_members.begin(), expected_members.end(),
                             [&member](const auto& existing) {
                                 return existing.node_id == member.node_id;
                             })) {
                expected_members.push_back(member);
            }
        }
        std::sort(expected_members.begin(), expected_members.end(),
                  [](const auto& lhs, const auto& rhs) {
                      return lhs.node_id.value() < rhs.node_id.value();
                  });
        if (record.c_new_voters != current.c_new_voters ||
            added.size() != 1 || !removed.empty() ||
            record.c_old_voters != current.c_old_voters ||
            record.members != expected_members ||
            record.retired_nodes != current.retired_nodes) {
            throw std::invalid_argument(
                "stable transition may add exactly one learner only");
        }
    } else {
        std::set<std::string> promoted;
        std::set_difference(
            record.c_new_voters.begin(), record.c_new_voters.end(),
            current.c_new_voters.begin(), current.c_new_voters.end(),
            std::inserter(promoted, promoted.end()));
        std::set<std::string> removed;
        std::set_difference(
            current.c_new_voters.begin(), current.c_new_voters.end(),
            record.c_new_voters.begin(), record.c_new_voters.end(),
            std::inserter(removed, removed.end()));
        const bool promotion =
            promoted.size() == 1 && removed.empty() &&
            current.learners.contains(*promoted.begin()) &&
            record.learners.size() + 1 == current.learners.size();
        const bool removal =
            removed.size() == 1 && promoted.empty() &&
            record.learners == current.learners &&
            current.c_new_voters.size() > 1;
        if (record.c_old_voters != current.c_new_voters ||
            (!promotion && !removal) ||
            record.members != current.members ||
            record.retired_nodes != current.retired_nodes) {
            throw std::invalid_argument(
                "enter_joint must promote one learner or remove one voter");
        }
    }

    RaftMembershipAppliedState next = state_;
    next.configuration = record;
    next.applied_index = index;
    next.applied_term = term;
    next.configuration_sha256 = raftMembershipRecordDigest(record);
    next.retained_change_ids.insert(record.change_id);
    return next;
}

bool RaftMembershipStateMachine::applyCommittedEntry(
    themisdb::sharding::RaftLog& log,
    const themisdb::sharding::LogEntry& entry) {
    if (!entry.command.starts_with(kRaftMembershipCommandPrefix)) {
        return false;
    }
    std::lock_guard<std::mutex> apply_lock(apply_mutex_);
    const auto record = decodeRaftMembershipCommand(entry.command);
    std::optional<RaftMembershipAppliedState> next;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (entry.index <= state_.applied_index) {
            if (entry.index == state_.applied_index &&
                entry.term == state_.applied_term &&
                record == state_.configuration) {
                return true;
            }
            throw std::invalid_argument(
                "membership replay conflicts at the durable apply cursor");
        }
        next.emplace(planApplication(record, entry.index, entry.term));
    }
    const auto durable = encodeDurableStateValue(*next);
    log.persistMembershipState(
        durable, next->applied_index, next->applied_term);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (state_.applied_index >= next->applied_index ||
            state_.configuration_sha256 !=
                next->configuration.previous_config_digest) {
            throw std::runtime_error(
                "membership state changed while durable apply was in progress");
        }
        state_ = std::move(*next);
    }
    return true;
}

void RaftMembershipStateMachine::applyCommittedEntries(
    themisdb::sharding::RaftLog& log) {
    const auto commit_index = log.getCommitIndexChecked();
    if (!commit_index) {
        throw std::runtime_error(
            "cannot read Raft commit index during membership replay");
    }
    std::uint64_t cursor;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        cursor = state_.applied_index;
    }
    if (cursor > *commit_index) {
        throw std::runtime_error(
            "membership apply cursor is ahead of the committed Raft prefix");
    }
    const auto snapshot_index = log.getSnapshotIndex();
    if (cursor < snapshot_index) {
        throw std::runtime_error(
            "membership snapshot state was not restored to the journal anchor");
    }
    for (std::uint64_t index = cursor + 1; index <= *commit_index; ++index) {
        const auto entry = log.getEntry(index);
        if (!entry) {
            throw std::runtime_error(
                "committed membership replay entry is unavailable");
        }
        (void)applyCommittedEntry(log, *entry);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (entry->command.starts_with(kRaftMembershipCommandPrefix) &&
                state_.applied_index != index) {
                throw std::runtime_error(
                    "membership apply cursor did not advance exactly");
            }
        }
        if (index == std::numeric_limits<std::uint64_t>::max()) {
            break;
        }
    }
}

void RaftMembershipStateMachine::restoreDurableState(
    std::string_view canonical_configuration,
    std::uint64_t applied_index,
    std::uint64_t applied_term) {
    const auto durable =
        parseStrictJson(canonical_configuration,
                        "Raft membership durable state");
    if (!exactFields(durable, {"schema_version", "state_type",
                               "configuration", "retained_change_ids"}) ||
        durable.at("schema_version") != kRaftMembershipProtocolVersion ||
        durable.at("state_type") != "raft_membership_durable_state") {
        throw std::runtime_error(
            "Raft membership durable state has unknown fields or version");
    }
    auto record = decodeCanonicalRaftMembershipRecord(
        requireString(durable.at("configuration"), "configuration"));
    const auto retained = requireStringSet(
        durable.at("retained_change_ids"), "retained_change_ids");
    if (!retained.contains(record.change_id) ||
        !retained.contains(protocol_.initial_configuration.change_id)) {
        throw std::runtime_error(
            "Raft membership durable state lost retained change IDs");
    }
    requireBinding(protocol_, record);
    if (applied_index == 0) {
        if (record != protocol_.initial_configuration || applied_term != 0) {
            throw std::runtime_error(
                "protocol journal genesis membership state conflicts");
        }
    } else if (applied_term == 0 ||
               record.epoch < protocol_.initial_configuration.epoch) {
        throw std::runtime_error(
            "protocol journal membership state is malformed");
    }
    std::lock_guard<std::mutex> lock(mutex_);
    state_.configuration = std::move(record);
    state_.applied_index = applied_index;
    state_.applied_term = applied_term;
    state_.configuration_sha256 =
        raftMembershipRecordDigest(state_.configuration);
    state_.retained_change_ids = retained;
    if (encodeDurableStateValue(state_) != canonical_configuration) {
        throw std::runtime_error(
            "Raft membership durable state is not canonical");
    }
}

std::vector<std::uint8_t>
RaftMembershipStateMachine::captureSnapshotExtension(
    std::uint64_t committed_index,
    std::uint64_t committed_term,
    std::string_view snapshot_prefix_digest) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (committed_index == 0 || committed_term == 0 ||
        state_.applied_index > committed_index ||
        (state_.applied_index == committed_index &&
         state_.applied_term != committed_term)) {
        throw std::runtime_error(
            "membership snapshot cannot represent the requested boundary");
    }
    if (!isLowercaseDigest(snapshot_prefix_digest)) {
        throw std::invalid_argument(
            "membership snapshot prefix digest must be lowercase SHA-256");
    }
    OrderedJson extension = OrderedJson::object();
    extension["schema_version"] = kRaftMembershipProtocolVersion;
    extension["extension_type"] = "themisdb.raft.membership.v1";
    extension["raft_group_id"] = protocol_.raft_group_id.value();
    extension["database_generation"] =
        protocol_.database_generation.value();
    extension["committed_index"] = committed_index;
    extension["committed_term"] = committed_term;
    extension["snapshot_prefix_digest"] = snapshot_prefix_digest;
    extension["applied_index"] = committed_index;
    extension["applied_term"] = committed_term;
    extension["committed_config_epoch"] = state_.configuration.epoch;
    extension["committed_config_digest"] = state_.configuration_sha256;
    extension["configuration"] =
        Json::parse(encodeCanonicalRaftMembershipRecord(state_.configuration));
    extension["retained_change_ids"] = state_.retained_change_ids;
    extension["retired_nodes"] = OrderedJson::array();
    for (const auto& retired : state_.configuration.retired_nodes) {
        extension["retired_nodes"].push_back(retiredJson(retired));
    }
    return toBytes(extension.dump());
}

std::string RaftMembershipStateMachine::restoreSnapshotExtension(
    const std::vector<std::uint8_t>& extension,
    std::uint64_t committed_index,
    std::uint64_t committed_term) {
    const auto encoded = fromBytes(extension);
    const auto root =
        parseStrictJson(encoded, "Raft membership snapshot extension");
    if (!exactFields(root, {"schema_version", "extension_type",
                            "raft_group_id", "database_generation",
                            "committed_index", "committed_term",
                            "snapshot_prefix_digest",
                            "applied_index", "applied_term",
                            "committed_config_epoch",
                            "committed_config_digest", "configuration",
                            "retained_change_ids", "retired_nodes"}) ||
        root.at("schema_version") != kRaftMembershipProtocolVersion ||
        root.at("extension_type") != "themisdb.raft.membership.v1" ||
        root.at("raft_group_id") != protocol_.raft_group_id.value() ||
        root.at("database_generation") !=
            protocol_.database_generation.value() ||
        requireUnsigned(root.at("committed_index"), "committed_index") !=
            committed_index ||
        requireUnsigned(root.at("committed_term"), "committed_term") !=
            committed_term) {
        throw std::invalid_argument(
            "membership snapshot extension binding or boundary conflicts");
    }
    const auto config_text = root.at("configuration").dump();
    auto config = decodeCanonicalRaftMembershipRecord(config_text);
    requireBinding(protocol_, config);
    const auto applied_index =
        requireUnsigned(root.at("applied_index"), "applied_index");
    const auto applied_term =
        requireUnsigned(root.at("applied_term"), "applied_term");
    if (applied_index > committed_index ||
        (applied_index == committed_index &&
         applied_term != committed_term) ||
        root.at("committed_config_epoch") != config.epoch ||
        root.at("committed_config_digest") !=
            raftMembershipRecordDigest(config)) {
        throw std::invalid_argument(
            "membership snapshot configuration digest or cursor conflicts");
    }
    const auto changes = requireStringSet(
        root.at("retained_change_ids"), "retained_change_ids");
    if (!changes.contains(config.change_id)) {
        throw std::invalid_argument(
            "membership snapshot omits its committed change ID");
    }
    if (!root.at("retired_nodes").is_array() ||
        root.at("retired_nodes") != recordJson(config).at("retired_nodes")) {
        throw std::invalid_argument(
            "membership snapshot tombstones conflict");
    }
    const auto canonical = encodeCanonicalRaftMembershipRecord(config);
    const auto snapshot_prefix_digest = requireString(
        root.at("snapshot_prefix_digest"), "snapshot_prefix_digest");
    if (!isLowercaseDigest(snapshot_prefix_digest)) {
        throw std::invalid_argument(
            "membership snapshot prefix digest is invalid");
    }
    const auto canonical_extension =
        OrderedJson::parse(encoded).dump();
    if (canonical_extension != encoded) {
        throw std::invalid_argument(
            "membership snapshot extension is not canonical JSON");
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (state_.applied_index > applied_index ||
        (state_.applied_index == applied_index &&
         (state_.applied_term != applied_term ||
          encodeCanonicalRaftMembershipRecord(state_.configuration) !=
              canonical))) {
        throw std::runtime_error(
            "membership snapshot restore would roll back or conflict");
    }
    state_.configuration = std::move(config);
    state_.applied_index = applied_index;
    state_.applied_term = applied_term;
    state_.configuration_sha256 =
        raftMembershipRecordDigest(state_.configuration);
    state_.retained_change_ids = changes;
    return snapshot_prefix_digest;
}

std::unique_ptr<RaftMembershipStateMachine>
RaftMembershipStateMachine::clone() const {
    std::lock_guard<std::mutex> lock(mutex_);
    auto result =
        std::make_unique<RaftMembershipStateMachine>(protocol_);
    result->state_ = state_;
    return result;
}

RaftMembershipRecord
RaftMembershipStateMachine::makeTransitionRecord(
    RaftMembershipTransition transition,
    const std::set<std::string>& c_new_voters,
    const std::set<std::string>& learners,
    std::vector<RaftMembershipMember> members,
    std::vector<RaftMembershipRetiredNode> retired_nodes,
    std::string_view change_label) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (state_.configuration.epoch ==
        std::numeric_limits<std::uint64_t>::max()) {
        throw std::overflow_error("Raft membership epoch is exhausted");
    }
    std::sort(members.begin(), members.end(), [](const auto& lhs,
                                                const auto& rhs) {
        return lhs.node_id.value() < rhs.node_id.value();
    });
    std::sort(retired_nodes.begin(), retired_nodes.end(),
              [](const auto& lhs, const auto& rhs) {
                  return lhs.node_id.value() < rhs.node_id.value();
              });
    RaftMembershipRecord record{
        kRaftMembershipProtocolVersion,
        protocol_.raft_group_id,
        protocol_.database_generation,
        state_.configuration.epoch + 1,
        state_.configuration.epoch,
        state_.configuration_sha256,
        {},
        transition,
        protocol_.trust_policy,
        std::move(members),
        transition == RaftMembershipTransition::EnterJoint
            ? state_.configuration.c_new_voters
            : std::set<std::string>{},
        c_new_voters,
        learners,
        std::move(retired_nodes)};
    const auto change_bytes =
        state_.configuration_sha256 + "|" +
        std::to_string(record.epoch) + "|" +
        std::string(change_label);
    record.change_id = sha256(change_bytes);
    if (state_.retained_change_ids.contains(record.change_id)) {
        throw std::runtime_error("generated membership change_id is not unique");
    }
    validateRecord(record);
    return record;
}

RaftMembershipRecord RaftMembershipStateMachine::makeAddLearnerRecord(
    const RaftMembershipMember& learner) const {
    std::set<std::string> voters;
    std::set<std::string> learners;
    std::vector<RaftMembershipMember> members;
    std::vector<RaftMembershipRetiredNode> retired;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (state_.configuration.transition ==
                RaftMembershipTransition::EnterJoint ||
            state_.configuration.learners.contains(learner.node_id.value()) ||
            state_.configuration.c_new_voters.contains(
                learner.node_id.value()) ||
            std::any_of(state_.configuration.retired_nodes.begin(),
                        state_.configuration.retired_nodes.end(),
                        [&](const auto& tombstone) {
                            return tombstone.node_id == learner.node_id;
                        })) {
            throw std::invalid_argument(
                "learner add requires stable state and an unused node ID");
        }
        voters = state_.configuration.c_new_voters;
        learners = state_.configuration.learners;
        members = state_.configuration.members;
        retired = state_.configuration.retired_nodes;
    }
    members.push_back(learner);
    learners.insert(learner.node_id.value());
    return makeTransitionRecord(
        RaftMembershipTransition::Stable, voters, learners,
        std::move(members), std::move(retired),
        "add-learner:" + learner.node_id.value());
}

RaftMembershipRecord
RaftMembershipStateMachine::makePromoteLearnerRecord(
    std::string_view node_id) const {
    std::set<std::string> voters;
    std::set<std::string> learners;
    std::vector<RaftMembershipMember> members;
    std::vector<RaftMembershipRetiredNode> retired;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (state_.configuration.transition ==
                RaftMembershipTransition::EnterJoint ||
            !state_.configuration.learners.contains(std::string(node_id))) {
            throw std::invalid_argument(
                "promotion requires a current learner in stable state");
        }
        voters = state_.configuration.c_new_voters;
        learners = state_.configuration.learners;
        members = state_.configuration.members;
        retired = state_.configuration.retired_nodes;
    }
    voters.insert(std::string(node_id));
    learners.erase(std::string(node_id));
    return makeTransitionRecord(
        RaftMembershipTransition::EnterJoint, voters, learners,
        std::move(members), std::move(retired),
        "promote-learner:" + std::string(node_id));
}

RaftMembershipRecord RaftMembershipStateMachine::makeRemoveVoterRecord(
    std::string_view node_id) const {
    std::set<std::string> voters;
    std::set<std::string> learners;
    std::vector<RaftMembershipMember> members;
    std::vector<RaftMembershipRetiredNode> retired;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (state_.configuration.transition ==
                RaftMembershipTransition::EnterJoint ||
            !state_.configuration.c_new_voters.contains(std::string(node_id)) ||
            state_.configuration.c_new_voters.size() == 1) {
            throw std::invalid_argument(
                "removal requires a non-final voter in stable state");
        }
        voters = state_.configuration.c_new_voters;
        learners = state_.configuration.learners;
        members = state_.configuration.members;
        retired = state_.configuration.retired_nodes;
        if (std::none_of(members.begin(), members.end(),
                         [&](const auto& candidate) {
                             return candidate.node_id.value() == node_id;
                         })) {
            throw std::runtime_error("voter descriptor is missing");
        }
    }
    voters.erase(std::string(node_id));
    return makeTransitionRecord(
        RaftMembershipTransition::EnterJoint, voters, learners,
        std::move(members), std::move(retired),
        "remove-voter:" + std::string(node_id));
}

RaftMembershipRecord
RaftMembershipStateMachine::makeFinalizeJointRecord() const {
    std::set<std::string> voters;
    std::set<std::string> learners;
    std::vector<RaftMembershipMember> members;
    std::vector<RaftMembershipRetiredNode> retired;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (state_.configuration.transition !=
            RaftMembershipTransition::EnterJoint) {
            throw std::invalid_argument(
                "finalization requires an active joint transition");
        }
        voters = state_.configuration.c_new_voters;
        learners = state_.configuration.learners;
        members = state_.configuration.members;
        retired = state_.configuration.retired_nodes;
        for (const auto& old_only : state_.configuration.c_old_voters) {
            if (state_.configuration.c_new_voters.contains(old_only)) {
                continue;
            }
            const auto member = std::find_if(
                members.begin(), members.end(), [&](const auto& candidate) {
                    return candidate.node_id.value() == old_only;
                });
            if (member == members.end()) {
                throw std::runtime_error(
                    "joint removal is missing the old voter descriptor");
            }
            retired.push_back({RaftStorageNodeId{old_only},
                               member->identity_binding_digest,
                               state_.configuration.epoch + 1});
            members.erase(member);
        }
    }
    return makeTransitionRecord(
        RaftMembershipTransition::FinalizeJoint, voters, learners,
        std::move(members), std::move(retired), "finalize-joint");
}

}  // namespace themis::sharding
