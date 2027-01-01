/**
 * @file graph_index.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


// Graph adjacency index implementation

#include "index/graph_index.h"
#include "index/detail/graph_key_codec.h"
#include "index/connection_guard.h"  // Phase 3 A-6: Connection leak prevention
#include <stdexcept>
#include "storage/rocksdb_wrapper.h"
#include "storage/key_schema.h"
#include "storage/base_entity.h"
#include "utils/logger.h"
#include "security/encryption.h"
#include "utils/audit_logger.h"  // Phase 1: Knowledge Graph Protection

#include <queue>
#include <shared_mutex>
#include <unordered_set>
#include <algorithm>
#include <chrono>
#include <iostream>

namespace themis {

namespace {

std::optional<std::vector<uint8_t>> checkedGraphRead(
	RocksDBWrapper& db, std::string_view key) {
	auto read = db.get(key);
	if (!read) {
		throw std::runtime_error(
			"GraphIndex storage read failed: " + read.error().message());
	}
	return std::move(read.value());
}

bool hasGraphIdControlCharacter(std::string_view value) {
    for (std::size_t i = 0; i < value.size(); ++i) {
        const auto ch = static_cast<unsigned char>(value[i]);
        if (ch < 0x20 || ch == 0x7f) {
            return true;
        }
        // UTF-8 encoding of Unicode C1 control code points U+0080..U+009F.
        if (ch == 0xc2 && i + 1 < value.size()) {
            const auto next = static_cast<unsigned char>(value[i + 1]);
            if (next >= 0x80 && next <= 0x9f) {
                return true;
            }
        }
    }
    return false;
}

struct DecodedBoundedEdge {
    GraphIndexManager::BoundedTraversalEdge record;
    std::optional<std::string> type;
};

bool decodeBoundedEdgeDocument(
    GraphIndexManager::StorageMode storageMode,
    std::string_view edgeId,
    std::string_view expectedFrom,
    std::string_view expectedTo,
    std::string_view legacyGraphId,
    std::string_view serialized,
    DecodedBoundedEdge& decoded,
    std::string& error) {
    try {
        const auto blob =
            std::vector<uint8_t>(serialized.begin(), serialized.end());
        const auto edge = BaseEntity::deserialize(std::string(edgeId), blob);
        const auto storedId = edge.getFieldAsString("id");
        const auto storedFrom = edge.getFieldAsString("_from");
        const auto storedTo = edge.getFieldAsString("_to");
        if (!storedId || *storedId != edgeId || !storedFrom ||
            *storedFrom != expectedFrom || !storedTo || *storedTo != expectedTo) {
            error = "edge document does not match its adjacency entry";
            return false;
        }

        const auto storedGraph = edge.getFieldAsString("_graph");
        std::string graphId;
        if (storedGraph) {
            graphId = *storedGraph;
        } else if (storageMode == GraphIndexManager::StorageMode::Legacy) {
            // Historical PropertyGraphManager documents encode graph scope in
            // their graph-qualified storage key, not in the entity body.
            graphId = std::string(legacyGraphId);
        }

        double weight = 1.0;
        if (const auto storedWeight = edge.getFieldAsDouble("_weight")) {
            weight = *storedWeight;
        } else if (const auto legacyWeight = edge.getFieldAsDouble("weight")) {
            weight = *legacyWeight;
        }
        const auto type = edge.getFieldAsString("_type");
        decoded = {
            {
                std::string(edgeId),
                std::string(expectedFrom),
                std::string(expectedTo),
                std::move(graphId),
                type.value_or(""),
                weight
            },
            type
        };
        return true;
    } catch (const std::exception&) {
        error = "edge document is invalid";
        return false;
    }
}

bool decodeBoundedNodeDocument(
    std::string_view vertexId,
    std::string_view serialized,
    std::string& error) {
    try {
        const auto blob =
            std::vector<uint8_t>(serialized.begin(), serialized.end());
        const auto node = BaseEntity::deserialize(std::string(vertexId), blob);
        const auto storedId = node.getFieldAsString("id");
        if (!storedId || *storedId != vertexId) {
            error = "node document identity does not match its exact key";
            return false;
        }
        return true;
    } catch (const std::exception&) {
        error = "node document is invalid";
        return false;
    }
}

/**
 * @brief Parse Temporal Field For Edge.
 * @param[in] edge Input parameter.
 * @param[in] field Input parameter.
 * @param[in] edge_id Identifier of the edge.
 * @param[in] context Input parameter.
 * @return Return value.
 * @details Calls: getFieldAsInt(), has_value(), getFieldAsString(), std::stoll(), size(), THEMIS_DEBUG(), what().
 */
std::optional<int64_t> parseTemporalFieldForEdge(const BaseEntity& edge,
                                                 std::string_view field,
                                                 std::string_view edge_id,
                                                 std::string_view context) {
	auto as_int = edge.getFieldAsInt(field);
	if (as_int.has_value()) {
	  return as_int;
	}
	auto as_str = edge.getFieldAsString(field);
	if (!as_str.has_value()) {
	  return std::nullopt;
	}
	try {
		size_t pos = 0;
		int64_t parsed = std::stoll(*as_str, &pos, 10);
		if (pos == as_str->size()) {
		  return parsed;
		}
	} catch (const std::exception& e) {
		THEMIS_DEBUG("{}: invalid temporal field '{}' on edge {}: {}", context, field, edge_id, e.what());
	} catch (...) {
		THEMIS_DEBUG("{}: invalid temporal field '{}' on edge {} with unknown error", context, field, edge_id);
	}
	return std::nullopt;
}

struct ExistingGraphEdgeIdentity {
	std::string from;
	std::string to;
	std::string graphId;
};

bool decodeExistingGraphEdgeIdentity(
	GraphIndexManager::StorageMode storageMode,
	std::string_view edgeId,
	const std::optional<std::vector<uint8_t>>& stored,
	std::optional<ExistingGraphEdgeIdentity>& identity,
	std::string& error) {
	if (!stored) {
		identity.reset();
		return true;
	}
	try {
		const auto existing =
			BaseEntity::deserialize(std::string(edgeId), *stored);
		const auto storedId = existing.getFieldAsString("id");
		const auto from = existing.getFieldAsString("_from");
		const auto to = existing.getFieldAsString("_to");
		if (!storedId || std::string_view(*storedId) != edgeId || !from || !to ||
			from->empty() || to->empty()) {
			error = "existing edge identity or endpoints cannot be verified";
			return false;
		}
		if (const auto encryptedFields = existing.getFieldAsString("encrypt_fields")) {
			const auto isEndpoint = [](std::string_view field) {
				return field == "_from" || field == "_to";
			};
			try {
				const auto fields = nlohmann::json::parse(*encryptedFields);
				if (fields.is_array()) {
					for (const auto& field : fields) {
						if (field.is_string() && isEndpoint(field.get<std::string>())) {
							error = "existing edge has encrypted endpoints that cannot be verified";
							return false;
						}
					}
				}
			} catch (const nlohmann::json::parse_error&) {
				std::size_t start = 0;
				while (start <= encryptedFields->size()) {
					const auto comma = encryptedFields->find(',', start);
					const auto length = comma == std::string::npos
						? encryptedFields->size() - start
						: comma - start;
					std::string_view field(encryptedFields->data() + start, length);
					const auto first = field.find_first_not_of(" \t\n\r");
					if (first != std::string_view::npos) {
						field.remove_prefix(first);
						const auto last = field.find_last_not_of(" \t\n\r");
						field = field.substr(0, last + 1);
						if (isEndpoint(field)) {
							error = "existing edge has encrypted endpoints that cannot be verified";
							return false;
						}
					}
					if (comma == std::string::npos) {
						break;
					}
					start = comma + 1;
				}
			}
		}
		if (storageMode == GraphIndexManager::StorageMode::Legacy &&
			(storedId->find(':') != std::string::npos ||
			 from->find(':') != std::string::npos ||
			 to->find(':') != std::string::npos)) {
			error = "existing edge has ambiguous legacy key components";
			return false;
		}
		identity = ExistingGraphEdgeIdentity{
			*from,
			*to,
			existing.getFieldAsString("_graph").value_or("")};
	} catch (const std::exception& exception) {
		error = "existing edge cannot be decoded: " + std::string(exception.what());
		return false;
	}
	return true;
}

bool readExistingGraphEdgeIdentity(
	RocksDBWrapper& db,
	GraphIndexManager::StorageMode storageMode,
	std::string_view edgeId,
	std::optional<ExistingGraphEdgeIdentity>& identity,
	std::string& error) {
	const auto storageKey = storageMode == GraphIndexManager::StorageMode::FreshV2
		? index::detail::graphKey(
			index::detail::GraphKeyFamily::index,
			index::detail::GraphKeyKind::edge, {edgeId})
		: KeySchema::makeGraphEdgeKey(edgeId);
	const auto stored = db.get(storageKey);
	if (!stored) {
		error = "cannot verify existing edge: " + stored.error().message();
		return false;
	}
	return decodeExistingGraphEdgeIdentity(
		storageMode, edgeId, stored.value(), identity, error);
}

bool readExistingGraphEdgeIdentity(
	RocksDBWrapper::TransactionWrapper& transaction,
	GraphIndexManager::StorageMode storageMode,
	std::string_view edgeId,
	std::optional<ExistingGraphEdgeIdentity>& identity,
	std::string& error) {
	const auto storageKey = storageMode == GraphIndexManager::StorageMode::FreshV2
		? index::detail::graphKey(
			index::detail::GraphKeyFamily::index,
			index::detail::GraphKeyKind::edge, {edgeId})
		: KeySchema::makeGraphEdgeKey(edgeId);
	const auto stored = transaction.get(storageKey);
	if (!stored) {
		error =
			"cannot verify transaction edge: " + stored.error().message();
		return false;
	}
	return decodeExistingGraphEdgeIdentity(
		storageMode, edgeId, stored.value(), identity, error);
}

bool canonicalizeLegacySensitiveSelector(const BaseEntity& source,
                                         BaseEntity& stored,
                                         std::vector<std::string>& encryptList) {
	if (!encryptList.empty() || stored.hasField("encrypt_fields")) {
		return false;
	}
	const auto sensitive = source.getFieldAsBool("_sensitive");
	if (!sensitive || !*sensitive) {
		return false;
	}

	encryptList = {"_weight", "metadata"};
	auto fields = source.getAllFields();
	fields["encrypt_fields"] = std::string(R"(["_weight","metadata"])");
	fields.erase("_sensitive");
	stored = BaseEntity::fromFields(source.getPrimaryKey(), fields);
	return true;
}

} // namespace

GraphIndexManager::BoundedTraversalError
GraphIndexManager::Status::boundedTraversalError() const noexcept {
    if (ok) {
        return BoundedTraversalError::None;
    }
    if (message.find("missing start node") != std::string::npos ||
        message.find("start node is missing") != std::string::npos) {
        return BoundedTraversalError::MissingStart;
    }
    if (message.find("missing target node") != std::string::npos ||
        message.find("target node is missing") != std::string::npos) {
        return BoundedTraversalError::MissingTarget;
    }
    if (message.find("deadline exceeded") != std::string::npos) {
        return BoundedTraversalError::Deadline;
    }
    if (message.find("limit exceeded") != std::string::npos) {
        return BoundedTraversalError::WorkLimit;
    }
    if (message.find("work meter") != std::string::npos ||
        message.find("work budget exhausted") != std::string::npos ||
        message.find("content budget exhausted") != std::string::npos) {
        return BoundedTraversalError::Cancelled;
    }
    if (message.find("invalid input") != std::string::npos ||
        message.find("invalid or work limit") != std::string::npos) {
        return BoundedTraversalError::Input;
    }
    if (message.find("malformed") != std::string::npos ||
        message.find("edge document") != std::string::npos ||
        message.find("node document") != std::string::npos ||
        message.find("adjacency is missing") != std::string::npos) {
        return BoundedTraversalError::MalformedGraph;
    }
    return BoundedTraversalError::StorageFailure;
}

/**
 * @brief static
 * @param[in] sv Input parameter.
 * @return Return value.
 * @details Calls: begin(), end().
 */
std::vector<uint8_t> GraphIndexManager::toBytes(std::string_view sv) {
	return std::vector<uint8_t>(sv.begin(), sv.end());
}

GraphIndexManager::GraphIndexManager(RocksDBWrapper& db)
	: GraphIndexManager(db, StorageMode::Legacy) {}

GraphIndexManager::GraphIndexManager(RocksDBWrapper& db, StorageMode storage_mode)
	: db_(db), storage_mode_(storage_mode) {
	if (storage_mode_ == StorageMode::FreshV2) {
		initializeFreshV2Storage_();
	} else {
		if (db_.graph_storage_ownership_.load(std::memory_order_acquire) ==
			RocksDBWrapper::GraphStorageOwnership::FreshV2) {
			throw std::runtime_error(
				"legacy graph mode refuses an in-process fresh-v2 database");
		}
		const auto marker = db_.get("themis:graph-storage-mode");
		if (!marker) {
			throw std::runtime_error(
				"legacy graph mode cannot inspect the graph storage marker: " +
				marker.error().message());
		}
		if (marker.value()) {
			throw std::runtime_error(
				"legacy graph mode refuses a database carrying an explicit graph storage marker");
		}
	}
}

GraphIndexManager::StorageMode GraphIndexManager::storageMode() const noexcept {
	return storage_mode_;
}

bool GraphIndexManager::isBoundTo(const RocksDBWrapper& db) const noexcept {
	return &db_ == &db;
}

std::string GraphIndexManager::nodeKey_(std::string_view vertexId) const {
	if (storage_mode_ == StorageMode::FreshV2) {
		return index::detail::graphKey(
			index::detail::GraphKeyFamily::index,
			index::detail::GraphKeyKind::node, {vertexId});
	}
	return KeySchema::makeGraphNodeKey(vertexId);
}

std::string GraphIndexManager::edgeKey_(std::string_view edgeId) const {
	if (storage_mode_ == StorageMode::FreshV2) {
		return index::detail::graphKey(
			index::detail::GraphKeyFamily::index,
			index::detail::GraphKeyKind::edge, {edgeId});
	}
	return KeySchema::makeGraphEdgeKey(edgeId);
}

std::string GraphIndexManager::outKey_(std::string_view fromPk,
									   std::string_view edgeId) const {
	if (storage_mode_ == StorageMode::FreshV2) {
		return index::detail::graphKey(
			index::detail::GraphKeyFamily::index,
			index::detail::GraphKeyKind::out, {fromPk, edgeId});
	}
	return KeySchema::makeGraphOutdexKey(fromPk, edgeId);
}

std::string GraphIndexManager::inKey_(std::string_view toPk,
									  std::string_view edgeId) const {
	if (storage_mode_ == StorageMode::FreshV2) {
		return index::detail::graphKey(
			index::detail::GraphKeyFamily::index,
			index::detail::GraphKeyKind::in, {toPk, edgeId});
	}
	return KeySchema::makeGraphIndexKey(toPk, edgeId);
}

std::string GraphIndexManager::outPrefix_() const {
	return storage_mode_ == StorageMode::FreshV2
		? index::detail::graphKeyPrefix(
			index::detail::GraphKeyFamily::index,
			index::detail::GraphKeyKind::out, {})
		: std::string("graph:out:");
}

std::string GraphIndexManager::outPrefix_(std::string_view fromPk) const {
	return storage_mode_ == StorageMode::FreshV2
		? index::detail::graphKeyPrefix(
			index::detail::GraphKeyFamily::index,
			index::detail::GraphKeyKind::out, {fromPk})
		: "graph:out:" + std::string(fromPk) + ":";
}

std::string GraphIndexManager::inPrefix_() const {
	return storage_mode_ == StorageMode::FreshV2
		? index::detail::graphKeyPrefix(
			index::detail::GraphKeyFamily::index,
			index::detail::GraphKeyKind::in, {})
		: std::string("graph:in:");
}

std::string GraphIndexManager::inPrefix_(std::string_view toPk) const {
	return storage_mode_ == StorageMode::FreshV2
		? index::detail::graphKeyPrefix(
			index::detail::GraphKeyFamily::index,
			index::detail::GraphKeyKind::in, {toPk})
		: "graph:in:" + std::string(toPk) + ":";
}

void GraphIndexManager::initializeFreshV2Storage_() {
	constexpr std::string_view marker = "themis:graph-storage-mode";
	constexpr std::string_view markerValue = "fresh-v2";
	[[maybe_unused]] const auto graphFence = db_.acquireGraphWriteGuard();
	const auto markerRead = db_.get(marker);
	if (!markerRead) {
		throw std::runtime_error(
			"fresh-v2 graph mode: cannot inspect graph storage marker: " +
			markerRead.error().message());
	}
	const auto existing = markerRead.value();
	if (!existing) {
		auto expected = RocksDBWrapper::GraphStorageOwnership::Unclaimed;
		if (!db_.graph_storage_ownership_.compare_exchange_strong(
				expected, RocksDBWrapper::GraphStorageOwnership::FreshV2,
				std::memory_order_acq_rel)) {
			throw std::runtime_error(
				"fresh-v2 graph mode: graph storage is already owned by another manager");
		}

		auto iteratorResult = db_.newSafeIterator();
		if (!iteratorResult) {
			db_.graph_storage_ownership_.store(
				RocksDBWrapper::GraphStorageOwnership::Unclaimed,
				std::memory_order_release);
			throw std::runtime_error(
				"fresh-v2 graph mode: cannot inspect database: " +
				iteratorResult.error().message());
		}
		auto iterator = std::move(iteratorResult.value());
		iterator.SeekToFirst();
		if (iterator.Valid()) {
			db_.graph_storage_ownership_.store(
				RocksDBWrapper::GraphStorageOwnership::Unclaimed,
				std::memory_order_release);
			throw std::runtime_error(
				"fresh-v2 graph mode requires an empty database; no graph marker is present");
		}
		const auto iteratorError = iterator.statusMessage();
		if (!iteratorError.empty()) {
			db_.graph_storage_ownership_.store(
				RocksDBWrapper::GraphStorageOwnership::Unclaimed,
				std::memory_order_release);
			throw std::runtime_error(
				"fresh-v2 graph mode: database inspection failed: " + iteratorError);
		}
		const std::vector<std::uint8_t> value(
			markerValue.begin(), markerValue.end());
		auto batch = db_.createGraphWriteBatch(graphFence);
		if (!batch) {
			db_.graph_storage_ownership_.store(
				RocksDBWrapper::GraphStorageOwnership::Unclaimed,
				std::memory_order_release);
			throw std::runtime_error(
				"fresh-v2 graph mode: cannot create graph ownership transaction");
		}
		batch->putGraph(marker, value);
		if (!batch->commit()) {
			db_.graph_storage_ownership_.store(
				RocksDBWrapper::GraphStorageOwnership::Unclaimed,
				std::memory_order_release);
			throw std::runtime_error(
				"fresh-v2 graph mode: failed to persist graph storage marker");
		}
		return;
	}
	if (std::string(existing->begin(), existing->end()) !=
		std::string(markerValue)) {
		throw std::runtime_error(
			"fresh-v2 graph mode: database carries an incompatible graph storage marker");
	}

	auto iteratorResult = db_.newSafeIterator();
	if (!iteratorResult) {
		throw std::runtime_error(
			"fresh-v2 graph mode: cannot validate marked database: " +
			iteratorResult.error().message());
	}
	auto iterator = std::move(iteratorResult.value());
	iterator.SeekToFirst();
	while (iterator.Valid()) {
		const auto key = iterator.key();
		if (key.starts_with("node:") || key.starts_with("edge:") ||
			key.starts_with("label:") || key.starts_with("type:") ||
			(key.starts_with("graph:") && !key.starts_with("graph:v2:"))) {
			throw std::runtime_error(
				"fresh-v2 graph mode: legacy graph keys are present; refusing startup");
		}
		if (key.starts_with("graph:v2:")) {
			const auto decoded = index::detail::decodeGraphKey(key);
			if (!decoded ||
				decoded->family != index::detail::GraphKeyFamily::index ||
				(decoded->kind != index::detail::GraphKeyKind::node &&
				 decoded->kind != index::detail::GraphKeyKind::edge &&
				 decoded->kind != index::detail::GraphKeyKind::out &&
				 decoded->kind != index::detail::GraphKeyKind::in)) {
				throw std::runtime_error(
					"fresh-v2 graph mode: malformed or unsupported graph key; refusing startup");
			}
		}
		iterator.Next();
	}
	const auto iteratorError = iterator.statusMessage();
	if (!iteratorError.empty()) {
		throw std::runtime_error(
			"fresh-v2 graph mode: database validation failed: " + iteratorError);
	}
	auto expected = RocksDBWrapper::GraphStorageOwnership::Unclaimed;
	if (!db_.graph_storage_ownership_.compare_exchange_strong(
			expected, RocksDBWrapper::GraphStorageOwnership::FreshV2,
			std::memory_order_acq_rel) &&
		expected != RocksDBWrapper::GraphStorageOwnership::FreshV2) {
		throw std::runtime_error(
			"fresh-v2 graph mode: graph storage is already owned by another manager");
	}
}

std::optional<std::vector<uint8_t>>
GraphIndexManager::readEdgeDocument(std::string_view edgeId) const {
	return checkedGraphRead(db_, edgeKey_(edgeId));
}

std::pair<GraphIndexManager::Status, std::optional<std::vector<uint8_t>>>
GraphIndexManager::readEdgeDocument(
	std::string_view edgeId, std::string_view graphId) const {
	constexpr std::size_t max_component_bytes = 1024;
	const auto validComponent = [this](std::string_view value) {
		return !value.empty() && value.size() <= max_component_bytes &&
			(storage_mode_ == StorageMode::FreshV2 ||
			 value.find(':') == std::string_view::npos) &&
			!hasGraphIdControlCharacter(value);
	};
	if (!validComponent(edgeId) ||
		(storage_mode_ == StorageMode::FreshV2
			? !validComponent(graphId)
			: (!graphId.empty() && !validComponent(graphId)))) {
		return {
			Status::Error(
				"readEdgeDocument(graph): invalid graph scope or edge ID"),
			std::nullopt
		};
	}
	if (!db_.isOpen()) {
		return {
			Status::Error("readEdgeDocument(graph): database is not open"),
			std::nullopt
		};
	}
	const std::string key =
		storage_mode_ == StorageMode::FreshV2 || graphId.empty()
			? edgeKey_(edgeId)
			: "edge:" + std::string(graphId) + ":" + std::string(edgeId);
	const auto read = db_.get(key);
	if (!read) {
		return {
			Status::Error(
				"readEdgeDocument(graph): " + read.error().message()),
			std::nullopt
		};
	}
	if (!read.value() || storage_mode_ != StorageMode::FreshV2) {
		return {Status::OK(), read.value()};
	}
	try {
		const auto entity = BaseEntity::deserialize(edgeId, *read.value());
		const auto storedId = entity.getFieldAsString("id");
		const auto storedGraph = entity.getFieldAsString("_graph");
		if (!storedId || *storedId != edgeId || !storedGraph) {
			return {
				Status::Error(
					"readEdgeDocument(graph): edge identity is malformed"),
				std::nullopt
			};
		}
		if (*storedGraph == graphId) {
			return {Status::OK(), read.value()};
		}
		return {Status::OK(), std::nullopt};
	} catch (const std::exception&) {
		return {
			Status::Error(
				"readEdgeDocument(graph): edge document is malformed"),
			std::nullopt
		};
	}
}

std::optional<std::vector<uint8_t>>
GraphIndexManager::readNodeDocument(std::string_view vertexId) const {
	return checkedGraphRead(db_, nodeKey_(vertexId));
}

