/**
 * @file postgres_session.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#ifdef THEMIS_ENABLE_POSTGRES_WIRE

#include "server/postgres_session.h"
#include <stdexcept>
#include "query/relational_sql_executor.h"
#include "version.h"
#include <boost/beast/core.hpp>
#include <algorithm>
#include <bit>
#include <charconv>
#include <iostream>
#include <cctype>
#include <cmath>
#include <cstring>
#include <limits>
#include <sstream>
#include <string_view>
#include <iomanip>
#include "utils/logger.h"

namespace {
    [[nodiscard]] std::uint16_t readU16(
        std::span<const uint8_t> bytes,
        std::size_t& offset) {
        if (offset > bytes.size() || bytes.size() - offset < 2) {
            throw std::runtime_error("truncated 16-bit integer");
        }
        const auto value = static_cast<std::uint16_t>(
            (static_cast<std::uint16_t>(bytes[offset]) << 8) |
            static_cast<std::uint16_t>(bytes[offset + 1]));
        offset += 2;
        return value;
    }

    [[nodiscard]] std::uint32_t readU32(
        std::span<const uint8_t> bytes,
        std::size_t& offset) {
        if (offset > bytes.size() || bytes.size() - offset < 4) {
            throw std::runtime_error("truncated 32-bit integer");
        }
        const auto value =
            (static_cast<std::uint32_t>(bytes[offset]) << 24) |
            (static_cast<std::uint32_t>(bytes[offset + 1]) << 16) |
            (static_cast<std::uint32_t>(bytes[offset + 2]) << 8) |
            static_cast<std::uint32_t>(bytes[offset + 3]);
        offset += 4;
        return value;
    }

    [[nodiscard]] std::string readCString(
        std::span<const uint8_t> bytes,
        std::size_t& offset) {
        if (offset > bytes.size()) {
            throw std::runtime_error("invalid C string offset");
        }
        const auto begin = bytes.begin() + static_cast<std::ptrdiff_t>(offset);
        const auto terminator = std::find(begin, bytes.end(), uint8_t{0});
        if (terminator == bytes.end()) {
            throw std::runtime_error("unterminated C string");
        }
        std::string value(
            reinterpret_cast<const char*>(bytes.data() + offset),
            static_cast<std::size_t>(terminator - begin));
        offset += value.size() + 1;
        return value;
    }

    /**
     * @brief Log Current Exception.
     * @param[in] context Input parameter.
     * @details Calls: what().
     */
    void logCurrentException(const char* context) {
        try {
            throw;
        } catch (const std::exception& e) {
            std::cerr << "[PostgresSession] " << context << ": " << e.what() << "\n";
        } catch (...) {
            std::cerr << "[PostgresSession] " << context << ": unknown exception\n";
        }
    }

    [[nodiscard]] std::string normalizedSqlCommand(std::string_view sql) {
        std::string result;
        result.reserve(sql.size());
        bool pending_space = false;
        for (const auto raw : sql) {
            const auto ch = static_cast<unsigned char>(raw);
            if (std::isspace(ch)) {
                pending_space = !result.empty();
                continue;
            }
            if (pending_space) {
                result.push_back(' ');
                pending_space = false;
            }
            result.push_back(
                static_cast<char>(std::toupper(ch)));
        }
        return result;
    }

    [[nodiscard]] bool isServerVersionQuery(std::string_view sql) {
        const auto normalized = normalizedSqlCommand(sql);
        return normalized == "SELECT VERSION()";
    }

    [[nodiscard]] std::string serverVersionIdentity() {
        return "PostgreSQL 14.0 (ThemisDB " THEMIS_VERSION_STRING
            " bounded relational provider)";
    }

    [[nodiscard]] std::uint64_t readBigEndian(
        std::span<const std::uint8_t> bytes,
        std::size_t width) {
        if (bytes.size() != width) {
            throw std::runtime_error(
                "binary PostgreSQL value has the wrong byte length");
        }
        std::uint64_t result = 0;
        for (const auto byte : bytes) {
            result = (result << 8) | byte;
        }
        return result;
    }

    void appendBigEndian(
        std::vector<std::uint8_t>& bytes,
        std::uint64_t value,
        std::size_t width) {
        for (std::size_t index = width; index > 0; --index) {
            bytes.push_back(
                static_cast<std::uint8_t>(
                    (value >> ((index - 1) * 8)) & 0xFFU));
        }
    }

    template <typename T>
    [[nodiscard]] std::string renderFloatingPoint(T value) {
        if (!std::isfinite(value)) {
            throw std::runtime_error(
                "binary PostgreSQL floating-point value is not finite");
        }
        std::array<char, 128> buffer{};
        const auto rendered = std::to_chars(
            buffer.data(),
            buffer.data() + buffer.size(),
            value,
            std::chars_format::general,
            std::numeric_limits<T>::max_digits10);
        if (rendered.ec != std::errc{}) {
            throw std::runtime_error(
                "cannot render binary PostgreSQL floating-point value");
        }
        return std::string(
            buffer.data(),
            static_cast<std::size_t>(
                rendered.ptr - buffer.data()));
    }

    struct ParsedNumeric {
        bool negative = false;
        std::string digits;
        std::int32_t scale = 0;
    };

    [[nodiscard]] ParsedNumeric parseNumeric(const std::string& text) {
        ParsedNumeric result;
        std::size_t offset = 0;
        if (offset < text.size() && (text[offset] == '+' ||
                                    text[offset] == '-')) {
            result.negative = text[offset++] == '-';
        }
        const auto integer_begin = offset;
        while (offset < text.size() && text[offset] >= '0' &&
               text[offset] <= '9') {
            result.digits.push_back(text[offset++]);
        }
        if (integer_begin == offset) {
            if (offset >= text.size() || text[offset] != '.' ||
                offset + 1 >= text.size()) {
                throw std::runtime_error("invalid PostgreSQL numeric value");
            }
        }
        std::int32_t fractional_digits = 0;
        if (offset < text.size() && text[offset] == '.') {
            ++offset;
            const auto fraction_begin = offset;
            while (offset < text.size() && text[offset] >= '0' &&
                   text[offset] <= '9') {
                result.digits.push_back(text[offset++]);
                ++fractional_digits;
            }
            if (fraction_begin == offset) {
                throw std::runtime_error(
                    "invalid PostgreSQL numeric fraction");
            }
        }
        std::int32_t exponent = 0;
        if (offset < text.size() &&
            (text[offset] == 'e' || text[offset] == 'E')) {
            ++offset;
            const auto parsed = std::from_chars(
                text.data() + offset,
                text.data() + text.size(),
                exponent);
            if (parsed.ec != std::errc{} ||
                parsed.ptr != text.data() + text.size()) {
                throw std::runtime_error(
                    "invalid PostgreSQL numeric exponent");
            }
            offset = text.size();
        }
        if (offset != text.size() || result.digits.empty()) {
            throw std::runtime_error("invalid PostgreSQL numeric value");
        }
        result.scale = fractional_digits - exponent;
        if (result.scale < 0) {
            if (static_cast<std::size_t>(-result.scale) >
                32767U - result.digits.size()) {
                throw std::runtime_error(
                    "PostgreSQL numeric exponent is too large");
            }
            result.digits.append(
                static_cast<std::size_t>(-result.scale), '0');
            result.scale = 0;
        }
        if (result.scale > 16383) {
            throw std::runtime_error(
                "PostgreSQL numeric scale is too large");
        }
        while (result.digits.size() > 1 &&
               result.digits.front() == '0') {
            result.digits.erase(result.digits.begin());
        }
        return result;
    }

    [[nodiscard]] std::vector<std::uint8_t> encodeNumeric(
        const std::string& text) {
        const auto parsed = parseNumeric(text);
        auto zero =
            std::all_of(
                parsed.digits.begin(),
                parsed.digits.end(),
                [](char digit) { return digit == '0'; });
        if (zero) {
            std::vector<std::uint8_t> result;
            appendBigEndian(result, 0, 2);  // ndigits
            appendBigEndian(result, 0, 2);  // weight
            appendBigEndian(result, 0, 2);  // positive sign
            appendBigEndian(
                result,
                static_cast<std::uint16_t>(parsed.scale),
                2);
            return result;
        }

        std::string integer;
        std::string fraction;
        if (static_cast<std::size_t>(parsed.scale) >=
            parsed.digits.size()) {
            fraction.assign(
                static_cast<std::size_t>(parsed.scale) -
                    parsed.digits.size(),
                '0');
            fraction += parsed.digits;
            integer = "0";
        } else {
            const std::size_t integer_digits =
                parsed.digits.size() -
                static_cast<std::size_t>(parsed.scale);
            integer = parsed.digits.substr(0, integer_digits);
            fraction = parsed.digits.substr(integer_digits);
        }
        while (integer.size() > 1 && integer.front() == '0') {
            integer.erase(integer.begin());
        }
        if (integer == "0") {
            integer.clear();
        }
        const auto integer_padding =
            integer.empty()
                ? 0
                : (4 - (integer.size() % 4)) % 4;
        const auto fraction_padding =
            (4 - (fraction.size() % 4)) % 4;
        integer.insert(0, integer_padding, '0');
        fraction.append(fraction_padding, '0');
        const auto grouped = integer + fraction;
        if (grouped.size() > 32767U * 4U) {
            throw std::runtime_error(
                "PostgreSQL numeric has too many digit groups");
        }
        const auto integer_groups =
            static_cast<std::int32_t>(integer.size() / 4);
        const auto digit_groups =
            static_cast<std::uint16_t>(grouped.size() / 4);
        std::vector<std::uint8_t> result;
        appendBigEndian(result, digit_groups, 2);
        appendBigEndian(
            result,
            static_cast<std::uint16_t>(
                static_cast<std::int16_t>(integer_groups - 1)),
            2);
        appendBigEndian(
            result,
            parsed.negative ? 0x4000U : 0U,
            2);
        appendBigEndian(
            result,
            static_cast<std::uint16_t>(parsed.scale),
            2);
        for (std::size_t offset = 0;
             offset < grouped.size(); offset += 4) {
            std::uint16_t group = 0;
            const auto parsed_group = std::from_chars(
                grouped.data() + offset,
                grouped.data() + offset + 4,
                group);
            if (parsed_group.ec != std::errc{} ||
                parsed_group.ptr != grouped.data() + offset + 4) {
                throw std::runtime_error(
                    "invalid PostgreSQL numeric digit group");
            }
            appendBigEndian(result, group, 2);
        }
        return result;
    }

    [[nodiscard]] std::string decodeNumeric(
        std::span<const std::uint8_t> bytes) {
        if (bytes.size() < 8 || (bytes.size() - 8) % 2 != 0) {
            throw std::runtime_error(
                "invalid binary PostgreSQL numeric length");
        }
        std::size_t offset = 0;
        const auto group_count = readU16(bytes, offset);
        const auto weight =
            static_cast<std::int16_t>(readU16(bytes, offset));
        const auto sign = readU16(bytes, offset);
        const auto scale = readU16(bytes, offset);
        if (bytes.size() - offset !=
            static_cast<std::size_t>(group_count) * 2) {
            throw std::runtime_error(
                "binary PostgreSQL numeric group count mismatch");
        }
        if (sign != 0 && sign != 0x4000) {
            throw std::runtime_error(
                "non-finite PostgreSQL numeric is not supported");
        }
        if (scale > 16383) {
            throw std::runtime_error(
                "binary PostgreSQL numeric scale is too large");
        }
        if (group_count == 0) {
            return scale == 0
                ? "0"
                : std::string("0.") + std::string(scale, '0');
        }

        std::string grouped;
        grouped.reserve(static_cast<std::size_t>(group_count) * 4);
        for (std::uint16_t index = 0; index < group_count; ++index) {
            const auto group = readU16(bytes, offset);
            if (group >= 10000) {
                throw std::runtime_error(
                    "binary PostgreSQL numeric digit group is invalid");
            }
            std::array<char, 4> rendered{};
            const auto conversion = std::to_chars(
                rendered.data(), rendered.data() + rendered.size(), group);
            const auto count =
                static_cast<std::size_t>(
                    conversion.ptr - rendered.data());
            grouped.append(4 - count, '0');
            grouped.append(rendered.data(), count);
        }
        const std::int64_t decimal_position =
            (static_cast<std::int64_t>(weight) + 1) * 4;
        std::string integer;
        std::string fraction;
        if (decimal_position <= 0) {
            integer = "0";
            fraction.assign(
                static_cast<std::size_t>(-decimal_position), '0');
            fraction += grouped;
        } else if (
            decimal_position >= static_cast<std::int64_t>(grouped.size())) {
            integer = grouped +
                std::string(
                    static_cast<std::size_t>(
                        decimal_position -
                        static_cast<std::int64_t>(grouped.size())),
                    '0');
        } else {
            integer = grouped.substr(
                0, static_cast<std::size_t>(decimal_position));
            fraction = grouped.substr(
                static_cast<std::size_t>(decimal_position));
        }
        while (integer.size() > 1 && integer.front() == '0') {
            integer.erase(integer.begin());
        }
        if (fraction.size() < scale) {
            fraction.append(scale - fraction.size(), '0');
        } else if (fraction.size() > scale) {
            if (std::any_of(
                    fraction.begin() +
                        static_cast<std::ptrdiff_t>(scale),
                    fraction.end(),
                    [](char digit) { return digit != '0'; })) {
                throw std::runtime_error(
                    "binary PostgreSQL numeric exceeds declared scale");
            }
            fraction.resize(scale);
        }
        std::string rendered = integer;
        if (scale > 0) {
            rendered.push_back('.');
            rendered += fraction;
        }
        if (sign == 0x4000) {
            const auto nonzero = std::any_of(
                rendered.begin(),
                rendered.end(),
                [](char ch) { return ch >= '1' && ch <= '9'; });
            if (nonzero) {
                rendered.insert(rendered.begin(), '-');
            }
        }
        return rendered;
    }

    [[nodiscard]] std::int64_t daysFromCivil(
        std::int64_t year,
        unsigned month,
        unsigned day) {
        year -= month <= 2;
        const auto era =
            (year >= 0 ? year : year - 399) / 400;
        const auto year_of_era =
            static_cast<unsigned>(year - era * 400);
        const auto shifted_month =
            month > 2
                ? static_cast<std::int64_t>(month) - 3
                : static_cast<std::int64_t>(month) + 9;
        const auto day_of_year =
            static_cast<unsigned>(
                (153 * shifted_month + 2) / 5 +
                static_cast<std::int64_t>(day) - 1);
        const auto day_of_era =
            year_of_era * 365U +
            year_of_era / 4U -
            year_of_era / 100U +
            day_of_year;
        return era * 146097 + day_of_era - 719468;
    }

    [[nodiscard]] std::string civilDateFromDays(std::int64_t day) {
        day += 719468;
        const auto era =
            (day >= 0 ? day : day - 146096) / 146097;
        const auto day_of_era =
            static_cast<unsigned>(day - era * 146097);
        const auto year_of_era =
            (day_of_era -
             day_of_era / 1460 +
             day_of_era / 36524 -
             day_of_era / 146096) /
            365;
        auto year = static_cast<std::int64_t>(year_of_era) +
            era * 400;
        const auto day_of_year =
            day_of_era -
            (365 * year_of_era +
             year_of_era / 4 -
             year_of_era / 100);
        const auto month_prime =
            (5 * day_of_year + 2) / 153;
        const auto day_of_month =
            day_of_year -
            (153 * month_prime + 2) / 5 +
            1;
        const auto month =
            month_prime + (month_prime < 10 ? 3 : -9);
        year += month <= 2;
        if (year < 1 || year > 9999) {
            throw std::runtime_error(
                "binary PostgreSQL date is outside the supported range");
        }
        std::ostringstream output;
        output.imbue(std::locale::classic());
        output << std::setfill('0')
               << std::setw(4) << year << '-'
               << std::setw(2) << month << '-'
               << std::setw(2) << day_of_month;
        return output.str();
    }

    [[nodiscard]] std::int64_t parseIsoDateDays(
        const std::string& text) {
        if (text.size() != 10 || text[4] != '-' || text[7] != '-') {
            throw std::runtime_error(
                "binary PostgreSQL date requires YYYY-MM-DD");
        }
        unsigned year = 0;
        unsigned month = 0;
        unsigned day = 0;
        const auto y = std::from_chars(
            text.data(), text.data() + 4, year);
        const auto m = std::from_chars(
            text.data() + 5, text.data() + 7, month);
        const auto d = std::from_chars(
            text.data() + 8, text.data() + 10, day);
        if (y.ec != std::errc{} || y.ptr != text.data() + 4 ||
            m.ec != std::errc{} || m.ptr != text.data() + 7 ||
            d.ec != std::errc{} || d.ptr != text.data() + 10 ||
            year == 0 || month < 1 || month > 12 || day < 1 ||
            day > 31) {
            throw std::runtime_error("invalid binary PostgreSQL date");
        }
        const auto current = daysFromCivil(year, month, day);
        if (civilDateFromDays(current) != text) {
            throw std::runtime_error("invalid binary PostgreSQL date");
        }
        return current;
    }

    constexpr std::int64_t kPostgresEpochDay =
        10957;  // 2000-01-01 relative to 1970-01-01

    [[nodiscard]] std::int64_t parseTimestampMicros(
        const std::string& text) {
        if (text.size() < 19 ||
            (text[10] != ' ' && text[10] != 'T') ||
            text[13] != ':' || text[16] != ':') {
            throw std::runtime_error(
                "binary PostgreSQL timestamp requires an ISO date and time");
        }
        const auto days = parseIsoDateDays(text.substr(0, 10));
        int hour = 0;
        int minute = 0;
        int second = 0;
        const auto h = std::from_chars(
            text.data() + 11, text.data() + 13, hour);
        const auto m = std::from_chars(
            text.data() + 14, text.data() + 16, minute);
        const auto s = std::from_chars(
            text.data() + 17, text.data() + 19, second);
        if (h.ec != std::errc{} || h.ptr != text.data() + 13 ||
            m.ec != std::errc{} || m.ptr != text.data() + 16 ||
            s.ec != std::errc{} || s.ptr != text.data() + 19 ||
            hour > 23 || minute > 59 || second > 59) {
            throw std::runtime_error(
                "invalid binary PostgreSQL timestamp time");
        }
        std::uint64_t micros = 0;
        std::size_t offset = 19;
        if (offset < text.size()) {
            if (text[offset++] != '.') {
                throw std::runtime_error(
                    "invalid binary PostgreSQL timestamp fraction");
            }
            const auto fraction_begin = offset;
            std::array<char, 6> fraction{};
            fraction.fill('0');
            std::size_t copied = 0;
            while (offset < text.size() && text[offset] >= '0' &&
                   text[offset] <= '9') {
                if (copied < fraction.size()) {
                    fraction[copied] =
                        text[offset];
                    ++copied;
                } else if (text[offset] != '0') {
                    throw std::runtime_error(
                        "binary PostgreSQL timestamp precision exceeds microseconds");
                }
                ++offset;
            }
            if (fraction_begin == offset) {
                throw std::runtime_error(
                    "invalid binary PostgreSQL timestamp fraction");
            }
            if (offset != text.size()) {
                throw std::runtime_error(
                    "binary PostgreSQL timestamp has trailing text");
            }
            for (const auto digit : fraction) {
                micros = micros * 10 +
                    static_cast<std::uint64_t>(digit - '0');
            }
        }
        return
            (days - kPostgresEpochDay) * 86400000000LL +
            (static_cast<std::int64_t>(hour) * 3600 +
             static_cast<std::int64_t>(minute) * 60 +
             second) *
                1000000LL +
            static_cast<std::int64_t>(micros);
    }

    [[nodiscard]] std::string renderTimestampMicros(
        std::int64_t timestamp) {
        constexpr std::int64_t micros_per_day = 86400000000LL;
        std::int64_t day_offset = timestamp / micros_per_day;
        std::int64_t within_day = timestamp % micros_per_day;
        if (within_day < 0) {
            --day_offset;
            within_day += micros_per_day;
        }
        const auto date =
            civilDateFromDays(kPostgresEpochDay + day_offset);
        const auto hour = within_day / 3600000000LL;
        within_day %= 3600000000LL;
        const auto minute = within_day / 60000000LL;
        within_day %= 60000000LL;
        const auto second = within_day / 1000000LL;
        const auto micros = within_day % 1000000LL;
        std::ostringstream output;
        output.imbue(std::locale::classic());
        output << date << ' '
               << std::setfill('0')
               << std::setw(2) << hour << ':'
               << std::setw(2) << minute << ':'
               << std::setw(2) << second;
        if (micros != 0) {
            output << '.'
                   << std::setw(6) << micros;
            auto rendered = output.str();
            while (rendered.back() == '0') {
                rendered.pop_back();
            }
            return rendered;
        }
        return output.str();
    }

    [[nodiscard]] std::string decodeBinaryParameter(
        std::int32_t oid,
        std::span<const std::uint8_t> bytes) {
        switch (oid) {
            case 16: {
                if (bytes.size() != 1 || bytes.front() > 1) {
                    throw std::runtime_error(
                        "invalid binary PostgreSQL bool");
                }
                return bytes.front() == 1 ? "true" : "false";
            }
            case 21:
                return std::to_string(static_cast<std::int16_t>(
                    readBigEndian(bytes, 2)));
            case 23:
                return std::to_string(static_cast<std::int32_t>(
                    readBigEndian(bytes, 4)));
            case 20:
                return std::to_string(static_cast<std::int64_t>(
                    readBigEndian(bytes, 8)));
            case 700: {
                const auto bits =
                    static_cast<std::uint32_t>(
                        readBigEndian(bytes, 4));
                return renderFloatingPoint(std::bit_cast<float>(bits));
            }
            case 701: {
                const auto bits = readBigEndian(bytes, 8);
                return renderFloatingPoint(std::bit_cast<double>(bits));
            }
            case 1700:
                return decodeNumeric(bytes);
            case 25:
            case 1043:
                if (std::find(
                        bytes.begin(),
                        bytes.end(),
                        std::uint8_t{0}) != bytes.end()) {
                    throw std::runtime_error(
                        "binary PostgreSQL text contains NUL");
                }
                return std::string(
                    reinterpret_cast<const char*>(bytes.data()),
                    bytes.size());
            case 1082:
                return civilDateFromDays(
                    kPostgresEpochDay +
                    static_cast<std::int32_t>(
                        readBigEndian(bytes, 4)));
            case 1114:
                return renderTimestampMicros(
                    static_cast<std::int64_t>(
                        readBigEndian(bytes, 8)));
            default:
                throw std::runtime_error(
                    "PostgreSQL binary parameter OID " +
                    std::to_string(oid) +
                    " is not supported");
        }
    }

    [[nodiscard]] std::vector<std::uint8_t> encodeBinaryValue(
        std::int32_t oid,
        const std::string& text) {
        std::vector<std::uint8_t> result;
        switch (oid) {
            case 16:
                if (text != "true" && text != "t" && text != "TRUE" &&
                    text != "false" && text != "f" && text != "FALSE") {
                    throw std::runtime_error(
                        "invalid PostgreSQL bool result");
                }
                result.push_back(
                    text == "true" || text == "t" || text == "TRUE"
                        ? 1
                        : 0);
                return result;
            case 21: {
                std::int16_t value = 0;
                const auto parsed = std::from_chars(
                    text.data(), text.data() + text.size(), value);
                if (parsed.ec != std::errc{} ||
                    parsed.ptr != text.data() + text.size()) {
                    throw std::runtime_error(
                        "invalid PostgreSQL int2 result");
                }
                appendBigEndian(
                    result,
                    static_cast<std::uint16_t>(value),
                    2);
                return result;
            }
            case 23: {
                std::int32_t value = 0;
                const auto parsed = std::from_chars(
                    text.data(), text.data() + text.size(), value);
                if (parsed.ec != std::errc{} ||
                    parsed.ptr != text.data() + text.size()) {
                    throw std::runtime_error(
                        "invalid PostgreSQL int4 result");
                }
                appendBigEndian(
                    result,
                    static_cast<std::uint32_t>(value),
                    4);
                return result;
            }
            case 20: {
                std::int64_t value = 0;
                const auto parsed = std::from_chars(
                    text.data(), text.data() + text.size(), value);
                if (parsed.ec != std::errc{} ||
                    parsed.ptr != text.data() + text.size()) {
                    throw std::runtime_error(
                        "invalid PostgreSQL int8 result");
                }
                appendBigEndian(
                    result,
                    static_cast<std::uint64_t>(value),
                    8);
                return result;
            }
            case 700: {
                const float value = std::stof(text);
                if (!std::isfinite(value)) {
                    throw std::runtime_error(
                        "PostgreSQL float4 result is not finite");
                }
                appendBigEndian(
                    result,
                    std::bit_cast<std::uint32_t>(value),
                    4);
                return result;
            }
            case 701: {
                const double value = std::stod(text);
                if (!std::isfinite(value)) {
                    throw std::runtime_error(
                        "PostgreSQL float8 result is not finite");
                }
                appendBigEndian(
                    result,
                    std::bit_cast<std::uint64_t>(value),
                    8);
                return result;
            }
            case 1700:
                return encodeNumeric(text);
            case 25:
            case 1043:
                return std::vector<std::uint8_t>(
                    text.begin(), text.end());
            case 1082:
                appendBigEndian(
                    result,
                    static_cast<std::uint32_t>(
                        static_cast<std::int32_t>(
                            parseIsoDateDays(text) -
                            kPostgresEpochDay)),
                    4);
                return result;
            case 1114:
                appendBigEndian(
                    result,
                    static_cast<std::uint64_t>(
                        parseTimestampMicros(text)),
                    8);
                return result;
            default:
                throw std::runtime_error(
                    "PostgreSQL binary result OID " +
                    std::to_string(oid) +
                    " is not supported");
        }
    }

    [[nodiscard]] std::int16_t formatCodeForColumn(
        const std::vector<std::int16_t>& formats,
        std::size_t column_index) {
        if (formats.empty()) {
            return 0;
        }
        if (formats.size() == 1) {
            return formats.front();
        }
        if (column_index >= formats.size()) {
            throw std::runtime_error(
                "Bind result format count does not match the row description");
        }
        return formats[column_index];
    }

    [[nodiscard]] bool supportsBinaryWireOid(std::int32_t oid) {
        switch (oid) {
            case 16:
            case 20:
            case 21:
            case 23:
            case 25:
            case 700:
            case 701:
            case 1043:
            case 1082:
            case 1114:
            case 1700:
                return true;
            default:
                return false;
        }
    }

    [[nodiscard]] std::string normalizeJdbcTemporalText(
        std::int32_t oid,
        std::string text) {
        if (oid != 1082 && oid != 1114) {
            return text;
        }
        const auto suffix_begin =
            oid == 1082
                ? std::string::npos
                : text.find_last_of("+-");
        const std::size_t zone_begin =
            oid == 1082
                ? text.size() >= 10 && text[10] == ' '
                      ? 10
                      : std::string::npos
                : suffix_begin != std::string::npos &&
                          suffix_begin >= 19
                      ? suffix_begin
                      : std::string::npos;
        if (zone_begin == std::string::npos) {
            return text;
        }
        const auto zone = std::string_view(text).substr(zone_begin);
        if (!zone.empty() && zone.front() == ' ') {
            text.erase(zone_begin, 1);
        }
        const auto normalized_zone =
            std::string_view(text).substr(zone_begin);
        if (normalized_zone.size() == 3 ||
            normalized_zone.size() == 6 &&
                normalized_zone[3] == ':') {
            const auto sign = normalized_zone[0];
            const auto hour =
                (normalized_zone[1] - '0') * 10 +
                normalized_zone[2] - '0';
            const auto minute =
                normalized_zone.size() == 6
                    ? (normalized_zone[4] - '0') * 10 +
                          normalized_zone[5] - '0'
                    : 0;
            if ((sign == '+' || sign == '-') &&
                hour >= 0 && hour <= 14 &&
                minute >= 0 && minute <= 59 &&
                (hour != 14 || minute == 0) &&
                std::all_of(
                    normalized_zone.begin() + 1,
                    normalized_zone.end(),
                    [](char ch) {
                        return (ch >= '0' && ch <= '9') ||
                               ch == ':';
                    })) {
                text.resize(zone_begin);
                return text;
            }
        }
        return text;
    }

    [[nodiscard]] bool isSerializableBegin(const std::string& command) {
        if (command == "BEGIN" ||
            command == "BEGIN TRANSACTION" ||
            command == "START TRANSACTION") {
            return true;
        }
        return command ==
                   "BEGIN ISOLATION LEVEL SERIALIZABLE" ||
               command ==
                   "BEGIN TRANSACTION ISOLATION LEVEL SERIALIZABLE" ||
               command ==
                   "START TRANSACTION ISOLATION LEVEL SERIALIZABLE";
    }

    [[nodiscard]] bool isJdbcSessionSetupCommand(
        std::string_view command) {
        const auto normalized =
            normalizedSqlCommand(command);
        if (normalized == "SET EXTRA_FLOAT_DIGITS = 2" ||
            normalized == "SET EXTRA_FLOAT_DIGITS = 3" ||
            normalized == "SET EXTRA_FLOAT_DIGITS=2" ||
            normalized == "SET EXTRA_FLOAT_DIGITS=3") {
            return true;
        }
        return
            (normalized.rfind(
                 "SET APPLICATION_NAME = '", 0) == 0 ||
             normalized.rfind(
                 "SET APPLICATION_NAME='", 0) == 0) &&
            !normalized.empty() &&
            normalized.back() == '\'';
    }

    [[nodiscard]] std::string executionSqlState(const themis::Error& error) {
        return error.code() ==
                       themis::errors::ErrorCode::ERR_CONCURRENCY_CONFLICT
                   ? "40001"
                   : "42000";
    }
}

