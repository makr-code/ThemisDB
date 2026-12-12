#include "sharding/detail/tensor_fragment_stream_framer.h"

#include <gtest/gtest.h>

#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using themis::sharding::detail::TensorFragmentStreamFramer;
using Frame = std::pair<std::string, bool>;

TEST(TensorFragmentStreamFramer, CoalescesThousandsOfSmallSourceChunks) {
    const std::string input(4097, 'x');
    TensorFragmentStreamFramer framer(input.size(), 5);
    std::vector<Frame> frames;
    const auto emit = [&frames](std::span<const char> bytes, bool final) {
        frames.emplace_back(bytes.empty() ? std::string{} :
                            std::string(bytes.data(), bytes.size()), final);
    };
    for (const auto& byte : input) {
        framer.append(std::span<const char>(&byte, 1), emit);
    }
    framer.finish(emit);
    ASSERT_EQ(frames.size(), 820U);
    std::string result;
    for (std::size_t i = 0; i < frames.size(); ++i) {
        result += frames[i].first;
        EXPECT_EQ(frames[i].second, i + 1 == frames.size());
        EXPECT_EQ(frames[i].first.size(), i + 1 == frames.size() ? 2U : 5U);
    }
    EXPECT_EQ(result, input);
}

TEST(TensorFragmentStreamFramer, SplitsLargeChunksAndEmitsEmptyStream) {
    std::vector<Frame> frames;
    const auto emit = [&frames](std::span<const char> bytes, bool final) {
        frames.emplace_back(bytes.empty() ? std::string{} :
                            std::string(bytes.data(), bytes.size()), final);
    };
    TensorFragmentStreamFramer framer(6, 3);
    const std::string input = "abcdef";
    framer.append(input, emit);
    framer.finish(emit);
    ASSERT_EQ(frames.size(), 2U);
    EXPECT_EQ(frames[0], Frame("abc", false));
    EXPECT_EQ(frames[1], Frame("def", true));

    frames.clear();
    TensorFragmentStreamFramer empty(0, 3);
    empty.finish(emit);
    ASSERT_EQ(frames.size(), 1U);
    EXPECT_EQ(frames[0], Frame("", true));
}

TEST(TensorFragmentStreamFramer, RejectsShortAndOverlongStreams) {
    const auto emit = [](std::span<const char>, bool) {};
    TensorFragmentStreamFramer short_stream(3, 5);
    const std::string short_data = "ab";
    short_stream.append(short_data, emit);
    EXPECT_THROW(short_stream.finish(emit), std::runtime_error);

    TensorFragmentStreamFramer long_stream(3, 5);
    const std::string long_data = "abcd";
    EXPECT_THROW(long_stream.append(long_data, emit), std::length_error);
    EXPECT_THROW(TensorFragmentStreamFramer(1, 0), std::invalid_argument);
}

TEST(TensorFragmentStreamFramer, PropagatesSinkFailure) {
    TensorFragmentStreamFramer framer(1, 1);
    const std::string input = "x";
    EXPECT_THROW(framer.append(input, [](std::span<const char>, bool) {
        throw std::runtime_error("sink failed");
    }), std::runtime_error);
}

} // namespace