std::pair<GraphIndexManager::Status, std::optional<std::vector<uint8_t>>>
GraphIndexManager::readNodeDocument(
    std::string_view vertexId, std::string_view graphId) const {
    constexpr std::size_t max_component_bytes = 1024;
    const auto validComponent = [this](std::string_view value) {
        return !value.empty() && value.size() <= max_component_bytes &&
            (storage_mode_ == StorageMode::FreshV2 ||
             value.find(':') == std::string_view::npos) &&
            !hasGraphIdControlCharacter(value);
    };
    if (!validComponent(vertexId) || !validComponent(graphId)) {
        return {Status::Error(
                    "readNodeDocument(graph): invalid graph scope or node ID"),
                std::nullopt};
    }
    if (!db_.isOpen()) {
        return {Status::Error(
                    "readNodeDocument(graph): database is not open"),
                std::nullopt};
    }
    const std::string key =
        storage_mode_ == StorageMode::FreshV2
            ? nodeKey_(vertexId)
            : "node:" + std::string(graphId) + ":" + std::string(vertexId);
    const auto read = db_.get(key);
    if (!read) {
        return {Status::Error(
                    "readNodeDocument(graph): " + read.error().message()),
                std::nullopt};
    }
    return {Status::OK(), read.value()};
}

std::pair<GraphIndexManager::Status, std::optional<std::vector<uint8_t>>>
GraphIndexManager::readNodeDocument(
    const RocksDBWrapper::SnapshotHandle& snapshot,
    std::string_view vertexId, std::string_view graphId) const {
    constexpr std::size_t max_component_bytes = 1024;
    const auto validComponent = [this](std::string_view value) {
        return !value.empty() && value.size() <= max_component_bytes &&
            (storage_mode_ == StorageMode::FreshV2 ||
             value.find(':') == std::string_view::npos) &&
            !hasGraphIdControlCharacter(value);
    };
    if (!validComponent(vertexId) || !validComponent(graphId)) {
        return {Status::Error(
                    "readNodeDocument(snapshot): invalid graph scope or node ID"),
                std::nullopt};
    }
    const std::string key =
        storage_mode_ == StorageMode::FreshV2
            ? nodeKey_(vertexId)
            : "node:" + std::string(graphId) + ":" + std::string(vertexId);
    const auto read = db_.getChecked(snapshot, key, 64 * 1024);
    if (!read) {
        return {Status::Error(
                    "readNodeDocument(snapshot): " + read.error().message()),
                std::nullopt};
    }
    return {Status::OK(), read.value()};
}

std::pair<GraphIndexManager::Status, std::optional<std::vector<uint8_t>>>
GraphIndexManager::readEdgeDocument(
	std::string_view edgeId,
	RocksDBWrapper::TransactionWrapper& transaction) {
	const auto value = transaction.get(edgeKey_(edgeId));
	if (!value) {
		return {
			Status::Error(
				"readEdgeDocument(transaction): " +
				value.error().message()),
			std::nullopt};
	}
	return {Status::OK(), value.value()};
}

std::pair<GraphIndexManager::Status, std::optional<std::vector<uint8_t>>>
GraphIndexManager::readNodeDocument(
	std::string_view vertexId,
	RocksDBWrapper::TransactionWrapper& transaction) {
	const auto value = transaction.get(nodeKey_(vertexId));
	if (!value) {
		return {
			Status::Error(
				"readNodeDocument(transaction): " +
				value.error().message()),
			std::nullopt};
	}
	return {Status::OK(), value.value()};
}

GraphIndexManager::Status GraphIndexManager::putNode(
	const BaseEntity& node,
	RocksDBWrapper::TransactionWrapper& transaction) {
	const auto vertexId = node.getPrimaryKey();
	if (vertexId.empty() || vertexId.size() > 1024 ||
		(storage_mode_ == StorageMode::Legacy &&
		 vertexId.find(':') != std::string::npos) ||
		(storage_mode_ == StorageMode::FreshV2 &&
		 hasGraphIdControlCharacter(vertexId))) {
		return Status::Error("putNode(txn): invalid vertex ID");
	}
	if (!transaction.acquireGraphWriteCapability()) {
		return Status::Error(
			"putNode(txn): could not acquire graph transaction capability");
	}
	transaction.setSavePoint();
	if (!transaction.putGraph(nodeKey_(vertexId), node.serialize())) {
		(void)transaction.rollbackToSavePoint();
		return Status::Error("putNode(txn): failed to stage node document");
	}
	if (!transaction.popSavePoint()) {
		return Status::Error("putNode(txn): could not release savepoint");
	}
	return Status::OK();
}

GraphIndexManager::Status GraphIndexManager::deleteNode(
	std::string_view vertexId,
	RocksDBWrapper::TransactionWrapper& transaction) {
	if (vertexId.empty() || vertexId.size() > 1024 ||
		(storage_mode_ == StorageMode::Legacy &&
		 vertexId.find(':') != std::string_view::npos) ||
		(storage_mode_ == StorageMode::FreshV2 &&
		 hasGraphIdControlCharacter(vertexId))) {
		return Status::Error("deleteNode(txn): invalid vertex ID");
	}
	if (!transaction.acquireGraphWriteCapability()) {
		return Status::Error(
			"deleteNode(txn): could not acquire graph transaction capability");
	}

	const auto outgoing_prefix = outPrefix_(vertexId);
	bool outgoing_incident = false;
	const auto outgoing_scan = transaction.scanPrefix(
		outgoing_prefix, [&](std::string_view key, std::string_view) {
			const auto staged =
				transaction.staged_values_.find(std::string(key));
			if (staged != transaction.staged_values_.end() &&
				!staged->second) {
				return true;
			}
			outgoing_incident = true;
			return false;
		});
	if (!outgoing_scan) {
		return Status::Error(
			"deleteNode(txn): outgoing adjacency scan failed: " +
			outgoing_scan.error().message());
	}
	if (outgoing_incident) {
		return Status::Error(
			"deleteNode(txn): node still has outgoing edges");
	}
	const auto incoming_prefix = inPrefix_(vertexId);
	bool incoming_incident = false;
	const auto incoming_scan = transaction.scanPrefix(
		incoming_prefix, [&](std::string_view key, std::string_view) {
			const auto staged =
				transaction.staged_values_.find(std::string(key));
			if (staged != transaction.staged_values_.end() &&
				!staged->second) {
				return true;
			}
			incoming_incident = true;
			return false;
		});
	if (!incoming_scan) {
		return Status::Error(
			"deleteNode(txn): incoming adjacency scan failed: " +
			incoming_scan.error().message());
	}
	if (incoming_incident) {
		return Status::Error(
			"deleteNode(txn): node still has incoming edges");
	}
	for (const auto& [key, value] : transaction.staged_values_) {
		if (value &&
			(key.starts_with(outgoing_prefix) ||
			 key.starts_with(incoming_prefix))) {
			return Status::Error(
				"deleteNode(txn): node has staged incident adjacency");
		}
	}

	transaction.setSavePoint();
	if (!transaction.delGraph(nodeKey_(vertexId))) {
		(void)transaction.rollbackToSavePoint();
		return Status::Error("deleteNode(txn): failed to stage node deletion");
	}
	if (!transaction.popSavePoint()) {
		return Status::Error("deleteNode(txn): could not release savepoint");
	}
	return Status::OK();
}

/**
 * @brief Phase 1: Set audit logger for tracking graph operations
 * @param[in] logger Input parameter.
 * @param[in] user_context Input parameter.
 * @details Calls: std::move().
 */
void GraphIndexManager::setAuditLogger(std::shared_ptr<utils::AuditLogger> logger, std::string user_context) {
	audit_logger_ = std::move(logger);
	user_context_ = std::move(user_context);
}

/**
 * @brief Set User Context.
 * @param[in] user_id Identifier of the user.
 * @details Calls: std::move().
 */
void GraphIndexManager::setUserContext(std::string user_id) {
	user_context_ = std::move(user_id);
}

/**
 * @brief Phase 4: Set expression evaluator for advanced filtering
 * @param[in] evaluator Input parameter.
 * @details Calls: std::move().
 */
void GraphIndexManager::setExpressionEvaluator(std::shared_ptr<IExpressionEvaluator> evaluator) {
	expression_evaluator_ = std::move(evaluator);
}

std::shared_ptr<IExpressionEvaluator> GraphIndexManager::getExpressionEvaluator() const {
	return expression_evaluator_;
}

// Helper: Log audit event if audit logger is configured
void GraphIndexManager::logAuditEvent_(const std::string& event_type, const std::string& resource,
                                       const std::string& operation, size_t count, int depth) const {
	if (!audit_logger_) {
	  return;
	}
	
	try {
		nlohmann::json details = {
			{"operation", operation},
			{"resource", resource}
		};
		
		if (count > 0) {
			details["count"] = count;
		}
		if (depth > 0) {
			details["depth"] = depth;
		}
		
		// Map event_type string to SecurityEventType enum
		utils::SecurityEventType event;
		if (event_type == "GRAPH_TRAVERSAL") {
			event = utils::SecurityEventType::GRAPH_TRAVERSAL;
		} else if (event_type == "BULK_NODE_ACCESS") {
			event = utils::SecurityEventType::BULK_NODE_ACCESS;
		} else if (event_type == "BULK_EDGE_ACCESS") {
			event = utils::SecurityEventType::BULK_EDGE_ACCESS;
		} else if (event_type == "TEMPORAL_QUERY") {
			event = utils::SecurityEventType::TEMPORAL_QUERY;
		} else {
			event = utils::SecurityEventType::CUSTOM_EVENT;
			details["custom_event_type"] = event_type;
		}
		
		audit_logger_->logSecurityEvent(event, user_context_, resource, details);
	} catch (const std::exception& e) {
		// Don't fail graph operations if audit logging fails
		THEMIS_WARN("Failed to log audit event: {}", e.what());
	}
}

/**
 * @brief Create Write Batch.
 * @return Return value.
 * @details Implements createWriteBatch without additional internal calls.
 */
std::unique_ptr<RocksDBWrapper::WriteBatchWrapper> GraphIndexManager::createWriteBatch() {
	return db_.createWriteBatch();
}

/**
 * @brief Add Edge.
 * @param[in] edge Input parameter.
 * @return Return value.
 * @details Calls: isOpen(), Status::Error(), getFieldAsString(), empty(), THEMIS_ERROR(), createWriteBatch(), rollback(), commit().
 */
GraphIndexManager::Status GraphIndexManager::putNode(const BaseEntity& node) {
	if (!db_.isOpen()) {
	  return Status::Error("putNode: Datenbank ist nicht geöffnet");
	}
	const auto vertex_id = node.getPrimaryKey();
	if (vertex_id.empty() || vertex_id.size() > 1024 ||
		(storage_mode_ == StorageMode::Legacy &&
		 vertex_id.find(':') != std::string::npos) ||
		(storage_mode_ == StorageMode::FreshV2 &&
		 hasGraphIdControlCharacter(vertex_id))) {
	  return Status::Error("putNode: invalid vertex ID");
	}

	auto graph_fence = db_.acquireGraphWriteGuard();
	auto batch = db_.createGraphWriteBatch(graph_fence);
	if (!batch) {
	  return Status::Error("putNode: Konnte WriteBatch nicht erstellen");
	}
	batch->putGraph(nodeKey_(vertex_id), node.serialize());
	if (!batch->commit()) {
	  return Status::Error("putNode: Commit des Batches fehlgeschlagen");
	}
	return Status::OK();
}

GraphIndexManager::Status GraphIndexManager::addEdge(const BaseEntity& edge) {
	return addEdgeWithOutcome(edge).status;
}

GraphIndexManager::EdgeMutationResult
GraphIndexManager::addEdgeWithOutcome(const BaseEntity& edge) {
	if (!db_.isOpen()) {
	  return {Status::Error("addEdge: Datenbank ist nicht geöffnet"), {}, {}, {}, {}, false};
	}

	auto eidOpt = edge.getFieldAsString("id");
	auto fromOpt = edge.getFieldAsString("_from");
	auto toOpt = edge.getFieldAsString("_to");
	if (!eidOpt || !fromOpt || !toOpt) {
		return {Status::Error("addEdge: Felder 'id', '_from' und '_to' sind erforderlich"),
		        {}, {}, {}, {}, false};
	}

	// QW-45 Guard: Fail-closed validation for empty _from/_to fields
	if (fromOpt->empty()) {
		THEMIS_ERROR("QW-45 Guard: Edge rejected - _from field is empty (fail-closed)");
		return {Status::Error("addEdge: QW-45 Guard - _from node ID cannot be empty"),
		        *eidOpt, {}, {}, {}, false};
	}
	if (toOpt->empty()) {
		THEMIS_ERROR("QW-45 Guard: Edge rejected - _to field is empty (fail-closed)");
		return {Status::Error("addEdge: QW-45 Guard - _to node ID cannot be empty"),
		        *eidOpt, {}, {}, {}, false};
	}
	if (eidOpt->empty()) {
		THEMIS_ERROR("QW-45 Guard: Edge rejected - id field is empty (fail-closed)");
		return {Status::Error("addEdge: QW-45 Guard - edge ID cannot be empty"),
		        {}, {}, {}, {}, false};
	}
	if (storage_mode_ == StorageMode::FreshV2 &&
		(eidOpt->size() > 1024 || fromOpt->size() > 1024 || toOpt->size() > 1024 ||
		 hasGraphIdControlCharacter(*eidOpt) ||
		 hasGraphIdControlCharacter(*fromOpt) ||
		 hasGraphIdControlCharacter(*toOpt))) {
		return {Status::Error("addEdge: fresh-v2 graph components are invalid"),
		        *eidOpt, {}, {}, {}, false};
	}
	const auto graphIdOpt = edge.getFieldAsString("_graph");
	const auto typeOpt = edge.getFieldAsString("_type");
	if (storage_mode_ == StorageMode::FreshV2 &&
		((graphIdOpt && (graphIdOpt->size() > 1024 ||
		                 hasGraphIdControlCharacter(*graphIdOpt))) ||
		 (typeOpt && (typeOpt->size() > 128 ||
		              hasGraphIdControlCharacter(*typeOpt))))) {
		return {Status::Error("addEdge: fresh-v2 graph metadata is invalid"),
		        *eidOpt, {}, {}, {}, false};
	}

	auto graph_fence = db_.acquireGraphWriteGuard();
	const auto ownershipMarker = db_.get("themis:graph-storage-mode");
	if (!ownershipMarker) {
		return {Status::Error("addEdge: cannot inspect graph storage ownership marker"),
		        *eidOpt, {}, {}, {}, false};
	}
	if (db_.graph_storage_ownership_.load(std::memory_order_acquire) ==
		RocksDBWrapper::GraphStorageOwnership::FreshV2 &&
		storage_mode_ == StorageMode::Legacy) {
		return {Status::Error("addEdge: graph storage ownership marker changed"),
		        *eidOpt, {}, {}, {}, false};
	}
	if ((storage_mode_ == StorageMode::Legacy && ownershipMarker.value()) ||
		(storage_mode_ == StorageMode::FreshV2 &&
		 (!ownershipMarker.value() ||
		  std::string(ownershipMarker.value()->begin(),
					  ownershipMarker.value()->end()) != "fresh-v2"))) {
		return {Status::Error("addEdge: graph storage ownership marker changed"),
		        *eidOpt, {}, {}, {}, false};
	}
	auto batch = db_.createGraphWriteBatch(graph_fence);
	if (!batch) {
	  return {Status::Error("addEdge: Konnte WriteBatch nicht erstellen"),
	          *eidOpt, {}, {}, {}, false};
	}

	std::optional<ExistingGraphEdgeIdentity> existing;
	std::string identityError;
	if (!readExistingGraphEdgeIdentity(
			db_, storage_mode_, *eidOpt, existing, identityError)) {
		return {Status::Error("addEdge: refusing to overwrite: " + identityError),
		        *eidOpt, {}, {}, {}, false};
	}

	std::unique_lock<std::shared_mutex> topologyLock(topology_mutex_);
	auto st = addEdge(edge, *batch);
	if (!st.ok) {
	  batch->rollback();
	  return {st, *eidOpt, {}, {}, {}, false};
	}
	if (!batch->commit()) {
	  batch->rollback();
	  return {Status::Error("addEdge: Commit des Batches fehlgeschlagen"),
	          *eidOpt, {}, {}, {}, false};
	}

	const std::string& eid = *eidOpt;
	const std::string& from = *fromOpt;
	const std::string& to = *toOpt;
	if (topologyLoaded_.load(std::memory_order_acquire)) {
		if (existing) {
			removeEdgeFromTopologyUnlocked_(eid, existing->from, existing->to, existing->graphId);
		}
		addEdgeToTopologyUnlocked_(
			eid, from, to, edge.getFieldAsString("_graph").value_or(""));
	}
	auto raw = db_.get(outKey_(from, eid));
	const bool raw_present = raw && raw.value().has_value();
	const size_t raw_size = raw_present ? raw.value()->size() : 0;
	THEMIS_INFO("addEdge: from={} to={} edge={} raw_present={} raw_size={}",
				from, to, eid, raw_present, raw_size);
	return {
		Status::OK(),
		eid,
		existing ? std::optional<std::string>(existing->from) : std::nullopt,
		existing ? std::optional<std::string>(existing->to) : std::nullopt,
		existing ? std::optional<std::string>(existing->graphId) : std::nullopt,
		true
	};
}

/**
 * @brief Delete Edge.
 * @param[in] edgeId Input parameter.
 * @return Return value.
 * @details Calls: isOpen(), Status::Error(), empty(), KeySchema::makeGraphEdgeKey(), get(), Status::OK(), BaseEntity::deserialize(), std::string().
 */
GraphIndexManager::Status GraphIndexManager::deleteEdge(std::string_view edgeId) {
	return deleteEdgeWithOutcome(edgeId).status;
}

GraphIndexManager::EdgeMutationResult
GraphIndexManager::deleteEdgeWithOutcome(std::string_view edgeId) {
	if (!db_.isOpen()) {
	  return {Status::Error("deleteEdge: Datenbank ist nicht geöffnet"),
	          std::string(edgeId), {}, {}, {}, false};
	}
	if (edgeId.empty()) {
	  return {Status::Error("deleteEdge: edgeId darf nicht leer sein"),
	          {}, {}, {}, {}, false};
	}
	if (storage_mode_ == StorageMode::Legacy &&
		edgeId.find(':') != std::string_view::npos) {
		return {Status::Error("deleteEdge: ambiguous legacy graph edge ID"),
		        std::string(edgeId), {}, {}, {}, false};
	}

	// Edge laden, um _from/_to zu ermitteln
	auto graph_fence = db_.acquireGraphWriteGuard();
	const auto ownershipMarker = db_.get("themis:graph-storage-mode");
	if (!ownershipMarker) {
		return {Status::Error("deleteEdge: cannot inspect graph storage ownership marker"),
		        std::string(edgeId), {}, {}, {}, false};
	}
	if (db_.graph_storage_ownership_.load(std::memory_order_acquire) ==
		RocksDBWrapper::GraphStorageOwnership::FreshV2 &&
		storage_mode_ == StorageMode::Legacy) {
		return {Status::Error("deleteEdge: graph storage ownership marker changed"),
		        std::string(edgeId), {}, {}, {}, false};
	}
	if ((storage_mode_ == StorageMode::Legacy && ownershipMarker.value()) ||
		(storage_mode_ == StorageMode::FreshV2 &&
		 (!ownershipMarker.value() ||
		  std::string(ownershipMarker.value()->begin(),
					  ownershipMarker.value()->end()) != "fresh-v2"))) {
		return {Status::Error("deleteEdge: graph storage ownership marker changed"),
		        std::string(edgeId), {}, {}, {}, false};
	}
	auto batch = db_.createGraphWriteBatch(graph_fence);
	if (!batch) {
	  return {Status::Error("deleteEdge: Konnte WriteBatch nicht erstellen"),
	          std::string(edgeId), {}, {}, {}, false};
	}

	std::optional<ExistingGraphEdgeIdentity> existing;
	std::string identityError;
	if (!readExistingGraphEdgeIdentity(
			db_, storage_mode_, edgeId, existing, identityError)) {
		return {Status::Error("deleteEdge: " + identityError),
		        std::string(edgeId), {}, {}, {}, false};
	}
	if (!existing) {
		// Idempotent: nothing to delete.
		return {Status::OK(), std::string(edgeId), {}, {}, {}, false};
	}

	std::unique_lock<std::shared_mutex> topologyLock(topology_mutex_);
	auto st = deleteEdge(edgeId, *batch);
	if (!st.ok) {
	  batch->rollback();
	  return {st, std::string(edgeId), {}, {}, {}, false};
	}
	if (!batch->commit()) {
	  batch->rollback();
	  return {Status::Error("deleteEdge: Commit des Batches fehlgeschlagen"),
	          std::string(edgeId), {}, {}, {}, false};
	}
	if (topologyLoaded_.load(std::memory_order_acquire)) {
		removeEdgeFromTopologyUnlocked_(
			std::string(edgeId), existing->from, existing->to, existing->graphId);
	}
	return {
		Status::OK(),
		std::string(edgeId),
		existing->from,
		existing->to,
		existing->graphId,
		true
	};
}

/**
 * @brief Add Edge.
 * @param[in] edge Input parameter.
 * @param[in,out] batch Input/output parameter.
 * @return Return value.
 * @details Calls: getFieldAsString(), Status::Error(), empty(), THEMIS_ERROR(), nlohmann::json::parse(), is_array(), size(), is_string().
 */
