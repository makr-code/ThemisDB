/**
 * @file resp_protocol.h
 * @brief Binary-safe RESP2/RESP3 command framing and response encoding helpers.
 */
#pragma once

#include <cstddef>
#include <deque>
#include <span>
#include <string>
#include <vector>

namespace themis::network {

/// @brief One parsed RESP command array; values remain binary-safe.
struct RespParsedCommand {
  std::vector<std::string> values;
};

/**
 * @brief Incremental, bounded RESP array parser used by the production
 * listener.
 *
 * `feed()` is not thread-safe. Bytes may contain fragmented or coalesced
 * commands and are retained only until complete commands can be published.
 * Oversized frames and non-array/non-bulk command elements are permanent
 * parser failures; callers must close the transport rather than resynchronize.
 */
class RespCommandParser {
public:
  struct Limits {
    std::size_t max_frame_bytes = 256 * 1024;
    std::size_t max_arguments = 16;
    std::size_t max_argument_bytes = 64 * 1024;
  };

  /// @brief Construct an empty parser with bounded admission limits.
  explicit RespCommandParser(Limits limits = {});

  /**
   * @brief Append bytes and emit every complete command in wire order.
   * @param bytes Socket chunk; arbitrary fragmentation and pipelining allowed.
   * @param commands Complete commands appended in order.
   * @return False on a protocol or limit failure; `error()` contains the
   *         stable diagnostic.
   * @note No incomplete command bytes are discarded on a normal return.
   */
  [[nodiscard]] bool feed(std::span<const char> bytes,
                          std::vector<RespParsedCommand> &commands);

  [[nodiscard]] const std::string &error() const noexcept;

private:
  struct FramePrefix {
    std::size_t offset = 0;
    std::size_t array_count = 0;
    std::vector<std::string> values;
  };

  [[nodiscard]] bool parseOne(bool final, RespParsedCommand &command,
                              std::size_t &consumed);
  [[nodiscard]] bool fail(std::string message);

  Limits limits_;
  std::string buffer_;
  std::string error_;
};

/**
 * @brief Encode the bounded subset of RESP3 replies published by this pilot.
 *
 * Returned buffers contain no framing state and may be queued for asynchronous
 * writes. Allocation failures propagate as exceptions.
 */
class RespReplyEncoder {
public:
  [[nodiscard]] static std::string simple(std::string_view value);
  [[nodiscard]] static std::string error(std::string_view code,
                                         std::string_view message);
  [[nodiscard]] static std::string bulk(std::string_view value);
  [[nodiscard]] static std::string nullBulk();
  [[nodiscard]] static std::string hello();
};

} // namespace themis::network
