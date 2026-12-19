/**
 * @file deadlock_predictor.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.13
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "transaction/deadlock_predictor.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace themis {

// ── Construction / configuration ──────────────────────────────────────────────

DeadlockPredictor::DeadlockPredictor(Config config)
    : config_(std::move(config)) {}

/**
 * @brief Set Config.
 * @param[in] config Input parameter.
 * @details Calls: lk(), std::move().
 */
void DeadlockPredictor::setConfig(Config config) {
    std::lock_guard<std::mutex> lk(mutex_);
    config_ = std::move(config);
    prediction_score_cache_.clear();
}

DeadlockPredictor::Config DeadlockPredictor::getConfig() const {
    /**
     * @brief Lk.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lk(mutex_);
    return config_;
}

/**
 * @brief ── Training API ──────────────────────────────────────────────────────────────
 * @param[in] TransactionId Input parameter.
 * @param[in] locks_acquired Input parameter.
 * @param[in] duration Input parameter.
 */

void DeadlockPredictor::recordTransaction(
        TransactionId /* txn_id */,
        const std::vector<std::string>& locks_acquired,
        std::chrono::microseconds duration)
{
    if (locks_acquired.empty()) {
        return;
    }

    /**
     * @brief Lk.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lk(mutex_);

    prediction_score_cache_.clear();
    ++transaction_count_;

    // Record per-key hold times (evenly split across all locked keys).
    std::chrono::microseconds per_key{duration.count() /
                                      static_cast<long>(locks_acquired.size())};
    for (const auto& key : locks_acquired) {
        auto& vec = hold_times_[key];
        vec.push_back(per_key);
        // Keep the per-key history bounded.
        if (vec.size() > config_.max_patterns) {
            vec.erase(vec.begin());
        }
    }

    // Store the pattern (deduplicate by exact key sequence).
    auto pattern_it = std::find_if(patterns_.begin(), patterns_.end(),
        [&locks_acquired](const auto& p) { return p.keys == locks_acquired; });
    
    if (pattern_it != patterns_.end()) {
        ++pattern_it->frequency;
        // Running average of hold time.
        pattern_it->hold_time = std::chrono::microseconds(
            (pattern_it->hold_time.count() * (pattern_it->frequency - 1) + duration.count()) /
            pattern_it->frequency);
    } else {
        LockPattern pat;
        pat.keys       = locks_acquired;
        pat.hold_time  = duration;
        pat.frequency  = 1;
        patterns_.push_back(std::move(pat));

        // Evict oldest entry when the buffer is full.
        if (patterns_.size() > config_.max_patterns) {
            patterns_.pop_front();
        }
    }

    // Increment co-occurrence counts for every pair in this transaction.
    // These base co-occurrence weights allow the predictor to build a conflict
    // map even before any deadlock is observed.  Deadlock events then apply an
    // additional multiplier (deadlock_weight_multiplier) so that pairs confirmed
    // to deadlock receive substantially higher scores.
    for (size_t i = 0; i < locks_acquired.size(); ++i) {
        for (size_t j = i + 1; j < locks_acquired.size(); ++j) {
            const std::string pk = makePairKey(locks_acquired[i], locks_acquired[j]);
            double new_val = (pair_conflicts_[pk] += 1.0);

            // Track running maximum so normalisation is always up-to-date.
            if (new_val > max_conflict_score_) {
                max_conflict_score_ = new_val;
            }

            // Evict when the map is too large (remove the entry with the lowest
            // count to keep the most significant conflict pairs).
            if (pair_conflicts_.size() > config_.max_conflict_pairs) {
                auto it_min = std::min_element(
                    pair_conflicts_.begin(), pair_conflicts_.end(),
                    [](const auto& a, const auto& b) {
                        return a.second < b.second;
                    });
                pair_conflicts_.erase(it_min);
            }
        }
    }
}

/**
 * @brief Record Deadlock.
 * @param[in] keys Input parameter.
 * @details Calls: empty(), lk(), size(), makePairKey(), std::min_element(), begin(), end(), erase().
 */
void DeadlockPredictor::recordDeadlock(const std::vector<std::string>& keys) {
    if (keys.empty()) {
        return;
    }

    std::lock_guard<std::mutex> lk(mutex_);

    prediction_score_cache_.clear();
    ++deadlock_count_;

    // Apply a higher weight to pairs that participated in a real deadlock.
    for (size_t i = 0; i < keys.size(); ++i) {
        for (size_t j = i + 1; j < keys.size(); ++j) {
            const std::string pk = makePairKey(keys[i], keys[j]);
            double new_val = (pair_conflicts_[pk] += config_.deadlock_weight_multiplier);

            // Track running maximum so normalisation is always up-to-date.
            if (new_val > max_conflict_score_) {
                max_conflict_score_ = new_val;
            }

            // Apply the same eviction policy as recordTransaction() to keep the
            // map bounded and prevent unbounded memory growth.
            if (pair_conflicts_.size() > config_.max_conflict_pairs) {
                auto it_min = std::min_element(
                    pair_conflicts_.begin(), pair_conflicts_.end(),
                    [](const auto& a, const auto& b) {
                        return a.second < b.second;
                    });
                // If we are evicting the entry whose value equals max_conflict_score_,
                // we need to recompute the max from the remaining entries.
                double evicted_val = it_min->second;
                pair_conflicts_.erase(it_min);
                if (evicted_val >= max_conflict_score_) {
                    max_conflict_score_ = 0.0;
                    for (const auto& [_, v] : pair_conflicts_) {
                        if (v > max_conflict_score_) {
                          max_conflict_score_ = v;
                        }
                    }
                }
            }
        }
    }

    // Mark any matching stored patterns as deadlocked.
    for (auto& p : patterns_) {
        // Check whether the pattern contains all keys in the deadlock cycle.
        bool all_present = true;
        for (const auto& k : keys) {
            if (std::find(p.keys.begin(), p.keys.end(), k) == p.keys.end()) {
                all_present = false;
                break;
            }
        }
        if (all_present) {
            p.was_deadlocked = true;
        }
    }
}

// ── Prediction API ────────────────────────────────────────────────────────────

double DeadlockPredictor::predictDeadlockProbability(
        const std::vector<std::string>& proposed_locks,
        const std::set<TransactionId>&  active_transactions) const
{
    /**
     * @brief Lk.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lk(mutex_);

    if (transaction_count_ < config_.min_samples_for_prediction ||
        proposed_locks.empty()) {
        return 0.0;
    }

    prediction_key_scratch_.clear();
    for (const auto& key : proposed_locks) {
        const auto length = static_cast<uint32_t>(key.size());
        prediction_key_scratch_.append(
            reinterpret_cast<const char*>(&length), sizeof(length));
        prediction_key_scratch_.append(key);
    }

    double score = 0.0;
    const auto cached = prediction_score_cache_.find(prediction_key_scratch_);
    if (cached != prediction_score_cache_.end()) {
        score = cached->second;
    } else {
        score = computeConflictScore(proposed_locks);
        constexpr size_t kMaxCachedPredictions = 4096;
        if (prediction_score_cache_.size() < kMaxCachedPredictions) {
            prediction_score_cache_.emplace(prediction_key_scratch_, score);
        }
    }

    if (max_conflict_score_ <= 0.0) {
        return 0.0;
    }

    // Normalise to [0, 1].
    double probability = score / max_conflict_score_;

    // Scale slightly by the number of concurrent active transactions: more
    // concurrent transactions → higher contention.
    if (!active_transactions.empty()) {
        double contention_factor = 1.0 +
            std::log1p(static_cast<double>(active_transactions.size())) * 0.05;
        probability *= contention_factor;
    }

    return std::min(probability, 1.0);
}

std::vector<std::string> DeadlockPredictor::recommendLockOrder(
        const std::vector<std::string>& keys) const
{
    /**
     * @brief Lk.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lk(mutex_);

    if (keys.empty()) {
        return {};
    }

    // Build a "danger score" per key based on how often it has appeared in
    // conflict pairs.  Keys with lower danger scores are safer to acquire first.
    std::unordered_map<std::string, double> danger = {};

    for (const auto& key : keys) {
        danger[key] = 0.0;
    }
    for (const auto& [pair_key, weight] : pair_conflicts_) {
        // pair_key is encoded as "a\x00b" (NUL-byte separator) – split on '\x00'.
        auto sep = pair_key.find('\x00');
        if (sep == std::string::npos) {
          continue;
        }

        std::string a = pair_key.substr(0, sep);
        std::string b = pair_key.substr(sep + 1);

        if (danger.count(a)) {
          danger[a] += weight;
        }
        if (danger.count(b)) {
          danger[b] += weight;
        }
    }

    /**
     * @brief Sort: lower danger → acquire earlier; break ties lexicographically.
     * @param[in] keys Input parameter.
     * @return Return value.
     */
    std::vector<std::string> result(keys);
    std::sort(result.begin(), result.end(),
              [&](const std::string& x, const std::string& y) {
                  double dx = danger.count(x) ? danger.at(x) : 0.0;
                  double dy = danger.count(y) ? danger.at(y) : 0.0;
                  if (dx != dy) {
                    return dx < dy;
                  }
                  return x < y;
              });
    return result;
}

std::chrono::milliseconds DeadlockPredictor::recommendTimeout(
        const std::vector<std::string>& keys) const
{
    /**
     * @brief Lk.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lk(mutex_);

    if (keys.empty()) {
        return config_.min_recommended_timeout;
    }

    // Collect all observed hold times for the requested keys.
    std::vector<std::chrono::microseconds> samples = {};

    for (const auto& key : keys) {
        auto it = hold_times_.find(key);
        if (it != hold_times_.end()) {
            samples.insert(samples.end(), it->second.begin(), it->second.end());
        }
    }

    if (samples.empty()) {
        return config_.min_recommended_timeout;
    }

    auto p_us = percentile(std::move(samples), config_.timeout_percentile);

    // Convert to milliseconds, add a 2× safety margin.
    auto timeout_ms = std::chrono::duration_cast<std::chrono::milliseconds>(p_us) * 2;

    if (timeout_ms < config_.min_recommended_timeout) {
        return config_.min_recommended_timeout;
    }
    if (timeout_ms > config_.max_recommended_timeout) {
        return config_.max_recommended_timeout;
    }
    return timeout_ms;
}

// ── Introspection ─────────────────────────────────────────────────────────────

size_t DeadlockPredictor::recordedTransactionCount() const {
    /**
     * @brief Lk.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lk(mutex_);
    return static_cast<size_t>(transaction_count_);
}

size_t DeadlockPredictor::recordedDeadlockCount() const {
    /**
     * @brief Lk.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lk(mutex_);
    return static_cast<size_t>(deadlock_count_);
}

std::vector<DeadlockPredictor::LockPattern> DeadlockPredictor::getPatterns() const {
    /**
     * @brief Lk.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lk(mutex_);
    return {patterns_.begin(), patterns_.end()};
}

/**
 * @brief Reset the modification detection flag.
 * @details Calls: lk(), clear().
 */
void DeadlockPredictor::reset() {
    std::lock_guard<std::mutex> lk(mutex_);
    patterns_.clear();
    pair_conflicts_.clear();
    prediction_score_cache_.clear();
    hold_times_.clear();
    deadlock_count_   = 0;
    transaction_count_ = 0;
    max_conflict_score_ = 0.0;
}

// ── Internal helpers ──────────────────────────────────────────────────────────

/**
 * @brief static
 * @param[in] a Input parameter.
 * @param[in] b Input parameter.
 * @return Return value.
 * @details Implements makePairKey without additional internal calls.
 */
std::string DeadlockPredictor::makePairKey(const std::string& a, const std::string& b) {
    // Use NUL byte (ASCII 0) as separator so keys containing ':' are unambiguous.
    if (a <= b) {
        return a + '\x00' + b;
    }
    return b + '\x00' + a;
}

double DeadlockPredictor::computeConflictScore(
        const std::vector<std::string>& keys) const
{
    double score = 0.0;
    size_t max_pair_key_size = 0;
    for (size_t i = 0; i < keys.size(); ++i) {
        for (size_t j = i + 1; j < keys.size(); ++j) {
            max_pair_key_size = std::max(
                max_pair_key_size, keys[i].size() + keys[j].size() + 1);
        }
    }

    // Reuse a bounded buffer across predictions; avoid retaining memory for unusually long keys.
    constexpr size_t kMaxRetainedPairKeySize = 256;
    std::string temporary_pair_key;
    std::string& pair_key = max_pair_key_size <= kMaxRetainedPairKeySize
        ? conflict_key_scratch_
        : temporary_pair_key;
    pair_key.clear();
    if (pair_key.capacity() < max_pair_key_size) {
        pair_key.reserve(max_pair_key_size);
    }
    for (size_t i = 0; i < keys.size(); ++i) {
        for (size_t j = i + 1; j < keys.size(); ++j) {
            pair_key.clear();
            if (keys[i] <= keys[j]) {
                pair_key.append(keys[i]);
                pair_key.push_back('\0');
                pair_key.append(keys[j]);
            } else {
                pair_key.append(keys[j]);
                pair_key.push_back('\0');
                pair_key.append(keys[i]);
            }
            auto it = pair_conflicts_.find(pair_key);
            if (it != pair_conflicts_.end()) {
                score += it->second;
            }
        }
    }
    return score;
}

/**
 * @brief static
 * @param[in] values Input parameter.
 * @param[in] p Input parameter.
 * @return Return value.
 */
std::chrono::microseconds DeadlockPredictor::percentile(
        std::vector<std::chrono::microseconds> values, int p)
{
    if (values.empty()) {
        return std::chrono::microseconds{0};
    }
    std::sort(values.begin(), values.end());
    // Clamp p to [0, 100].
    p = std::max(0, std::min(100, p));
    // p == 0 → return the minimum (first element after sort).
    if (p == 0) {
        return values.front();
    }
    size_t idx = static_cast<size_t>(
        std::ceil(static_cast<double>(p) / 100.0 *
                  static_cast<double>(values.size())) - 1);
    idx = std::min(idx, values.size() - 1);
    return values[idx];
}

} // namespace themis
