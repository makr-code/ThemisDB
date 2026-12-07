/**
 * @file hlc.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


// Copyright 2025 ThemisDB
// Licensed under MIT License

#pragma once

#include <chrono>
#include <cstdint>
#include <atomic>
#include <stdexcept>
#include <string>

namespace themis {

/**
 * @brief Hybrid Logical Clock (HLC) Timestamp
 *
 * A compact 64-bit representation combining physical time and a logical counter:
 *   - Upper 44 bits: wall-clock milliseconds since Unix epoch (~557 years of range)
 *   - Lower 20 bits: logical counter (up to 1,048,575 events per millisecond)
 *
 * This layout guarantees:
 *   - Monotonically increasing values across all nodes that exchange messages
 *   - Total ordering of events on a single node
 *   - Efficient big-endian byte encoding for key-sorted MVCC version lookups
 *
 * Based on: Kulkarni et al. (2014) "Logical Physical Clocks and Consistent Snapshots
 * in Globally Distributed Databases" - HotDep '14.
 */
struct HLCTimestamp {
    uint64_t value{0};  // Encoded (physical_ms << 20) | logical

    // Backwards-compatibility fields (older code used named aggregate init)
    // These are kept in sync with `value` when constructors are used.
    uint64_t wall_clock_ms{0};
    uint32_t logical_clock{0};

    static constexpr uint32_t LOGICAL_BITS = 20;
    static constexpr uint64_t LOGICAL_MASK = (1ULL << LOGICAL_BITS) - 1;
    static constexpr uint64_t MAX_LOGICAL  = LOGICAL_MASK;
    static constexpr uint64_t MAX_PHYSICAL_MS = (1ULL << 44) - 1;

    HLCTimestamp() = default;
    explicit HLCTimestamp(uint64_t v) : value(v) {
        wall_clock_ms = (value >> LOGICAL_BITS);
        logical_clock = static_cast<uint32_t>(value & LOGICAL_MASK);
    }

    /**
     * Backwards-compatible constructor used by older tests: HLCTimestamp(physical, logical)
     */
    HLCTimestamp(uint64_t physical_ms, uint32_t logical_cnt)
        : value((physical_ms << LOGICAL_BITS) | (static_cast<uint64_t>(logical_cnt) & LOGICAL_MASK)),
          wall_clock_ms(physical_ms), logical_clock(logical_cnt) {}

    // Note: avoid user-defined converting constructors so that designated
    // initializers (C-style designators) remain usable in tests. Use helper
    // factory methods for encoded construction.

    /** Physical component (wall-clock milliseconds since Unix epoch) */
    uint64_t physical() const { return (value != 0) ? (value >> LOGICAL_BITS) : wall_clock_ms; }

    /** Logical component (tie-breaker within the same millisecond) */
    uint32_t logical() const { return (value != 0) ? static_cast<uint32_t>(value & LOGICAL_MASK) : logical_clock; }

    /** Backwards-compat wrapper names expected by tests */
    uint64_t getPhysicalTime() const { return physical(); }
    uint32_t getLogicalCounter() const { return logical(); }

    /** Build an HLCTimestamp from physical and logical components */
    static HLCTimestamp from(uint64_t physical_ms, uint32_t logical_counter) {
        HLCTimestamp t;
        t.value = (physical_ms << LOGICAL_BITS) | (static_cast<uint64_t>(logical_counter) & LOGICAL_MASK);
        t.wall_clock_ms = physical_ms;
        t.logical_clock = logical_counter;
        return t;
    }

    /**
     * @brief Convert a positive Unix nanosecond timestamp to the exact HLC layout.
     * @param unix_time_ns Positive signed nanoseconds since the Unix epoch.
     * @return HLC with physical milliseconds equal to `ns / 1,000,000` and
     *         logical counter equal to `ns % 1,000,000`.
     * @throws std::invalid_argument if the value is non-positive or its
     *         physical component cannot be represented by the 44-bit HLC field.
     * @note This preserves the integer timestamp; it does not make it unique
     *       or establish a stable source identity.
     */
    [[nodiscard]] static HLCTimestamp fromUnixNanoseconds(int64_t unix_time_ns) {
        if (unix_time_ns <= 0) {
            throw std::invalid_argument("HLC nanosecond timestamp must be positive");
        }
        constexpr uint64_t kNanosecondsPerMillisecond = 1'000'000;
        const auto timestamp = static_cast<uint64_t>(unix_time_ns);
        const auto physical_ms = timestamp / kNanosecondsPerMillisecond;
        const auto logical = timestamp % kNanosecondsPerMillisecond;
        if (physical_ms > MAX_PHYSICAL_MS || logical > MAX_LOGICAL) {
            throw std::invalid_argument("HLC nanosecond timestamp is outside the representable range");
        }
        return from(physical_ms, static_cast<uint32_t>(logical));
    }