PostgresSession::PostgresSession(
    asio::ip::tcp::socket socket,
    std::shared_ptr<themis::query::RelationalSqlExecutor> sqlExecutor,
    std::function<void()> onClose)
    : socket_(std::move(socket))
    , readTimeoutTimer_(socket_.get_executor())
    , writeTimeoutTimer_(socket_.get_executor())
    , sqlExecutor_(std::move(sqlExecutor))
    , onClose_(std::move(onClose)) {
    if (!sqlExecutor_) {
        throw std::invalid_argument(
            "PostgresSession requires the host relational SQL provider");
    }
    receiveBuffer_.reserve(8192);
}

PostgresSession::~PostgresSession() {
    stop();
}

/**
 * @brief Start.
 * @details Calls: store(), doRead().
 */
void PostgresSession::start() {
    bool expected = true;
    if (!stopped_.compare_exchange_strong(
            expected, false, std::memory_order_acq_rel)) {
        return;
    }
    doRead();
}

/**
 * @brief Stop.
 * @details Calls: exchange(), weak_from_this(), closeSocket(), lock(), asio::dispatch(), get_executor(), close_fn().
 */
void PostgresSession::stop() {
    if (stopped_.exchange(true, std::memory_order_acq_rel)) {
        return;
    }
    auto weak_self = weak_from_this();
    if (auto self = weak_self.lock()) {
        asio::dispatch(socket_.get_executor(), [self]() {
            self->closeSocket();
        });
        return;
    }
    closeSocket();
}