GraphIndexManager::Status GraphIndexManager::addEdge(const BaseEntity& edge, RocksDBWrapper::WriteBatchWrapper& batch) {
	if (!batch.graph_writer_) {
		return Status::Error("addEdge(batch): caller-owned graph batches are not supported");
	}
	// Phase 3 A-6: Connection safety verified
	// WriteBatch is RAII-compliant: automatically released on scope exit or exception.
	// No manual connection management needed.
	
	auto eidOpt = edge.getFieldAsString("id");
	auto fromOpt = edge.getFieldAsString("_from");
	auto toOpt = edge.getFieldAsString("_to");
	if (!eidOpt || !fromOpt || !toOpt) {
	  return Status::Error("addEdge(tx): Felder 'id', '_from', '_to' fehlen");
	}
	
	// QW-45 Guard: Fail-closed validation for empty _from/_to fields
	if (fromOpt->empty()) {
		THEMIS_ERROR("QW-45 Guard: Edge rejected in WriteBatch - _from field is empty (fail-closed)");
		return Status::Error("addEdge(batch): QW-45 Guard - _from node ID cannot be empty");
	}
	if (toOpt->empty()) {
		THEMIS_ERROR("QW-45 Guard: Edge rejected in WriteBatch - _to field is empty (fail-closed)");
		return Status::Error("addEdge(batch): QW-45 Guard - _to node ID cannot be empty");
	}
	if (eidOpt->empty()) {
		THEMIS_ERROR("QW-45 Guard: Edge rejected in WriteBatch - id field is empty (fail-closed)");
		return Status::Error("addEdge(batch): QW-45 Guard - edge ID cannot be empty");
	}
	if (storage_mode_ == StorageMode::Legacy &&
		(eidOpt->find(':') != std::string::npos ||
		 fromOpt->find(':') != std::string::npos ||
		 toOpt->find(':') != std::string::npos)) {
		return Status::Error("addEdge(batch): ambiguous legacy graph key component");
	}
	if (storage_mode_ == StorageMode::FreshV2 &&
		(eidOpt->size() > 1024 || fromOpt->size() > 1024 || toOpt->size() > 1024 ||
		 hasGraphIdControlCharacter(*eidOpt) ||
		 hasGraphIdControlCharacter(*fromOpt) ||
		 hasGraphIdControlCharacter(*toOpt))) {
		return Status::Error("addEdge(batch): fresh-v2 graph components are invalid");
	}
	const auto graphIdOpt = edge.getFieldAsString("_graph");
	const auto typeOpt = edge.getFieldAsString("_type");
	if (storage_mode_ == StorageMode::FreshV2 &&
		((graphIdOpt && (graphIdOpt->size() > 1024 ||
		                 hasGraphIdControlCharacter(*graphIdOpt))) ||
		 (typeOpt && (typeOpt->size() > 128 ||
		              hasGraphIdControlCharacter(*typeOpt))))) {
		return Status::Error("addEdge(batch): fresh-v2 graph metadata is invalid");
	}
	std::optional<ExistingGraphEdgeIdentity> existing;
	std::string identityError;
	if (!readExistingGraphEdgeIdentity(
			db_, storage_mode_, *eidOpt, existing, identityError)) {
		return Status::Error("addEdge(batch): refusing to overwrite " + identityError);
	}
	
	const std::string& eid = *eidOpt; const std::string& from = *fromOpt; const std::string& to = *toOpt;
	// If FieldEncryption is configured, optionally encrypt fields listed in
	// `encrypt_fields` (preferred) or fall back to legacy `_sensitive` boolean.
	BaseEntity stored = edge; // make a mutable copy
	try {
		if (field_encryption_) {
			std::vector<std::string> encryptList;

			// Preferred: encrypt_fields as JSON-string or comma-separated list
			auto encOpt = edge.getFieldAsString("encrypt_fields");
			if (encOpt) {
				try {
					auto j = nlohmann::json::parse(*encOpt);
					if (j.is_array()) {
						// Wave-B I3: iterator-safety fix — index-based loop prevents invalidation.
						// Iterating j by index ensures encryptList.push_back() cannot
						// invalidate any active iterator even if the same container were
						// involved (they are distinct here, but the pattern is consistent).
						for (size_t ji = 0; ji < j.size(); ++ji) {
							const auto& jv = j[ji];
							if (jv.is_string()) {
							  encryptList.push_back(jv.get<std::string>());
							}
						}
					}
				} catch (const std::exception& e) {
					THEMIS_DEBUG("addEdge: failed to parse encrypt_fields JSON, using CSV fallback: {}", e.what());
				} catch (...) {
					THEMIS_DEBUG("addEdge: failed to parse encrypt_fields JSON with unknown error, using CSV fallback");
					// Fallback: comma-separated
					std::string s = *encOpt;
					size_t start = 0;
					// Wave-B I3: iterator-safety fix — index-based loop prevents invalidation.
					// `start` is a byte offset into string `s`; encryptList.push_back()
					// operates on a separate vector and cannot invalidate this iteration.
					while (start < s.size()) {
						auto pos = s.find(',', start);
						std::string part = (pos == std::string::npos) ? s.substr(start) : s.substr(start, pos - start);
						// trim
						auto l = part.find_first_not_of(" \t\n\r");
						auto r = part.find_last_not_of(" \t\n\r");
						if (l != std::string::npos && r != std::string::npos) {
						  encryptList.push_back(part.substr(l, r - l + 1));
						}
						if (pos == std::string::npos) {
						  break;
						}
						start = pos + 1;
					}
				}
			}

			// A-2.6: Safe vector growth during iteration
			// Using index-based parsing (size_t start) allows safe push_back to encryptList
			// without iterator invalidation concerns
			// LEGACY PATH (requires human approval — INDEX-AUD-GI-01)
			// Reason: _sensitive boolean field predates encrypt_fields list (introduced in v2.1);
			//   existing edge documents written before v2.1 may only carry _sensitive=true.
			// Activation: addEdge rewrite when encryptList is empty and _sensitive==true is present.
			// Primary Delta: v2.1+ documents use encrypt_fields list; this fallback is not used for new writes.
			// Approved By: makr-code — human approval for bounded legacy migration (INDEX-AUD-GI-01)
			// Removal Target: v2.6.0 (after data migration confirms no _sensitive=true records remain)
			// Migration: preserve encryption, but persist the v2.1+ selector and remove _sensitive.
			if (canonicalizeLegacySensitiveSelector(edge, stored, encryptList)) {
				THEMIS_INFO("addEdge: migrated legacy _sensitive selector on edge {}", eid);
			}

			// Perform encryption for listed fields
			for (const auto& fld : encryptList) {
				if (!edge.hasField(fld)) {
				  continue;
				}
				if (fld == "_weight") {
					// Prefer numeric weight
					if (auto wOpt = edge.getFieldAsDouble("_weight"); wOpt) {
						std::string wstr = std::to_string(*wOpt);
						auto blob = field_encryption_->encrypt(wstr, "edges.weight");
						stored.setField("_weight", std::string(blob.toBase64()));
						continue;
					}
					// Fallback: string/int
					if (auto wStr = edge.getFieldAsString("_weight"); wStr) {
						auto blob = field_encryption_->encrypt(*wStr, "edges.weight");
						stored.setField("_weight", std::string(blob.toBase64()));
						continue;
					}
				} else if (fld == "metadata") {
					if (auto metaOpt = edge.getFieldAsString("metadata"); metaOpt) {
						auto blob = field_encryption_->encrypt(*metaOpt, "edges.metadata");
						stored.setField("metadata", std::string(blob.toBase64()));
						continue;
					}
				} else {
					// Generic: try string field
					if (auto sval = edge.getFieldAsString(fld); sval) {
						auto blob = field_encryption_->encrypt(*sval, std::string("edges.") + fld);
						stored.setField(fld, std::string(blob.toBase64()));
						continue;
					}
					// Try binary blobs
					if (auto bin = edge.getField(fld); bin && std::holds_alternative<std::vector<uint8_t>>(*bin)) {
						auto& vec = std::get<std::vector<uint8_t>>(*bin);
						auto blob = field_encryption_->encrypt(vec, std::string("edges.") + fld);
						stored.setField(fld, std::string(blob.toBase64()));
						continue;
					}
				}
			}
		}
	} catch (const std::exception& e) {
		THEMIS_ERROR("addEdge: encryption failed: {}", e.what());
		return Status::Error(std::string("addEdge: encryption failed: ") + e.what());
	}

	// A replacement is one batch: remove the old adjacency keys before adding
	// the new document and adjacency. In-memory topology is published only by
	// the manager-owned commit path after RocksDB succeeds.
	if (existing) {
		batch.delGraph(outKey_(existing->from, eid));
		batch.delGraph(inKey_(existing->to, eid));
	}
	batch.putGraph(edgeKey_(eid), stored.serialize());
	batch.putGraph(outKey_(from, eid), toBytes(to));
	batch.putGraph(inKey_(to, eid), toBytes(from));

	return Status::OK();
}

/**
 * @brief Delete Edge.
 * @param[in] edgeId Input parameter.
 * @param[in,out] batch Input/output parameter.
 * @return Return value.
 * @details Calls: empty(), Status::Error(), KeySchema::makeGraphEdgeKey(), get(), Status::OK(), BaseEntity::deserialize(), std::string(), getFieldAsString().
 */
GraphIndexManager::Status GraphIndexManager::deleteEdge(std::string_view edgeId, RocksDBWrapper::WriteBatchWrapper& batch) {
	if (!batch.graph_writer_) {
		return Status::Error("deleteEdge(batch): caller-owned graph batches are not supported");
	}
	if (edgeId.empty()) {
	  return Status::Error("deleteEdge(tx): edgeId leer");
	}
	if (storage_mode_ == StorageMode::Legacy &&
		edgeId.find(':') != std::string_view::npos) {
		return Status::Error("deleteEdge(tx): ambiguous legacy graph edge ID");
	}
	if (storage_mode_ == StorageMode::FreshV2 &&
		(edgeId.size() > 1024 || hasGraphIdControlCharacter(edgeId))) {
		return Status::Error("deleteEdge(batch): fresh-v2 edge ID is invalid");
	}
	const std::string edgeKey = edgeKey_(edgeId);
	std::optional<ExistingGraphEdgeIdentity> existing;
	std::string identityError;
	if (!readExistingGraphEdgeIdentity(
			db_, storage_mode_, edgeId, existing, identityError)) {
		return Status::Error("deleteEdge(batch): " + identityError);
	}
	if (!existing) {
	  return Status::OK();
	}
	batch.delGraph(edgeKey);
	batch.delGraph(outKey_(existing->from, edgeId));
	batch.delGraph(inKey_(existing->to, edgeId));
	return Status::OK();
}

std::pair<GraphIndexManager::Status, std::vector<std::string>>
GraphIndexManager::outNeighbors(std::string_view fromPk) const {
	if (!db_.isOpen()) return {Status::Error("outNeighbors: Datenbank ist nicht geöffnet"), {}};

	if (topologyLoaded_.load(std::memory_order_acquire)) {
		{
			/**
			 * @brief Lock.
			 * @param[in] topology_mutex_ Input parameter.
			 * @return Return value.
			 */
			std::shared_lock<std::shared_mutex> lock(topology_mutex_);
			auto it = outEdges_.find(std::string(fromPk));
			if (it != outEdges_.end() && !it->second.empty()) {
				std::vector<std::string> result;
				result.reserve(it->second.size());
				for (const auto& adj : it->second) {
					result.push_back(adj.targetPk);
				}
				return {Status::OK(), std::move(result)};
			}
		}

		// Topology may be stale or partially populated after a mutation. Repair from
		// RocksDB before deciding the node has no outgoing edges.
		const auto rebuild = const_cast<GraphIndexManager*>(this)->rebuildTopology();
		if (!rebuild.ok) {
			return {rebuild, {}};
		}
		{
			/**
			 * @brief Lock.
			 * @param[in] topology_mutex_ Input parameter.
			 * @return Return value.
			 */
			std::shared_lock<std::shared_mutex> lock(topology_mutex_);
			auto it = outEdges_.find(std::string(fromPk));
			if (it != outEdges_.end() && !it->second.empty()) {
				std::vector<std::string> result;
				result.reserve(it->second.size());
				for (const auto& adj : it->second) {
					result.push_back(adj.targetPk);
				}
				return {Status::OK(), std::move(result)};
			}
		}
	}

	// Fallback to RocksDB scan (O(log N))
	std::vector<std::string> result;
	const std::string prefix = outPrefix_(fromPk);
	const auto scan = db_.scanPrefix(prefix, [&result](std::string_view /*key*/, std::string_view val){
		result.emplace_back(std::string(val));
		return true;
	});
	if (!scan) {
		return {
			Status::Error("outNeighbors: storage scan failed: " +
			              scan.error().message()),
			{}};
	}
	
	// Phase 1: Audit log for bulk node access (threshold: 100+ neighbors)
	if (result.size() >= 100) {
		logAuditEvent_("BULK_NODE_ACCESS", std::string(fromPk), "outNeighbors",result.size(), 0);
	}
	
	return {Status::OK(), std::move(result)};
}

std::pair<GraphIndexManager::Status, std::vector<std::string>>
GraphIndexManager::inNeighbors(std::string_view toPk) const {
	if (!db_.isOpen()) return {Status::Error("inNeighbors: Datenbank ist nicht geöffnet"), {}};

	if (topologyLoaded_.load(std::memory_order_acquire)) {
		{
			/**
			 * @brief Lock.
			 * @param[in] topology_mutex_ Input parameter.
			 * @return Return value.
			 */
			std::shared_lock<std::shared_mutex> lock(topology_mutex_);
			auto it = inEdges_.find(std::string(toPk));
			if (it != inEdges_.end() && !it->second.empty()) {
				std::vector<std::string> result;
				result.reserve(it->second.size());
				for (const auto& adj : it->second) {
					result.push_back(adj.targetPk);
				}
				return {Status::OK(), std::move(result)};
			}
		}

		const auto rebuild = const_cast<GraphIndexManager*>(this)->rebuildTopology();
		if (rebuild.ok) {
			/**
			 * @brief Lock.
			 * @param[in] topology_mutex_ Input parameter.
			 * @return Return value.
			 */
			std::shared_lock<std::shared_mutex> lock(topology_mutex_);
			auto it = inEdges_.find(std::string(toPk));
			if (it != inEdges_.end() && !it->second.empty()) {
				std::vector<std::string> result;
				result.reserve(it->second.size());
				for (const auto& adj : it->second) {
					result.push_back(adj.targetPk);
				}
				return {Status::OK(), std::move(result)};
			}
		}
	}

	// Fallback to RocksDB scan (O(log N))
	std::vector<std::string> result;
	const std::string prefix = inPrefix_(toPk);
	db_.scanPrefix(prefix, [&result](std::string_view /*key*/, std::string_view val){
		result.emplace_back(std::string(val));
		return true;
	});
	return {Status::OK(), std::move(result)};
}

std::pair<GraphIndexManager::Status, std::vector<GraphIndexManager::AdjacencyInfo>>
GraphIndexManager::outAdjacency(std::string_view fromPk) const {
	if (!db_.isOpen()) return {Status::Error("outAdjacency: Datenbank ist nicht geöffnet"), {}};

	if (topologyLoaded_.load(std::memory_order_acquire)) {
		{
			/**
			 * @brief Lock.
			 * @param[in] topology_mutex_ Input parameter.
			 * @return Return value.
			 */
			std::shared_lock<std::shared_mutex> lock(topology_mutex_);
			auto it = outEdges_.find(std::string(fromPk));
			if (it != outEdges_.end() && !it->second.empty()) {
				return {Status::OK(), it->second};
			}
		}

		const auto rebuild = const_cast<GraphIndexManager*>(this)->rebuildTopology();
		if (rebuild.ok) {
			/**
			 * @brief Lock.
			 * @param[in] topology_mutex_ Input parameter.
			 * @return Return value.
			 */
			std::shared_lock<std::shared_mutex> lock(topology_mutex_);
			auto it = outEdges_.find(std::string(fromPk));
			if (it != outEdges_.end() && !it->second.empty()) {
				return {Status::OK(), it->second};
			}
		}
	}

	// Fallback: RocksDB-Scan – EdgeId aus Key extrahieren
	std::vector<AdjacencyInfo> result;
	std::string scanError;
	const std::string prefix = outPrefix_(fromPk);
	db_.scanPrefix(prefix, [&result, &scanError, fromPk, this](std::string_view key,
												          std::string_view val) {
		std::string graphId, parsedFrom, edgeId;
		if (!parseOutKey_(key, graphId, parsedFrom, edgeId)) {
			if (storage_mode_ == StorageMode::FreshV2) {
				scanError = "outAdjacency: malformed fresh-v2 adjacency key";
				return false;
			}
			return true;
		}
		if (storage_mode_ == StorageMode::FreshV2) {
			try {
				const auto blob = readEdgeDocument(edgeId);
				if (!blob) {
					scanError = "outAdjacency: edge document is missing";
					return false;
				}
				const auto edge = BaseEntity::deserialize(edgeId, *blob);
				const auto storedId = edge.getFieldAsString("id");
				const auto storedFrom = edge.getFieldAsString("_from");
				const auto storedTo = edge.getFieldAsString("_to");
				if (!storedId || *storedId != edgeId || !storedFrom ||
					*storedFrom != std::string(fromPk) || !storedTo ||
					*storedTo != std::string(val)) {
					scanError = "outAdjacency: edge document does not match adjacency";
					return false;
				}
				graphId = edge.getFieldAsString("_graph").value_or("");
			} catch (const std::exception&) {
				scanError = "outAdjacency: edge document is invalid";
				return false;
			}
		}
		result.push_back({.edgeId = std::move(edgeId),
			.targetPk = std::string(val), .graphId = std::move(graphId)});
		return true;
	});
	if (!scanError.empty()) {
		return {Status::Error(scanError), {}};
	}
	return {Status::OK(), std::move(result)};
}

std::pair<GraphIndexManager::Status, std::vector<GraphIndexManager::AdjacencyInfo>>
GraphIndexManager::inAdjacency(std::string_view toPk) const {
	if (!db_.isOpen()) return {Status::Error("inAdjacency: Datenbank ist nicht geöffnet"), {}};

	if (topologyLoaded_.load(std::memory_order_acquire)) {
		{
			/**
			 * @brief Lock.
			 * @param[in] topology_mutex_ Input parameter.
			 * @return Return value.
			 */
			std::shared_lock<std::shared_mutex> lock(topology_mutex_);
			auto it = inEdges_.find(std::string(toPk));
			if (it != inEdges_.end() && !it->second.empty()) {
				return {Status::OK(), it->second};
			}
		}

		const auto rebuild = const_cast<GraphIndexManager*>(this)->rebuildTopology();
		if (rebuild.ok) {
			/**
			 * @brief Lock.
			 * @param[in] topology_mutex_ Input parameter.
			 * @return Return value.
			 */
			std::shared_lock<std::shared_mutex> lock(topology_mutex_);
			auto it = inEdges_.find(std::string(toPk));
			if (it != inEdges_.end() && !it->second.empty()) {
				return {Status::OK(), it->second};
			}
		}
	}

	// Fallback: RocksDB-Scan – EdgeId aus Key extrahieren
	std::vector<AdjacencyInfo> result;
	std::string scanError;
	const std::string prefix = inPrefix_(toPk);
	db_.scanPrefix(prefix, [&result, &scanError, toPk, this](std::string_view key,
													      std::string_view val) {
		std::string graphId, parsedTo, edgeId;
		if (!parseInKey_(key, graphId, parsedTo, edgeId)) {
			if (storage_mode_ == StorageMode::FreshV2) {
				scanError = "inAdjacency: malformed fresh-v2 adjacency key";
				return false;
			}
			return true;
		}
		if (storage_mode_ == StorageMode::FreshV2) {
			try {
				const auto blob = readEdgeDocument(edgeId);
				if (!blob) {
					scanError = "inAdjacency: edge document is missing";
					return false;
				}
				const auto edge = BaseEntity::deserialize(edgeId, *blob);
				const auto storedId = edge.getFieldAsString("id");
				const auto storedFrom = edge.getFieldAsString("_from");
				const auto storedTo = edge.getFieldAsString("_to");
				if (!storedId || *storedId != edgeId || !storedFrom ||
					*storedFrom != std::string(val) || !storedTo ||
					*storedTo != std::string(toPk)) {
					scanError = "inAdjacency: edge document does not match adjacency";
					return false;
				}
				graphId = edge.getFieldAsString("_graph").value_or("");
			} catch (const std::exception&) {
				scanError = "inAdjacency: edge document is invalid";
				return false;
			}
		}
		result.push_back({.edgeId = std::move(edgeId),
			.targetPk = std::string(val), .graphId = std::move(graphId)});
		return true;
	});
	if (!scanError.empty()) {
		return {Status::Error(scanError), {}};
	}
	return {Status::OK(), std::move(result)};
}

std::pair<GraphIndexManager::Status, std::vector<std::string>>
GraphIndexManager::bfs(std::string_view startPk, int maxDepth) const {
	if (!db_.isOpen()) return {Status::Error("bfs: Datenbank ist nicht geöffnet"), {}};
	if (startPk.empty()) return {Status::Error("bfs: startPk darf nicht leer sein"), {}};
	if (maxDepth < 0) return {Status::Error("bfs: maxDepth muss >= 0 sein"), {}};

	auto all_vertices = getAllVertices();
	if (all_vertices.empty() && !topologyLoaded_.load(std::memory_order_acquire)) {
		const auto rebuild = const_cast<GraphIndexManager*>(this)->rebuildTopology();
		if (rebuild.ok) {
			all_vertices = getAllVertices();
		}
	}
	if (std::find(all_vertices.begin(), all_vertices.end(), std::string(startPk)) == all_vertices.end()) {
		// Fallback: scan the underlying graph keys directly so a stale or unloaded
		// topology never turns a valid persisted vertex into a false "Start node not found".
		std::unordered_set<std::string> seen;
		db_.scanPrefix(outPrefix_(), [&seen](std::string_view key, std::string_view /*val*/) {
			std::string graphId, fromPk, edgeId;
			if (!parseOutKey_(key, graphId, fromPk, edgeId)) {
				return true;
			}
			if (!fromPk.empty()) {
				seen.insert(fromPk);
			}
			return true;
		});
		db_.scanPrefix(inPrefix_(), [&seen](std::string_view key, std::string_view /*val*/) {
			std::string graphId, toPk, edgeId;
			if (!parseInKey_(key, graphId, toPk, edgeId)) {
				return true;
			}
			if (!toPk.empty()) {
				seen.insert(toPk);
			}
			return true;
		});
		if (seen.find(std::string(startPk)) == seen.end()) {
			return {Status::Error("bfs: Start node not found"), {}};
		}
	}

	std::vector<std::string> order;
	std::unordered_set<std::string> visited;
	std::queue<std::pair<std::string,int>> q;

	q.emplace(std::string(startPk), 0);
	visited.insert(std::string(startPk));

	// Use in-memory topology for faster BFS if available
	if (topologyLoaded_.load(std::memory_order_acquire)) {
		while (!q.empty()) {
			auto [node, depth] = q.front();
			q.pop();

			order.push_back(node);
			if (depth == maxDepth) {
			  continue;
			}

			/**
			 * @brief LOCK: Tier 1 (Global topology protection, read-only) — Phase 3 A-5
			 * @param[in] topology_mutex_ Input parameter.
			 * @return Return value.
			 */
			std::shared_lock<std::shared_mutex> lock(topology_mutex_);
			auto it = outEdges_.find(node);
			if (it != outEdges_.end()) {
				for (const auto& adj : it->second) {
					// Non-typed BFS: traverse all graphs
					if (!visited.count(adj.targetPk)) {
						visited.insert(adj.targetPk);
						q.emplace(adj.targetPk, depth + 1);
					}
				}
			}
		}
		return {Status::OK(), std::move(order)};
	}

	// Fallback to RocksDB scan-based BFS (all graphs)
	while (!q.empty()) {
		auto [node, depth] = q.front();
		q.pop();

		order.push_back(node);
		if (depth == maxDepth) {
		  continue;
		}

		const std::string prefix = outPrefix_();
		db_.scanPrefix(prefix, [&](std::string_view key, std::string_view val){
			std::string graphId, fromPk, edgeId;
			if (!parseOutKey_(key, graphId, fromPk, edgeId) || fromPk != node) {
			  return true;
			}

			/**
			 * @brief Neigh.
			 * @param[in] val Input parameter.
			 * @return Return value.
			 */
			std::string neigh(val);
			if (!visited.count(neigh)) {
				visited.insert(neigh);
				q.emplace(neigh, depth + 1);
			}
			return true;
		});
	}
	
	// Phase 1: Audit log for graph traversal
	logAuditEvent_("GRAPH_TRAVERSAL", std::string(startPk), "bfs",order.size(), maxDepth);
	
	return {Status::OK(), std::move(order)};
}

std::pair<GraphIndexManager::Status, GraphIndexManager::BoundedTraversalResult>
GraphIndexManager::boundedBfs(
	std::string_view startPk,
	std::string_view graphId,
	int maxDepth,
	std::size_t maxVertices,
	std::size_t maxEdges,
	std::chrono::milliseconds timeout,
	std::string_view edgeType,
	const BoundedTraversalWorkMeter& workMeter
) const {
	auto snapshot = db_.createSnapshot();
	if (!snapshot) {
		return {Status::Error(
			"boundedBfs: could not create graph snapshot"), {}};
	}
	return boundedBfs(
		snapshot.value(), startPk, graphId, maxDepth, maxVertices, maxEdges,
		timeout, edgeType, workMeter);
}

