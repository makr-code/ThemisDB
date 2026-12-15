#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>

namespace themis::sharding::detail {

class TensorFragmentStreamFramer {
public:
    TensorFragmentStreamFramer(std::uint64_t size, std::size_t frame_size)
        : size_(size), frame_size_(frame_size) {
        if (frame_size_ == 0) {
            throw std::invalid_argument("tensor fragment frame size is zero");
        }
        pending_.reserve(frame_size_);
    }

    template <typename Emit>
    void append(std::span<const char> bytes, Emit&& emit) {
        if (received_ > size_ || bytes.size() > size_ - received_) {
            throw std::length_error(
                "tensor fragment source exceeded its declared size");
        }
        received_ += bytes.size();
        std::size_t offset = 0;
        while (offset < bytes.size()) {
            const auto count = std::min(frame_size_ - pending_.size(),
                                        bytes.size() - offset);
            pending_.append(bytes.data() + offset, count);
            offset += count;
            if (pending_.size() == frame_size_ ||
                (received_ == size_ && offset == bytes.size())) {
                emit(std::span<const char>(pending_.data(), pending_.size()),
                     received_ == size_ && offset == bytes.size());
                pending_.clear();
            }
        }
    }

    template <typename Emit>
    void finish(Emit&& emit) {
        if (received_ != size_) {
            throw std::runtime_error(
                "tensor fragment stream ended before declared size");
        }
        if (size_ == 0) {
            emit(std::span<const char>{}, true);
        }
    }

private:
    std::uint64_t size_;
    std::uint64_t received_ = 0;
    std::size_t frame_size_;
    std::string pending_;
};

} // namespace themis::sharding::detail