/**
 * @brief Close Socket.
 * @details Calls: cancel(), lock(), clear(), shutdown(), close().
 */
void PostgresSession::closeSocket() {
    rollbackActiveTransaction("session close");
    boost::beast::error_code ec;
    readTimeoutTimer_.cancel();
    writeTimeoutTimer_.cancel();
    {
        std::lock_guard<std::mutex> lock(writeMutex_);
        writeQueue_.clear();
        writeInProgress_ = false;
    }
    socket_.shutdown(asio::ip::tcp::socket::shutdown_both, ec);
    socket_.close(ec);
    if (!closeNotified_.exchange(true, std::memory_order_acq_rel) && onClose_) {
        auto callback = std::move(onClose_);
        try {
            callback();
        } catch (...) {
            THEMIS_WARN(
                "postgres_session: close callback raised an exception");
        }
    }
}

/**
 * @brief Arm Read Timeout.
 * @details Calls: shared_from_this(), expires_after(), async_wait(), load(), sendErrorResponse(), stop(), THEMIS_WARN(), logCurrentException().
 */
void PostgresSession::armReadTimeout() {
    auto self = shared_from_this();
    readTimeoutTimer_.expires_after(kReadTimeout);
    readTimeoutTimer_.async_wait([this, self](const boost::beast::error_code& ec) {
        if (ec || stopped_.load(std::memory_order_acquire)) {
            return;
        }
        try {
            sendErrorResponse("FAILURE", "57014", "Connection timed out while waiting for client message");
            stop();
        } catch (...) {
            THEMIS_WARN("postgres_session: unhandled exception caught");
            logCurrentException("Read-timeout handler error");
            stop();
        }
    });
}

/**
 * @brief Cancel Read Timeout.
 * @details Calls: cancel().
 */
void PostgresSession::cancelReadTimeout() {
    readTimeoutTimer_.cancel();
}

/**
 * @brief Arm Write Timeout.
 * @details Calls: shared_from_this(), expires_after(), async_wait(), load(), sendErrorResponse(), stop(), THEMIS_WARN(), logCurrentException().
 */
void PostgresSession::armWriteTimeout() {
    auto self = shared_from_this();
    writeTimeoutTimer_.expires_after(kWriteTimeout);
    writeTimeoutTimer_.async_wait([this, self](const boost::beast::error_code& ec) {
        if (ec || stopped_.load(std::memory_order_acquire)) {
            return;
        }
        try {
            sendErrorResponse("FAILURE", "57014", "Connection timed out while sending response");
            stop();
        } catch (...) {
            THEMIS_WARN("postgres_session: unhandled exception caught");
            logCurrentException("Write-timeout handler error");
            stop();
        }
    });
}

/**
 * @brief Cancel Write Timeout.
 * @details Calls: cancel().
 */
void PostgresSession::cancelWriteTimeout() {
    writeTimeoutTimer_.cancel();
}

char PostgresSession::currentTransactionStatus() const {
    std::lock_guard<std::recursive_mutex> lock(transactionMutex_);
    if (!transactionId_) {
        return 'I';
    }
    return transactionFailed_ ? 'E' : 'T';
}

void PostgresSession::rollbackActiveTransaction(
    const char* context) noexcept {
    std::lock_guard<std::recursive_mutex> lock(transactionMutex_);
    if (!transactionId_) {
        return;
    }
    const auto transaction_id = *transactionId_;
    try {
        const auto rollback =
            sqlExecutor_->rollbackTransaction(transaction_id);
        if (!rollback) {
            THEMIS_ERROR(
                "postgres_session: {} rollback failed for transaction {}: {}",
                context, transaction_id, rollback.error().context());
        }
    } catch (...) {
        THEMIS_ERROR(
            "postgres_session: {} rollback threw for transaction {}",
            context, transaction_id);
    }
    transactionId_.reset();
    transactionFailed_ = false;
}