std::pair<GraphIndexManager::Status, GraphIndexManager::BoundedTraversalResult>
GraphIndexManager::boundedBfs(
	const RocksDBWrapper::SnapshotHandle& snapshot,
	std::string_view startPk,
	std::string_view graphId,
	int maxDepth,
	std::size_t maxVertices,
	std::size_t maxEdges,
	std::chrono::milliseconds timeout,
	std::string_view edgeType,
	const BoundedTraversalWorkMeter& workMeter
) const {
	constexpr std::size_t max_key_component_bytes = 1024;
	constexpr std::size_t max_edge_type_bytes = 128;
	constexpr std::size_t max_vertices_limit = 4096;
	constexpr std::size_t max_edges_limit = 65536;
	constexpr std::size_t max_edge_document_bytes = 64 * 1024;
	constexpr auto max_timeout = std::chrono::seconds(30);

	const auto validComponent = [this](std::string_view value, std::size_t maxBytes) {
		return !value.empty() && value.size() <= maxBytes &&
			(storage_mode_ == StorageMode::FreshV2 ||
			 value.find(':') == std::string_view::npos) &&
			value.find('\0') == std::string_view::npos;
	};
	if (!db_.isOpen()) {
		return {Status::Error("boundedBfs: database is not open"), {}};
	}
	if (!validComponent(startPk, max_key_component_bytes) ||
		!validComponent(graphId, max_key_component_bytes) ||
		(!edgeType.empty() && !validComponent(edgeType, max_edge_type_bytes)) ||
		maxDepth < 0 || maxDepth > 8 ||
		maxVertices == 0 || maxVertices > max_vertices_limit ||
		maxEdges == 0 || maxEdges > max_edges_limit ||
		timeout.count() <= 0 || timeout > max_timeout) {
		return {Status::Error("boundedBfs: invalid input or work limit"), {}};
	}

	auto iteratorResult = db_.newSafeIterator(snapshot);
	if (!iteratorResult) {
		return {Status::Error("boundedBfs: could not create graph index iterator"), {}};
	}
	auto iterator = std::move(iteratorResult.value());
	auto edgeIteratorResult = db_.newSafeIterator(snapshot);
	if (!edgeIteratorResult) {
		return {Status::Error("boundedBfs: could not create edge document iterator"), {}};
	}
	auto edgeIterator = std::move(edgeIteratorResult.value());

	BoundedTraversalResult result;
	result.nodes.push_back({std::string(startPk), 0});
	std::unordered_set<std::string> visited;
	visited.insert(std::string(startPk));
	const auto startedAt = std::chrono::steady_clock::now();
	const auto deadline = startedAt + timeout;

	// A scan of outgoing keys alone cannot notice an outgoing key removed by a
	// colliding writer. Check each visible incoming key against its outgoing
	// counterpart first, in the same snapshot and under the same work budget.
	// This is detection only: if both keys are missing, ownership/completeness
	// cannot be inferred from legacy storage.
	if (maxDepth > 0) {
		const std::string inPrefix = storage_mode_ == StorageMode::FreshV2
			? inPrefix_()
			: "graph:in:" + std::string(graphId) + ":";
		iterator.Seek(inPrefix);
		while (iterator.Valid() && iterator.key().starts_with(inPrefix)) {
			std::string parsedGraph, targetPk, edgeId;
			if (!parseInKey_(iterator.key(), parsedGraph, targetPk, edgeId)) {
				return {Status::Error("boundedBfs: malformed incoming adjacency entry"), {}};
			}
			if (storage_mode_ == StorageMode::FreshV2) {
				edgeIterator.Seek(edgeKey_(edgeId));
				if (!edgeIterator.statusMessage().empty() ||
					!edgeIterator.Valid() ||
					edgeIterator.key() != edgeKey_(edgeId)) {
					return {Status::Error(
						"boundedBfs: edge document read failed or is missing"), {}};
				}
				try {
					const auto edge = BaseEntity::deserialize(
						edgeId, BaseEntity::Blob(
							edgeIterator.value().begin(),
							edgeIterator.value().end()));
					const auto edgeGraph = edge.getFieldAsString("_graph");
					if (!edgeGraph) {
						return {Status::Error(
							"boundedBfs: edge document is missing graph identity"), {}};
					}
					if (*edgeGraph != graphId) {
						iterator.Next();
						continue;
					}
				} catch (...) {
					return {Status::Error(
						"boundedBfs: edge document is invalid"), {}};
				}
			}
			if (std::chrono::steady_clock::now() >= deadline) {
				return {Status::Error("boundedBfs: traversal deadline exceeded"), {}};
			}
			if (++result.edgesExamined > maxEdges) {
				return {Status::Error("boundedBfs: edge examination limit exceeded"), {}};
			}
			if (workMeter) {
				bool allowed = false;
				try {
					allowed = workMeter(1, 0);
				} catch (const std::exception&) {
					return {Status::Error("boundedBfs: work meter failed"), {}};
				}
				if (!allowed) {
					return {Status::Error("boundedBfs: work budget exhausted"), {}};
				}
			}

			const auto sourcePk = iterator.value();
			if (!validComponent(targetPk, max_key_component_bytes) ||
				!validComponent(edgeId, max_key_component_bytes) ||
				!validComponent(sourcePk, max_key_component_bytes)) {
				return {Status::Error("boundedBfs: malformed incoming adjacency entry"), {}};
			}
			if (storage_mode_ == StorageMode::FreshV2) {
				const auto storedEdgeKey = edgeKey_(edgeId);
				edgeIterator.Seek(storedEdgeKey);
				const auto edgeReadError = edgeIterator.statusMessage();
				if (!edgeReadError.empty()) {
					return {Status::Error(
						"boundedBfs: edge document read failed: " + edgeReadError), {}};
				}
				if (!edgeIterator.Valid() ||
					edgeIterator.key() != storedEdgeKey) {
					return {Status::Error("boundedBfs: edge document is missing"), {}};
				}
				const auto serialized = edgeIterator.value();
				if (workMeter) {
					bool allowed = false;
					try {
						allowed = workMeter(0, serialized.size());
					} catch (const std::exception&) {
						return {Status::Error("boundedBfs: work meter failed"), {}};
					}
					if (!allowed) {
						return {Status::Error(
							"boundedBfs: content budget exhausted"), {}};
					}
				}
				if (std::chrono::steady_clock::now() >= deadline) {
					return {Status::Error(
						"boundedBfs: traversal deadline exceeded"), {}};
				}
				if (serialized.size() > max_edge_document_bytes) {
					return {Status::Error(
						"boundedBfs: edge document is missing or exceeds 64 KiB"), {}};
				}
				DecodedBoundedEdge decodedEdge;
				std::string decodeError;
				if (!decodeBoundedEdgeDocument(
						storage_mode_, edgeId, sourcePk, targetPk, graphId,
						serialized, decodedEdge, decodeError)) {
					return {Status::Error("boundedBfs: " + decodeError), {}};
				}
				if (decodedEdge.record.graphId != graphId) {
					iterator.Next();
					continue;
				}
			}
			const std::string outKey = storage_mode_ == StorageMode::FreshV2
				? outKey_(sourcePk, edgeId)
				: "graph:out:" + std::string(graphId) + ":" +
					std::string(sourcePk) + ":" + edgeId;
			edgeIterator.Seek(outKey);
			const auto outError = edgeIterator.statusMessage();
			if (!outError.empty()) {
				return {Status::Error("boundedBfs: outgoing adjacency read failed: " + outError), {}};
			}
			if (!edgeIterator.Valid() || edgeIterator.key() != outKey ||
				edgeIterator.value() != targetPk) {
				return {Status::Error("boundedBfs: outgoing adjacency is missing or inconsistent"), {}};
			}
			iterator.Next();
		}
		const auto inError = iterator.statusMessage();
		if (!inError.empty()) {
			return {Status::Error("boundedBfs: incoming adjacency scan failed: " + inError), {}};
		}
		if (std::chrono::steady_clock::now() >= deadline) {
			return {Status::Error("boundedBfs: traversal deadline exceeded"), {}};
		}
	}

	for (std::size_t currentIndex = 0; currentIndex < result.nodes.size(); ++currentIndex) {
		const auto currentVertexId = result.nodes[currentIndex].vertexId;
		const auto currentDepth = result.nodes[currentIndex].depth;
		if (currentDepth >= static_cast<std::size_t>(maxDepth)) {
			continue;
		}

		const std::string prefix = storage_mode_ == StorageMode::FreshV2
			? outPrefix_(currentVertexId)
			: "graph:out:" + std::string(graphId) + ":" + currentVertexId + ":";
		iterator.Seek(prefix);
		while (iterator.Valid() && iterator.key().starts_with(prefix)) {
			if (std::chrono::steady_clock::now() >= deadline) {
				return {Status::Error("boundedBfs: traversal deadline exceeded"), {}};
			}
			if (++result.edgesExamined > maxEdges) {
				return {Status::Error("boundedBfs: edge examination limit exceeded"), {}};
			}
			if (workMeter) {
				bool allowed = false;
				try {
					allowed = workMeter(1, 0);
				} catch (const std::exception&) {
					return {Status::Error("boundedBfs: work meter failed"), {}};
				}
				if (!allowed) {
					return {Status::Error("boundedBfs: work budget exhausted"), {}};
				}
			}

			std::string parsedGraph, parsedSource, parsedEdge;
			if (!parseOutKey_(iterator.key(), parsedGraph, parsedSource, parsedEdge) ||
				parsedSource != currentVertexId) {
				return {Status::Error("boundedBfs: malformed graph adjacency entry"), {}};
			}
			const auto targetPkView = iterator.value();
			if (!validComponent(parsedEdge, max_key_component_bytes) ||
				!validComponent(targetPkView, max_key_component_bytes)) {
				return {Status::Error("boundedBfs: malformed graph adjacency entry"), {}};
			}
			const std::string edgeId = std::move(parsedEdge);
			const std::string targetPk(targetPkView);

			const std::string edgeStorageKey = storage_mode_ == StorageMode::FreshV2
				? edgeKey_(edgeId)
				: "edge:" + std::string(graphId) + ":" + edgeId;
			edgeIterator.Seek(edgeStorageKey);
			const auto edgeIteratorError = edgeIterator.statusMessage();
			if (!edgeIteratorError.empty()) {
				return {Status::Error("boundedBfs: edge document read failed: " + edgeIteratorError), {}};
			}
			if (!edgeIterator.Valid() || edgeIterator.key() != edgeStorageKey) {
				return {Status::Error("boundedBfs: edge document is missing or exceeds 64 KiB"), {}};
			}
			const auto edgeBytes = edgeIterator.value();
			if (workMeter) {
				bool allowed = false;
				try {
					allowed = workMeter(0, edgeBytes.size());
				} catch (const std::exception&) {
					return {Status::Error("boundedBfs: work meter failed"), {}};
				}
				if (!allowed) {
					return {Status::Error("boundedBfs: content budget exhausted"), {}};
				}
			}
			if (std::chrono::steady_clock::now() >= deadline) {
				return {Status::Error(
					"boundedBfs: traversal deadline exceeded"), {}};
			}
			if (edgeBytes.size() > max_edge_document_bytes) {
				return {Status::Error("boundedBfs: edge document is missing or exceeds 64 KiB"), {}};
			}

			DecodedBoundedEdge decodedEdge;
			std::string decodeError;
			if (!decodeBoundedEdgeDocument(
					storage_mode_, edgeId, currentVertexId, targetPk, graphId,
					edgeBytes, decodedEdge, decodeError)) {
				return {Status::Error("boundedBfs: " + decodeError), {}};
			}
			if (decodedEdge.record.graphId != graphId) {
				iterator.Next();
				continue;
			}
			// The same snapshot must also contain the matching reverse adjacency.
			// Reuse the document iterator only after consuming its value.
			const std::string reverseKey = storage_mode_ == StorageMode::FreshV2
				? inKey_(targetPk, edgeId)
				: "graph:in:" + std::string(graphId) + ":" + targetPk + ":" + edgeId;
			edgeIterator.Seek(reverseKey);
			const auto reverseIteratorError = edgeIterator.statusMessage();
			if (!reverseIteratorError.empty()) {
				return {Status::Error("boundedBfs: reverse adjacency read failed: " + reverseIteratorError), {}};
			}
			if (!edgeIterator.Valid() || edgeIterator.key() != reverseKey ||
				edgeIterator.value() != currentVertexId) {
				return {Status::Error("boundedBfs: reverse adjacency is missing or inconsistent"), {}};
			}
			if (!edgeType.empty()) {
				if (!decodedEdge.type || *decodedEdge.type != edgeType) {
					iterator.Next();
					continue;
				}
			}

			if (visited.insert(targetPk).second) {
				if (result.nodes.size() >= maxVertices) {
					return {Status::Error("boundedBfs: vertex limit exceeded"), {}};
				}
				result.nodes.push_back({
					targetPk,
					currentDepth + 1,
					currentVertexId,
					edgeId
				});
				result.edges.push_back(std::move(decodedEdge.record));
			}
			iterator.Next();
		}

		const auto iteratorError = iterator.statusMessage();
		if (!iteratorError.empty()) {
			return {Status::Error("boundedBfs: graph index scan failed: " + iteratorError), {}};
		}
		if (std::chrono::steady_clock::now() >= deadline) {
			return {Status::Error("boundedBfs: traversal deadline exceeded"), {}};
		}
	}
	if (std::chrono::steady_clock::now() >= deadline) {
		return {Status::Error("boundedBfs: traversal deadline exceeded"), {}};
	}
	return {Status::OK(), std::move(result)};
}

std::pair<GraphIndexManager::Status, GraphIndexManager::BoundedTraversalResult>
GraphIndexManager::boundedShortestPath(
	std::string_view startPk,
	std::string_view targetPk,
	std::string_view graphId,
	int maxHops,
	std::size_t maxVertices,
	std::size_t maxEdges,
	std::chrono::milliseconds timeout,
	std::string_view edgeType,
	const BoundedTraversalWorkMeter& workMeter
) const {
	auto snapshot = db_.createSnapshot();
	if (!snapshot) {
		return {Status::Error(
			"boundedShortestPath: could not create graph snapshot"), {}};
	}
	return boundedShortestPath(
		snapshot.value(), startPk, targetPk, graphId, maxHops, maxVertices,
		maxEdges, timeout, edgeType, workMeter);
}

std::pair<GraphIndexManager::Status, GraphIndexManager::BoundedTraversalResult>
GraphIndexManager::boundedShortestPath(
	const RocksDBWrapper::SnapshotHandle& snapshot,
	std::string_view startPk,
	std::string_view targetPk,
	std::string_view graphId,
	int maxHops,
	std::size_t maxVertices,
	std::size_t maxEdges,
	std::chrono::milliseconds timeout,
	std::string_view edgeType,
	const BoundedTraversalWorkMeter& workMeter
) const {
	constexpr std::size_t max_key_component_bytes = 1024;
	constexpr std::size_t max_edge_type_bytes = 128;
	constexpr std::size_t max_vertices_limit = 4096;
	constexpr std::size_t max_edges_limit = 65536;
	constexpr std::size_t max_document_bytes = 64 * 1024;
	constexpr auto max_timeout = std::chrono::seconds(30);

	const auto validComponent = [this](
		std::string_view value, std::size_t maxBytes) {
		return !value.empty() && value.size() <= maxBytes &&
			(storage_mode_ == StorageMode::FreshV2 ||
			 value.find(':') == std::string_view::npos) &&
			value.find('\0') == std::string_view::npos &&
			!hasGraphIdControlCharacter(value);
	};
	if (!db_.isOpen()) {
		return {Status::Error(
			"boundedShortestPath: database is not open"), {}};
	}
	if (!validComponent(startPk, max_key_component_bytes) ||
		!validComponent(targetPk, max_key_component_bytes) ||
		!validComponent(graphId, max_key_component_bytes) ||
		(!edgeType.empty() &&
		 !validComponent(edgeType, max_edge_type_bytes)) ||
		maxHops < 0 || maxHops > 10 ||
		maxVertices == 0 || maxVertices > max_vertices_limit ||
		maxEdges == 0 || maxEdges > max_edges_limit ||
		timeout.count() <= 0 || timeout > max_timeout) {
		return {Status::Error(
			"boundedShortestPath: invalid input or work limit"), {}};
	}

	const auto startedAt = std::chrono::steady_clock::now();
	const auto deadline = startedAt + timeout;
	auto scanResult = db_.newSafeIterator(snapshot);
	auto documentResult = db_.newSafeIterator(snapshot);
	auto nodeResult = db_.newSafeIterator(snapshot);
	if (!scanResult || !documentResult || !nodeResult) {
		return {Status::Error(
			"boundedShortestPath: could not create graph iterators"), {}};
	}
	auto scan = std::move(scanResult.value());
	auto document = std::move(documentResult.value());
	auto node = std::move(nodeResult.value());

	const auto chargeContent = [&workMeter](
		std::size_t bytes) -> bool {
		if (!workMeter) {
			return true;
		}
		try {
			return workMeter(0, bytes);
		} catch (const std::exception&) {
			return false;
		}
	};

	const auto validateExactNode = [&](
		std::string_view vertexId, bool isStart) -> Status {
		if (std::chrono::steady_clock::now() >= deadline) {
			return Status::Error(
				"boundedShortestPath: traversal deadline exceeded");
		}
		const std::string key = storage_mode_ == StorageMode::FreshV2
			? nodeKey_(vertexId)
			: "node:" + std::string(graphId) + ":" + std::string(vertexId);
		node.Seek(key);
		if (const auto error = node.statusMessage(); !error.empty()) {
			return Status::Error(
				"boundedShortestPath: node read failed: " + error);
		}
		if (!node.Valid() || node.key() != key) {
			return Status::Error(
				isStart
					? "boundedShortestPath: missing start node"
					: "boundedShortestPath: missing target node");
		}
		const auto serialized = node.value();
		if (!chargeContent(serialized.size())) {
			return Status::Error(
				"boundedShortestPath: work meter cancelled node validation");
		}
		if (std::chrono::steady_clock::now() >= deadline) {
			return Status::Error(
				"boundedShortestPath: traversal deadline exceeded");
		}
		if (serialized.size() > max_document_bytes) {
			return Status::Error(
				"boundedShortestPath: node document exceeds 64 KiB");
		}
		std::string decodeError;
		if (!decodeBoundedNodeDocument(vertexId, serialized, decodeError)) {
			return Status::Error(
				"boundedShortestPath: " + decodeError);
		}
		return Status::OK();
	};

	if (const auto status = validateExactNode(startPk, true); !status.ok) {
		return {status, {}};
	}
	if (startPk != targetPk) {
		if (const auto status = validateExactNode(targetPk, false); !status.ok) {
			return {status, {}};
		}
	}

	BoundedTraversalResult result;
	if (startPk == targetPk) {
		result.nodes.push_back({std::string(startPk), 0, {}, {}});
		if (std::chrono::steady_clock::now() >= deadline) {
			return {Status::Error(
				"boundedShortestPath: traversal deadline exceeded"), {}};
		}
		return {Status::OK(), std::move(result)};
	}

	struct Parent {
		std::string vertexId;
		BoundedTraversalEdge edge;
	};

	std::unordered_set<std::string> visited{std::string(startPk)};
	std::unordered_map<std::string, Parent> parents;
	std::vector<std::string> queue{std::string(startPk)};
	std::vector<std::size_t> depths{0};

	for (std::size_t queueIndex = 0; queueIndex < queue.size(); ++queueIndex) {
		const auto currentVertexId = queue[queueIndex];
		const auto currentDepth = depths[queueIndex];
		if (currentDepth >= static_cast<std::size_t>(maxHops)) {
			continue;
		}

		const std::string prefix = storage_mode_ == StorageMode::FreshV2
			? outPrefix_(currentVertexId)
			: "graph:out:" + std::string(graphId) + ":" +
				currentVertexId + ":";
		scan.Seek(prefix);
		while (scan.Valid() && scan.key().starts_with(prefix)) {
			if (std::chrono::steady_clock::now() >= deadline) {
				return {Status::Error(
					"boundedShortestPath: traversal deadline exceeded"), {}};
			}
			if (++result.edgesExamined > maxEdges) {
				return {Status::Error(
					"boundedShortestPath: edge examination limit exceeded"), {}};
			}
			if (workMeter) {
				bool allowed = false;
				try {
					allowed = workMeter(1, 0);
				} catch (const std::exception&) {
					return {Status::Error(
						"boundedShortestPath: work meter failed"), {}};
				}
				if (!allowed) {
					return {Status::Error(
						"boundedShortestPath: work budget exhausted"), {}};
				}
			}
			if (std::chrono::steady_clock::now() >= deadline) {
				return {Status::Error(
					"boundedShortestPath: traversal deadline exceeded"), {}};
			}

			std::string parsedGraph;
			std::string parsedSource;
			std::string parsedEdge;
			if (!parseOutKey_(
					scan.key(), parsedGraph, parsedSource, parsedEdge) ||
				parsedSource != currentVertexId) {
				return {Status::Error(
					"boundedShortestPath: malformed graph adjacency entry"), {}};
			}
			const auto targetView = scan.value();
			if (!validComponent(parsedEdge, max_key_component_bytes) ||
				!validComponent(targetView, max_key_component_bytes)) {
				return {Status::Error(
					"boundedShortestPath: malformed graph adjacency entry"), {}};
			}
			const std::string edgeId = std::move(parsedEdge);
			const std::string nextVertexId(targetView);

			const std::string edgeKey = storage_mode_ == StorageMode::FreshV2
				? edgeKey_(edgeId)
				: "edge:" + std::string(graphId) + ":" + edgeId;
			document.Seek(edgeKey);
			if (const auto error = document.statusMessage(); !error.empty()) {
				return {Status::Error(
					"boundedShortestPath: edge document read failed: " + error), {}};
			}
			if (!document.Valid() || document.key() != edgeKey) {
				return {Status::Error(
					"boundedShortestPath: edge document is missing"), {}};
			}
			const auto serialized = document.value();
			if (!chargeContent(serialized.size())) {
				return {Status::Error(
					"boundedShortestPath: content budget exhausted"), {}};
			}
			if (std::chrono::steady_clock::now() >= deadline) {
				return {Status::Error(
					"boundedShortestPath: traversal deadline exceeded"), {}};
			}
			if (serialized.size() > max_document_bytes) {
				return {Status::Error(
					"boundedShortestPath: edge document exceeds 64 KiB"), {}};
			}

			DecodedBoundedEdge decodedEdge;
			std::string decodeError;
			if (!decodeBoundedEdgeDocument(
					storage_mode_, edgeId, currentVertexId, nextVertexId,
					graphId, serialized, decodedEdge, decodeError)) {
				return {Status::Error(
					"boundedShortestPath: " + decodeError), {}};
			}
			if (decodedEdge.record.graphId != graphId) {
				scan.Next();
				continue;
			}

			const std::string reverseKey =
				storage_mode_ == StorageMode::FreshV2
					? inKey_(nextVertexId, edgeId)
					: "graph:in:" + std::string(graphId) + ":" +
						nextVertexId + ":" + edgeId;
			document.Seek(reverseKey);
			if (const auto error = document.statusMessage(); !error.empty()) {
				return {Status::Error(
					"boundedShortestPath: reverse adjacency read failed: " +
					error), {}};
			}
			if (!document.Valid() || document.key() != reverseKey ||
				document.value() != currentVertexId) {
				return {Status::Error(
					"boundedShortestPath: reverse adjacency is missing or "
					"inconsistent"), {}};
			}
			if (!edgeType.empty() &&
				(!decodedEdge.type || *decodedEdge.type != edgeType)) {
				scan.Next();
				continue;
			}

			if (!visited.insert(nextVertexId).second) {
				scan.Next();
				continue;
			}
			if (visited.size() > maxVertices) {
				return {Status::Error(
					"boundedShortestPath: vertex limit exceeded"), {}};
			}
			parents.emplace(
				nextVertexId,
				Parent{
					currentVertexId,
					std::move(decodedEdge.record)
				});
			queue.push_back(nextVertexId);
			depths.push_back(currentDepth + 1);

			if (nextVertexId == targetPk) {
				if (std::chrono::steady_clock::now() >= deadline) {
					return {Status::Error(
						"boundedShortestPath: traversal deadline exceeded"), {}};
				}
				std::vector<std::string> pathVertices;
				std::vector<BoundedTraversalEdge> pathEdges;
				for (auto vertex = std::string(targetPk);
					 vertex != startPk;) {
					const auto found = parents.find(vertex);
					if (found == parents.end()) {
						return {Status::Error(
							"boundedShortestPath: malformed traversal parents"), {}};
					}
					pathVertices.push_back(vertex);
					pathEdges.push_back(found->second.edge);
					vertex = found->second.vertexId;
				}
				pathVertices.push_back(std::string(startPk));
				std::reverse(pathVertices.begin(), pathVertices.end());
				std::reverse(pathEdges.begin(), pathEdges.end());

				result.nodes.reserve(pathVertices.size());
				for (std::size_t i = 0; i < pathVertices.size(); ++i) {
					if (i == 0) {
						result.nodes.push_back({pathVertices[i], 0, {}, {}});
					} else {
						result.nodes.push_back({
							pathVertices[i],
							i,
							pathEdges[i - 1].fromVertexId,
							pathEdges[i - 1].edgeId
						});
					}
				}
				result.edges = std::move(pathEdges);
				if (std::chrono::steady_clock::now() >= deadline) {
					return {Status::Error(
						"boundedShortestPath: traversal deadline exceeded"), {}};
				}
				return {Status::OK(), std::move(result)};
			}
			scan.Next();
		}
		if (const auto error = scan.statusMessage(); !error.empty()) {
			return {Status::Error(
				"boundedShortestPath: graph index scan failed: " + error), {}};
		}
		if (std::chrono::steady_clock::now() >= deadline) {
			return {Status::Error(
				"boundedShortestPath: traversal deadline exceeded"), {}};
		}
	}
	return {Status::OK(), std::move(result)};
}

