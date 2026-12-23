#pragma once

#include "sharding/wal_shipper.h"

#include <filesystem>
#include <string>

namespace themis::sharding::detail {

enum class WALShippingStateLoadStatus {
    Missing,
    Loaded,
    Error
};

struct WALShippingStateLoadResult {
    WALShippingStateLoadStatus status{WALShippingStateLoadStatus::Missing};
    LSN lsn{0, 0};
    std::string error;
};

/**
 * @brief Internal durable store for sender ACK cursors.
 *
 * Records are versioned and bound to the exact primary, replica and endpoint
 * identities. The file key is an unambiguous length-prefixed identity digest;
 * record contents are checked on every read so a digest collision or endpoint
 * replacement fails closed.
 */
class WALShippingStateStore {
public:
    WALShippingStateStore(std::filesystem::path wal_directory,
                          std::string primary_id,
                          uint64_t source_epoch);

    [[nodiscard]] const std::filesystem::path& directory() const noexcept;
    [[nodiscard]] std::filesystem::path stateFilePath(
        const std::string& replica_id) const;

    [[nodiscard]] WALShippingStateLoadResult load(
        const std::string& replica_id,
        const std::string& endpoint) const;

    [[nodiscard]] bool persist(const std::string& replica_id,
                               const std::string& endpoint,
                               const LSN& acknowledged_lsn,
                               std::string& error) const;

private:
    std::filesystem::path directory_;
    std::string primary_id_;
    uint64_t source_epoch_ = 0;
};

/**
 * @brief Durably publish an exact ACK before mutating the in-memory cursor.
 * @return false when the state write fails; on failure `replica` is unchanged.
 */
[[nodiscard]] bool commitShippingConfirmation(
    const WALShippingStateStore& store,
    ReplicaInfo& replica,
    const LSN& acknowledged_lsn,
    std::string& error);

} // namespace themis::sharding::detail