void PostgresSession::handleStartupMessage(int32_t protocolVersion, 
                                          const std::map<std::string, std::string>& params) {
    // PostgreSQL startup message handler
    // Validate protocol version (3.0 = 196608)
    const int32_t POSTGRES_PROTOCOL_V3 = 196608; // (3 << 16) | 0
    
    if (protocolVersion != POSTGRES_PROTOCOL_V3) {
        // Send error for unsupported protocol version
        sendErrorResponse("FATAL", "08P01", 
            "Unsupported protocol version: " + std::to_string(protocolVersion) + 
            ". Expected " + std::to_string(POSTGRES_PROTOCOL_V3));
        stop();
        return;
    }
    
    // Extract database, user, and options
    auto dbIt = params.find("database");
    auto userIt = params.find("user");
    
    if (dbIt != params.end()) {
      databaseName_ = dbIt->second;
    }
    if (userIt != params.end()) {
      userName_ = userIt->second;
    }
    
    // Validate that user and database are provided
    if (userName_.empty()) {
        sendErrorResponse("FATAL", "28P01", "No user specified in connection");
        stop();
        return;
    }
    
    if (databaseName_.empty()) {
        databaseName_ = userName_; // Default database name to username
    }
    const auto client_encoding = params.find("client_encoding");
    if (client_encoding != params.end() &&
        normalizedSqlCommand(client_encoding->second) != "UTF8" &&
        normalizedSqlCommand(client_encoding->second) != "UTF-8" &&
        normalizedSqlCommand(client_encoding->second) != "UNICODE") {
        sendErrorResponse(
            "FATAL",
            "28000",
            "Only UTF8 client_encoding is supported by this compatibility listener");
        stop();
        return;
    }
    
    inStartup_.store(false, std::memory_order_release);
    
    // Implement authentication
    // For ThemisDB, we accept connections but mark them as authenticated
    // In a full implementation, this would validate against user database
    // For now, we implement trust authentication (no password required)
    // Production systems should implement MD5 or SCRAM-SHA-256
    sendAuthenticationOk();
    
    // Send server parameters
    sendParameterStatus("server_version", "14.0 (ThemisDB compatibility)");
    sendParameterStatus("server_encoding", "UTF8");
    sendParameterStatus("client_encoding", "UTF8");
    sendParameterStatus("DateStyle", "ISO, MDY");
    sendParameterStatus("TimeZone", "UTC");
    sendParameterStatus("integer_datetimes", "on");
    sendParameterStatus("standard_conforming_strings", "on");
    sendParameterStatus("extra_float_digits", "3");
    sendParameterStatus("is_superuser", "off");
    sendParameterStatus("session_authorization", userName_);
    const auto application_name = params.find("application_name");
    sendParameterStatus(
        "application_name",
        application_name == params.end() ? "" : application_name->second);
    
    sendBackendKeyData(12345, 67890);
    sendReadyForQuery('I');
    
    isAuthenticated_.store(true, std::memory_order_release);
}

/**
 * @brief Handle Query.
 * @param[in] query Input parameter.
 * @details Calls: find_first_not_of(), sendErrorResponse(), sendReadyForQuery(), currentTransactionStatus(), substr(), find_last_not_of(), reserve(), size().
 */
void PostgresSession::handleQuery(const std::string& query) {
    std::lock_guard<std::recursive_mutex> transaction_lock(
        transactionMutex_);
    std::string_view trimmed = query;
    const size_t start = query.find_first_not_of(" \t\n\r");
    if (start == std::string::npos) {
        sendErrorResponse("FAILURE", "42601", "Syntax error: empty query");
        sendReadyForQuery(currentTransactionStatus());
        return;
    }
    trimmed = trimmed.substr(start);
    const size_t end = query.find_last_not_of(" \t\n\r;");
    if (end != std::string::npos && end >= start) {
        trimmed = trimmed.substr(0, end - start + 1);
    }

    const auto upperQuery = normalizedSqlCommand(trimmed);
    if (upperQuery.find(';') != std::string::npos) {
        std::vector<std::string> statements;
        std::size_t offset = 0;
        while (offset < upperQuery.size()) {
            const auto separator =
                upperQuery.find(';', offset);
            auto statement =
                std::string_view(upperQuery).substr(
                    offset,
                    separator == std::string::npos
                        ? std::string::npos
                        : separator - offset);
            const auto first =
                statement.find_first_not_of(" \t\n\r");
            const auto last =
                statement.find_last_not_of(" \t\n\r");
            if (first == std::string::npos) {
                statement = {};
            } else {
                statement = statement.substr(
                    first, last - first + 1);
            }
            if (statement.empty()) {
                sendErrorResponse(
                    "ERROR",
                    "42601",
                    "Empty statement in JDBC session setup query");
                sendReadyForQuery(currentTransactionStatus());
                return;
            }
            if (!isJdbcSessionSetupCommand(statement)) {
                sendErrorResponse(
                    "ERROR",
                    "0A000",
                    "Multi-statement Simple Query is supported only for "
                    "bounded JDBC session setup");
                sendReadyForQuery(currentTransactionStatus());
                return;
            }
            statements.emplace_back(statement);
            if (separator == std::string::npos) {
                break;
            }
            offset = separator + 1;
        }
        for (const auto& statement : statements) {
            static_cast<void>(statement);
            sendCommandComplete("SET");
        }
        sendReadyForQuery(currentTransactionStatus());
        return;
    }
    const auto commit =
        upperQuery == "COMMIT" || upperQuery == "END";
    const auto rollback =
        upperQuery == "ROLLBACK" || upperQuery == "ABORT";

    if (transactionId_ && transactionFailed_ && !rollback) {
        sendErrorResponse(
            "ERROR",
            "25P02",
            "current transaction is aborted; commands ignored until end of transaction block");
        sendReadyForQuery('E');
        return;
    }

    if (isSerializableBegin(upperQuery)) {
        if (transactionId_) {
            sendErrorResponse(
                "ERROR", "25001",
                "Transaction is already active");
            sendReadyForQuery(currentTransactionStatus());
            return;
        }
        const auto begun = sqlExecutor_->beginTransaction(
            themis::IsolationLevel::SERIALIZABLE);
        if (!begun) {
            sendErrorResponse(
                "ERROR", "0A000", begun.error().context());
            sendReadyForQuery('I');
            return;
        }
        if (stopped_.load(std::memory_order_acquire)) {
            static_cast<void>(
                sqlExecutor_->rollbackTransaction(*begun));
            return;
        }
        transactionId_ = *begun;
        transactionFailed_ = false;
        sendCommandComplete("BEGIN");
        sendReadyForQuery('T');
        return;
    }

    if (upperQuery.rfind("BEGIN", 0) == 0 ||
        upperQuery.rfind("START TRANSACTION", 0) == 0) {
        sendErrorResponse(
            "ERROR", "0A000",
            "Only SERIALIZABLE isolation is supported for explicit "
            "PostgreSQL compatibility transactions");
        sendReadyForQuery(currentTransactionStatus());
        return;
    }

    const bool set_session_serializable =
        upperQuery ==
        "SET SESSION CHARACTERISTICS AS TRANSACTION ISOLATION LEVEL "
        "SERIALIZABLE";
    const bool set_transaction_serializable =
        upperQuery ==
        "SET TRANSACTION ISOLATION LEVEL SERIALIZABLE";
    if (set_session_serializable ||
        set_transaction_serializable) {
        if (set_transaction_serializable && !transactionId_) {
            sendErrorResponse(
                "ERROR", "25001",
                "SET TRANSACTION requires an active transaction");
            sendReadyForQuery('I');
            return;
        }
        sendCommandComplete("SET");
        sendReadyForQuery(currentTransactionStatus());
        return;
    }
    if (isJdbcSessionSetupCommand(upperQuery)) {
        sendCommandComplete("SET");
        sendReadyForQuery(currentTransactionStatus());
        return;
    }
    if (upperQuery.find("ISOLATION LEVEL") != std::string::npos) {
        sendErrorResponse(
            "ERROR", "0A000",
            "Only SERIALIZABLE isolation is supported by this compatibility adapter");
        sendReadyForQuery(currentTransactionStatus());
        return;
    }
    if (upperQuery == "SHOW TRANSACTION ISOLATION LEVEL" ||
        upperQuery == "SHOW DEFAULT_TRANSACTION_ISOLATION") {
        sendRowDescription({
            {"transaction_isolation", 0, 0, 25, -1, -1, 0}});
        sendDataRow(std::vector<std::string>{"serializable"});
        sendCommandComplete("SHOW");
        sendReadyForQuery(currentTransactionStatus());
        return;
    }

    if (commit) {
        if (!transactionId_) {
            sendErrorResponse(
                "WARNING", "25P01", "there is no transaction in progress");
            sendCommandComplete("COMMIT");
            sendReadyForQuery('I');
            return;
        }
        const auto transaction_id = *transactionId_;
        const auto committed =
            sqlExecutor_->commitTransaction(transaction_id);
        if (!committed) {
            sendErrorResponse(
                "ERROR", "40001", committed.error().context());
            sendReadyForQuery('E');
            return;
        }
        transactionId_.reset();
        transactionFailed_ = false;
        sendCommandComplete("COMMIT");
        sendReadyForQuery('I');
        return;
    }

    if (rollback) {
        if (!transactionId_) {
            sendCommandComplete("ROLLBACK");
            sendReadyForQuery('I');
            return;
        }
        const auto transaction_id = *transactionId_;
        const auto rolled_back =
            sqlExecutor_->rollbackTransaction(transaction_id);
        if (!rolled_back) {
            sendErrorResponse(
                "ERROR", "40001", rolled_back.error().context());
            sendReadyForQuery('E');
            return;
        }
        transactionId_.reset();
        transactionFailed_ = false;
        sendCommandComplete("ROLLBACK");
        sendReadyForQuery('I');
        return;
    }

    if (isSchemaQuery(std::string(trimmed))) {
        sendErrorResponse(
            "ERROR",
            "0A000",
            "PostgreSQL catalog SQL is not supported by this bounded provider");
        sendReadyForQuery(currentTransactionStatus());
        return;
    }

    if (isServerVersionQuery(trimmed)) {
        std::vector<FieldDescription> fields = {
            {"version", 0, 0, 25, -1, -1, 0}
        };
        sendRowDescription(fields);
        sendDataRow(std::vector<std::string>{serverVersionIdentity()});
        sendCommandComplete("SELECT 1");
        sendReadyForQuery(currentTransactionStatus());
        return;
    }

    if (upperQuery == "SELECT CURRENT_DATABASE()") {
        std::vector<FieldDescription> fields = {
            {"current_database", 0, 0, 19, -1, -1, 0}
        };
        sendRowDescription(fields);
        sendDataRow(std::vector<std::string>{
            databaseName_.empty() ? "themisdb" : databaseName_});
        sendCommandComplete("SELECT 1");
        sendReadyForQuery(currentTransactionStatus());
        return;
    }

    if (upperQuery.find("COPY") == 0) {
        sendErrorResponse(
            "ERROR", "0A000", "COPY is not supported by this bounded provider");
        sendReadyForQuery(currentTransactionStatus());
        return;
    }

    const auto result = transactionId_
        ? sqlExecutor_->execute(
              std::string(trimmed), {}, *transactionId_)
        : sqlExecutor_->execute(std::string(trimmed), {});
    if (!result) {
        sendErrorResponse(
            "ERROR",
            executionSqlState(result.error()),
            result.error().context());
        sendReadyForQuery(currentTransactionStatus());
        return;
    }
    std::vector<FieldDescription> result_fields;
    if (!result->columns.empty()) {
        result_fields.reserve(result->columns.size());
        for (const auto& column : result->columns) {
            result_fields.push_back({
                column.name,
                0,
                0,
                column.type_oid,
                column.type_size,
                column.type_modifier,
                0});
        }
        sendRowDescription(result_fields);
    }
    for (const auto& row : result->rows) {
        sendDataRow(row, result_fields);
    }
    sendCommandComplete(result->command_tag);
    sendReadyForQuery(currentTransactionStatus());
}

/**
 * @brief Handle Parse.
 * @param[in] stmt Input parameter.
 * @param[in] query Input parameter.
 * @param[in] paramTypes Input parameter.
 * @details Calls: erase(), find_first_not_of(), find_last_not_of(), empty(), sendErrorResponse(), lock(), sendParseComplete(), std::string().
 */
