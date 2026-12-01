/**
 * @file timeseries.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "timeseries/timeseries.h"
#include "utils/logger.h"
#include <rocksdb/utilities/transaction_db.h>
#include <rocksdb/utilities/transaction.h>
#include <sstream>
#include <iomanip>
#include <algorithm>

namespace themis {

// ===== DataPoint JSON Serialization =====

nlohmann::json TimeSeriesStore::DataPoint::toJson() const {
    nlohmann::json j;
    j["timestamp_ms"] = timestamp_ms;
    j["value"] = value;
    j["metadata"] = metadata;
    return j;
}

/**
 * @brief From Json.
 * @param[in] j Input parameter.
 * @return Return value.
 * @details Calls: value(), int64_t(), nlohmann::json::object().
 */
TimeSeriesStore::DataPoint TimeSeriesStore::DataPoint::fromJson(const nlohmann::json& j) {
    DataPoint point;
    point.timestamp_ms = j.value("timestamp_ms", int64_t(0));
    point.value = j.value("value", 0.0);
    point.metadata = j.value("metadata", nlohmann::json::object());
    return point;
}

// ===== Aggregation JSON Serialization =====

nlohmann::json TimeSeriesStore::Aggregation::toJson() const {
    nlohmann::json j;
    j["min"] = min;
    j["max"] = max;
    j["avg"] = avg;
    j["sum"] = sum;
    j["count"] = count;
    return j;
}

// ===== TimeSeriesStore Implementation =====

TimeSeriesStore::TimeSeriesStore(rocksdb::TransactionDB* db, rocksdb::ColumnFamilyHandle* cf)
    : db_(db), cf_(cf) {
}

rocksdb::ColumnFamilyHandle* TimeSeriesStore::resolveColumnFamily() const {
    if (cf_ != nullptr) {
        return cf_;
    }

    return db_ != nullptr ? db_->DefaultColumnFamily() : nullptr;
}

std::string TimeSeriesStore::makeKey(std::string_view metric, 
                                     std::string_view entity,
                                     int64_t timestamp_ms) const {
    // Format: ts:{metric}:{entity}:{timestamp_ms}
    // Pad timestamp with zeros for lexicographic ordering
    std::ostringstream oss = {};
    oss << KEY_PREFIX << metric << ":" << entity << ":" 
        << std::setw(20) << std::setfill('0') << timestamp_ms;
    return oss.str();
}

std::string TimeSeriesStore::makePrefix(std::string_view metric,
                                       std::string_view entity) const {
    std::ostringstream oss = {};
    oss << KEY_PREFIX << metric << ":" << entity << ":";
    return oss.str();
}

/**
 * @brief Put.
 * @param[in] metric Input parameter.
 * @param[in] entity Input parameter.
 * @param[in] point Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: THEMIS_ERROR(), resolveColumnFamily(), makeKey(), toJson(), dump(), Put(), ok(), ToString().
 */
bool TimeSeriesStore::put(std::string_view metric, 
                         std::string_view entity,
                         const DataPoint& point) {
    if (!db_) {
        THEMIS_ERROR("TimeSeriesStore::put - DB not initialized");
        return false;
    }

    auto* column_family = resolveColumnFamily();
    if (!column_family) {
        THEMIS_ERROR("TimeSeriesStore::put - Column family not available");
        return false;
    }
    if (metric.empty() || entity.empty() ||
        metric.find(':') != std::string_view::npos ||
        entity.find(':') != std::string_view::npos) {
        THEMIS_ERROR("TimeSeriesStore::put - metric/entity must be non-empty and cannot contain ':'");
        return false;
    }
    
    std::string key = makeKey(metric, entity, point.timestamp_ms);
    nlohmann::json value_json = point.toJson();
    std::string value_str = value_json.dump();
    
    rocksdb::WriteOptions write_opts;
    rocksdb::Status s = db_->Put(write_opts, column_family, key, value_str);
    
    if (!s.ok()) {
        THEMIS_ERROR("TimeSeriesStore::put - RocksDB Put failed: {}", s.ToString());
        return false;
    }
    
    return true;
}

