/**
 * @file raft_configuration.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include <set>
#include <string>
#include <mutex>

namespace themis {
namespace sharding {

/**
 * @brief Raft membership configuration entry.
 *
 * Describes either a stable configuration (`is_joint_consensus == false`) or a
 * joint-consensus transition requiring quorums in both old and new sets.
 */
struct ConfigurationEntry {
    std::set<std::string> old_members;  ///< Previous membership; empty outside transitions.
    std::set<std::string> new_members;  ///< Active or target membership set.
    bool is_joint_consensus;            ///< True while joint consensus rules are active.
};

/**
 * @brief Thread-safe manager for Raft cluster membership state.
 *
 * Supports local joint-consensus calculations. This helper does not establish
 * committed membership, persist configuration, or validate transitions.
 * Each operation is synchronized individually; results from separate calls
 * need not refer to the same configuration.
 */
class RaftConfiguration {
public:
    /** @brief Construct empty configuration without members. */
    RaftConfiguration();

    /**
     * @brief Construct stable configuration from initial member set.
     * @param members Non-empty initial active member set with no empty IDs.
     * @throws std::invalid_argument If the set is empty or contains an empty ID.
     */
    explicit RaftConfiguration(const std::set<std::string>& members);

    // Membership changes
    /**
     * @brief Start joint-consensus transition that adds one node.
     * @param node_id Node identifier to include in the new configuration.
     * @throws std::invalid_argument If the ID is empty, already a member, or the
     *         configuration has not been initialized with voters.
     * @throws std::runtime_error If another membership transition is already active.
     */
    void addNode(const std::string& node_id);

    /**
     * @brief Start joint-consensus transition that removes one node.
     * @param node_id Node identifier to remove from new configuration.
     * @throws std::invalid_argument If the ID is empty, not a member, or removing
     *         it would leave no voter.
     * @throws std::runtime_error If another membership transition is already active.
     */
    void removeNode(const std::string& node_id);

    /**
     * @brief Apply externally prepared configuration state.
     * @param entry Configuration entry to install atomically.
     * @throws std::invalid_argument If required member sets are empty or contain
     *         empty IDs, a stable entry has old members, or a joint entry has
     *         identical old and new members; also if a joint entry does not
     *         extend the current stable members, a joint transition is replaced,
     *         or a stable entry does not finalize the active joint target.
     * @note Invalid entries leave the current configuration unchanged.
     *       Re-applying the exact current entry is idempotent. This local helper
     *       does not prove that the entry was committed or authenticated.
     */
    void applyConfiguration(const ConfigurationEntry& entry);

    // State queries
    /** @brief Return true while a membership transition is active. */
    bool isInTransition() const;

    /** @brief Return true when joint-consensus quorum rules are enabled. */
    bool isJointConsensus() const;

    /**
     * @brief Check whether a node belongs to current effective membership.
     * @param node_id Node identifier to test.
     * @return True when node participates in the active state.
     */
    bool isMember(const std::string& node_id) const;

    /**
     * @brief Return effective members for the current state.
     * @return Union of old/new members during transition, otherwise stable set.
     */
    std::set<std::string> getMembers() const;

    /** @brief Return old configuration members used in joint consensus. */
    std::set<std::string> getOldMembers() const;

    /** @brief Return new/target configuration members. */
    std::set<std::string> getNewMembers() const;

    // Quorum calculation
    /**
     * @brief Validate whether provided votes satisfy quorum requirements.
     * @param votes Node IDs that voted/acknowledged.
     * @return True when quorum is met for stable or joint-consensus state;
     *         false for an empty configuration. IDs outside the configuration
     *         do not count.
     * @note This checks local state only; it does not establish a committed
     *       configuration or authenticate the provided IDs.
     */
    [[nodiscard]] bool hasQuorum(const std::set<std::string>& votes) const;

    /**
     * @brief Return the majority size of a non-empty stable configuration.
     * @return Stable configuration's majority threshold.
     * @throws std::logic_error If the configuration is empty or joint.
     * @note A scalar cannot express joint-consensus quorum. Use hasQuorum()
     *       with authenticated voter IDs; a count alone does not validate them.
     */
    [[nodiscard]] size_t getQuorumSize() const;

private:
    std::set<std::string> old_members_;
    std::set<std::string> new_members_;
    bool is_joint_consensus_;
    mutable std::mutex mutex_;

    /**
     * @brief Compute majority quorum for membership size.
     * @param size Number of members in configuration.
     * @return Majority threshold (`size/2 + 1`).
     */
    size_t calculateQuorum(size_t size) const;
};

}  // namespace sharding
}  // namespace themis