void PostgresSession::handleParse(const std::string& stmt, const std::string& query, 
                                 const std::vector<int32_t>& paramTypes) {
    std::lock_guard<std::recursive_mutex> transaction_lock(
        transactionMutex_);
    if (transactionId_ && transactionFailed_) {
        sendErrorResponse(
            "ERROR", "25P02",
            "current transaction is aborted; commands ignored until rollback");
        return;
    }
    std::string trimmedQuery = query;
    const auto first = trimmedQuery.find_first_not_of(" \t\n\r");
    if (first == std::string::npos) {
        sendErrorResponse("ERROR", "42601", "Empty query string");
        return;
    }
    trimmedQuery.erase(0, first);
    const auto last = trimmedQuery.find_last_not_of(" \t\n\r;");
    if (last == std::string::npos) {
        sendErrorResponse("ERROR", "42601", "Empty query string");
        return;
    }
    trimmedQuery.erase(last + 1);

    if (isServerVersionQuery(trimmedQuery)) {
        if (!paramTypes.empty()) {
            sendErrorResponse(
                "ERROR", "42601",
                "SELECT version() does not accept parameters");
            return;
        }
    } else {
        const auto validation =
            sqlExecutor_->prepare(trimmedQuery, paramTypes);
        if (!validation) {
            sendErrorResponse("ERROR", "42601", validation.error().context());
            return;
        }
    }
    {
        std::lock_guard<std::mutex> lock(preparedStatementsMutex_);
        preparedStatements_[stmt] = {
            trimmedQuery, paramTypes, false};
    }
    sendParseComplete();
}

/**
 * @brief Handle Bind.
 * @param[in] portal Input parameter.
 * @param[in] stmt Input parameter.
 * @param[in] params Input parameter.
 * @details Calls: lock(), find(), end(), sendErrorResponse(), empty(), size(), std::to_string(), sendBindComplete().
 */
void PostgresSession::handleBind(
    const std::string& portal,
    const std::string& stmt,
    const std::vector<themis::query::RelationalSqlParameter>& params,
    const std::vector<std::int16_t>& result_formats) {
    std::lock_guard<std::recursive_mutex> transaction_lock(
        transactionMutex_);
    if (transactionId_ && transactionFailed_) {
        sendErrorResponse(
            "ERROR", "25P02",
            "current transaction is aborted; commands ignored until rollback");
        return;
    }
    PreparedStatement preparedStmt;
    {
        std::lock_guard<std::mutex> lock(preparedStatementsMutex_);
        auto stmtIt = preparedStatements_.find(stmt);
        if (stmtIt == preparedStatements_.end()) {
            sendErrorResponse("ERROR", "26000", "Prepared statement not found: " + stmt);
            return;
        }
        preparedStmt = stmtIt->second;
    }
    std::vector<std::optional<std::string>> values;
    values.reserve(params.size());
    for (const auto& parameter : params) {
        values.push_back(parameter.text);
    }
    std::vector<themis::query::RelationalSqlParameter> binding;
    if (isServerVersionQuery(preparedStmt.query)) {
        if (!values.empty()) {
            sendErrorResponse(
                "ERROR", "22P02",
                "SELECT version() does not accept parameters");
            return;
        }
    } else {
        const auto bound = sqlExecutor_->bind(
            preparedStmt.query, preparedStmt.paramTypes, std::move(values));
        if (!bound) {
            sendErrorResponse(
                "ERROR", "22P02", bound.error().context());
            return;
        }
        binding = *bound;
    }
    using Column = themis::query::RelationalSqlColumn;
    std::vector<Column> description;
    if (isServerVersionQuery(preparedStmt.query)) {
        description.push_back({"version", 25, -1, -1});
    } else {
        const auto described =
            sqlExecutor_->describe(preparedStmt.query, binding);
        if (!described) {
            sendErrorResponse(
                "ERROR", "42000", described.error().context());
            return;
        }
        description = *described;
    }
    if (result_formats.size() > 1 &&
        result_formats.size() != description.size()) {
        sendErrorResponse(
            "ERROR",
            "08P01",
            "Bind result format count does not match the row description");
        return;
    }
    std::vector<FieldDescription> fields;
    fields.reserve(description.size());
    for (std::size_t index = 0; index < description.size(); ++index) {
        const auto& column = description[index];
        const auto format =
            formatCodeForColumn(result_formats, index);
        if (format == 1 &&
            !supportsBinaryWireOid(column.type_oid)) {
            sendErrorResponse(
                "ERROR",
                "0A000",
                "Binary result format is not supported for PostgreSQL OID " +
                    std::to_string(column.type_oid));
            return;
        }
        fields.push_back({
            column.name,
            0,
            0,
            column.type_oid,
            column.type_size,
            column.type_modifier,
            format});
    }
    {
        std::lock_guard<std::mutex> lock(portalsMutex_);
        portals_[portal] = {
            stmt,
            binding,
            result_formats,
            0,
            {},
            std::move(fields),
            {},
            false,
            preparedStmt.rowDescriptionSent};
    }
    sendBindComplete();
}

/**
 * @brief Handle Execute.
 * @param[in] portal Input parameter.
 * @param[in] maxRows Input parameter.
 * @details Calls: lock(), find(), end(), sendErrorResponse(), reserve(), size(), std::to_string(), emplace_back().
 */
void PostgresSession::handleExecute(const std::string& portal, int32_t maxRows) {
    std::lock_guard<std::recursive_mutex> transaction_lock(
        transactionMutex_);
    if (transactionId_ && transactionFailed_) {
        sendErrorResponse(
            "ERROR", "25P02",
            "current transaction is aborted; commands ignored until rollback");
        return;
    }
    Portal portalData;
    {
        std::lock_guard<std::mutex> lock(portalsMutex_);
        auto portalIt = portals_.find(portal);
        if (portalIt == portals_.end()) {
            sendErrorResponse("ERROR", "34000", "Portal not found: " + portal);
            return;
        }
        portalData = portalIt->second;
    }

    PreparedStatement preparedStmt;
    {
        std::lock_guard<std::mutex> lock(preparedStatementsMutex_);
        auto stmtIt = preparedStatements_.find(portalData.statementName);
        if (stmtIt == preparedStatements_.end()) {
            sendErrorResponse("ERROR", "26000", "Prepared statement not found");
            return;
        }
        preparedStmt = stmtIt->second;
    }
    
    if (portalData.currentRow == 0 &&
        portalData.cachedResults.empty() &&
        !portalData.resultsComplete) {
        if (isServerVersionQuery(preparedStmt.query)) {
            portalData.commandTag = "SELECT 1";
            portalData.cachedResults = {{
                std::optional<std::string>{serverVersionIdentity()}
            }};
        } else {
            const auto execution = transactionId_
                ? sqlExecutor_->execute(
                      preparedStmt.query,
                      portalData.params,
                      *transactionId_)
                : sqlExecutor_->execute(
                      preparedStmt.query,
                      portalData.params);
            if (!execution) {
                sendErrorResponse(
                    "ERROR",
                    executionSqlState(execution.error()),
                    execution.error().context());
                return;
            }
            portalData.commandTag = execution->command_tag;
            portalData.cachedResults = execution->rows;
            if (execution->columns.size() != portalData.fields.size()) {
                sendErrorResponse(
                    "ERROR",
                    "XX000",
                    "Portal execution changed its RowDescription");
                return;
            }
        }
        if (!portalData.rowDescriptionSent &&
            !portalData.fields.empty()) {
            portalData.rowDescriptionSent = true;
            sendRowDescription(portalData.fields);
        }
    }

    const auto remaining =
        portalData.cachedResults.size() - portalData.currentRow;
    const auto rows_to_send =
        maxRows == 0
            ? remaining
            : std::min<std::size_t>(
                  remaining, static_cast<std::size_t>(maxRows));
    for (std::size_t index = 0; index < rows_to_send; ++index) {
        sendDataRow(
            portalData.cachedResults[portalData.currentRow + index],
            portalData.fields);
    }
    portalData.currentRow += rows_to_send;
    if (portalData.currentRow >= portalData.cachedResults.size()) {
        sendCommandComplete(portalData.commandTag);
        portalData.resultsComplete = true;
    } else {
        sendPortalSuspended();
    }
    {
        std::lock_guard<std::mutex> lock(portalsMutex_);
        auto portalIt = portals_.find(portal);
        if (portalIt != portals_.end()) {
            portalIt->second = std::move(portalData);
        }
    }
}

/**
 * @brief Handle Describe.
 * @param[in] type Input parameter.
 * @param[in] name Input parameter.
 * @details Uses the relational provider for schema and result metadata.
 */
void PostgresSession::handleDescribe(char type, const std::string& name) {
    std::lock_guard<std::recursive_mutex> transaction_lock(
        transactionMutex_);
    if (transactionId_ && transactionFailed_) {
        sendErrorResponse(
            "ERROR", "25P02",
            "current transaction is aborted; commands ignored until rollback");
        return;
    }
    PreparedStatement statement;
    std::vector<themis::query::RelationalSqlParameter> parameters;
    std::vector<std::int16_t> result_formats;
    if (type == 'S') {
        std::lock_guard<std::mutex> lock(preparedStatementsMutex_);
        const auto it = preparedStatements_.find(name);
        if (it == preparedStatements_.end()) {
            sendErrorResponse(
                "ERROR", "26000",
                "Prepared statement not found: " + name);
            return;
        }
        statement = it->second;
        std::vector<std::int32_t> parameter_types;
        if (!isServerVersionQuery(statement.query)) {
            const auto described = sqlExecutor_->describeParameterTypes(
                statement.query, statement.paramTypes);
            if (!described) {
                sendErrorResponse(
                    "ERROR", "42000", described.error().context());
                return;
            }
            parameter_types = *described;
        }
        parameters.reserve(parameter_types.size());
        for (const auto oid : parameter_types) {
            parameters.push_back({oid, std::nullopt});
        }
        sendParameterDescription(parameter_types);
    } else {
        Portal portal;
        {
            std::lock_guard<std::mutex> lock(portalsMutex_);
            const auto it = portals_.find(name);
            if (it == portals_.end()) {
                sendErrorResponse(
                    "ERROR", "34000", "Portal not found: " + name);
                return;
            }
            portal = it->second;
        }
        {
            std::lock_guard<std::mutex> lock(preparedStatementsMutex_);
            const auto it =
                preparedStatements_.find(portal.statementName);
            if (it == preparedStatements_.end()) {
                sendErrorResponse(
                    "ERROR", "26000", "Prepared statement not found");
                return;
            }
            statement = it->second;
        }
        parameters = std::move(portal.params);
        result_formats = portal.resultFormatCodes;
    }

    using Column = themis::query::RelationalSqlColumn;
    std::vector<Column> description;
    if (isServerVersionQuery(statement.query)) {
        description.push_back({"version", 25, -1, -1});
    } else {
        const auto described =
            sqlExecutor_->describe(statement.query, parameters);
        if (!described) {
            sendErrorResponse("ERROR", "42000", described.error().context());
            return;
        }
        description = *described;
    }
    if (description.empty()) {
        sendNoData();
        if (type == 'P') {
            std::lock_guard<std::mutex> lock(portalsMutex_);
            const auto portal_it = portals_.find(name);
            if (portal_it != portals_.end()) {
                portal_it->second.rowDescriptionSent = true;
            }
        } else {
            std::lock_guard<std::mutex> lock(preparedStatementsMutex_);
            const auto statement_it = preparedStatements_.find(name);
            if (statement_it != preparedStatements_.end()) {
                statement_it->second.rowDescriptionSent = true;
            }
        }
        return;
    }
    std::vector<FieldDescription> fields;
    fields.reserve(description.size());
    for (std::size_t index = 0; index < description.size(); ++index) {
        const auto& column = description[index];
        fields.push_back({
            column.name,
            0,
            0,
            column.type_oid,
            column.type_size,
            column.type_modifier,
            type == 'P'
                ? formatCodeForColumn(result_formats, index)
                : 0});
    }
    sendRowDescription(std::move(fields));
    if (type == 'P') {
        std::lock_guard<std::mutex> lock(portalsMutex_);
        const auto portal_it = portals_.find(name);
        if (portal_it != portals_.end()) {
            portal_it->second.rowDescriptionSent = true;
            portal_it->second.fields = fields;
        }
    } else {
        std::lock_guard<std::mutex> lock(preparedStatementsMutex_);
        const auto statement_it = preparedStatements_.find(name);
        if (statement_it != preparedStatements_.end()) {
            statement_it->second.rowDescriptionSent = true;
        }
    }
}

