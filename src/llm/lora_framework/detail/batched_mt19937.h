#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <random>
#include <span>

#ifdef __AVX2__
#include <immintrin.h>
#endif

namespace themis::llm::lora::detail {

// Private initialization engine: the standard MT19937 sequence, with independent
// twist/tempering operations batched so SIMD does not change the random stream.
class BatchedMt19937 {
public:
    using result_type = std::uint32_t;

    explicit BatchedMt19937(result_type seed) noexcept {
        state_[0] = seed;
        for (std::size_t i = 1; i < state_.size(); ++i) {
            state_[i] = 1812433253u * (state_[i - 1] ^ (state_[i - 1] >> 30)) +
                static_cast<result_type>(i);
        }
    }

    [[nodiscard]] static constexpr result_type min() noexcept { return 0; }
    [[nodiscard]] static constexpr result_type max() noexcept { return UINT32_MAX; }

    [[nodiscard]] result_type operator()() noexcept {
        if (next_ == output_.size()) {
            refill();
        }
        return output_[next_++];
    }

    void fill_uniform(std::span<float> destination, float lower, float upper) {
        std::uniform_real_distribution<float> distribution(lower, upper);
        while (!destination.empty()) {
            if (next_ == output_.size()) {
                refill();
            }
            const auto count = std::min(destination.size(), output_.size() - next_);
            std::size_t i = 0;
#if defined(__AVX2__) && defined(_MSC_VER) && _MSC_VER >= 1944
            // MSVC's canonical float uses the high 24 MT bits. Keep its separate
            // multiply/add rounding and half-open interval, including SIMD tails.
            const auto scale = _mm256_set1_ps(1.0f / 16777216.0f);
            const auto range = _mm256_set1_ps(upper - lower);
            const auto offset = _mm256_set1_ps(lower);
            for (; i + 8 <= count; i += 8) {
                auto bits = _mm256_loadu_si256(
                    reinterpret_cast<const __m256i*>(output_.data() + next_));
                bits = _mm256_srli_epi32(bits, 8);
                auto value = _mm256_mul_ps(_mm256_cvtepi32_ps(bits), scale);
                value = _mm256_add_ps(_mm256_mul_ps(value, range), offset);
                _mm256_storeu_ps(destination.data() + i, value);
                next_ += 8;
            }
#endif
            for (; i < count; ++i) {
                destination[i] = distribution(*this);
            }
            destination = destination.subspan(count);
        }
    }

private:
    void twist_scalar(std::size_t i, std::size_t source) noexcept {
        const auto combined = (state_[i] & 0x80000000u) | (state_[i + 1] & 0x7fffffffu);
        state_[i] = state_[source] ^ (combined >> 1) ^
            ((0u - (combined & 1u)) & 0x9908b0dfu);
    }

    void refill() noexcept {
        std::size_t i = 0;
#ifdef __AVX2__
        const auto upper = _mm256_set1_epi32(static_cast<int>(0x80000000u));
        const auto lower = _mm256_set1_epi32(0x7fffffffu);
        const auto one = _mm256_set1_epi32(1);
        const auto twist = _mm256_set1_epi32(static_cast<int>(0x9908b0dfu));
        const auto twist_block = [&](std::size_t index, std::size_t source) {
            const auto current = _mm256_loadu_si256(
                reinterpret_cast<const __m256i*>(state_.data() + index));
            const auto next = _mm256_loadu_si256(
                reinterpret_cast<const __m256i*>(state_.data() + index + 1));
            const auto combined = _mm256_or_si256(
                _mm256_and_si256(current, upper), _mm256_and_si256(next, lower));
            const auto odd = _mm256_sub_epi32(
                _mm256_setzero_si256(), _mm256_and_si256(combined, one));
            const auto source_state = _mm256_loadu_si256(
                reinterpret_cast<const __m256i*>(state_.data() + source));
            const auto updated = _mm256_xor_si256(source_state, _mm256_xor_si256(
                _mm256_srli_epi32(combined, 1), _mm256_and_si256(odd, twist)));
            _mm256_storeu_si256(reinterpret_cast<__m256i*>(state_.data() + index), updated);
        };
        for (; i + 8 <= 227; i += 8) {
            twist_block(i, i + 397);
        }
#endif
        // The second segment reads already-updated state. Do not batch across
        // the recurrence boundary or the wraparound final element.
        for (; i < 227; ++i) {
            twist_scalar(i, i + 397);
        }
#ifdef __AVX2__
        for (; i + 8 <= 623; i += 8) {
            twist_block(i, i - 227);
        }
#endif
        for (; i < 623; ++i) {
            twist_scalar(i, i - 227);
        }
        const auto combined = (state_[623] & 0x80000000u) | (state_[0] & 0x7fffffffu);
        state_[623] = state_[396] ^ (combined >> 1) ^
            ((0u - (combined & 1u)) & 0x9908b0dfu);

        i = 0;
#ifdef __AVX2__
        for (; i + 8 <= state_.size(); i += 8) {
            auto value = _mm256_loadu_si256(
                reinterpret_cast<const __m256i*>(state_.data() + i));
            value = _mm256_xor_si256(value, _mm256_srli_epi32(value, 11));
            value = _mm256_xor_si256(value, _mm256_and_si256(
                _mm256_slli_epi32(value, 7), _mm256_set1_epi32(static_cast<int>(0x9d2c5680u))));
            value = _mm256_xor_si256(value, _mm256_and_si256(
                _mm256_slli_epi32(value, 15), _mm256_set1_epi32(static_cast<int>(0xefc60000u))));
            value = _mm256_xor_si256(value, _mm256_srli_epi32(value, 18));
            _mm256_storeu_si256(reinterpret_cast<__m256i*>(output_.data() + i), value);
        }
#endif
        for (; i < state_.size(); ++i) {
            auto value = state_[i];
            value ^= value >> 11;
            value ^= (value << 7) & 0x9d2c5680u;
            value ^= (value << 15) & 0xefc60000u;
            value ^= value >> 18;
            output_[i] = value;
        }
        next_ = 0;
    }

    std::array<result_type, 624> state_{};
    std::array<result_type, 624> output_{};
    std::size_t next_ = 624;
};

} // namespace themis::llm::lora::detail
