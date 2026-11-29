#pragma once

#include <bit>
#include <cstdint>
#include <limits>

namespace themis::llm::detail {

// Inspect IEEE 754 exponent bits: -ffast-math can optimize away std::isfinite.
inline bool embeddingFinite(float value) {
    static_assert(sizeof(float) == sizeof(std::uint32_t) &&
                  std::numeric_limits<float>::is_iec559);
    return (std::bit_cast<std::uint32_t>(value) & 0x7f800000u) != 0x7f800000u;
}

inline bool embeddingFinite(double value) {
    static_assert(sizeof(double) == sizeof(std::uint64_t) &&
                  std::numeric_limits<double>::is_iec559);
    return (std::bit_cast<std::uint64_t>(value) & UINT64_C(0x7ff0000000000000)) !=
           UINT64_C(0x7ff0000000000000);
}

} // namespace themis::llm::detail
