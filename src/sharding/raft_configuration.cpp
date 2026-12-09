/**
 * @file raft_configuration.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "sharding/raft_configuration.h"
#include <stdexcept>

namespace themis {
namespace sharding {

namespace {

void validateMemberIds(
    const std::set<std::string>& members,
    const char* configuration_name) {
    if (members.empty()) {
        throw std::invalid_argument(
            std::string(configuration_name) + " membership must not be empty");
    }
    if (members.count("") != 0) {
        throw std::invalid_argument(
            std::string(configuration_name) + " membership contains an empty node ID");
    }
}

}  // namespace

RaftConfiguration::RaftConfiguration()
    : is_joint_consensus_(false) {}

RaftConfiguration::RaftConfiguration(const std::set<std::string>& members)
    : new_members_(members), is_joint_consensus_(false) {
    validateMemberIds(new_members_, "initial");
}

/**
 * @brief Add Node.
 * @param[in] node_id Identifier of the node.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: lock(), insert().
 */
void RaftConfiguration::addNode(const std::string& node_id) {
    if (node_id.empty()) {
        throw std::invalid_argument("Cannot add a node with an empty ID");
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (is_joint_consensus_) {
        throw std::runtime_error("Membership change already in progress");
    }
    if (new_members_.empty()) {
        throw std::invalid_argument(
            "Cannot change membership before the initial configuration is applied");
    }
    if (new_members_.count(node_id) != 0) {
        throw std::invalid_argument("Node is already a member");
    }
    old_members_ = new_members_;
    new_members_.insert(node_id);
    is_joint_consensus_ = true;
}

/**
 * @brief Remove Node.
 * @param[in] node_id Identifier of the node.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: lock(), erase().
 */
void RaftConfiguration::removeNode(const std::string& node_id) {
    if (node_id.empty()) {
        throw std::invalid_argument("Cannot remove a node with an empty ID");
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (is_joint_consensus_) {
        throw std::runtime_error("Membership change already in progress");
    }
    if (new_members_.count(node_id) == 0) {
        throw std::invalid_argument("Cannot remove a node that is not a member");
    }
    if (new_members_.size() == 1) {
        throw std::invalid_argument("Cannot remove the final Raft voter");
    }
    old_members_ = new_members_;
    new_members_.erase(node_id);
    is_joint_consensus_ = true;
}

/**
 * @brief Apply Configuration.
 * @param[in] entry Input parameter.
 * @details Calls: lock().
 */
void RaftConfiguration::applyConfiguration(const ConfigurationEntry& entry) {
    validateMemberIds(entry.new_members, "new");
    if (entry.is_joint_consensus) {
        validateMemberIds(entry.old_members, "old");
        if (entry.old_members == entry.new_members) {
            throw std::invalid_argument(
                "Joint consensus requires distinct old and new configurations");
        }
    } else if (!entry.old_members.empty()) {
        throw std::invalid_argument(
            "Stable configuration must not contain old members");
    }

    std::lock_guard<std::mutex> lock(mutex_);

    if (entry.is_joint_consensus) {
        if (is_joint_consensus_) {
            if (old_members_ == entry.old_members &&
                new_members_ == entry.new_members) {
                return;
            }
            throw std::invalid_argument(
                "Cannot replace an active joint Raft configuration");
        }
        if (new_members_.empty() || entry.old_members != new_members_) {
            throw std::invalid_argument(
                "Joint Raft configuration must start from the current stable members");
        }
    } else if (is_joint_consensus_) {
        if (entry.new_members != new_members_) {
            throw std::invalid_argument(
                "Stable Raft configuration must finalize the active joint target");
        }
    } else if (!new_members_.empty() && entry.new_members != new_members_) {
        throw std::invalid_argument(
            "Stable Raft configuration cannot replace current members directly");
    }

    old_members_ = entry.old_members;
    new_members_ = entry.new_members;
    is_joint_consensus_ = entry.is_joint_consensus;
}

bool RaftConfiguration::isInTransition() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    return is_joint_consensus_;
}

bool RaftConfiguration::isJointConsensus() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    return is_joint_consensus_;
}

bool RaftConfiguration::isMember(const std::string& node_id) const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    if (is_joint_consensus_) {
        return old_members_.count(node_id) > 0 || new_members_.count(node_id) > 0;
    }
    return new_members_.count(node_id) > 0;
}

std::set<std::string> RaftConfiguration::getMembers() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    if (is_joint_consensus_) {
        std::set<std::string> all;
        all.insert(old_members_.begin(), old_members_.end());
        all.insert(new_members_.begin(), new_members_.end());
        return all;
    }
    return new_members_;
}

std::set<std::string> RaftConfiguration::getOldMembers() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    return old_members_;
}

std::set<std::string> RaftConfiguration::getNewMembers() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    return new_members_;
}

bool RaftConfiguration::hasQuorum(const std::set<std::string>& votes) const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    
    if (is_joint_consensus_) {
        // Joint consensus: need majority in BOTH old and new
        size_t old_votes = 0;
        for (const auto& vote : votes) {
            if (old_members_.count(vote) > 0) {
                old_votes++;
            }
        }
        
        size_t new_votes = 0;
        for (const auto& vote : votes) {
            if (new_members_.count(vote) > 0) {
                new_votes++;
            }
        }
        
        size_t old_quorum = calculateQuorum(old_members_.size());
        size_t new_quorum = calculateQuorum(new_members_.size());
        
        return old_votes >= old_quorum && new_votes >= new_quorum;
    } else {
        // Simple majority in new configuration
        size_t vote_count = 0;
        for (const auto& vote : votes) {
            if (new_members_.count(vote) > 0) {
                vote_count++;
            }
        }
        return vote_count >= calculateQuorum(new_members_.size());
    }
}

size_t RaftConfiguration::getQuorumSize() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    if (is_joint_consensus_) {
        throw std::logic_error(
            "Joint consensus requires quorum checks against both member sets");
    }
    if (new_members_.empty()) {
        throw std::logic_error("Cannot calculate quorum for an empty configuration");
    }
    return calculateQuorum(new_members_.size());
}

size_t RaftConfiguration::calculateQuorum(size_t size) const {
    return (size / 2) + 1;
}

}  // namespace sharding
}  // namespace themis
