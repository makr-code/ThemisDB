#pragma once

#include "sharding/raft_log.h"

#include <string>
#include <string_view>

namespace themis::sharding::detail {

[[nodiscard]] bool hasRaftTwoPhaseCommitDecisionPrefix(
    std::string_view command) noexcept;

[[nodiscard]] bool validateRaftTwoPhaseCommitDecisionEntry(
    const themisdb::sharding::LogEntry& entry,
    std::string_view expected_group,
    std::string& error);

} // namespace themis::sharding::detail