/**
 * @brief Handle Close.
 * @param[in] type Input parameter.
 * @param[in] name Input parameter.
 * @details Calls: lock(), find(), end(), erase(), sendCloseComplete().
 */
void PostgresSession::handleClose(char type, const std::string& name) {
    // PostgreSQL Close message handler
    // Closes and deallocates a prepared statement or portal
    
    if (type == 'S') {
        // Close statement
        {
            std::lock_guard<std::mutex> lock(preparedStatementsMutex_);
            auto it = preparedStatements_.find(name);
            if (it != preparedStatements_.end()) {
                preparedStatements_.erase(it);
            }
        }
        sendCloseComplete();
    } else if (type == 'P') {
        // Close portal
        {
            std::lock_guard<std::mutex> lock(portalsMutex_);
            auto it = portals_.find(name);
            if (it != portals_.end()) {
                portals_.erase(it);
            }
        }
        sendCloseComplete();
    }
}

/**
 * @brief Handle Sync.
 * @details Calls: sendReadyForQuery(), currentTransactionStatus().
 */
void PostgresSession::handleSync() {
    // PostgreSQL Sync message handler
    // Ends extended query protocol flow and reports transaction status
    extendedProtocolFailed_ = false;
    sendReadyForQuery(currentTransactionStatus());
}

/**
 * @brief Handle Terminate.
 * @details Calls: stop().
 */
void PostgresSession::handleTerminate() {
    // PostgreSQL Terminate message handler
    stop();
}

/**
 * @brief Handle Copy Data.
 * @param[in] data Input parameter.
 * @details Calls: load(), sendErrorResponse(), dataStr(), begin(), end(), stream(), std::getline(), empty().
 */
void PostgresSession::handleCopyData(const std::vector<uint8_t>& data) {
    static_cast<void>(data);
    sendErrorResponse(
        "ERROR", "0A000",
        "COPY is not supported by the relational SQL provider");
}

/**
 * @brief Handle Copy Done.
 * @details Calls: load(), sendErrorResponse(), lock(), size(), substr(), find_first_not_of(), find_last_not_of(), clear().
 */
void PostgresSession::handleCopyDone() {
    sendErrorResponse(
        "ERROR", "0A000",
        "COPY is not supported by the relational SQL provider");
}

/**
 * @brief Handle Copy Fail.
 * @param[in] message Input parameter.
 * @details Calls: store(), lock(), clear(), sendErrorResponse().
 */
void PostgresSession::handleCopyFail(const std::string& message) {
    static_cast<void>(message);
    sendErrorResponse(
        "ERROR", "0A000",
        "COPY is not supported by the relational SQL provider");
}

// Send methods

/**
 * @brief Send Authentication Ok.
 * @details Calls: writeMessage().
 */
void PostgresSession::sendAuthenticationOk() {
    std::vector<uint8_t> payload = {0, 0, 0, 0}; // Authentication OK
    writeMessage('R', payload);
}

/**
 * @brief Send Parameter Status.
 * @param[in] name Input parameter.
 * @param[in] value Input parameter.
 * @details Calls: reserve(), size(), insert(), end(), begin(), push_back(), writeMessage().
 */
void PostgresSession::sendParameterStatus(const std::string& name, const std::string& value) {
    std::vector<uint8_t> payload = {};

    payload.reserve(name.size() + value.size() + 2);  // name + null + value + null
    payload.insert(payload.end(), name.begin(), name.end());
    payload.push_back(0);
    payload.insert(payload.end(), value.begin(), value.end());
    payload.push_back(0);
    writeMessage('S', payload);
}

/**
 * @brief Send Backend Key Data.
 * @param[in] processId Input parameter.
 * @param[in] secretKey Input parameter.
 * @details Calls: payload(), writeMessage().
 */
void PostgresSession::sendBackendKeyData(int32_t processId, int32_t secretKey) {
    std::vector<uint8_t> payload(8);
    // Big-endian encoding
    payload[0] = (processId >> 24) & 0xFF;
    payload[1] = (processId >> 16) & 0xFF;
    payload[2] = (processId >> 8) & 0xFF;
    payload[3] = processId & 0xFF;
    payload[4] = (secretKey >> 24) & 0xFF;
    payload[5] = (secretKey >> 16) & 0xFF;
    payload[6] = (secretKey >> 8) & 0xFF;
    payload[7] = secretKey & 0xFF;
    writeMessage('K', payload);
}

/**
 * @brief Send Ready For Query.
 * @param[in] transactionStatus Input parameter.
 * @details Calls: writeMessage().
 */
void PostgresSession::sendReadyForQuery(char transactionStatus) {
    std::vector<uint8_t> payload = {static_cast<uint8_t>(transactionStatus)};
    writeMessage('Z', payload);
}

/**
 * @brief Send Row Description.
 * @param[in] fields Input parameter.
 * @details Calls: reserve(), size(), push_back(), insert(), end(), begin(), writeMessage().
 */
void PostgresSession::sendRowDescription(const std::vector<FieldDescription>& fields) {
    std::vector<uint8_t> payload;
    
    // Estimate size: 2 bytes for count + (avg_field_name_size + 19 bytes) per field
    // Average field name is ~15 chars, so ~34 bytes per field + 2 for header
    payload.reserve(2 + fields.size() * 34);
    
    // Field count
    uint16_t fieldCount = fields.size();
    payload.push_back((fieldCount >> 8) & 0xFF);
    payload.push_back(fieldCount & 0xFF);
    
    for (const auto& field : fields) {
        // Field name (null-terminated)
        payload.insert(payload.end(), field.name.begin(), field.name.end());
        payload.push_back(0);
        
        // Table OID (4 bytes)
        payload.push_back((field.tableOid >> 24) & 0xFF);
        payload.push_back((field.tableOid >> 16) & 0xFF);
        payload.push_back((field.tableOid >> 8) & 0xFF);
        payload.push_back(field.tableOid & 0xFF);
        
        // Column attribute number (2 bytes)
        payload.push_back((field.columnAttrNumber >> 8) & 0xFF);
        payload.push_back(field.columnAttrNumber & 0xFF);
        
        // Data type OID (4 bytes)
        payload.push_back((field.dataTypeOid >> 24) & 0xFF);
        payload.push_back((field.dataTypeOid >> 16) & 0xFF);
        payload.push_back((field.dataTypeOid >> 8) & 0xFF);
        payload.push_back(field.dataTypeOid & 0xFF);
        
        // Data type size (2 bytes, signed)
        payload.push_back((field.dataTypeSize >> 8) & 0xFF);
        payload.push_back(field.dataTypeSize & 0xFF);
        
        // Type modifier (4 bytes, signed)
        payload.push_back((field.typeModifier >> 24) & 0xFF);
        payload.push_back((field.typeModifier >> 16) & 0xFF);
        payload.push_back((field.typeModifier >> 8) & 0xFF);
        payload.push_back(field.typeModifier & 0xFF);
        
        // Format code (2 bytes) - 0=text, 1=binary
        payload.push_back((field.formatCode >> 8) & 0xFF);
        payload.push_back(field.formatCode & 0xFF);
    }
    
    writeMessage('T', payload);
}

/**
 * @brief Send Data Row.
 * @param[in] values Input parameter.
 * @details Calls: size(), push_back(), insert(), end(), begin(), writeMessage().
 */
void PostgresSession::sendDataRow(const std::vector<std::string>& values) {
    std::vector<std::optional<std::string>> nullable;
    nullable.reserve(values.size());
    for (const auto& value : values) {
        nullable.emplace_back(value);
    }
    sendDataRow(nullable);
}

void PostgresSession::sendDataRow(
    const std::vector<std::optional<std::string>>& values) {
    std::vector<uint8_t> payload;
    
    // Column count
    uint16_t colCount = values.size();
    payload.push_back((colCount >> 8) & 0xFF);
    payload.push_back(colCount & 0xFF);
    
    for (const auto& value : values) {
        if (!value) {
            for (int index = 0; index < 4; ++index) {
                payload.push_back(0xFF);
            }
            continue;
        }
        const int32_t len = static_cast<int32_t>(value->size());
        payload.push_back((len >> 24) & 0xFF);
        payload.push_back((len >> 16) & 0xFF);
        payload.push_back((len >> 8) & 0xFF);
        payload.push_back(len & 0xFF);
        
        // Column value
        payload.insert(payload.end(), value->begin(), value->end());
    }
    
    writeMessage('D', payload);
}

void PostgresSession::sendDataRow(
    const std::vector<std::optional<std::string>>& values,
    const std::vector<FieldDescription>& fields) {
    if (values.size() != fields.size()) {
        throw std::runtime_error(
            "DataRow value count does not match the RowDescription");
    }
    std::vector<std::uint8_t> payload;
    payload.reserve(values.size() * 12 + 2);
    appendBigEndian(
        payload,
        static_cast<std::uint16_t>(values.size()),
        2);
    for (std::size_t index = 0; index < values.size(); ++index) {
        if (!values[index]) {
            appendBigEndian(payload, 0xFFFFFFFFU, 4);
            continue;
        }
        const auto data =
            fields[index].formatCode == 1
                ? encodeBinaryValue(
                      fields[index].dataTypeOid,
                      *values[index])
                : fields[index].dataTypeOid == 16
                      ? std::vector<std::uint8_t>{
                            static_cast<std::uint8_t>(
                                *values[index] == "true" ||
                                        *values[index] == "t" ||
                                        *values[index] == "TRUE"
                                    ? 't'
                                    : 'f')}
                      : std::vector<std::uint8_t>(
                            values[index]->begin(),
                            values[index]->end());
        if (data.size() >
            static_cast<std::size_t>(
                std::numeric_limits<std::int32_t>::max())) {
            throw std::runtime_error(
                "PostgreSQL DataRow value exceeds the protocol limit");
        }
        appendBigEndian(
            payload,
            static_cast<std::uint32_t>(data.size()),
            4);
        payload.insert(payload.end(), data.begin(), data.end());
    }
    writeMessage('D', std::move(payload));
}

void PostgresSession::sendDataRowBinary(const std::vector<std::pair<std::vector<uint8_t>, int32_t>>& values) {
    // Send DataRow in binary format
    // Each value is a pair of (binary_data, type_oid)
    std::vector<uint8_t> payload;
    
    // Column count
    uint16_t colCount = values.size();
    payload.push_back((colCount >> 8) & 0xFF);
    payload.push_back(colCount & 0xFF);
    
    for (const auto& [data, typeOid] : values) {
        // Column length
        int32_t len = data.size();
        payload.push_back((len >> 24) & 0xFF);
        payload.push_back((len >> 16) & 0xFF);
        payload.push_back((len >> 8) & 0xFF);
        payload.push_back(len & 0xFF);
        
        // Binary column value
        payload.insert(payload.end(), data.begin(), data.end());
    }
    
    writeMessage('D', payload);
}

/**
 * @brief Send Portal Suspended.
 * @details Calls: writeMessage().
 */
void PostgresSession::sendPortalSuspended() {
    // Send PortalSuspended message ('s')
    // Indicates that execution was suspended due to maxRows limit
    writeMessage('s', {});
}

/**
 * @brief Send Command Complete.
 * @param[in] commandTag Input parameter.
 * @details Calls: insert(), end(), begin(), push_back(), writeMessage().
 */