// BFS with edge type filtering and graph scope (server-side)
std::pair<GraphIndexManager::Status, std::vector<std::string>>
GraphIndexManager::bfs(std::string_view startPk, int maxDepth, std::string_view edge_type, std::string_view graph_id) const {
	if (!db_.isOpen()) return {Status::Error("bfs: Datenbank ist nicht geöffnet"), {}};
	if (startPk.empty()) return {Status::Error("bfs: startPk darf nicht leer sein"), {}};
	if (maxDepth < 0) return {Status::Error("bfs: maxDepth muss >= 0 sein"), {}};

	auto all_vertices = getAllVertices();
	if (std::find(all_vertices.begin(), all_vertices.end(), std::string(startPk)) == all_vertices.end()) {
		return {Status::Error("bfs: Start node not found"), {}};
	}

	std::vector<std::string> order;
	std::unordered_set<std::string> visited;
	std::queue<std::pair<std::string,int>> q;

	q.emplace(std::string(startPk), 0);
	visited.insert(std::string(startPk));

	/**
	 * @brief Type Filter.
	 * @param[in] edge_type Input parameter.
	 * @return Return value.
	 */
	std::string typeFilter(edge_type);
	/**
	 * @brief Graph Filter.
	 * @param[in] graph_id Identifier of the graph.
	 * @return Return value.
	 */
	std::string graphFilter(graph_id);

	// Use in-memory topology for faster BFS if available
	if (topologyLoaded_.load(std::memory_order_acquire)) {
		while (!q.empty()) {
			auto [node, depth] = q.front();
			q.pop();

			order.push_back(node);
			if (depth == maxDepth) {
			  continue;
			}

			/**
			 * @brief LOCK: Tier 1 (Global topology protection, read-only) — Phase 3 A-5
			 * @param[in] topology_mutex_ Input parameter.
			 * @return Return value.
			 */
			std::shared_lock<std::shared_mutex> lock(topology_mutex_);
			auto it = outEdges_.find(node);
			if (it != outEdges_.end()) {
				for (const auto& adj : it->second) {
					// Filter by graph and edge type
					if (!graphFilter.empty() && adj.graphId != graphFilter) {
					  continue;
					}
					std::string edgeType = getEdgeType_(adj.graphId, adj.edgeId);
					if (!typeFilter.empty() && edgeType != typeFilter) {
						continue; // Skip edges with different type
					}

					if (!visited.count(adj.targetPk)) {
						visited.insert(adj.targetPk);
						q.emplace(adj.targetPk, depth + 1);
					}
				}
			}
		}
		return {Status::OK(), std::move(order)};
	}

	// Fallback to RocksDB scan-based BFS
	while (!q.empty()) {
		auto [node, depth] = q.front();
		q.pop();

		order.push_back(node);
		if (depth == maxDepth) {
		  continue;
		}

		if (graphFilter.empty()) {
			// graph_id required for on-disk scan in multi-graph mode
			return {Status::Error("bfs: graph_id required for scan without topology"), {}};
		}
		const std::string prefix = storage_mode_ == StorageMode::FreshV2
			? outPrefix_(node)
			: "graph:out:" + graphFilter + ":" + node + ":";
		db_.scanPrefix(prefix, [&](std::string_view key, std::string_view val){
			// Extract edgeId from key
			std::string gid, from, edgeId;
			if (!parseOutKey_(key, gid, from, edgeId)) {
			  return true;
			}
			if (storage_mode_ == StorageMode::FreshV2 &&
				getEdgeField(edgeId, "_graph").value_or("") != graphFilter) {
				return true;
			}

			// Filter by edge type
			std::string edgeType = getEdgeType_(gid, edgeId);
			if (!typeFilter.empty() && edgeType != typeFilter) {
				return true; // Skip edges with different type
			}

			/**
			 * @brief Neigh.
			 * @param[in] val Input parameter.
			 * @return Return value.
			 */
			std::string neigh(val);
			if (!visited.count(neigh)) {
				visited.insert(neigh);
				q.emplace(neigh, depth + 1);
			}
			return true;
		});
	}
	return {Status::OK(), std::move(order)};
}

// ────────────────────────────────────────────────────────────────────────────
// In-Memory Topology Management
// ────────────────────────────────────────────────────────────────────────────

/**
 * @brief Rebuild Topology.
 * @return Return value.
 * @details Calls: isOpen(), Status::Error(), lock(), clear(), scanPrefix(), keyStr(), rfind(), substr().
 */
GraphIndexManager::Status GraphIndexManager::rebuildTopology() {
	if (!db_.isOpen()) {
	  return Status::Error("rebuildTopology: Datenbank ist nicht geöffnet");
	}

	[[maybe_unused]] const auto graphFence = db_.acquireGraphWriteGuard();
	auto snapshotResult = db_.createSnapshot();
	if (!snapshotResult) {
		return Status::Error("rebuildTopology: could not create graph snapshot");
	}
	auto snapshot = std::move(snapshotResult.value());
	auto outgoingResult = db_.newSafeIterator(snapshot);
	auto incomingResult = db_.newSafeIterator(snapshot);
	auto documentResult = db_.newSafeIterator(snapshot);
	if (!outgoingResult || !incomingResult || !documentResult) {
		return Status::Error("rebuildTopology: could not create graph iterators");
	}
	auto outgoing = std::move(outgoingResult.value());
	auto incoming = std::move(incomingResult.value());
	auto document = std::move(documentResult.value());

	// W5: Materialize edge topology locally to avoid [this] capture and mutable state closure
	std::unordered_map<std::string, std::vector<GraphIndexManager::AdjacencyInfo>> local_out_edges;
	std::unordered_map<std::string, std::vector<GraphIndexManager::AdjacencyInfo>> local_in_edges;
	std::unordered_set<std::string> outgoingEdgeIds;
	std::unordered_set<std::string> incomingEdgeIds;
	std::string rebuildError;

	// Scan all outgoing edges: graph:out:<graph_id>:<fromPk>:<edgeId> -> toPk
	size_t out_scan_count = 0;
	// W5: Non-capturing lambda with explicit local container; db access via outer scope
	const auto outgoingPrefix = outPrefix_();
	for (outgoing.Seek(outgoingPrefix);
		 outgoing.Valid() && outgoing.key().starts_with(outgoingPrefix);
		 outgoing.Next()) {
		const auto key = outgoing.key();
		const auto value = outgoing.value();
		std::string graphId, fromPk, edgeId;
		if (!parseOutKey_(key, graphId, fromPk, edgeId)) {
			if (storage_mode_ == StorageMode::FreshV2) {
				rebuildError = "rebuildTopology: malformed fresh-v2 outgoing key";
				break;
			}
			continue;
		}
		const auto documentKey = edgeKey_(edgeId);
		document.Seek(documentKey);
		if (!document.statusMessage().empty()) {
			rebuildError = "rebuildTopology: outgoing edge document read failed: " +
				document.statusMessage();
			break;
		}
		if (document.Valid() && document.key() == documentKey) {
			try {
				const auto bytes = document.value();
				const std::vector<std::uint8_t> blob(bytes.begin(), bytes.end());
				BaseEntity edge = BaseEntity::deserialize(edgeId, blob);
				const auto storedId = edge.getFieldAsString("id");
				const auto storedFrom = edge.getFieldAsString("_from");
				const auto storedTo = edge.getFieldAsString("_to");
				if (!storedId || *storedId != edgeId || !storedFrom ||
					!storedTo || storedFrom->empty() || storedTo->empty() ||
					(storage_mode_ == StorageMode::FreshV2 &&
					 (*storedFrom != fromPk || *storedTo != std::string(value)))) {
					if (storage_mode_ == StorageMode::FreshV2) {
						rebuildError =
							"rebuildTopology: outgoing edge document does not match adjacency";
						break;
					}
					continue;
				}
				fromPk = *storedFrom;
				graphId = edge.getFieldAsString("_graph").value_or("");
			} catch (const std::exception&) {
				if (storage_mode_ == StorageMode::FreshV2) {
					rebuildError = "rebuildTopology: outgoing edge document is invalid";
					break;
				}
				continue;
			}
		} else if (storage_mode_ == StorageMode::FreshV2) {
			rebuildError = "rebuildTopology: outgoing edge document is missing";
			break;
		}
		if (fromPk.empty()) {
			continue;
		}
		std::string toPk(value);
		if (storage_mode_ == StorageMode::FreshV2 &&
			!outgoingEdgeIds.insert(edgeId).second) {
			rebuildError = "rebuildTopology: duplicate fresh-v2 outgoing edge";
			break;
		}
		// W5: Add to local container, not member; update after scan completes
		local_out_edges[fromPk].push_back({edgeId, toPk, graphId});
		++out_scan_count;
	}
	if (rebuildError.empty() && !outgoing.statusMessage().empty()) {
		rebuildError =
			"rebuildTopology: outgoing adjacency scan failed: " +
			outgoing.statusMessage();
	}
	THEMIS_INFO("rebuildTopology: scanned {} outgoing edge keys", out_scan_count);

	// Scan all incoming edges: graph:in:<graph_id>:<toPk>:<edgeId> -> fromPk
	// W5: Non-capturing lambda with explicit local container; db access via outer scope
	if (!rebuildError.empty()) {
		return Status::Error(rebuildError);
	}
	const auto incomingPrefix = inPrefix_();
	for (incoming.Seek(incomingPrefix);
		 incoming.Valid() && incoming.key().starts_with(incomingPrefix);
		 incoming.Next()) {
		const auto key = incoming.key();
		const auto value = incoming.value();
		std::string graphId, toPk, edgeId;
		if (!parseInKey_(key, graphId, toPk, edgeId)) {
			if (storage_mode_ == StorageMode::FreshV2) {
				rebuildError = "rebuildTopology: malformed fresh-v2 incoming key";
				break;
			}
			continue;
		}
		const auto documentKey = edgeKey_(edgeId);
		document.Seek(documentKey);
		if (!document.statusMessage().empty()) {
			rebuildError = "rebuildTopology: incoming edge document read failed: " +
				document.statusMessage();
			break;
		}
		if (document.Valid() && document.key() == documentKey) {
			try {
				const auto bytes = document.value();
				const std::vector<std::uint8_t> blob(bytes.begin(), bytes.end());
				BaseEntity edge = BaseEntity::deserialize(edgeId, blob);
				const auto storedId = edge.getFieldAsString("id");
				const auto storedFrom = edge.getFieldAsString("_from");
				const auto storedTo = edge.getFieldAsString("_to");
				if (!storedId || *storedId != edgeId || !storedFrom ||
					!storedTo || storedFrom->empty() || storedTo->empty() ||
					(storage_mode_ == StorageMode::FreshV2 &&
					 (*storedTo != toPk || *storedFrom != std::string(value)))) {
					if (storage_mode_ == StorageMode::FreshV2) {
						rebuildError =
							"rebuildTopology: incoming edge document does not match adjacency";
						break;
					}
					continue;
				}
				toPk = *storedTo;
				graphId = edge.getFieldAsString("_graph").value_or("");
			} catch (const std::exception&) {
				if (storage_mode_ == StorageMode::FreshV2) {
					rebuildError = "rebuildTopology: incoming edge document is invalid";
					break;
				}
				continue;
			}
		} else if (storage_mode_ == StorageMode::FreshV2) {
			rebuildError = "rebuildTopology: incoming edge document is missing";
			break;
		}
		if (toPk.empty()) {
			continue;
		}
		std::string fromPk(value);
		if (storage_mode_ == StorageMode::FreshV2 &&
			!incomingEdgeIds.insert(edgeId).second) {
			rebuildError = "rebuildTopology: duplicate fresh-v2 incoming edge";
			break;
		}
		// W5: Add to local container, not member; update after scan completes
		local_in_edges[toPk].push_back({edgeId, fromPk, graphId});
	}
	if (rebuildError.empty() && !incoming.statusMessage().empty()) {
		rebuildError =
			"rebuildTopology: incoming adjacency scan failed: " +
			incoming.statusMessage();
	}
	if (!rebuildError.empty()) {
		return Status::Error(rebuildError);
	}
	if (storage_mode_ == StorageMode::FreshV2 &&
		outgoingEdgeIds != incomingEdgeIds) {
		return Status::Error(
			"rebuildTopology: fresh-v2 outgoing and incoming adjacency differ");
	}

	std::lock_guard<std::shared_mutex> lock(topology_mutex_);
	outEdges_ = std::move(local_out_edges);
	inEdges_ = std::move(local_in_edges);
	topologyLoaded_.store(true, std::memory_order_release);
	return Status::OK();
}

/**
 * @brief Add Edge To Topology.
 * @param[in] edgeId Input parameter.
 * @param[in] fromPk Input parameter.
 * @param[in] toPk Input parameter.
 * @param[in] graphId Input parameter.
 * @details Calls: lock(), addEdgeToTopologyUnlocked_().
 */
void GraphIndexManager::addEdgeToTopology_(const std::string& edgeId, const std::string& fromPk, const std::string& toPk, const std::string& graphId) {
 // LOCK: Tier 1 (Global topology protection) — Phase 3 A-5
	std::lock_guard<std::shared_mutex> lock(topology_mutex_);
	addEdgeToTopologyUnlocked_(edgeId, fromPk, toPk, graphId);
}

/**
 * @brief Remove Edge From Topology.
 * @param[in] edgeId Input parameter.
 * @param[in] fromPk Input parameter.
 * @param[in] toPk Input parameter.
 * @param[in] graphId Input parameter.
 * @details Calls: lock(), removeEdgeFromTopologyUnlocked_().
 */
void GraphIndexManager::removeEdgeFromTopology_(const std::string& edgeId, const std::string& fromPk, const std::string& toPk, const std::string& graphId) {
 // LOCK: Tier 1 (Global topology protection) — Phase 3 A-5
	std::lock_guard<std::shared_mutex> lock(topology_mutex_);
	removeEdgeFromTopologyUnlocked_(edgeId, fromPk, toPk, graphId);
}

/**
 * @brief Add Edge To Topology Unlocked.
 * @param[in] edgeId Input parameter.
 * @param[in] fromPk Input parameter.
 * @param[in] toPk Input parameter.
 * @param[in] graphId Input parameter.
 * @details Calls: push_back().
 */
void GraphIndexManager::addEdgeToTopologyUnlocked_(const std::string& edgeId, const std::string& fromPk, const std::string& toPk, const std::string& graphId) {
	outEdges_[fromPk].push_back({edgeId, toPk, graphId});
	inEdges_[toPk].push_back({edgeId, fromPk, graphId});
}

/**
 * @brief Remove Edge From Topology Unlocked.
 * @param[in] edgeId Input parameter.
 * @param[in] fromPk Input parameter.
 * @param[in] toPk Input parameter.
 * @param[in] graphId Input parameter.
 * @details Calls: find(), end(), erase(), std::remove_if(), begin(), empty().
 */
void GraphIndexManager::removeEdgeFromTopologyUnlocked_(const std::string& edgeId, const std::string& fromPk, const std::string& toPk, const std::string& graphId) {
	// Remove from outEdges_
	auto outIt = outEdges_.find(fromPk);
	if (outIt != outEdges_.end()) {
		auto& vec = outIt->second;
		vec.erase(std::remove_if(vec.begin(), vec.end(),
			[&edgeId](const AdjacencyInfo& info) { return info.edgeId == edgeId; }),
			vec.end());
		if (vec.empty()) {
		  outEdges_.erase(outIt);
		}
	}

	// Remove from inEdges_
	auto inIt = inEdges_.find(toPk);
	if (inIt != inEdges_.end()) {
		auto& vec = inIt->second;
		vec.erase(std::remove_if(vec.begin(), vec.end(),
			[&edgeId](const AdjacencyInfo& info) { return info.edgeId == edgeId; }),
			vec.end());
		if (vec.empty()) {
		  inEdges_.erase(inIt);
		}
	}
}

size_t GraphIndexManager::getTopologyNodeCount() const {
	/**
	 * @brief LOCK: Tier 1 (Global topology protection, read-only) — Phase 3 A-5
	 * @param[in] topology_mutex_ Input parameter.
	 * @return Return value.
	 */
	std::shared_lock<std::shared_mutex> lock(topology_mutex_);
	std::unordered_set<std::string> nodes = {};

	for (const auto& [node, _] : outEdges_) {
	  nodes.insert(node);
	}
	for (const auto& [node, _] : inEdges_) {
	  nodes.insert(node);
	}
	return nodes.size();
}

std::pair<GraphIndexManager::Status, std::vector<std::string>>
GraphIndexManager::allVertices() const {
	{
		/**
		 * @brief LOCK: Tier 1 (Global topology protection, read-only) — Phase 3 A-5
		 * @param[in] topology_mutex_ Input parameter.
		 * @return Return value.
		 */
		std::shared_lock<std::shared_mutex> lock(topology_mutex_);
		if (topologyLoaded_.load(std::memory_order_acquire)) {
			// Fast path: in-memory topology is populated.
			std::unordered_set<std::string> seen = {};

			for (const auto& [v, _] : outEdges_) {
			  seen.insert(v);
			}
			for (const auto& [v, _] : inEdges_) {
			  seen.insert(v);
			}
			return {Status::OK(), std::vector<std::string>(seen.begin(), seen.end())};
		}
	}
	// Slow path: topology not yet in memory – enumerate vertices directly from
	// RocksDB by scanning the outdex and index key prefixes.
	std::unordered_set<std::string> seen;
	db_.scanPrefix(outPrefix_(), [&seen](std::string_view key, std::string_view /*val*/) {
		std::string graphId, fromPk, edgeId;
		if (!parseOutKey_(key, graphId, fromPk, edgeId)) {
			return true;
		}
		if (!fromPk.empty()) {
			seen.insert(fromPk);
		}
		return true;
	});
	db_.scanPrefix(inPrefix_(), [&seen](std::string_view key, std::string_view /*val*/) {
		std::string graphId, toPk, edgeId;
		if (!parseInKey_(key, graphId, toPk, edgeId)) {
			return true;
		}
		if (!toPk.empty()) {
			seen.insert(toPk);
		}
		return true;
	});
	return {Status::OK(), std::vector<std::string>(seen.begin(), seen.end())};
}

size_t GraphIndexManager::getTopologyEdgeCount() const {
	/**
	 * @brief LOCK: Tier 1 (Global topology protection, read-only) — Phase 3 A-5
	 * @param[in] topology_mutex_ Input parameter.
	 * @return Return value.
	 */
	std::shared_lock<std::shared_mutex> lock(topology_mutex_);
	size_t total = 0;
	for (const auto& [_, edges] : outEdges_) {
		total += edges.size();
	}
	return total;
}

std::vector<std::string> GraphIndexManager::getAllVertices() const {
	{
		/**
		 * @brief Lock.
		 * @param[in] topology_mutex_ Input parameter.
		 * @return Return value.
		 */
		std::shared_lock<std::shared_mutex> lock(topology_mutex_);
		if (topologyLoaded_.load(std::memory_order_acquire)) {
			std::unordered_set<std::string> nodes = {};
			for (const auto& [node, _] : outEdges_) {
			  nodes.insert(node);
			}
			for (const auto& [node, _] : inEdges_) {
			  nodes.insert(node);
			}
			return {nodes.begin(), nodes.end()};
		}
	}

	// Topology can be unloaded or stale even though the keys are still present in
	// RocksDB. Fall back to the persisted adjacency index instead of returning an
	// empty vertex set and incorrectly reporting the start node as missing.
	std::unordered_set<std::string> seen;
	db_.scanPrefix(outPrefix_(), [&seen](std::string_view key, std::string_view /*val*/) {
		std::string graphId, fromPk, edgeId;
		if (!parseOutKey_(key, graphId, fromPk, edgeId)) {
			return true;
		}
		if (!fromPk.empty()) {
			seen.insert(fromPk);
		}
		return true;
	});
	db_.scanPrefix(inPrefix_(), [&seen](std::string_view key, std::string_view /*val*/) {
		std::string graphId, toPk, edgeId;
		if (!parseInKey_(key, graphId, toPk, edgeId)) {
			return true;
		}
		if (!toPk.empty()) {
			seen.insert(toPk);
		}
		return true;
	});
	return {seen.begin(), seen.end()};
}

// ────────────────────────────────────────────────────────────────────────────
// Shortest-Path-Algorithmen
// ────────────────────────────────────────────────────────────────────────────

