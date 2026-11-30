/**
 * @file query_resource_limits.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.15
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include <cstddef>
#include <cstdint>
#include <chrono>
#include <limits>

namespace themis {
namespace query {

struct QueryResourceLimits {
    /// Zero means no row-count limit.
    size_t max_rows = 0;

    /// Zero means no limit; otherwise this caps caller-reported row-byte estimates.
    size_t max_memory_bytes = 0;

    /// Zero means no timeout.
    uint32_t timeout_ms = 0;
};

/**
 * @brief Tracks caller-reported row usage and elapsed time for one query.
 * @note Row and byte counters saturate at the maximum representable size. Byte
 *       accounting uses caller-provided estimates; it does not measure actual
 *       or peak heap usage. Callers must check before materializing rows for
 *       the guard to bound that work.
 */
class QueryResourceGuard {
public:
    /**
     * @brief Query Resource Guard.
     * @param[in] limits Input parameter.
     * @return Return value.
     */
    explicit QueryResourceGuard(const QueryResourceLimits& limits)
        : limits_(limits)
        , row_count_(0)
        , memory_bytes_(0)
        , start_(std::chrono::steady_clock::now())
    {}

    /**
     * @brief Checks whether the configured timeout has elapsed.
     * @return True when a non-zero timeout has elapsed; otherwise false.
     */
    [[nodiscard]] bool isTimedOut() const noexcept {
        if (limits_.timeout_ms == 0) {
          return false;
        }
        auto elapsed = std::chrono::steady_clock::now() - start_;
        return std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count()
               >= static_cast<long long>(limits_.timeout_ms);
    }

    enum class Violation { None, RowLimit, MemoryLimit, Timeout };

    /**
     * @brief Accounts for one attempted row and checks its resource budget.
     * @param row_bytes Caller-estimated bytes for the row; this is not measured
     *        heap usage.
     * @return Timeout takes precedence, followed by row-count then byte-limit
     *         violations. The attempted row is counted even when rejected.
     * @note Counters saturate rather than wrapping on size_t overflow.
     */
    [[nodiscard]] Violation checkRow(size_t row_bytes = 0) noexcept {
        const auto max_size = (std::numeric_limits<size_t>::max)();
        const bool row_limit_exceeded =
            limits_.max_rows > 0 && row_count_ >= limits_.max_rows;
        if (row_count_ < max_size) {
            ++row_count_;
        }

        const bool memory_limit_exceeded =
            limits_.max_memory_bytes > 0 &&
            (memory_bytes_ > limits_.max_memory_bytes ||
             (memory_bytes_ <= limits_.max_memory_bytes &&
              row_bytes > limits_.max_memory_bytes - memory_bytes_));
        memory_bytes_ = row_bytes > max_size - memory_bytes_
            ? max_size
            : memory_bytes_ + row_bytes;

        if (isTimedOut()) {
          return Violation::Timeout;
        }
        if (row_limit_exceeded)
            return Violation::RowLimit;
        if (memory_limit_exceeded)
            return Violation::MemoryLimit;
        return Violation::None;
    }

    /// @return Number of attempted rows, saturated at size_t maximum.
    size_t rowCount()    const noexcept { return row_count_; }
    /// @return Sum of caller-reported row-byte estimates, saturated at size_t maximum.
    size_t memoryBytes() const noexcept { return memory_bytes_; }
    /// @return Milliseconds elapsed since this guard was constructed.
    uint64_t elapsedMs() const noexcept {
        auto elapsed = std::chrono::steady_clock::now() - start_;
        return static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count());
    }

    /// @return The immutable limits used by this guard.
    const QueryResourceLimits& limits() const noexcept { return limits_; }

private:
    QueryResourceLimits limits_;
    size_t row_count_{0};
    size_t memory_bytes_{0};
    std::chrono::steady_clock::time_point start_;
};

} // namespace query
} // namespace themis