void PostgresSession::sendCommandComplete(const std::string& commandTag) {
    std::vector<uint8_t> payload;
    payload.insert(payload.end(), commandTag.begin(), commandTag.end());
    payload.push_back(0);
    writeMessage('C', payload);
}

/**
 * @brief Send Parse Complete.
 * @details Calls: writeMessage().
 */
void PostgresSession::sendParseComplete() {
    writeMessage('1', {});
}

/**
 * @brief Send Bind Complete.
 * @details Calls: writeMessage().
 */
void PostgresSession::sendBindComplete() {
    writeMessage('2', {});
}

/**
 * @brief Send Parameter Description.
 * @param[in] paramTypes Input parameter.
 * @details Calls: size(), push_back(), writeMessage().
 */
void PostgresSession::sendParameterDescription(const std::vector<int32_t>& paramTypes) {
    std::vector<uint8_t> payload;
    
    // Number of parameters
    uint16_t paramCount = paramTypes.size();
    payload.push_back((paramCount >> 8) & 0xFF);
    payload.push_back(paramCount & 0xFF);
    
    // Parameter type OIDs
    for (int32_t typeOid : paramTypes) {
        payload.push_back((typeOid >> 24) & 0xFF);
        payload.push_back((typeOid >> 16) & 0xFF);
        payload.push_back((typeOid >> 8) & 0xFF);
        payload.push_back(typeOid & 0xFF);
    }
    
    writeMessage('t', payload);
}

/**
 * @brief Send No Data.
 * @details Calls: writeMessage().
 */
void PostgresSession::sendNoData() {
    writeMessage('n', {});
}

/**
 * @brief Send Close Complete.
 * @details Calls: writeMessage().
 */
void PostgresSession::sendCloseComplete() {
    writeMessage('3', {});
}

/**
 * @brief Send Copy In Response.
 * @param[in] formatCodes Input parameter.
 * @details Calls: empty(), push_back(), size(), writeMessage().
 */
void PostgresSession::sendCopyInResponse(const std::vector<int16_t>& formatCodes) {
    // Send CopyInResponse message ('G')
    // Format: overall_format(1) + num_columns(2) + format_codes(2 * N)
    
    std::vector<uint8_t> payload;
    
    // Overall format: 0 = text, 1 = binary
    uint8_t overallFormat = formatCodes.empty() ? 0 : (formatCodes[0] == 1 ? 1 : 0);
    payload.push_back(overallFormat);
    
    // Number of columns
    uint16_t numColumns = formatCodes.size();
    payload.push_back((numColumns >> 8) & 0xFF);
    payload.push_back(numColumns & 0xFF);
    
    // Format code for each column (0 = text, 1 = binary)
    for (int16_t format : formatCodes) {
        payload.push_back((format >> 8) & 0xFF);
        payload.push_back(format & 0xFF);
    }
    
    writeMessage('G', payload);
}

/**
 * @brief Send Copy Out Response.
 * @param[in] formatCodes Input parameter.
 * @details Calls: empty(), push_back(), size(), writeMessage().
 */
void PostgresSession::sendCopyOutResponse(const std::vector<int16_t>& formatCodes) {
    // Send CopyOutResponse message ('H')
    // Same format as CopyInResponse
    
    std::vector<uint8_t> payload;
    
    uint8_t overallFormat = formatCodes.empty() ? 0 : (formatCodes[0] == 1 ? 1 : 0);
    payload.push_back(overallFormat);
    
    uint16_t numColumns = formatCodes.size();
    payload.push_back((numColumns >> 8) & 0xFF);
    payload.push_back(numColumns & 0xFF);
    
    for (int16_t format : formatCodes) {
        payload.push_back((format >> 8) & 0xFF);
        payload.push_back(format & 0xFF);
    }
    
    writeMessage('H', payload);
}

/**
 * @brief Send Copy Both Response.
 * @param[in] formatCodes Input parameter.
 * @details Calls: empty(), push_back(), size(), writeMessage().
 */
void PostgresSession::sendCopyBothResponse(const std::vector<int16_t>& formatCodes) {
    // Send CopyBothResponse message ('W')
    // Used for replication
    
    std::vector<uint8_t> payload;
    
    uint8_t overallFormat = formatCodes.empty() ? 0 : (formatCodes[0] == 1 ? 1 : 0);
    payload.push_back(overallFormat);
    
    uint16_t numColumns = formatCodes.size();
    payload.push_back((numColumns >> 8) & 0xFF);
    payload.push_back(numColumns & 0xFF);
    
    for (int16_t format : formatCodes) {
        payload.push_back((format >> 8) & 0xFF);
        payload.push_back(format & 0xFF);
    }
    
    writeMessage('W', payload);
}

/**
 * @brief Send Copy Data.
 * @param[in] data Input parameter.
 * @details Calls: writeMessage().
 */
void PostgresSession::sendCopyData(const std::vector<uint8_t>& data) {
    // Send CopyData message ('d')
    // Just the raw data bytes
    writeMessage('d', data);
}

/**
 * @brief Send Copy Done.
 * @details Calls: writeMessage().
 */
void PostgresSession::sendCopyDone() {
    // Send CopyDone message ('c')
    // No payload
    writeMessage('c', {});
}

/**
 * @brief Send Error Response.
 * @param[in] severity Input parameter.
 * @param[in] code Input parameter.
 * @param[in] message Input parameter.
 * @details Calls: push_back(), insert(), end(), begin(), writeMessage().
 */
void PostgresSession::sendErrorResponse(const std::string& severity, const std::string& code, 
                                       const std::string& message) {
    std::lock_guard<std::recursive_mutex> transaction_lock(
        transactionMutex_);
    if (transactionId_ && severity != "FATAL") {
        transactionFailed_ = true;
    }
    if (processingExtendedMessage_) {
        extendedProtocolFailed_ = true;
    }
    std::vector<uint8_t> payload;
    
    // Severity
    payload.push_back('S');
    payload.insert(payload.end(), severity.begin(), severity.end());
    payload.push_back(0);
    
    // Code
    payload.push_back('C');
    payload.insert(payload.end(), code.begin(), code.end());
    payload.push_back(0);
    
    // Message
    payload.push_back('M');
    payload.insert(payload.end(), message.begin(), message.end());
    payload.push_back(0);
    
    // Terminator
    payload.push_back(0);
    
    writeMessage('E', payload);
}

/**
 * @brief Do Read.
 * @details Calls: shared_from_this(), armReadTimeout(), async_read_some(), asio::buffer(), cancelReadTimeout(), load(), stop(), key().
 */
void PostgresSession::doRead() {
    auto self = shared_from_this();
    armReadTimeout();
    
    socket_.async_read_some(asio::buffer(buffer_),
        [this, self](boost::beast::error_code ec, std::size_t bytes_transferred) {
            cancelReadTimeout();
            if (ec || stopped_.load(std::memory_order_acquire)) {
                stop();
                return;
            }

            receiveBuffer_.insert(
                receiveBuffer_.end(),
                reinterpret_cast<const uint8_t*>(buffer_.data()),
                reinterpret_cast<const uint8_t*>(buffer_.data()) +
                    bytes_transferred);
            if (processReceiveBuffer()) {
                doRead();
            }
        });
}

bool PostgresSession::processReceiveBuffer() {
    try {
        while (!stopped_.load(std::memory_order_acquire)) {
            if (inStartup_.load(std::memory_order_acquire)) {
                if (receiveBuffer_.size() < 4) {
                    return true;
                }
                std::size_t offset = 0;
                const auto length = readU32(receiveBuffer_, offset);
                if (length < 8) {
                    throwProtocolError("startup message length is smaller than the header");
                }
                if (length > kMaxStartupMessageBytes) {
                    throwProtocolError("startup message exceeds the configured frame limit");
                }
                if (receiveBuffer_.size() < length) {
                    return true;
                }

                const std::span<const uint8_t> frame(
                    receiveBuffer_.data(), length);
                const bool continue_reading = processStartupFrame(frame);
                receiveBuffer_.erase(
                    receiveBuffer_.begin(),
                    receiveBuffer_.begin() +
                        static_cast<std::ptrdiff_t>(length));
                if (!continue_reading ||
                    stopped_.load(std::memory_order_acquire)) {
                    return false;
                }
                continue;
            }

            if (receiveBuffer_.size() < 5) {
                return true;
            }
            const char type = static_cast<char>(receiveBuffer_[0]);
            std::size_t offset = 1;
            const auto length = readU32(receiveBuffer_, offset);
            if (length < 4) {
                throwProtocolError("frontend message length is smaller than the length field");
            }
            if (length > kMaxFrontendMessageLength) {
                throwProtocolError("frontend message exceeds the configured frame limit");
            }
            const std::size_t total_length =
                static_cast<std::size_t>(length) + 1;
            if (receiveBuffer_.size() < total_length) {
                return true;
            }

            const std::span<const uint8_t> payload(
                receiveBuffer_.data() + 5,
                static_cast<std::size_t>(length) - 4);
            const bool continue_reading = processFrontendFrame(type, payload);
            receiveBuffer_.erase(
                receiveBuffer_.begin(),
                receiveBuffer_.begin() +
                    static_cast<std::ptrdiff_t>(total_length));
            if (!continue_reading ||
                stopped_.load(std::memory_order_acquire)) {
                return false;
            }
        }
        return false;
    } catch (const std::exception& exception) {
        rejectProtocolError(exception.what());
        return false;
    } catch (...) {
        rejectProtocolError("unknown frontend framing error");
        return false;
    }
}

bool PostgresSession::processStartupFrame(
    std::span<const uint8_t> frame) {
    std::size_t offset = 4;
    const auto protocol = readU32(frame, offset);
    if (protocol == 80877103U || protocol == 80877104U) {
        if (frame.size() != 8) {
            throwProtocolError(
                protocol == 80877103U
                    ? "malformed SSLRequest"
                    : "malformed GSSENCRequest");
        }
        enqueueRawWrite({'N'});
        return true;
    }
    if (protocol == 80877102U) {
        throwProtocolError("CancelRequest is not supported");
    }
    if (protocol != 196608U) {
        throwProtocolError(
            "unsupported PostgreSQL protocol version " +
            std::to_string(protocol));
    }

    std::map<std::string, std::string> params;
    while (offset < frame.size() && frame[offset] != 0) {
        auto key = readCString(frame, offset);
        auto value = readCString(frame, offset);
        params[std::move(key)] = std::move(value);
    }
    if (offset >= frame.size() || frame[offset] != 0) {
        throwProtocolError("startup parameters are missing their terminator");
    }
    ++offset;
    if (offset != frame.size()) {
        throwProtocolError("startup message contains trailing bytes");
    }

    handleStartupMessage(
        static_cast<std::int32_t>(protocol),
        params);
    return !stopped_.load(std::memory_order_acquire);
}