std::vector<TimeSeriesStore::DataPoint> TimeSeriesStore::query(
    std::string_view metric,
    std::string_view entity,
    const RangeQuery& query) const {
    
    std::vector<DataPoint> results = {};

    if (!db_) {
      return results;
    }

    auto* column_family = resolveColumnFamily();
    if (!column_family) {
        THEMIS_ERROR("TimeSeriesStore::query - Column family not available");
        return results;
    }
    
    std::string prefix = makePrefix(metric, entity);
    rocksdb::ReadOptions read_opts;
    std::unique_ptr<rocksdb::Iterator> it(db_->NewIterator(read_opts, column_family));
    
    if (query.from_ms <= query.to_ms && query.limit > 0) {
        for (it->Seek(prefix);
             it->Valid() && it->key().starts_with(prefix);
             it->Next()) {
            try {
                nlohmann::json j = nlohmann::json::parse(it->value().ToString());
                auto point = DataPoint::fromJson(j);
                if (point.timestamp_ms >= query.from_ms &&
                    point.timestamp_ms <= query.to_ms) {
                    results.push_back(std::move(point));
                }
            } catch (const std::exception& e) {
                THEMIS_WARN("TimeSeriesStore::query - Failed to parse data point: {}", e.what());
            }
        }
    }

    std::sort(results.begin(), results.end(),
              [descending = query.descending](const DataPoint& lhs,
                                               const DataPoint& rhs) {
                  return descending ? lhs.timestamp_ms > rhs.timestamp_ms
                                    : lhs.timestamp_ms < rhs.timestamp_ms;
              });
    if (results.size() > query.limit) {
        results.resize(query.limit);
    }
    
    return results;
}

std::vector<TimeSeriesStore::DataPoint> TimeSeriesStore::query(
    std::string_view metric,
    std::string_view entity) const {
    return query(metric, entity, RangeQuery{});
}

TimeSeriesStore::Aggregation TimeSeriesStore::aggregate(
    std::string_view metric,
    std::string_view entity,
    const RangeQuery& query) const {
    
    Aggregation agg;
    auto points = this->query(metric, entity, query);
    
    if (points.empty()) {
      return agg;
    }
    
    agg.min = points[0].value;
    agg.max = points[0].value;
    agg.sum = 0.0;
    
    for (const auto& p : points) {
        agg.min = std::min(agg.min, p.value);
        agg.max = std::max(agg.max, p.value);
        agg.sum += p.value;
    }
    
    agg.count = points.size();
    agg.avg = agg.sum / agg.count;
    
    return agg;
}

TimeSeriesStore::Aggregation TimeSeriesStore::aggregate(
    std::string_view metric,
    std::string_view entity) const {
    return aggregate(metric, entity, RangeQuery{});
}

/**
 * @brief Delete Old Points.
 * @param[in] metric Input parameter.
 * @param[in] entity Input parameter.
 * @param[in] before_ms Input parameter.
 * @return Return value.
 * @details Calls: resolveColumnFamily(), THEMIS_ERROR(), makePrefix(), makeKey(), it(), NewIterator(), Seek(), Valid().
 */
size_t TimeSeriesStore::deleteOldPoints(std::string_view metric,
                                       std::string_view entity,
                                       int64_t before_ms) {
    if (!db_) {
      return 0;
    }

    auto* column_family = resolveColumnFamily();
    if (!column_family) {
        THEMIS_ERROR("TimeSeriesStore::deleteOldPoints - Column family not available");
        return 0;
    }
    
    std::string prefix = makePrefix(metric, entity);
    size_t deleted = 0;
    rocksdb::WriteOptions write_opts;
    rocksdb::ReadOptions read_opts;
    
    std::unique_ptr<rocksdb::Iterator> it(db_->NewIterator(read_opts, column_family));
    it->Seek(prefix);
    
    while (it->Valid() && it->key().starts_with(prefix)) {
        try {
            nlohmann::json j = nlohmann::json::parse(it->value().ToString());
            const auto point = DataPoint::fromJson(j);
            if (point.timestamp_ms < before_ms) {
                rocksdb::Status s = db_->Delete(write_opts, column_family, it->key());
                if (s.ok()) {
                    deleted++;
                }
            }
        } catch (const std::exception&) {
            // Preserve malformed records rather than deleting them without an
            // authoritative timestamp.
        }
        
        it->Next();
    }
    
    return deleted;
}

std::optional<TimeSeriesStore::DataPoint> TimeSeriesStore::getLatest(
    std::string_view metric,
    std::string_view entity) const {
    
    if (!db_) {
      return std::nullopt;
    }

    auto* column_family = resolveColumnFamily();
    if (!column_family) {
        THEMIS_ERROR("TimeSeriesStore::getLatest - Column family not available");
        return std::nullopt;
    }
    
    std::string prefix = makePrefix(metric, entity);
    rocksdb::ReadOptions read_opts;
    std::unique_ptr<rocksdb::Iterator> it(db_->NewIterator(read_opts, column_family));

    std::optional<DataPoint> latest;
    for (it->Seek(prefix); it->Valid() && it->key().starts_with(prefix);
         it->Next()) {
        try {
            nlohmann::json j = nlohmann::json::parse(it->value().ToString());
            auto point = DataPoint::fromJson(j);
            if (!latest || point.timestamp_ms > latest->timestamp_ms) {
                latest = std::move(point);
            }
        } catch (const std::exception& e) {
            THEMIS_WARN("TimeSeriesStore::getLatest - Failed to parse data point: {}", e.what());
        }
    }
    return latest;
}

} // namespace themis