    bool operator<(const HLCTimestamp& o)  const { return value <  o.value; }
    bool operator<=(const HLCTimestamp& o) const { return value <= o.value; }
    bool operator>(const HLCTimestamp& o)  const { return value >  o.value; }
    bool operator>=(const HLCTimestamp& o) const { return value >= o.value; }
    bool operator==(const HLCTimestamp& o) const { return value == o.value; }
    bool operator!=(const HLCTimestamp& o) const { return value != o.value; }

    /**
     * @brief Encode timestamp as 8 big-endian bytes for use in RocksDB keys.
     *
     * Big-endian encoding ensures lexicographic key order matches chronological
     * order, which is required for correct MVCC range scans.
     */
    void encodeToBytes(uint8_t out[8]) const {
        uint64_t v = value;
        for (int i = 7; i >= 0; --i) {
            out[i] = static_cast<uint8_t>(v & 0xFF);
            v >>= 8;
        }
    }

    /** Decode 8 big-endian bytes back into an HLCTimestamp. */
    static HLCTimestamp decodeFromBytes(const uint8_t in[8]) {
        uint64_t v = 0;
        for (int i = 0; i < 8; ++i) {
            v = (v << 8) | in[i];
        }
        return HLCTimestamp(v);
    }

    /**
     * @brief Encode to an 8-byte string (for key construction).
     *
     * Produces a fixed-width, big-endian byte string that compares
     * correctly with memcmp / RocksDB's default bytewise comparator.
     */
    std::string encodeToString() const {
        std::string s(8, '\0');
        uint64_t v = value;
        for (int i = 7; i >= 0; --i) {
            s[i] = static_cast<char>(v & 0xFF);
            v >>= 8;
        }
        return s;
    }

    /** Decode from an 8-byte string produced by encodeToString(). */
    static HLCTimestamp decodeFromString(const std::string& s) {
        if (s.size() < 8) return HLCTimestamp{};
        uint64_t v = 0;
        for (int i = 0; i < 8; ++i) {
            v = (v << 8) | static_cast<uint8_t>(s[i]);
        }
        return HLCTimestamp(v);
    }

    /** Human-readable representation: "<physical_ms>.<logical>" */
    std::string toString() const;
};

/**
 * @brief Hybrid Logical Clock
 *
 * Thread-safe monotonic clock that combines wall-clock time with a logical
 * counter to provide a total order of events, even across nodes that exchange
 * HLC-stamped messages.
 *
 * API:
 *   now()             - generate a new timestamp for a local event
 *   update(received)  - advance the clock on receiving a remote timestamp
 *   peek()            - read the current timestamp without advancing it
 */
class HybridLogicalClock {
public:
    HybridLogicalClock();

    /**
     * @brief Generate a new timestamp for a local event.
     *
     * Guarantees: returned value > every previous value returned by this instance.
     */
    HLCTimestamp now();

    /**
     * @brief Advance the clock after receiving a message with timestamp @p received.
     *
     * Updates the clock to be strictly greater than both the local clock and
     * the received timestamp, then returns the new local timestamp.
     */
    HLCTimestamp update(HLCTimestamp received);

    /**
     * @brief Read the current timestamp without advancing it.
     *
     * The returned value reflects the last call to now() or update().
     */
    HLCTimestamp peek() const;

private:
    // Single atomic state encodes the full HLCTimestamp value:
    //   bits 63..20 = physical milliseconds since Unix epoch
    //   bits 19.. 0 = logical counter
    // All three public methods (now/update/peek) operate with CAS loops,
    // eliminating the mutex and allowing lock-free reads via peek().
    std::atomic<uint64_t> state_{0};

    static uint64_t wallClockMs();
    HLCTimestamp advanceTo(uint64_t phys_ms);
};

} // namespace themis
