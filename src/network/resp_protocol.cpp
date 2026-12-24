/**
 * @file resp_protocol.cpp
 * @brief Production RESP3 command parser and encoder.
 */

#include "network/resp_protocol.h"

#include <charconv>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>

namespace themis::network {
namespace {

std::optional<std::size_t> parsePositiveLength(const std::string &buffer,
                                               std::size_t begin,
                                               std::size_t end) {
  if (end == begin) {
    return std::nullopt;
  }
  std::size_t result = 0;
  const auto parsed =
      std::from_chars(buffer.data() + begin, buffer.data() + end, result);
  if (parsed.ec != std::errc{} || parsed.ptr != buffer.data() + end) {
    return std::nullopt;
  }
  return result;
}

std::string sanitize(std::string_view value) {
  std::string output(value);
  for (char &ch : output) {
    if (ch == '\r' || ch == '\n') {
      ch = ' ';
    }
  }
  return output;
}

} // namespace

RespCommandParser::RespCommandParser(Limits limits) : limits_(limits) {
  if (limits_.max_frame_bytes == 0 || limits_.max_arguments == 0 ||
      limits_.max_argument_bytes == 0) {
    throw std::invalid_argument("RESP parser limits must be nonzero");
  }
}

bool RespCommandParser::feed(std::span<const char> bytes,
                             std::vector<RespParsedCommand> &commands) {
  if (!error_.empty()) {
    return false;
  }

  std::size_t input_offset = 0;
  do {
    const auto available = limits_.max_frame_bytes - buffer_.size();
    if (available == 0) {
      return fail("RESP frame exceeds configured limit");
    }
    const auto appended = std::min(available, bytes.size() - input_offset);
    if (appended != 0) {
      buffer_.append(bytes.data() + input_offset, appended);
      input_offset += appended;
    }

    while (!buffer_.empty()) {
      RespParsedCommand command;
      std::size_t consumed = 0;
      if (!parseOne(false, command, consumed)) {
        return false;
      }
      if (consumed == 0) {
        break;
      }
      commands.push_back(std::move(command));
      buffer_.erase(0, consumed);
    }
  } while (input_offset < bytes.size());
  return true;
}

bool RespCommandParser::parseOne(bool, RespParsedCommand &command,
                                 std::size_t &consumed) {
  if (buffer_.empty()) {
    return true;
  }
  if (buffer_[0] != '*') {
    return fail("RESP command must be an array of bulk strings");
  }
  const auto array_end = buffer_.find("\r\n");
  if (array_end == std::string::npos) {
    return true;
  }
  const auto count = parsePositiveLength(buffer_, 1, array_end);
  if (!count || *count == 0 || *count > limits_.max_arguments) {
    return fail("RESP command argument count is invalid or too large");
  }
  std::size_t offset = array_end + 2;
  command.values.reserve(*count);
  std::size_t frame_size = offset;
  for (std::size_t index = 0; index < *count; ++index) {
    if (offset >= buffer_.size()) {
      return true;
    }
    if (buffer_[offset] != '$') {
      return fail("RESP command elements must be bulk strings");
    }
    const auto length_end = buffer_.find("\r\n", offset + 1);
    if (length_end == std::string::npos) {
      return true;
    }
    const auto length = parsePositiveLength(buffer_, offset + 1, length_end);
    if (!length || *length > limits_.max_argument_bytes) {
      return fail("RESP bulk string length is invalid or too large");
    }
    const std::size_t data_begin = length_end + 2;
    if (*length > limits_.max_frame_bytes ||
        data_begin > limits_.max_frame_bytes ||
        *length > limits_.max_frame_bytes - data_begin) {
      return fail("RESP frame exceeds configured limit");
    }
    if (buffer_.size() < data_begin + *length + 2) {
      return true;
    }
    if (buffer_[data_begin + *length] != '\r' ||
        buffer_[data_begin + *length + 1] != '\n') {
      return fail("RESP bulk string terminator is invalid");
    }
    command.values.emplace_back(buffer_.substr(data_begin, *length));
    offset = data_begin + *length + 2;
    frame_size = offset;
    if (frame_size > limits_.max_frame_bytes) {
      return fail("RESP frame exceeds configured limit");
    }
  }
  consumed = frame_size;
  return true;
}

bool RespCommandParser::fail(std::string message) {
  error_ = std::move(message);
  buffer_.clear();
  return false;
}

const std::string &RespCommandParser::error() const noexcept { return error_; }

std::string RespReplyEncoder::simple(std::string_view value) {
  return "+" + sanitize(value) + "\r\n";
}

std::string RespReplyEncoder::error(std::string_view code,
                                    std::string_view message) {
  return "-" + std::string(code) + " " + sanitize(message) + "\r\n";
}

std::string RespReplyEncoder::bulk(std::string_view value) {
  return "$" + std::to_string(value.size()) + "\r\n" + std::string(value) +
         "\r\n";
}

std::string RespReplyEncoder::nullBulk() { return "_\r\n"; }

std::string RespReplyEncoder::hello() {
#ifdef THEMIS_VERSION_STRING
  constexpr std::string_view version = THEMIS_VERSION_STRING;
#else
  constexpr std::string_view version = "unknown";
#endif
  return "%7\r\n"
         "+server\r\n+themisdb\r\n"
         "+version\r\n$" +
         std::to_string(version.size()) + "\r\n" + std::string(version) +
         "\r\n"
         "+proto\r\n:3\r\n"
         "+id\r\n:0\r\n"
         "+mode\r\n+standalone\r\n"
         "+role\r\n+primary\r\n"
         "+modules\r\n*0\r\n";
}

} // namespace themis::network