double GraphIndexManager::getEdgeWeight_(std::string_view graphId, std::string_view edgeId) const {
	auto blob = readEdgeDocument(edgeId);
	if (!blob.has_value() && storage_mode_ == StorageMode::Legacy && !graphId.empty()) {
		blob = checkedGraphRead(
			db_, std::string("edge:") + std::string(graphId) + ":" +
				 std::string(edgeId));
	}
	if (!blob.has_value()) return 1.0;

	BaseEntity edge = BaseEntity::deserialize(std::string(edgeId), *blob);
	// Prefer numeric representation
	if (auto weightOpt = edge.getFieldAsDouble("_weight"); weightOpt) {
	  return *weightOpt;
	}

	// If stored as string it might be either a plain number or an encrypted blob
	if (auto wstrOpt = edge.getFieldAsString("_weight"); wstrOpt) {
		const std::string& wstr = *wstrOpt;
		// Try to detect encrypted blob and decrypt when possible
		try {
			auto eb = EncryptedBlob::fromBase64(wstr);
			if (field_encryption_) {
				std::string dec = field_encryption_->decryptToString(eb);
				try {
					return std::stod(dec);
				} catch (const std::exception& e) {
					THEMIS_DEBUG("getEdgeWeight_: decrypted _weight is not numeric for edge {}: {}", edgeId, e.what());
					// fallthrough
				} catch (...) {
					THEMIS_DEBUG("getEdgeWeight_: decrypted _weight parse failed for edge {} with unknown error", edgeId);
					// fallthrough
				}
			}
		} catch (const std::exception& e) {
			THEMIS_DEBUG("getEdgeWeight_: _weight is not encrypted/base64 for edge {}: {}", edgeId, e.what());
			// not an encrypted blob
		} catch (...) {
			THEMIS_DEBUG("getEdgeWeight_: _weight decode failed for edge {} with unknown error", edgeId);
			// not an encrypted blob
		}

		// Fallback: attempt to parse as number
		try {
			return std::stod(wstr);
		} catch (const std::exception& e) {
			THEMIS_DEBUG("getEdgeWeight_: _weight is not numeric for edge {}: {}", edgeId, e.what());
			return 1.0;
		} catch (...) {
			THEMIS_DEBUG("getEdgeWeight_: _weight parse failed for edge {} with unknown error", edgeId);
			return 1.0;
		}
	}

	return 1.0;
}

// Public method for retrieving edge weight with custom attribute
double GraphIndexManager::getEdgeWeight(std::string_view graphId, std::string_view edgeId, 
                                       std::string_view weightAttribute) const {
	auto blob = readEdgeDocument(edgeId);
	if (!blob.has_value() && storage_mode_ == StorageMode::Legacy && !graphId.empty()) {
		blob = checkedGraphRead(
			db_, std::string("edge:") + std::string(graphId) + ":" +
				 std::string(edgeId));
	}
	if (!blob.has_value()) return 1.0;

	BaseEntity edge = BaseEntity::deserialize(std::string(edgeId), *blob);
	std::string attrName = std::string(weightAttribute);
	
	// Prefer numeric representation
	if (auto weightOpt = edge.getFieldAsDouble(attrName); weightOpt) {
	  return *weightOpt;
	}

	// If stored as string it might be either a plain number or an encrypted blob
	if (auto wstrOpt = edge.getFieldAsString(attrName); wstrOpt) {
		const std::string& wstr = *wstrOpt;
		// Try to detect encrypted blob and decrypt when possible
		try {
			auto eb = EncryptedBlob::fromBase64(wstr);
			if (field_encryption_) {
				std::string dec = field_encryption_->decryptToString(eb);
				try {
					return std::stod(dec);
				} catch (const std::exception& e) {
					THEMIS_DEBUG("getEdgeWeight: decrypted {} is not numeric for edge {}: {}", attrName, edgeId, e.what());
					// fallthrough
				} catch (...) {
					THEMIS_DEBUG("getEdgeWeight: decrypted {} parse failed for edge {} with unknown error", attrName, edgeId);
					// fallthrough
				}
			}
		} catch (const std::exception& e) {
			THEMIS_DEBUG("getEdgeWeight: {} is not encrypted/base64 for edge {}: {}", attrName, edgeId, e.what());
			// not an encrypted blob
		} catch (...) {
			THEMIS_DEBUG("getEdgeWeight: {} decode failed for edge {} with unknown error", attrName, edgeId);
			// not an encrypted blob
		}

		// Fallback: attempt to parse as number
		try {
			return std::stod(wstr);
		} catch (const std::exception& e) {
			THEMIS_DEBUG("getEdgeWeight: {} is not numeric for edge {}: {}", attrName, edgeId, e.what());
			return 1.0;
		} catch (...) {
			THEMIS_DEBUG("getEdgeWeight: {} parse failed for edge {} with unknown error", attrName, edgeId);
			return 1.0;
		}
	}

	return 1.0;
}

std::optional<std::string> GraphIndexManager::getEdgeField(
	std::string_view edgeId, std::string_view fieldName) const {
	// Try both storage formats: "edge:<edgeId>" and, for in-memory topology keys,
	// iterate over all known graphIds.  Prefer the format without graphId for
	// simplicity (matches the common single-graph use-case).
	auto blob = readEdgeDocument(edgeId);
	if (!blob.has_value() && storage_mode_ == StorageMode::Legacy) {
		/**
		 * @brief Try the topology keys in the in-memory edge map to find a graphId LOCK: Tier 1 (Global topology protection, read-only) — Phase 3 A-5
		 * @param[in] topology_mutex_ Input parameter.
		 * @return Return value.
		 */
		std::shared_lock<std::shared_mutex> lk(topology_mutex_);
		for (const auto& [from, adj_list] : outEdges_) {
			for (const auto& adj : adj_list) {
				if (adj.edgeId == edgeId && !adj.graphId.empty()) {
					const std::string edgeKeyWithGid =
						std::string("edge:") + adj.graphId + ":" + std::string(edgeId);
					blob = checkedGraphRead(db_, edgeKeyWithGid);
					if (blob.has_value()) {
					  break;
					}
				}
			}
			if (blob.has_value()) {
			  break;
			}
		}
	}
	if (!blob.has_value()) {
	  return std::nullopt;
	}

	BaseEntity edge = BaseEntity::deserialize(std::string(edgeId), *blob);
	return edge.getFieldAsString(fieldName);
}

std::optional<std::string> GraphIndexManager::getNodeField(
	std::string_view vertexId, std::string_view fieldName) const {
	const std::string nodeKey = nodeKey_(vertexId);
	auto blob = checkedGraphRead(db_, nodeKey);
	if (!blob.has_value()) {
	  return std::nullopt;
	}
	BaseEntity vertex = BaseEntity::deserialize(std::string(vertexId), *blob);
	return vertex.getFieldAsString(fieldName);
}

GraphIndexManager::NodePropertiesResult GraphIndexManager::getNodeProperties(
    std::string_view vertexId) const {
    if (vertexId.empty() || vertexId.size() > 1024 ||
        (storage_mode_ == StorageMode::Legacy &&
         vertexId.find(':') != std::string_view::npos) ||
        hasGraphIdControlCharacter(vertexId)) {
        return {NodePropertiesStatus::InvalidInput, {}};
    }

    const std::string nodeKey = nodeKey_(vertexId);
    const auto read = db_.get(nodeKey);
    if (!read) {
        return {(read.error().code() == errors::ErrorCode::ERR_STORAGE_NOT_OPEN ||
                 read.error().code() == errors::ErrorCode::ERR_INDEX_NOT_INITIALIZED)
                    ? NodePropertiesStatus::DatabaseUnavailable
                    : NodePropertiesStatus::StorageError,
                {}};
    }
    if (!read.value()) {
        return {NodePropertiesStatus::NotFound, {}};
    }

    try {
        BaseEntity entity = BaseEntity::deserialize(
            vertexId, *read.value());
        if (!entity.isParseSuccessful()) {
            return {NodePropertiesStatus::DeserializationError, {}};
        }
        return {NodePropertiesStatus::Found, std::move(entity)};
    } catch (const std::exception&) {
        return {NodePropertiesStatus::DeserializationError, {}};
    } catch (...) {
        return {NodePropertiesStatus::DeserializationError, {}};
    }
}

std::string GraphIndexManager::getEdgeType_(std::string_view graphId, std::string_view edgeId) const {
	auto blob = readEdgeDocument(edgeId);
	if (!blob.has_value() && storage_mode_ == StorageMode::Legacy && !graphId.empty()) {
		blob = checkedGraphRead(
			db_, std::string("edge:") + std::string(graphId) + ":" +
				 std::string(edgeId));
	}
	if (!blob.has_value()) return "";

	BaseEntity edge = BaseEntity::deserialize(std::string(edgeId), *blob);
	if (auto typeOpt = edge.getFieldAsString("_type"); typeOpt) {
		const std::string& t = *typeOpt;
		// Try decrypting if it's an encrypted blob
		try {
			auto eb = EncryptedBlob::fromBase64(t);
			if (field_encryption_) {
				return field_encryption_->decryptToString(eb);
			}
		} catch (const std::exception& e) {
			THEMIS_DEBUG("getEdgeType_: _type decode/decrypt failed for edge {}: {}", edgeId, e.what());
			// not an encrypted blob
		} catch (...) {
			THEMIS_DEBUG("getEdgeType_: _type decode/decrypt failed for edge {} with unknown error", edgeId);
			// not an encrypted blob
		}
		return t;
	}
	return std::string();
}

/**
 * @brief Parse Out Key.
 * @param[in] key Input parameter.
 * @param[in,out] graphId Input/output parameter.
 * @param[in,out] fromPk Input/output parameter.
 * @param[in,out] edgeId Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: rfind(), s(), substr(), find(), clear().
 */
bool GraphIndexManager::parseOutKey_(std::string_view key, std::string& graphId, std::string& fromPk, std::string& edgeId) {
	const auto decoded = index::detail::decodeGraphKey(key);
	if (decoded) {
		if (decoded->family != index::detail::GraphKeyFamily::index ||
			decoded->kind != index::detail::GraphKeyKind::out ||
			decoded->components.size() != 2) {
			return false;
		}
		graphId.clear();
		fromPk = decoded->components[0];
		edgeId = decoded->components[1];
		return true;
	}
	// Expect: graph:out:<graph_id>:<fromPk>:<edgeId>
	if (key.rfind("graph:out:", 0) != 0) {
	  return false;
	}
	std::string s(key.substr(10)); // after prefix
	size_t first = s.find(':');
	if (first == std::string::npos) {
	  return false;
	}
	size_t last = s.rfind(':');
	// Support two formats:
	// - graph:out:<graphId>:<fromPk>:<edgeId>
	// - graph:out:<fromPk>:<edgeId>  (legacy)
	if (last == first) {
		// LEGACY PATH (requires human approval — INDEX-AUD-GI-03): pre-v2.0 key format (graph:out)
		// Reason: same as above — old keys lack graphId segment.
		// Activation: out-key parsing when last==first.
		// Primary Delta: parses graph:out:<fromPk>:<edgeId> instead of graph:out:<graphId>:<fromPk>:<edgeId>.
		// Approved By: makr-code — human approval for bounded legacy migration (INDEX-AUD-GI-03)
		// Removal Target: v2.6.0
		graphId.clear();
		fromPk = s.substr(0, first);
		edgeId = s.substr(first + 1);
		return true;
	}
	graphId = s.substr(0, first);
	fromPk = s.substr(first + 1, last - first - 1);
	edgeId = s.substr(last + 1);
	return true;
}

/**
 * @brief Parse In Key.
 * @param[in] key Input parameter.
 * @param[in,out] graphId Input/output parameter.
 * @param[in,out] toPk Input/output parameter.
 * @param[in,out] edgeId Input/output parameter.
 * @return True when the operation succeeds.
 * @details Calls: rfind(), s(), substr(), find(), clear().
 */
bool GraphIndexManager::parseInKey_(std::string_view key, std::string& graphId, std::string& toPk, std::string& edgeId) {
	const auto decoded = index::detail::decodeGraphKey(key);
	if (decoded) {
		if (decoded->family != index::detail::GraphKeyFamily::index ||
			decoded->kind != index::detail::GraphKeyKind::in ||
			decoded->components.size() != 2) {
			return false;
		}
		graphId.clear();
		toPk = decoded->components[0];
		edgeId = decoded->components[1];
		return true;
	}
	// Expect: graph:in:<graph_id>:<toPk>:<edgeId>
	if (key.rfind("graph:in:", 0) != 0) {
	  return false;
	}
	std::string s(key.substr(9)); // after prefix
	size_t first = s.find(':');
	if (first == std::string::npos) {
	  return false;
	}
	size_t last = s.rfind(':');
	// LEGACY PATH (requires human approval — INDEX-AUD-GI-03): Support two formats
	// Reason: RocksDB in-keys written before v2.0 lack graphId segment; must support both.
	// Activation: in-key parsing when last==first (no graphId separator).
	// Primary Delta: v2.0+ in-keys include graphId; pre-v2.0 do not.
	// Approved By: makr-code — human approval for bounded legacy migration (INDEX-AUD-GI-03)
	// Removal Target: v2.6.0 (after full migration to v2.0+ key schema)
	if (last == first) {
		graphId.clear();
		toPk = s.substr(0, first);
		edgeId = s.substr(first + 1);
		return true;
	}
	graphId = s.substr(0, first);
	toPk = s.substr(first + 1, last - first - 1);
	edgeId = s.substr(last + 1);
	return true;
}

std::pair<GraphIndexManager::Status, GraphIndexManager::PathResult>
GraphIndexManager::dijkstra(std::string_view startPk, std::string_view targetPk) const {
	if (!db_.isOpen()) return {Status::Error("dijkstra: Datenbank ist nicht geöffnet"), {}};
	if (startPk.empty() || targetPk.empty()) {
		return {Status::Error("dijkstra: Start und Ziel dürfen nicht leer sein"), {}};
	}

	/**
	 * @brief Start.
	 * @param[in] startPk Input parameter.
	 * @return Return value.
	 */
	std::string start(startPk);
	/**
	 * @brief Target.
	 * @param[in] targetPk Input parameter.
	 * @return Return value.
	 */
	std::string target(targetPk);

	// Priority Queue: (cost, node)
	using QueueItem = std::pair<double, std::string>;
	auto cmp = [](const QueueItem& a, const QueueItem& b) { return a.first > b.first; };
	std::priority_queue<QueueItem, std::vector<QueueItem>, decltype(cmp)> pq(cmp);

	std::unordered_map<std::string, double> dist;
	std::unordered_map<std::string, std::string> prev;
	std::unordered_set<std::string> visited;

	dist[start] = 0.0;
	pq.emplace(0.0, start);

	while (!pq.empty()) {
		auto [cost, node] = pq.top();
		pq.pop();

		if (visited.count(node)) {
		  continue;
		}
		visited.insert(node);

		// Ziel erreicht?
		if (node == target) {
		  break;
		}

		// Nachbarn holen (In-Memory falls verfügbar)
		std::vector<std::string> neighbors = {};

		if (topologyLoaded_.load(std::memory_order_acquire)) {
			/**
			 * @brief LOCK: Tier 1 (Global topology protection, read-only) — Phase 3 A-5
			 * @param[in] topology_mutex_ Input parameter.
			 * @return Return value.
			 */
			std::shared_lock<std::shared_mutex> lock(topology_mutex_);
			auto it = outEdges_.find(node);
			if (it != outEdges_.end()) {
				for (const auto& adj : it->second) {
					// Non-typed Dijkstra: traverse all graphs
					neighbors.push_back(adj.targetPk);
					// Edge-Weight ermitteln
					double weight = getEdgeWeight_(adj.graphId, adj.edgeId);
					double newCost = dist[node] + weight;
					
					if (!dist.count(adj.targetPk) || newCost < dist[adj.targetPk]) {
						dist[adj.targetPk] = newCost;
						prev[adj.targetPk] = node;
						pq.emplace(newCost, adj.targetPk);
					}
				}
			}
		} else {
			// Fallback: RocksDB scan (all graphs)
			const std::string prefix = outPrefix_();
			db_.scanPrefix(prefix, [&](std::string_view key, std::string_view val) {
				std::string graphId, fromPk, edgeId;
				if (!parseOutKey_(key, graphId, fromPk, edgeId) ||
					fromPk != node) {
				  return true;
				}

				/**
				 * @brief Neighbor.
				 * @param[in] val Input parameter.
				 * @return Return value.
				 */
				std::string neighbor(val);
				double weight = getEdgeWeight_(graphId, edgeId);
				double newCost = dist[node] + weight;

				if (!dist.count(neighbor) || newCost < dist[neighbor]) {
					dist[neighbor] = newCost;
					prev[neighbor] = node;
					pq.emplace(newCost, neighbor);
				}
				return true;
			});
		}
	}

	// Pfad rekonstruieren
	if (!prev.count(target) && target != start) {
		return {Status::Error("dijkstra: Kein Pfad gefunden"), {}};
	}

	PathResult result;
	result.totalCost = dist[target];
	
	std::vector<std::string> path;
	std::string current = target;
	while (current != start) {
		path.push_back(current);
		auto it = prev.find(current);
		if (it == prev.end()) {
		  break;
		}
		current = it->second;
	}
	path.push_back(start);
	std::reverse(path.begin(), path.end());
	result.path = std::move(path);

	return {Status::OK(), std::move(result)};
}

// Dijkstra with edge type filtering and graph scope (server-side)
std::pair<GraphIndexManager::Status, GraphIndexManager::PathResult>
GraphIndexManager::dijkstra(std::string_view startPk, std::string_view targetPk, std::string_view edge_type, std::string_view graph_id) const {
	if (!db_.isOpen()) return {Status::Error("dijkstra: Datenbank ist nicht geöffnet"), {}};
	if (startPk.empty() || targetPk.empty()) {
		return {Status::Error("dijkstra: Start und Ziel dürfen nicht leer sein"), {}};
	}

	/**
	 * @brief Start.
	 * @param[in] startPk Input parameter.
	 * @return Return value.
	 */
	std::string start(startPk);
	/**
	 * @brief Target.
	 * @param[in] targetPk Input parameter.
	 * @return Return value.
	 */
	std::string target(targetPk);
	/**
	 * @brief Type Filter.
	 * @param[in] edge_type Input parameter.
	 * @return Return value.
	 */
	std::string typeFilter(edge_type);
	/**
	 * @brief Graph Filter.
	 * @param[in] graph_id Identifier of the graph.
	 * @return Return value.
	 */
	std::string graphFilter(graph_id);

	// Priority Queue: (cost, node)
	using QueueItem = std::pair<double, std::string>;
	auto cmp = [](const QueueItem& a, const QueueItem& b) { return a.first > b.first; };
	std::priority_queue<QueueItem, std::vector<QueueItem>, decltype(cmp)> pq(cmp);

	std::unordered_map<std::string, double> dist;
	std::unordered_map<std::string, std::string> prev;
	std::unordered_set<std::string> visited;

	dist[start] = 0.0;
	pq.emplace(0.0, start);

	while (!pq.empty()) {
		auto [cost, node] = pq.top();
		pq.pop();

		if (visited.count(node)) {
		  continue;
		}
		visited.insert(node);

		// Ziel erreicht?
		if (node == target) {
		  break;
		}

		// Nachbarn holen (In-Memory falls verfügbar)
		if (topologyLoaded_.load(std::memory_order_acquire)) {
			/**
			 * @brief LOCK: Tier 1 (Global topology protection, read-only) — Phase 3 A-5
			 * @param[in] topology_mutex_ Input parameter.
			 * @return Return value.
			 */
			std::shared_lock<std::shared_mutex> lock(topology_mutex_);
			auto it = outEdges_.find(node);
			if (it != outEdges_.end()) {
				for (const auto& adj : it->second) {
					// Filter by graph and edge type
					if (!graphFilter.empty() && adj.graphId != graphFilter) {
					  continue;
					}
					std::string edgeType = getEdgeType_(adj.graphId, adj.edgeId);
					if (!typeFilter.empty() && edgeType != typeFilter) {
						continue; // Skip edges with different type
					}

					// Edge-Weight ermitteln
					double weight = getEdgeWeight_(adj.graphId, adj.edgeId);
					double newCost = dist[node] + weight;
					
					if (!dist.count(adj.targetPk) || newCost < dist[adj.targetPk]) {
						dist[adj.targetPk] = newCost;
						prev[adj.targetPk] = node;
						pq.emplace(newCost, adj.targetPk);
					}
				}
			}
		} else {
			// Fallback: RocksDB scan
			if (graphFilter.empty()) {
				return {Status::Error("dijkstra: graph_id required for scan without topology"), {}};
			}
			const std::string prefix = storage_mode_ == StorageMode::FreshV2
				? outPrefix_(node)
				: "graph:out:" + graphFilter + ":" + node + ":";
			db_.scanPrefix(prefix, [&](std::string_view key, std::string_view val) {
				std::string gid, from, edgeId;
				if (!parseOutKey_(key, gid, from, edgeId)) {
				  return true;
				}

				if (storage_mode_ == StorageMode::FreshV2) {
					const auto graph = getEdgeField(edgeId, "_graph");
					if (!graph || *graph != graphFilter) return true;
					gid = *graph;
				}
				// Filter by edge type
				std::string edgeType = getEdgeType_(gid, edgeId);
				if (!typeFilter.empty() && edgeType != typeFilter) {
					return true; // Skip edges with different type
				}

				/**
				 * @brief Neighbor.
				 * @param[in] val Input parameter.
				 * @return Return value.
				 */
				std::string neighbor(val);
				double weight = getEdgeWeight_(gid, edgeId);
				double newCost = dist[node] + weight;
				
				if (!dist.count(neighbor) || newCost < dist[neighbor]) {
					dist[neighbor] = newCost;
					prev[neighbor] = node;
					pq.emplace(newCost, neighbor);
				}
				return true;
			});
		}
	}

	// Pfad rekonstruieren
	if (!prev.count(target) && target != start) {
		return {Status::Error("dijkstra: Kein Pfad gefunden"), {}};
	}

	PathResult result;
	result.totalCost = dist[target];
	
	std::vector<std::string> path;
	std::string current = target;
	while (current != start) {
		path.push_back(current);
		auto it = prev.find(current);
		if (it == prev.end()) {
		  break;
		}
		current = it->second;
	}
	path.push_back(start);
	std::reverse(path.begin(), path.end());
	result.path = std::move(path);

	return {Status::OK(), std::move(result)};
}