bool PostgresSession::processFrontendFrame(
    char type,
    std::span<const uint8_t> payload) {
    std::size_t offset = 0;
    const auto require_consumed = [&]() {
        if (offset != payload.size()) {
            throwProtocolError("frontend message contains trailing or truncated fields");
        }
    };

    if (extendedProtocolFailed_ && type != 'S' && type != 'X') {
        return true;
    }

    switch (type) {
        case 'Q': {
            const auto query = readCString(payload, offset);
            require_consumed();
            handleQuery(query);
            return true;
        }
        case 'P': {
            const auto statement = readCString(payload, offset);
            const auto query = readCString(payload, offset);
            const auto count = readU16(payload, offset);
            std::vector<std::int32_t> parameter_types;
            parameter_types.reserve(count);
            for (std::uint16_t index = 0; index < count; ++index) {
                parameter_types.push_back(
                    static_cast<std::int32_t>(readU32(payload, offset)));
            }
            require_consumed();
            processingExtendedMessage_ = true;
            handleParse(statement, query, parameter_types);
            processingExtendedMessage_ = false;
            return true;
        }
        case 'B': {
            const auto portal = readCString(payload, offset);
            const auto statement = readCString(payload, offset);
            const auto parameter_format_count = readU16(payload, offset);
            std::vector<std::int16_t> parameter_formats;
            parameter_formats.reserve(parameter_format_count);
            for (std::uint16_t index = 0;
                 index < parameter_format_count; ++index) {
                const auto format =
                    static_cast<std::int16_t>(
                        readU16(payload, offset));
                if (format != 0 && format != 1) {
                    processingExtendedMessage_ = true;
                    sendErrorResponse(
                        "ERROR", "0A000",
                        "Unsupported Bind parameter format code " +
                            std::to_string(format));
                    processingExtendedMessage_ = false;
                    return true;
                }
                parameter_formats.push_back(format);
            }

            const auto parameter_count = readU16(payload, offset);
            if (parameter_format_count != 0 &&
                parameter_format_count != 1 &&
                parameter_format_count != parameter_count) {
                throwProtocolError("Bind parameter format count does not match values");
            }
            PreparedStatement prepared_statement;
            {
                std::lock_guard<std::mutex> lock(
                    preparedStatementsMutex_);
                const auto prepared =
                    preparedStatements_.find(statement);
                if (prepared == preparedStatements_.end()) {
                    processingExtendedMessage_ = true;
                    sendErrorResponse(
                        "ERROR",
                        "26000",
                        "Prepared statement not found: " + statement);
                    processingExtendedMessage_ = false;
                    return true;
                }
                prepared_statement = prepared->second;
            }
            std::vector<std::int32_t> inferred_parameter_types;
            if (!isServerVersionQuery(prepared_statement.query)) {
                const auto inferred =
                    sqlExecutor_->describeParameterTypes(
                        prepared_statement.query,
                        prepared_statement.paramTypes);
                if (!inferred) {
                    processingExtendedMessage_ = true;
                    sendErrorResponse(
                        "ERROR",
                        "42000",
                        inferred.error().context());
                    processingExtendedMessage_ = false;
                    return true;
                }
                inferred_parameter_types = *inferred;
            }
            if (parameter_count != inferred_parameter_types.size()) {
                processingExtendedMessage_ = true;
                sendErrorResponse(
                    "ERROR",
                    "08P01",
                    "Bind parameter count does not match the prepared statement");
                processingExtendedMessage_ = false;
                return true;
            }
            std::vector<themis::query::RelationalSqlParameter> parameters;
            parameters.reserve(parameter_count);
            for (std::uint16_t index = 0; index < parameter_count; ++index) {
                const auto encoded_length = readU32(payload, offset);
                const auto length = static_cast<std::int32_t>(encoded_length);
                if (length == -1) {
                    parameters.push_back({
                        inferred_parameter_types[index],
                        std::nullopt});
                    continue;
                }
                if (length < 0 ||
                    static_cast<std::size_t>(length) >
                        payload.size() - offset) {
                    throwProtocolError("Bind parameter length is invalid");
                }
                const auto format =
                    parameter_formats.empty()
                        ? 0
                        : parameter_formats.size() == 1
                              ? parameter_formats.front()
                              : parameter_formats[index];
                const auto oid =
                    inferred_parameter_types[index];
                const std::span<const std::uint8_t> raw(
                    payload.data() + offset,
                    static_cast<std::size_t>(length));
                if (format == 0) {
                    parameters.push_back({
                        oid,
                        normalizeJdbcTemporalText(
                            oid,
                            std::string(
                                reinterpret_cast<const char*>(raw.data()),
                                raw.size()))});
                } else {
                    try {
                        parameters.push_back({
                            oid,
                            decodeBinaryParameter(oid, raw)});
                    } catch (const std::exception& exception) {
                        processingExtendedMessage_ = true;
                        sendErrorResponse(
                            "ERROR",
                            "22P02",
                            exception.what());
                        processingExtendedMessage_ = false;
                        return true;
                    }
                }
                offset += static_cast<std::size_t>(length);
            }

            const auto result_format_count = readU16(payload, offset);
            std::vector<std::int16_t> result_formats;
            result_formats.reserve(result_format_count);
            for (std::uint16_t index = 0;
                 index < result_format_count; ++index) {
                const auto format =
                    static_cast<std::int16_t>(
                        readU16(payload, offset));
                if (format != 0 && format != 1) {
                    processingExtendedMessage_ = true;
                    sendErrorResponse(
                        "ERROR", "0A000",
                        "Unsupported Bind result format code " +
                            std::to_string(format));
                    processingExtendedMessage_ = false;
                    return true;
                }
                result_formats.push_back(format);
            }
            require_consumed();
            processingExtendedMessage_ = true;
            handleBind(
                portal,
                statement,
                parameters,
                result_formats);
            processingExtendedMessage_ = false;
            return true;
        }
        case 'E': {
            const auto portal = readCString(payload, offset);
            const auto maximum_rows =
                static_cast<std::int32_t>(readU32(payload, offset));
            if (maximum_rows < 0) {
                throwProtocolError("Execute maxRows is negative");
            }
            require_consumed();
            processingExtendedMessage_ = true;
            handleExecute(portal, maximum_rows);
            processingExtendedMessage_ = false;
            return true;
        }
        case 'D':
        case 'C': {
            if (payload.empty()) {
                throwProtocolError("Describe/Close message is missing its target type");
            }
            const char target_type =
                static_cast<char>(payload[offset++]);
            if (target_type != 'S' && target_type != 'P') {
                throwProtocolError("Describe/Close target type must be S or P");
            }
            const auto name = readCString(payload, offset);
            require_consumed();
            processingExtendedMessage_ = true;
            if (type == 'D') {
                handleDescribe(target_type, name);
            } else {
                handleClose(target_type, name);
            }
            processingExtendedMessage_ = false;
            return true;
        }
        case 'S':
            require_consumed();
            handleSync();
            return true;
        case 'H':
            require_consumed();
            return true;
        case 'X':
            require_consumed();
            handleTerminate();
            return false;
        case 'd':
            handleCopyData(
                std::vector<uint8_t>(payload.begin(), payload.end()));
            return true;
        case 'c':
            require_consumed();
            handleCopyDone();
            return true;
        case 'f': {
            const auto message = readCString(payload, offset);
            require_consumed();
            handleCopyFail(message);
            return true;
        }
        default:
            throwProtocolError(
                std::string("unsupported frontend message type '") +
                type + "'");
    }
}

[[noreturn]] void PostgresSession::throwProtocolError(
    const std::string& message) const {
    throw std::runtime_error(message);
}

void PostgresSession::rejectProtocolError(const std::string& message) {
    THEMIS_WARN("PostgreSQL frontend framing rejected: {}", message);
    cancelReadTimeout();
    sendErrorResponse(
        inStartup_.load(std::memory_order_acquire) ? "FATAL" : "ERROR",
        "08P01",
        "Protocol violation: " + message);
    closeAfterWrite_.store(true, std::memory_order_release);
}

/**
 * @brief Do Write.
 * @details Calls: lock(), empty(), front(), shared_from_this(), armWriteTimeout(), asio::async_write(), asio::buffer(), cancelWriteTimeout().
 */
void PostgresSession::doWrite() {
    std::shared_ptr<std::vector<uint8_t>> message;
    {
        std::lock_guard<std::mutex> lock(writeMutex_);
        if (writeQueue_.empty()) {
            writeInProgress_ = false;
            return;
        }
        message = std::make_shared<std::vector<uint8_t>>(writeQueue_.front());
    }

    auto self = shared_from_this();
    armWriteTimeout();
    asio::async_write(socket_, asio::buffer(*message),
        [this, self, message](boost::beast::error_code ec, std::size_t /*bytes_transferred*/) {
            try {
                cancelWriteTimeout();
                if (ec || stopped_.load(std::memory_order_acquire)) {
                    stop();
                    return;
                }

                bool shouldContinue = false;
                {
                    std::lock_guard<std::mutex> lock(writeMutex_);
                    if (!writeQueue_.empty()) {
                        writeQueue_.pop_front();
                    }
                    shouldContinue = !writeQueue_.empty();
                    if (!shouldContinue) {
                        writeInProgress_ = false;
                    }
                }
                if (shouldContinue) {
                    doWrite();
                } else if (closeAfterWrite_.load(
                               std::memory_order_acquire)) {
                    stop();
                }
            } catch (const std::exception& e) {
                std::cerr << "[PostgresSession] Write completion handler error: " << e.what() << "\n";
                stop();
            } catch (...) {
                THEMIS_WARN("postgres_session: unhandled exception caught");
                logCurrentException("Write completion handler error");
                stop();
            }
        });
}

/**
 * @brief Write Message.
 * @param[in] type Input parameter.
 * @param[in] payload Input parameter.
 * @details Calls: push_back(), size(), insert(), end(), begin(), weak_from_this(), lock(), asio::dispatch().
 */
void PostgresSession::writeMessage(char type, const std::vector<uint8_t>& payload) {
    // Format PostgreSQL wire protocol message
    // Format: [Type(1 byte), Length(4 bytes, big-endian), Payload]
    // Length includes the 4 bytes of the length field itself
    
    std::vector<uint8_t> message;
    message.push_back(type);
    
    int32_t length = payload.size() + 4;
    message.push_back((length >> 24) & 0xFF);
    message.push_back((length >> 16) & 0xFF);
    message.push_back((length >> 8) & 0xFF);
    message.push_back(length & 0xFF);
    
    message.insert(message.end(), payload.begin(), payload.end());

    auto weak_self = weak_from_this();
    if (auto self = weak_self.lock()) {
        asio::dispatch(socket_.get_executor(), [self, message = std::move(message)]() mutable {
            self->enqueueWrite(std::move(message));
        });
        return;
    }

    enqueueWrite(std::move(message));
}

/**
 * @brief Enqueue Write.
 * @param[in] message Input parameter.
 * @details Calls: load(), lock(), empty(), push_back(), std::move(), doWrite().
 */
void PostgresSession::enqueueWrite(std::vector<uint8_t> message) {
    if (stopped_.load(std::memory_order_acquire)) {
        return;
    }

    bool shouldStartWrite = false;
    {
        std::lock_guard<std::mutex> lock(writeMutex_);
        shouldStartWrite = !writeInProgress_ && writeQueue_.empty();
        writeQueue_.push_back(std::move(message));
        if (shouldStartWrite) {
            writeInProgress_ = true;
        }
    }

    if (shouldStartWrite) {
        doWrite();
    }
}

void PostgresSession::enqueueRawWrite(std::vector<uint8_t> bytes) {
    enqueueWrite(std::move(bytes));
}

/**
 * @brief Is Schema Query.
 * @param[in] query Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: std::transform(), begin(), end(), find().
 */
bool PostgresSession::isSchemaQuery(const std::string& query) {
    std::string lowerQuery = query;
    std::transform(lowerQuery.begin(), lowerQuery.end(), lowerQuery.begin(), ::tolower);
    
    return lowerQuery.find("pg_catalog") != std::string::npos ||
           lowerQuery.find("information_schema") != std::string::npos ||
           lowerQuery.find("pg_type") != std::string::npos ||
           lowerQuery.find("pg_class") != std::string::npos ||
           lowerQuery.find("pg_namespace") != std::string::npos ||
           lowerQuery.find("pg_attribute") != std::string::npos ||
           lowerQuery.find("pg_database") != std::string::npos;
}

/**
 * @brief Handle Schema Query.
 * @param[in] query Input parameter.
 * @details Calls: std::transform(), begin(), end(), find(), sendRowDescription(), sendDataRow(), sendCommandComplete(), listCollections().
 */
void PostgresSession::handleSchemaQuery(const std::string& query) {
    static_cast<void>(query);
    sendErrorResponse(
        "ERROR",
        "0A000",
        "PostgreSQL catalog SQL is not supported by this bounded provider");
}

#endif // THEMIS_ENABLE_POSTGRES_WIRE
