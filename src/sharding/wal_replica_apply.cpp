/**
 * @file wal_replica_apply.cpp
 * @brief Production composition for the single-node replica apply callback.
 */

#include "sharding/wal_replica_apply.h"

#include "index/secondary_index.h"
#include "index/graph_index.h"
#include "storage/rocksdb_wrapper.h"

#include <stdexcept>
#include <string>
#include <utility>

namespace themis::sharding {

SourceAwareApplyHandler makeProductionReplicaApplyHandler(
    std::shared_ptr<RocksDBWrapper> db,
    std::shared_ptr<SecondaryIndexManager> secondary_index,
    std::shared_ptr<GraphIndexManager> graph_index) {
    if (!db || !secondary_index || !graph_index) {
        throw std::invalid_argument(
            "production replica apply requires RocksDB, secondary indexes "
            "and graph indexes");
    }
    return [db = std::move(db),
            secondary_index = std::move(secondary_index),
            graph_index = std::move(graph_index)](
               const WALEntry& entry,
               std::string_view source_id,
               uint64_t source_epoch) {
        if (!entry.data.is_object() ||
            !entry.data.contains("representation") ||
            !entry.data["representation"].is_string()) {
            return false;
        }
        const auto representation =
            entry.data["representation"].get<std::string>();
        if (representation == "entity-v1") {
            return applyReplicaEntryToRocksDB(
                *db, entry, source_id, source_epoch, *secondary_index);
        }
        if (representation == "graph-v1") {
            return applyReplicaEntryToRocksDB(
                *db, entry, source_id, source_epoch, *graph_index);
        }
        if (representation == "raw-kv-v1") {
            return applyReplicaEntryToRocksDB(
                *db, entry, source_id, source_epoch);
        }
        return false;
    };
}

SourceAwareBatchApplyHandler makeProductionReplicaBatchApplyHandler(
    std::shared_ptr<RocksDBWrapper> db,
    std::shared_ptr<SecondaryIndexManager> secondary_index,
    std::shared_ptr<GraphIndexManager> graph_index) {
    if (!db || !secondary_index || !graph_index) {
        throw std::invalid_argument(
            "production replica batch apply requires RocksDB, secondary "
            "indexes and graph indexes");
    }
    return [db = std::move(db),
            secondary_index = std::move(secondary_index),
            graph_index = std::move(graph_index)](
               const std::vector<WALEntry>& entries,
               std::string_view source_id,
               uint64_t source_epoch) {
        if (entries.empty()) {
            return false;
        }
        const auto first_representation =
            entries.front().data.value(
                "representation", std::string{});
        if (first_representation == "graph-v1") {
            return applyReplicaBatchToRocksDB(
                *db, entries, source_id, source_epoch, *graph_index);
        }
        if (first_representation == "entity-v1") {
            return applyReplicaBatchToRocksDB(
                *db, entries, source_id, source_epoch, *secondary_index);
        }
        return false;
    };
}

}  // namespace themis::sharding