std::pair<GraphIndexManager::Status, GraphIndexManager::PathResult>
GraphIndexManager::aStar(std::string_view startPk, std::string_view targetPk, HeuristicFunc heuristic) const {
	if (!db_.isOpen()) return {Status::Error("aStar: Datenbank ist nicht geöffnet"), {}};
	if (startPk.empty() || targetPk.empty()) {
		return {Status::Error("aStar: Start und Ziel dürfen nicht leer sein"), {}};
	}

	/**
	 * @brief Start.
	 * @param[in] startPk Input parameter.
	 * @return Return value.
	 */
	std::string start(startPk);
	/**
	 * @brief Target.
	 * @param[in] targetPk Input parameter.
	 * @return Return value.
	 */
	std::string target(targetPk);

	// Wenn keine Heuristik angegeben, verwende konstante 0 (= Dijkstra)
	auto h = heuristic ? heuristic : [](const std::string&) { return 0.0; };

	// Priority Queue: (f_score, node) wobei f = g + h
	using QueueItem = std::pair<double, std::string>;
	auto cmp = [](const QueueItem& a, const QueueItem& b) { return a.first > b.first; };
	std::priority_queue<QueueItem, std::vector<QueueItem>, decltype(cmp)> pq(cmp);

	std::unordered_map<std::string, double> g_score; // Tatsächliche Kosten vom Start
	std::unordered_map<std::string, double> f_score; // g + h (geschätzte Gesamtkosten)
	std::unordered_map<std::string, std::string> prev;
	std::unordered_set<std::string> visited;

	g_score[start] = 0.0;
	f_score[start] = h(start);
	pq.emplace(f_score[start], start);

	while (!pq.empty()) {
		auto [_, node] = pq.top();
		pq.pop();

		if (visited.count(node)) {
		  continue;
		}
		visited.insert(node);

		// Ziel erreicht?
		if (node == target) {
		  break;
		}

		// Nachbarn holen
		if (topologyLoaded_.load(std::memory_order_acquire)) {
			/**
			 * @brief LOCK: Tier 1 (Global topology protection, read-only) — Phase 3 A-5
			 * @param[in] topology_mutex_ Input parameter.
			 * @return Return value.
			 */
			std::shared_lock<std::shared_mutex> lock(topology_mutex_);
			auto it = outEdges_.find(node);
			if (it != outEdges_.end()) {
				for (const auto& adj : it->second) {
					// Non-typed A*: traverse all graphs
					if (visited.count(adj.targetPk)) {
					  continue;
					}

					double weight = getEdgeWeight_(adj.graphId, adj.edgeId);
					double tentative_g = g_score[node] + weight;

					if (!g_score.count(adj.targetPk) || tentative_g < g_score[adj.targetPk]) {
						prev[adj.targetPk] = node;
						g_score[adj.targetPk] = tentative_g;
						f_score[adj.targetPk] = tentative_g + h(adj.targetPk);
						pq.emplace(f_score[adj.targetPk], adj.targetPk);
					}
				}
			}
		} else {
			// Fallback: RocksDB scan (all graphs)
			const std::string prefix = outPrefix_();
			db_.scanPrefix(prefix, [&](std::string_view key, std::string_view val) {
				// Parse key to check if it belongs to this node
				std::string graphId, fromPk, edgeId;
				if (!parseOutKey_(key, graphId, fromPk, edgeId)) {
				  return true;
				}
				if (fromPk != node) {
				  return true;
				}
				
				/**
				 * @brief Neighbor.
				 * @param[in] val Input parameter.
				 * @return Return value.
				 */
				std::string neighbor(val);
				if (visited.count(neighbor)) {
				  return true;
				}

				double weight = getEdgeWeight_(graphId, edgeId);
				double tentative_g = g_score[node] + weight;

				if (!g_score.count(neighbor) || tentative_g < g_score[neighbor]) {
					prev[neighbor] = node;
					g_score[neighbor] = tentative_g;
					f_score[neighbor] = tentative_g + h(neighbor);
					pq.emplace(f_score[neighbor], neighbor);
				}
				return true;
			});
		}
	}

	// Pfad rekonstruieren
	if (!prev.count(target) && target != start) {
		return {Status::Error("aStar: Kein Pfad gefunden"), {}};
	}

	PathResult result;
	result.totalCost = g_score[target];
	
	std::vector<std::string> path;
	std::string current = target;
	while (current != start) {
		path.push_back(current);
		auto it = prev.find(current);
		if (it == prev.end()) {
		  break;
		}
		current = it->second;
	}
	path.push_back(start);
	std::reverse(path.begin(), path.end());
	result.path = std::move(path);

	return {Status::OK(), std::move(result)};
}

// ============================================================================
// MVCC Transaction Variants
// ============================================================================

/**
 * @brief Add Edge.
 * @param[in] edge Input parameter.
 * @param[in,out] txn Input/output parameter.
 * @return Return value.
 * @details Calls: isActive(), Status::Error(), getFieldAsString(), empty(), THEMIS_ERROR(), nlohmann::json::parse(), is_array(), is_string().
 */
GraphIndexManager::Status GraphIndexManager::addEdge(const BaseEntity& edge, RocksDBWrapper::TransactionWrapper& txn) {
	EdgeMutationResult outcome;
	return addEdge(edge, txn, outcome);
}

GraphIndexManager::Status GraphIndexManager::addEdge(
	const BaseEntity& edge,
	RocksDBWrapper::TransactionWrapper& txn,
	EdgeMutationResult& outcome) {
	outcome = {};
	if (!txn.isActive()) {
	  return Status::Error("addEdge(mvcc): Transaction ist nicht aktiv");
	}
	
	auto eidOpt = edge.getFieldAsString("id");
	auto fromOpt = edge.getFieldAsString("_from");
	auto toOpt = edge.getFieldAsString("_to");
	if (!eidOpt || !fromOpt || !toOpt) {
	  return Status::Error("addEdge(mvcc): Felder 'id', '_from', '_to' fehlen");
	}
	
	// QW-45 Guard: Fail-closed validation for empty _from/_to fields
	if (fromOpt->empty()) {
		THEMIS_ERROR("QW-45 Guard: Edge rejected in Transaction - _from field is empty (fail-closed)");
		return Status::Error("addEdge(txn): QW-45 Guard - _from node ID cannot be empty");
	}
	if (toOpt->empty()) {
		THEMIS_ERROR("QW-45 Guard: Edge rejected in Transaction - _to field is empty (fail-closed)");
		return Status::Error("addEdge(txn): QW-45 Guard - _to node ID cannot be empty");
	}
	if (eidOpt->empty()) {
		THEMIS_ERROR("QW-45 Guard: Edge rejected in Transaction - id field is empty (fail-closed)");
		return Status::Error("addEdge(txn): QW-45 Guard - edge ID cannot be empty");
	}
	if (storage_mode_ == StorageMode::Legacy &&
		(eidOpt->find(':') != std::string::npos ||
		 fromOpt->find(':') != std::string::npos ||
		 toOpt->find(':') != std::string::npos)) {
		return Status::Error("addEdge(txn): ambiguous legacy graph key component");
	}
	if (storage_mode_ == StorageMode::FreshV2 &&
		(eidOpt->size() > 1024 || fromOpt->size() > 1024 || toOpt->size() > 1024 ||
		 hasGraphIdControlCharacter(*eidOpt) ||
		 hasGraphIdControlCharacter(*fromOpt) ||
		 hasGraphIdControlCharacter(*toOpt))) {
		return Status::Error("addEdge(txn): fresh-v2 graph components are invalid");
	}
	if (edge.hasField("_sensitive")) {
		return Status::Error(
			"addEdge(txn): legacy _sensitive selector is unsupported; "
			"use encrypt_fields");
	}
	if (!txn.acquireGraphWriteCapability()) {
		return Status::Error(
			"addEdge(txn): could not acquire graph transaction capability");
	}
	std::optional<ExistingGraphEdgeIdentity> existing;
	std::string identityError;
	if (!readExistingGraphEdgeIdentity(
			txn, storage_mode_, *eidOpt, existing, identityError)) {
		return Status::Error("addEdge(txn): refusing to overwrite " + identityError);
	}
	outcome.edgeId = *eidOpt;
	if (existing) {
		outcome.previousFrom = existing->from;
		outcome.previousTo = existing->to;
		outcome.previousGraphId = existing->graphId;
	}
	
	const std::string& eid = *eidOpt; 
	const std::string& from = *fromOpt; 
	const std::string& to = *toOpt;
	
	// If FieldEncryption is configured, optionally encrypt fields listed in
	// `encrypt_fields` (preferred) or fall back to legacy `_sensitive` boolean.
	BaseEntity stored = edge; // mutable copy
	try {
		if (field_encryption_) {
			std::vector<std::string> encryptList;

			// Preferred: encrypt_fields as JSON-string or comma-separated list
			auto encOpt = edge.getFieldAsString("encrypt_fields");
			if (encOpt) {
				try {
					auto j = nlohmann::json::parse(*encOpt);
					if (j.is_array()) {
						for (const auto& v : j) {
						  if (v.is_string()) encryptList.push_back(v.get<std::string>());
						}
					}
				} catch (const std::exception& e) {
					THEMIS_DEBUG("addEdge(mvcc): failed to parse encrypt_fields JSON, using CSV fallback: {}", e.what());
				} catch (...) {
					THEMIS_DEBUG("addEdge(mvcc): failed to parse encrypt_fields JSON with unknown error, using CSV fallback");
					// Fallback: comma-separated
					std::string s = *encOpt;
					size_t start = 0;
					while (start < s.size()) {
						auto pos = s.find(',', start);
						std::string part = (pos == std::string::npos) ? s.substr(start) : s.substr(start, pos - start);
						// trim
						auto l = part.find_first_not_of(" \t\n\r");
						auto r = part.find_last_not_of(" \t\n\r");
						if (l != std::string::npos && r != std::string::npos) {
						  encryptList.push_back(part.substr(l, r - l + 1));
						}
						if (pos == std::string::npos) {
						  break;
						}
						start = pos + 1;
					}
				}
			}

			// Perform encryption for listed fields
			for (const auto& fld : encryptList) {
				if (!edge.hasField(fld)) {
				  continue;
				}
				if (fld == "_weight") {
					// Prefer numeric weight
					if (auto wOpt = edge.getFieldAsDouble("_weight"); wOpt) {
						std::string wstr = std::to_string(*wOpt);
						auto blob = field_encryption_->encrypt(wstr, "edges.weight");
						stored.setField("_weight", std::string(blob.toBase64()));
						continue;
					}
					// Fallback: string/int
					if (auto wStr = edge.getFieldAsString("_weight"); wStr) {
						auto blob = field_encryption_->encrypt(*wStr, "edges.weight");
						stored.setField("_weight", std::string(blob.toBase64()));
						continue;
					}
				} else if (fld == "metadata") {
					if (auto metaOpt = edge.getFieldAsString("metadata"); metaOpt) {
						auto blob = field_encryption_->encrypt(*metaOpt, "edges.metadata");
						stored.setField("metadata", std::string(blob.toBase64()));
						continue;
					}
				} else {
					// Generic: try string field
					if (auto sval = edge.getFieldAsString(fld); sval) {
						auto blob = field_encryption_->encrypt(*sval, std::string("edges.") + fld);
						stored.setField(fld, std::string(blob.toBase64()));
						continue;
					}
					// Try binary blobs
					if (auto bin = edge.getField(fld); bin && std::holds_alternative<std::vector<uint8_t>>(*bin)) {
						auto& vec = std::get<std::vector<uint8_t>>(*bin);
						auto blob = field_encryption_->encrypt(vec, std::string("edges.") + fld);
						stored.setField(fld, std::string(blob.toBase64()));
						continue;
					}
				}
			}
		}
	} catch (const std::exception& e) {
		THEMIS_ERROR("addEdge(mvcc): encryption failed: {}", e.what());
		return Status::Error(std::string("addEdge(mvcc): encryption failed: ") + e.what());
	}

	txn.setSavePoint();
	const auto rollback_stage = [&txn] {
		return txn.rollbackToSavePoint();
	};
	if (existing &&
		(!txn.delGraph(outKey_(existing->from, eid)) ||
		 !txn.delGraph(inKey_(existing->to, eid)))) {
		(void)rollback_stage();
		return Status::Error(
			"addEdge(txn): failed to stage predecessor adjacency removal");
	}
	if (!txn.putGraph(edgeKey_(eid), stored.serialize()) ||
		!txn.putGraph(outKey_(from, eid), toBytes(to)) ||
		!txn.putGraph(inKey_(to, eid), toBytes(from))) {
		(void)rollback_stage();
		return Status::Error(
			"addEdge(txn): failed to stage graph document or adjacency");
	}
	if (!txn.popSavePoint()) {
		return Status::Error("addEdge(txn): could not release savepoint");
	}

	{
		std::unique_lock<std::shared_mutex> lock(topology_mutex_);
		topologyLoaded_.store(false, std::memory_order_release);
		outEdges_.clear();
		inEdges_.clear();
	}
	outcome.status = Status::OK();
	return outcome.status;
}

/**
 * @brief Delete Edge.
 * @param[in] edgeId Input parameter.
 * @param[in,out] txn Input/output parameter.
 * @return Return value.
 * @details Calls: isActive(), Status::Error(), empty(), KeySchema::makeGraphEdgeKey(), get(), Status::OK(), BaseEntity::deserialize(), std::string().
 */
GraphIndexManager::Status GraphIndexManager::deleteEdge(std::string_view edgeId, RocksDBWrapper::TransactionWrapper& txn) {
	std::string graphId;
	return deleteEdge(edgeId, txn, graphId);
}

GraphIndexManager::Status GraphIndexManager::deleteEdge(
	std::string_view edgeId,
	RocksDBWrapper::TransactionWrapper& txn,
	EdgeMutationResult& outcome) {
	outcome = {};
	outcome.edgeId = std::string(edgeId);
	if (!txn.isActive() ||
		!txn.acquireGraphWriteCapability()) {
		outcome.status = Status::Error(
			"deleteEdge(txn): could not acquire graph transaction capability");
		return outcome.status;
	}
	std::optional<ExistingGraphEdgeIdentity> existing;
	std::string identity_error;
	if (!readExistingGraphEdgeIdentity(
			txn, storage_mode_, edgeId, existing, identity_error)) {
		outcome.status = Status::Error(
			"deleteEdge(txn): " + identity_error);
		return outcome.status;
	}
	std::string graph_id;
	const auto status = deleteEdge(edgeId, txn, graph_id);
	if (!status.ok) {
		outcome.status = status;
		return status;
	}
	outcome.previousGraphId = std::move(graph_id);
	if (existing) {
		outcome.previousFrom = existing->from;
		outcome.previousTo = existing->to;
	}
	outcome.status = Status::OK();
	return outcome.status;
}

GraphIndexManager::Status GraphIndexManager::deleteEdge(
	std::string_view edgeId,
	RocksDBWrapper::TransactionWrapper& txn,
	std::string& graphId) {
	graphId = "default";
	if (!txn.isActive()) {
	  return Status::Error("deleteEdge(mvcc): Transaction ist nicht aktiv");
	}
	if (edgeId.empty()) {
	  return Status::Error("deleteEdge(mvcc): edgeId leer");
	}
	if (storage_mode_ == StorageMode::Legacy &&
		edgeId.find(':') != std::string_view::npos) {
		return Status::Error("deleteEdge(mvcc): ambiguous legacy graph edge ID");
	}
	if (storage_mode_ == StorageMode::FreshV2 &&
		(edgeId.size() > 1024 || hasGraphIdControlCharacter(edgeId))) {
		return Status::Error("deleteEdge(mvcc): fresh-v2 edge ID is invalid");
	}
	if (!txn.acquireGraphWriteCapability()) {
		return Status::Error(
			"deleteEdge(txn): could not acquire graph transaction capability");
	}
	
	const std::string edgeKey = edgeKey_(edgeId);
	
	std::optional<ExistingGraphEdgeIdentity> existing;
	std::string identityError;
	if (!readExistingGraphEdgeIdentity(
			txn, storage_mode_, edgeId, existing, identityError)) {
		return Status::Error("deleteEdge(txn): " + identityError);
	}
	if (!existing) {
		return Status::OK();
	}
	graphId = existing->graphId.empty()
		? std::string{"default"}
		: existing->graphId;
	txn.setSavePoint();
	if (!txn.delGraph(edgeKey) ||
		!txn.delGraph(outKey_(existing->from, edgeId)) ||
		!txn.delGraph(inKey_(existing->to, edgeId))) {
		(void)txn.rollbackToSavePoint();
		return Status::Error(
			"deleteEdge(txn): failed to stage graph deletion");
	}
	if (!txn.popSavePoint()) {
		return Status::Error("deleteEdge(txn): could not release savepoint");
	}
	{
		std::unique_lock<std::shared_mutex> lock(topology_mutex_);
		topologyLoaded_.store(false, std::memory_order_release);
		outEdges_.clear();
		inEdges_.clear();
	}
	return Status::OK();
}

// ===== Sprint B: Temporal Graph Traversal =====

std::pair<GraphIndexManager::Status, std::vector<std::string>>
GraphIndexManager::bfsAtTime(std::string_view startPk, int64_t timestamp_ms, int maxDepth) const {
	if (!db_.isOpen()) return {Status::Error("bfsAtTime: Datenbank ist nicht geöffnet"), {}};
	if (startPk.empty()) return {Status::Error("bfsAtTime: startPk darf nicht leer sein"), {}};
	if (maxDepth < 0) return {Status::Error("bfsAtTime: maxDepth muss >= 0 sein"), {}};

	TemporalFilter filter = TemporalFilter::at(timestamp_ms);
	
	std::vector<std::string> order;
	std::unordered_set<std::string> visited;
	std::queue<std::pair<std::string,int>> q;

	q.emplace(std::string(startPk), 0);
	visited.insert(std::string(startPk));

	while (!q.empty()) {
		auto [node, depth] = q.front();
		q.pop();
		order.push_back(node);

		if (depth >= maxDepth) {
		  continue;
		}

		// Get outgoing edges with adjacency info
		auto [st, adj] = outAdjacency(node);
		if (!st.ok) {
		  continue;
		}

		for (const auto& info : adj) {
			// Load edge to check temporal validity
			auto blob = readEdgeDocument(info.edgeId);
			if (!blob) {
			  continue;
			}

			BaseEntity edge = BaseEntity::deserialize(info.edgeId, *blob);
			
			// Check temporal validity
			std::optional<int64_t> valid_from = edge.getFieldAsInt("valid_from");
			std::optional<int64_t> valid_to = edge.getFieldAsInt("valid_to");
			
			if (!filter.isValid(valid_from, valid_to)) {
				continue; // Skip edge - not valid at query time
			}

			// Include neighbor if valid
			if (visited.find(info.targetPk) == visited.end()) {
				visited.insert(info.targetPk);
				q.emplace(info.targetPk, depth + 1);
			}
		}
	}
	
	// Phase 1: Audit log for temporal query
	logAuditEvent_("TEMPORAL_QUERY", std::string(startPk), "bfsAtTime",order.size(), maxDepth);

	return {Status::OK(), std::move(order)};
}

std::pair<GraphIndexManager::Status, GraphIndexManager::PathResult>
GraphIndexManager::dijkstraAtTime(
	std::string_view startPk,
	std::string_view targetPk,
	int64_t timestamp_ms
) const {
	return dijkstraAtTime(startPk, targetPk, timestamp_ms, -1);
}

std::pair<GraphIndexManager::Status, GraphIndexManager::PathResult>
GraphIndexManager::dijkstraAtTime(
	std::string_view startPk,
	std::string_view targetPk,
	int64_t timestamp_ms,
	int max_edge_count
) const {
	if (!db_.isOpen()) return {Status::Error("dijkstraAtTime: Datenbank ist nicht geöffnet"), {}};
	if (startPk.empty() || targetPk.empty()) {
		return {Status::Error("dijkstraAtTime: start/target dürfen nicht leer sein"), {}};
	}
	if (max_edge_count < -1) {
		return {Status::Error("dijkstraAtTime: max_edge_count must be >= -1"), {}};
	}

	TemporalFilter filter = TemporalFilter::at(timestamp_ms);

	if (max_edge_count >= 0) {
		struct NodeState {
			std::string node;
			double cost = {};
			int edge_count = 0;
			std::vector<std::string> path;

			bool operator>(const NodeState& other) const { return cost > other.cost; }
		};

		std::priority_queue<NodeState, std::vector<NodeState>, std::greater<NodeState>> pq;
		std::unordered_map<std::string, std::unordered_map<int, double>> best_cost_by_depth;
		NodeState start;
		start.node = std::string(startPk);
		start.path.push_back(start.node);
		pq.push(std::move(start));
		best_cost_by_depth[std::string(startPk)][0] = 0.0;

		while (!pq.empty()) {
			NodeState current = pq.top();
			pq.pop();
			const auto node_costs = best_cost_by_depth.find(current.node);
			if (node_costs != best_cost_by_depth.end()) {
				const auto depth_cost = node_costs->second.find(current.edge_count);
				if (depth_cost != node_costs->second.end() && current.cost > depth_cost->second) {
					continue;
				}
			}
			if (current.node == targetPk) {
				PathResult result;
				result.path = std::move(current.path);
				result.totalCost = current.cost;
				return {Status::OK(), std::move(result)};
			}
			if (current.edge_count >= max_edge_count) {
				continue;
			}

			auto [status, adjacency] = outAdjacency(current.node);
			if (!status.ok) {
				continue;
			}
			for (const auto& info : adjacency) {
				auto blob = readEdgeDocument(info.edgeId);
				if (!blob) {
					continue;
				}
				BaseEntity edge = BaseEntity::deserialize(info.edgeId, *blob);
				const auto valid_from = edge.getFieldAsInt("valid_from");
				const auto valid_to = edge.getFieldAsInt("valid_to");
				if (!filter.isValid(valid_from, valid_to)) {
					continue;
				}

				double weight = 1.0;
				if (const auto edgeWeight = edge.getFieldAsDouble("_weight")) {
					weight = *edgeWeight;
				}
				const int next_edge_count = current.edge_count + 1;
				const double new_cost = current.cost + weight;
				auto& depth_costs = best_cost_by_depth[info.targetPk];
				const auto best_it = depth_costs.find(next_edge_count);
				if (best_it != depth_costs.end() && new_cost >= best_it->second) {
					continue;
				}
				depth_costs[next_edge_count] = new_cost;

				NodeState next;
				next.node = info.targetPk;
				next.cost = new_cost;
				next.edge_count = next_edge_count;
				next.path = current.path;
				next.path.push_back(info.targetPk);
				pq.push(std::move(next));
			}
		}
		return {Status::Error("dijkstraAtTime: Kein Pfad gefunden"), {}};
	}
	
	std::unordered_map<std::string, double> dist;
	std::unordered_map<std::string, std::string> prev;
	
	using PQElem = std::pair<double, std::string>;
	std::priority_queue<PQElem, std::vector<PQElem>, std::greater<>> pq;

	/**
	 * @brief Start.
	 * @param[in] startPk Input parameter.
	 * @return Return value.
	 */
	std::string start(startPk);
	/**
	 * @brief Target.
	 * @param[in] targetPk Input parameter.
	 * @return Return value.
	 */
	std::string target(targetPk);

	dist[start] = 0.0;
	pq.emplace(0.0, start);

	while (!pq.empty()) {
		auto [d, u] = pq.top();
		pq.pop();

		if (u == target) {
		  break;
		}
		if (dist.count(u) && d > dist[u]) {
		  continue;
		}

		auto [st, adj] = outAdjacency(u);
		if (!st.ok) {
		  continue;
		}

		for (const auto& info : adj) {
			// Load edge to check temporal validity and weight
			auto blob = readEdgeDocument(info.edgeId);
			if (!blob) {
			  continue;
			}

			BaseEntity edge = BaseEntity::deserialize(info.edgeId, *blob);
			
			// Check temporal validity
			std::optional<int64_t> valid_from = edge.getFieldAsInt("valid_from");
			std::optional<int64_t> valid_to = edge.getFieldAsInt("valid_to");
			
			if (!filter.isValid(valid_from, valid_to)) {
				continue; // Skip edge - not valid at query time
			}

			// Get edge weight
			double weight = 1.0;
			if (auto w = edge.getFieldAsDouble("_weight")) {
				weight = *w;
			}

			const std::string& v = info.targetPk;
			double alt = d + weight;

			if (!dist.count(v) || alt < dist[v]) {
				dist[v] = alt;
				prev[v] = u;
				pq.emplace(alt, v);
			}
		}
	}

	// Reconstruct path
	PathResult result = {};
	if (!dist.count(target)) {
		return {Status::Error("dijkstraAtTime: Kein Pfad gefunden"), result};
	}

	result.totalCost = dist[target];
	std::string curr = target;
	while (curr != start) {
		result.path.push_back(curr);
		if (!prev.count(curr)) {
		  break;
		}
		curr = prev[curr];
	}
	result.path.push_back(start);
	std::reverse(result.path.begin(), result.path.end());

	return {Status::OK(), result};
}

// ===== Sprint B Extended: Time-Range Queries =====

std::pair<GraphIndexManager::Status, std::vector<GraphIndexManager::EdgeInfo>>
GraphIndexManager::getEdgesInTimeRange(int64_t range_start_ms, int64_t range_end_ms, bool require_full_containment) const {
	if (!db_.isOpen()) {
		return {Status::Error("getEdgesInTimeRange: Datenbank ist nicht geöffnet"), {}};
	}

	TimeRangeFilter filter = TimeRangeFilter::between(range_start_ms, range_end_ms);
	std::vector<EdgeInfo> result;

	// Scan all edges with prefix "graph:out:"
	std::string prefix = outPrefix_();
	db_.scanPrefix(prefix, [this, &filter, require_full_containment, &result](std::string_view key, std::string_view val) {
		std::string graphId, fromPk, edgeId;
		if (!parseOutKey_(key, graphId, fromPk, edgeId)) return true;
		/**
		 * @brief To Pk.
		 * @param[in] val Input parameter.
		 * @return Return value.
		 */
		std::string toPk(val);

		// Load edge entity to check temporal fields (edges use "edge:" prefix, not "entity:")
		auto blob = readEdgeDocument(edgeId);
		if (!blob.has_value()) {
		  return true;
		}

		BaseEntity edge = BaseEntity::deserialize(edgeId, *blob);
		std::optional<int64_t> valid_from = parseTemporalFieldForEdge(edge, "valid_from", edgeId, "getEdgesInTimeRange");
		std::optional<int64_t> valid_to = parseTemporalFieldForEdge(edge, "valid_to", edgeId, "getEdgesInTimeRange");

		// Check if edge is in time range
		bool match = require_full_containment 
			? filter.fullyContains(valid_from, valid_to)
			: filter.hasOverlap(valid_from, valid_to);

		if (match) {
			result.push_back({edgeId, fromPk, toPk, valid_from, valid_to});
		}
		return true;
	});

	return {Status::OK(), result};
}

std::pair<GraphIndexManager::Status, std::vector<GraphIndexManager::EdgeInfo>>
GraphIndexManager::getOutEdgesInTimeRange(std::string_view fromPk, int64_t range_start_ms, int64_t range_end_ms, bool require_full_containment) const {
	if (!db_.isOpen()) {
		return {Status::Error("getOutEdgesInTimeRange: Datenbank ist nicht geöffnet"), {}};
	}
	if (fromPk.empty()) {
		return {Status::Error("getOutEdgesInTimeRange: fromPk darf nicht leer sein"), {}};
	}

	TimeRangeFilter filter = TimeRangeFilter::between(range_start_ms, range_end_ms);
	std::vector<EdgeInfo> result;

	// Scan edges with prefix "graph:out:<from_pk>:"
	std::string prefix = outPrefix_(fromPk);
	db_.scanPrefix(prefix, [this, &filter, &fromPk, require_full_containment, &result](std::string_view key, std::string_view val) {
		std::string graphId, parsedFrom, edgeId;
		if (!parseOutKey_(key, graphId, parsedFrom, edgeId)) return true;
		/**
		 * @brief To Pk.
		 * @param[in] val Input parameter.
		 * @return Return value.
		 */
		std::string toPk(val);

		// Load edge entity to check temporal fields (edges use "edge:" prefix, not "entity:")
		auto blob = readEdgeDocument(edgeId);
		if (!blob.has_value()) {
		  return true;
		}

		BaseEntity edge = BaseEntity::deserialize(edgeId, *blob);
		std::optional<int64_t> valid_from = parseTemporalFieldForEdge(edge, "valid_from", edgeId, "getOutEdgesInTimeRange");
		std::optional<int64_t> valid_to = parseTemporalFieldForEdge(edge, "valid_to", edgeId, "getOutEdgesInTimeRange");

		// Check if edge is in time range
		bool match = require_full_containment 
			? filter.fullyContains(valid_from, valid_to)
			: filter.hasOverlap(valid_from, valid_to);

		if (match) {
			result.push_back({edgeId, std::string(fromPk), toPk, valid_from, valid_to});
		}
		return true;
	});

	return {Status::OK(), result};
}

// Aggregate a numeric edge property across edges in a time range
std::pair<GraphIndexManager::Status, GraphIndexManager::TemporalAggregationResult>
GraphIndexManager::aggregateEdgePropertyInTimeRange(std::string_view property, Aggregation agg, int64_t range_start_ms, int64_t range_end_ms, bool require_full_containment, std::optional<std::string_view> edge_type) const {
	if (!db_.isOpen()) {
		return {Status::Error("aggregateEdgePropertyInTimeRange: Datenbank ist nicht geöffnet"), {}};
	}

	TimeRangeFilter filter = TimeRangeFilter::between(range_start_ms, range_end_ms);
	TemporalAggregationResult res;

	double sum = 0.0;
	size_t value_count = 0;
	double minv = 0.0, maxv = 0.0;
	bool have_minmax = false;

	std::string prefix = outPrefix_();
	db_.scanPrefix(prefix, [this, &filter, require_full_containment, &res, &sum, &value_count, &minv, &maxv, &have_minmax, &property, &edge_type, &agg](std::string_view key, std::string_view /*val*/) {
		// Parse key: support both formats:
		// - new: graph:out:<graph_id>:<fromPk>:<edgeId>
		// - legacy: graph:out:<fromPk>:<edgeId>
		std::string graphId, fromPk, edgeId;
		if (!parseOutKey_(key, graphId, fromPk, edgeId)) {
			THEMIS_WARN("aggregateEdgePropertyInTimeRange: ignoring malformed graph out-key");
			return true;
		}

		auto blob = readEdgeDocument(edgeId);
		if (!blob.has_value()) return true;

		BaseEntity edge = BaseEntity::deserialize(edgeId, *blob);
		std::optional<int64_t> valid_from = edge.getFieldAsInt("valid_from");
		std::optional<int64_t> valid_to = edge.getFieldAsInt("valid_to");

		bool match = require_full_containment ? filter.fullyContains(valid_from, valid_to) : filter.hasOverlap(valid_from, valid_to);
		if (!match) {
		  return true;
		}

		// If edge_type provided, check _type
		if (edge_type.has_value()) {
			std::string t = getEdgeType_(graphId, edgeId);
			if (t != std::string(*edge_type)) {
			  return true;
			}
		}

		// COUNT aggregates count of matching edges (regardless of property availability)
		if (agg == Aggregation::COUNT) {
			res.count++;
			return true;
		}

		// For numeric aggregations, read the numeric property
		auto valOpt = edge.getFieldAsDouble(std::string(property));
		if (!valOpt.has_value()) return true; // skip edges without numeric field

		double v = *valOpt;
		res.count++; // count of edges considered for numeric aggregation
		value_count++;

		switch (agg) {
			case Aggregation::SUM:
				sum += v;
				break;
			case Aggregation::AVG:
				sum += v;
				break;
			case Aggregation::MIN:
				if (!have_minmax || v < minv) {
				  minv = v, have_minmax = true;
				}
				break;
			case Aggregation::MAX:
				if (!have_minmax || v > maxv) {
				  maxv = v, have_minmax = true;
				}
				break;
			default:
				break;
		}

		return true;
	});

	// Finalize result
	if (agg == Aggregation::SUM) {
		res.value = sum;
	} else if (agg == Aggregation::AVG) {
		res.value = (value_count > 0) ? (sum / static_cast<double>(value_count)) : 0.0;
	} else if (agg == Aggregation::MIN) {
		res.value = have_minmax ? minv : 0.0;
	} else if (agg == Aggregation::MAX) {
		res.value = have_minmax ? maxv : 0.0;
	} else if (agg == Aggregation::COUNT) {
		res.value = 0.0;
	}

	return {Status::OK(), res};
}

std::pair<GraphIndexManager::Status, TemporalStats>
GraphIndexManager::getTemporalStats(int64_t range_start_ms, int64_t range_end_ms, bool require_full_containment) const {
	if (!db_.isOpen()) {
		return {Status::Error("getTemporalStats: Datenbank ist nicht geöffnet"), {}};
	}

	TimeRangeFilter filter = TimeRangeFilter::between(range_start_ms, range_end_ms);
	TemporalStats stats;

	// Scan all edges with prefix "graph:out:"
	std::string prefix = outPrefix_();
	db_.scanPrefix(prefix, [this, &filter, require_full_containment, &stats](std::string_view key, std::string_view /*val*/) {
		std::string graphId, fromPk, edgeId;
		if (!parseOutKey_(key, graphId, fromPk, edgeId)) return true;

		// Load edge entity to check temporal fields
		auto blob = readEdgeDocument(edgeId);
		if (!blob.has_value()) {
		  return true;
		}

		BaseEntity edge = BaseEntity::deserialize(edgeId, *blob);
		std::optional<int64_t> valid_from = edge.getFieldAsInt("valid_from");
		std::optional<int64_t> valid_to = edge.getFieldAsInt("valid_to");

		// Check if edge is in time range
		bool has_overlap = filter.hasOverlap(valid_from, valid_to);
		bool fully_contained = filter.fullyContains(valid_from, valid_to);

		if (require_full_containment ? fully_contained : has_overlap) {
			stats.edge_count++;
			
			if (fully_contained) {
				stats.fully_contained_count++;
			}

			// Update temporal range
			if (valid_from.has_value()) {
				if (!stats.earliest_start.has_value() || *valid_from < *stats.earliest_start) {
					stats.earliest_start = valid_from;
				}
			}
			if (valid_to.has_value()) {
				if (!stats.latest_end.has_value() || *valid_to > *stats.latest_end) {
					stats.latest_end = valid_to;
				}
			}

			// Calculate duration statistics for bounded edges
			if (valid_from.has_value() && valid_to.has_value()) {
				int64_t duration = *valid_to - *valid_from;
				stats.bounded_edge_count++;
				stats.total_duration_ms += static_cast<double>(duration);

				if (!stats.min_duration_ms.has_value() || duration < *stats.min_duration_ms) {
					stats.min_duration_ms = duration;
				}
				if (!stats.max_duration_ms.has_value() || duration > *stats.max_duration_ms) {
					stats.max_duration_ms = duration;
				}
			}
		}
		return true;
	});

	// Calculate average duration
	if (stats.bounded_edge_count > 0) {
		stats.avg_duration_ms = stats.total_duration_ms / static_cast<double>(stats.bounded_edge_count);
	}

	return {Status::OK(), stats};
}

// BFS with Path Constraints
std::pair<GraphIndexManager::Status, std::vector<std::string>>
GraphIndexManager::bfsWithConstraints(
	std::string_view startPk,
	int maxDepth,
	const PathConstraints& constraints,
	std::string_view edge_type,
	std::string_view graph_id
) const {
	if (!db_.isOpen()) return {Status::Error("bfsWithConstraints: Database not open"), {}};
	if (startPk.empty()) return {Status::Error("bfsWithConstraints: startPk cannot be empty"), {}};
	if (maxDepth < 0) return {Status::Error("bfsWithConstraints: maxDepth must be >= 0"), {}};

	// Check if start vertex is forbidden
	if (constraints.forbidden_vertices.count(std::string(startPk))) {
		return {Status::Error("bfsWithConstraints: Start vertex is forbidden"), {}};
	}

	std::vector<std::string> order;
	std::unordered_set<std::string> visited;
	std::unordered_set<std::string> visited_edges; // For unique_edges constraint
	std::queue<std::pair<std::string,int>> q;

	q.emplace(std::string(startPk), 0);
	if (constraints.unique_vertices) {
		visited.insert(std::string(startPk));
	}

	/**
	 * @brief Type Filter.
	 * @param[in] edge_type Input parameter.
	 * @return Return value.
	 */
	std::string typeFilter(edge_type);
	/**
	 * @brief Graph Filter.
	 * @param[in] graph_id Identifier of the graph.
	 * @return Return value.
	 */
	std::string graphFilter(graph_id);

	// Use in-memory topology if available
	if (topologyLoaded_.load(std::memory_order_acquire)) {
		while (!q.empty()) {
			auto [node, depth] = q.front();
			q.pop();

			// Check edge count constraints
			if (constraints.max_edge_count >= 0 && depth > constraints.max_edge_count) {
				continue;
			}

			order.push_back(node);
			
			if (depth == maxDepth) {
			  continue;
			}

			/**
			 * @brief LOCK: Tier 1 (Global topology protection, read-only) — Phase 3 A-5
			 * @param[in] topology_mutex_ Input parameter.
			 * @return Return value.
			 */
			std::shared_lock<std::shared_mutex> lock(topology_mutex_);
			auto it = outEdges_.find(node);
			if (it != outEdges_.end()) {
				for (const auto& adj : it->second) {
					// Filter by graph and edge type
					if (!graphFilter.empty() && adj.graphId != graphFilter) {
					  continue;
					}
					if (!typeFilter.empty()) {
						std::string edgeType = getEdgeType_(adj.graphId, adj.edgeId);
						if (edgeType != typeFilter) {
						  continue;
						}
					}

					// Check edge constraints
					if (constraints.forbidden_edges.count(adj.edgeId)) {
					  continue;
					}
					if (constraints.unique_edges && visited_edges.count(adj.edgeId)) {
					  continue;
					}
					
					// Check vertex constraints
					if (constraints.forbidden_vertices.count(adj.targetPk)) {
					  continue;
					}
					if (constraints.unique_vertices && visited.count(adj.targetPk)) {
					  continue;
					}

					// Add to visited sets
					if (constraints.unique_vertices) {
						visited.insert(adj.targetPk);
					}
					if (constraints.unique_edges) {
						visited_edges.insert(adj.edgeId);
					}

					q.emplace(adj.targetPk, depth + 1);
				}
			}
		}
	} else {
		// RocksDB scan-based BFS with constraints
		while (!q.empty()) {
			auto [node, depth] = q.front();
			q.pop();

			// Check edge count constraints
			if (constraints.max_edge_count >= 0 && depth > constraints.max_edge_count) {
				continue;
			}

			order.push_back(node);
			
			if (depth == maxDepth) {
			  continue;
			}

			if (graphFilter.empty()) {
				return {Status::Error("bfsWithConstraints: graph_id required for scan without topology"), {}};
			}

			const std::string prefix = storage_mode_ == StorageMode::FreshV2
				? outPrefix_(node)
				: "graph:out:" + graphFilter + ":" + node + ":";
			db_.scanPrefix(prefix, [&](std::string_view key, std::string_view val){
				std::string gid, from, edgeId;
				if (!parseOutKey_(key, gid, from, edgeId)) {
				  return true;
				}
				if (storage_mode_ == StorageMode::FreshV2) {
					const auto graph = getEdgeField(edgeId, "_graph");
					if (!graph || *graph != graphFilter) return true;
					gid = *graph;
				}

				// Filter by edge type
				if (!typeFilter.empty()) {
					std::string edgeType = getEdgeType_(gid, edgeId);
					if (edgeType != typeFilter) {
					  return true;
					}
				}

				// Check edge constraints
				if (constraints.forbidden_edges.count(edgeId)) {
				  return true;
				}
				if (constraints.unique_edges && visited_edges.count(edgeId)) {
				  return true;
				}

				/**
				 * @brief Neigh.
				 * @param[in] val Input parameter.
				 * @return Return value.
				 */
				std::string neigh(val);
				
				// Check vertex constraints
				if (constraints.forbidden_vertices.count(neigh)) {
				  return true;
				}
				if (constraints.unique_vertices && visited.count(neigh)) {
				  return true;
				}

				// Add to visited sets
				if (constraints.unique_vertices) {
					visited.insert(neigh);
				}
				if (constraints.unique_edges) {
					visited_edges.insert(edgeId);
				}

				q.emplace(neigh, depth + 1);
				return true;
			});
		}
	}

	// Check min_edge_count constraint
	if (constraints.min_edge_count > 0) {
		std::vector<std::string> filtered = {};

		for (const auto& vertex : order) {
			// In BFS, we need to track the depth/edge count for each vertex
			// This is a simplified check - for exact min_edge_count we'd need path tracking
			filtered.push_back(vertex);
		}
		order = std::move(filtered);
	}

	// Check required_vertices constraint
	if (!constraints.required_vertices.empty()) {
		bool all_required_found = true;
		for (const auto& req : constraints.required_vertices) {
			if (std::find(order.begin(), order.end(), req) == order.end()) {
				all_required_found = false;
				break;
			}
		}
		if (!all_required_found) {
			return {Status::Error("bfsWithConstraints: Not all required vertices found in path"), {}};
		}
	}

	return {Status::OK(), std::move(order)};
}

// Dijkstra with Path Constraints
std::pair<GraphIndexManager::Status, GraphIndexManager::PathResult>
GraphIndexManager::dijkstraWithConstraints(
	std::string_view startPk,
	std::string_view targetPk,
	const PathConstraints& constraints,
	std::string_view edge_type,
	std::string_view graph_id
) const {
	if (!db_.isOpen()) return {Status::Error("dijkstraWithConstraints: Database not open"), {}};
	if (startPk.empty() || targetPk.empty()) {
		return {Status::Error("dijkstraWithConstraints: startPk and targetPk cannot be empty"), {}};
	}

	// Check if start or target vertices are forbidden
	if (constraints.forbidden_vertices.count(std::string(startPk)) ||
	    constraints.forbidden_vertices.count(std::string(targetPk))) {
		return {Status::Error("dijkstraWithConstraints: Start or target vertex is forbidden"), {}};
	}

	struct NodeState {
		std::string node;
		double cost = {};
		int edge_count;
		std::vector<std::string> path;
		std::unordered_set<std::string> visited_edges;
		
		bool operator>(const NodeState& other) const { return cost > other.cost; }
	};

	std::priority_queue<NodeState, std::vector<NodeState>, std::greater<NodeState>> pq;
	std::unordered_map<std::string, double> best_cost;
	std::unordered_map<std::string, std::unordered_map<int, double>> best_cost_by_depth;

	NodeState start;
	start.node = std::string(startPk);
	start.cost = 0.0;
	start.edge_count = 0;
	start.path.push_back(std::string(startPk));
	
	pq.push(std::move(start));
	if (constraints.max_edge_count >= 0) {
		best_cost_by_depth[std::string(startPk)][0] = 0.0;
	} else {
		best_cost[std::string(startPk)] = 0.0;
	}

	/**
	 * @brief Type Filter.
	 * @param[in] edge_type Input parameter.
	 * @return Return value.
	 */
	std::string typeFilter(edge_type);
	/**
	 * @brief Graph Filter.
	 * @param[in] graph_id Identifier of the graph.
	 * @return Return value.
	 */
	std::string graphFilter(graph_id);

	while (!pq.empty()) {
		NodeState current = pq.top();
		pq.pop();

		// Found target
		if (current.node == targetPk) {
			// Check min_edge_count constraint
			if (current.edge_count < constraints.min_edge_count) {
				continue; // Path too short
			}
			
			// Check required_vertices constraint
			if (!constraints.required_vertices.empty()) {
				bool all_required_found = true;
				for (const auto& req : constraints.required_vertices) {
					if (std::find(current.path.begin(), current.path.end(), req) == current.path.end()) {
						all_required_found = false;
						break;
					}
				}
				if (!all_required_found) {
					continue; // Not all required vertices in path
				}
			}
			
			PathResult result;
			result.path = std::move(current.path);
			result.totalCost = current.cost;
			return {Status::OK(), std::move(result)};
		}

		// Skip if we found a better path to this node already
		if (constraints.max_edge_count >= 0) {
			const auto node_costs = best_cost_by_depth.find(current.node);
			if (node_costs != best_cost_by_depth.end()) {
				const auto depth_cost = node_costs->second.find(current.edge_count);
				if (depth_cost != node_costs->second.end() && current.cost > depth_cost->second) {
					continue;
				}
			}
		} else {
			const auto it = best_cost.find(current.node);
			if (it != best_cost.end() && current.cost > it->second) {
				continue;
			}
		}

		// Check edge count constraints
		if (constraints.max_edge_count >= 0 && current.edge_count >= constraints.max_edge_count) {
			continue;
		}

		// Get neighbors
		std::vector<AdjacencyInfo> neighbors = {};

		if (topologyLoaded_.load(std::memory_order_acquire)) {
			/**
			 * @brief LOCK: Tier 1 (Global topology protection, read-only) — Phase 3 A-5
			 * @param[in] topology_mutex_ Input parameter.
			 * @return Return value.
			 */
			std::shared_lock<std::shared_mutex> lock(topology_mutex_);
			auto adj_it = outEdges_.find(current.node);
			if (adj_it != outEdges_.end()) {
				neighbors = adj_it->second;
			}
		} else {
			// RocksDB scan fallback
			if (graphFilter.empty()) {
				return {Status::Error("dijkstraWithConstraints: graph_id required for scan without topology"), {}};
			}
			const std::string prefix = storage_mode_ == StorageMode::FreshV2
				? outPrefix_(current.node)
				: "graph:out:" + graphFilter + ":" + current.node + ":";
			db_.scanPrefix(prefix, [&](std::string_view key, std::string_view val){
				std::string gid, from, edgeId;
				if (!parseOutKey_(key, gid, from, edgeId)) {
				  return true;
				}
				if (storage_mode_ == StorageMode::FreshV2) {
					const auto graph = getEdgeField(edgeId, "_graph");
					if (!graph || *graph != graphFilter) return true;
					gid = *graph;
				}
				AdjacencyInfo info;
				info.edgeId = edgeId;
				info.targetPk = std::string(val);
				info.graphId = gid;
				neighbors.push_back(std::move(info));
				return true;
			});
		}

		// Process neighbors
		for (const auto& adj : neighbors) {
			// Filter by graph and edge type
			if (!graphFilter.empty() && adj.graphId != graphFilter) {
			  continue;
			}
			if (!typeFilter.empty()) {
				std::string edgeType = getEdgeType_(adj.graphId, adj.edgeId);
				if (edgeType != typeFilter) {
				  continue;
				}
			}

			// Check edge constraints
			if (constraints.forbidden_edges.count(adj.edgeId)) {
			  continue;
			}
			if (constraints.unique_edges && current.visited_edges.count(adj.edgeId)) {
			  continue;
			}

			// Check vertex constraints
			if (constraints.forbidden_vertices.count(adj.targetPk)) {
			  continue;
			}
			if (constraints.unique_vertices) {
				if (std::find(current.path.begin(), current.path.end(), adj.targetPk) != current.path.end()) {
					continue; // Already visited in this path
				}
			}

			// Get edge weight
			double weight = getEdgeWeight_(adj.graphId, adj.edgeId);
			double new_cost = current.cost + weight;

			// Check if this is a better path
			const int next_edge_count = current.edge_count + 1;
			bool is_better = false;
			if (constraints.max_edge_count >= 0) {
				auto& depth_costs = best_cost_by_depth[adj.targetPk];
				const auto best_it = depth_costs.find(next_edge_count);
				if (best_it == depth_costs.end() || new_cost < best_it->second) {
					depth_costs[next_edge_count] = new_cost;
					is_better = true;
				}
			} else {
				const auto best_it = best_cost.find(adj.targetPk);
				if (best_it == best_cost.end() || new_cost < best_it->second) {
					best_cost[adj.targetPk] = new_cost;
					is_better = true;
				}
			}
			if (is_better) {

				NodeState next;
				next.node = adj.targetPk;
				next.cost = new_cost;
				next.edge_count = next_edge_count;
				next.path = current.path;
				next.path.push_back(adj.targetPk);
				next.visited_edges = current.visited_edges;
				if (constraints.unique_edges) {
					next.visited_edges.insert(adj.edgeId);
				}
				
				pq.push(std::move(next));
			}
		}
	}

	return {Status::Error("dijkstraWithConstraints: No path found"), {}};
}

} // namespace themis
