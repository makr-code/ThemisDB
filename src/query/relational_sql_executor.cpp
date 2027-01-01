/**
 * @file relational_sql_executor.cpp
 * @brief RocksDB-backed bounded relational SQL execution.
 */

#include "query/relational_sql_executor.h"

#include "index/secondary_index.h"
#include "query/sql_parser.h"
#include "storage/base_entity.h"
#include "storage/key_schema.h"
#include "storage/rocksdb_wrapper.h"
#include "transaction/transaction_manager.h"
#include "utils/error_registry.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <limits>
#include <locale>
#include <map>
#include <mutex>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace themis::query {
namespace {

using Json = nlohmann::json;

constexpr std::size_t kMaxRowsPerStatement = 100000;
constexpr std::size_t kMaxResultBytes = 64 * 1024 * 1024;
constexpr std::size_t kMaxExactNumericDigits = 256;
constexpr std::size_t kMaxExactNumericScale = 1000;
constexpr std::string_view kExactDecimalTag = "$themis_exact_decimal";
constexpr std::string_view kSchemaPrefix = "pgschema:table:";

struct ParameterContext {
    const std::vector<RelationalSqlParameter>& values;
};

using RowContext = std::unordered_map<std::string, Json>;

[[nodiscard]] std::string upper(std::string text) {
    std::transform(
        text.begin(), text.end(), text.begin(),
        [](unsigned char ch) { return static_cast<char>(std::toupper(ch)); });
    return text;
}

[[nodiscard]] bool isIdentifier(const std::string& value) {
    if (value.empty() || value.size() > 1024) {
        return false;
    }
    if (!std::isalpha(static_cast<unsigned char>(value.front())) &&
        value.front() != '_') {
        return false;
    }
    return std::all_of(value.begin(), value.end(), [](unsigned char ch) {
        return std::isalnum(ch) || ch == '_';
    });
}

[[nodiscard]] int32_t postgresOid(const std::string& type_name) {
    auto type = upper(type_name);
    if (const auto modifier = type.find('(');
        modifier != std::string::npos) {
        type.erase(modifier);
    }
    if (type == "BOOL" || type == "BOOLEAN") {
        return 16;
    }
    if (type == "SMALLINT" || type == "INT2") {
        return 21;
    }
    if (type == "INTEGER" || type == "INT" || type == "INT4" ||
        type == "SERIAL") {
        return 23;
    }
    if (type == "BIGINT" || type == "INT8" || type == "BIGSERIAL") {
        return 20;
    }
    if (type == "REAL" || type == "FLOAT4") {
        return 700;
    }
    if (type == "DOUBLE PRECISION" || type == "FLOAT8" || type == "FLOAT") {
        return 701;
    }
    if (type == "NUMERIC" || type == "DECIMAL") {
        return 1700;
    }
    if (type == "TEXT") {
        return 25;
    }
    if (type == "CHAR" || type == "CHARACTER" ||
        type == "VARCHAR" || type == "CHARACTER VARYING") {
        return 1043;
    }
    if (type == "DATE") {
        return 1082;
    }
    if (type == "TIMESTAMP" ||
        type == "TIMESTAMP WITHOUT TIME ZONE") {
        return 1114;
    }
    throw std::invalid_argument("Unsupported SQL type '" + type_name + "'");
}

[[nodiscard]] int16_t postgresTypeSize(int32_t oid) {
    switch (oid) {
        case 16: return 1;
        case 20: return 8;
        case 21: return 2;
        case 23: return 4;
        case 700: return 4;
        case 701: return 8;
        case 1082: return 4;
        case 1114: return 8;
        default: return -1;
    }
}

[[nodiscard]] bool supportedParameterOid(int32_t oid) {
    return oid == 0 || oid == 16 || oid == 20 || oid == 21 ||
           oid == 23 || oid == 25 || oid == 1043 || oid == 700 ||
           oid == 701 || oid == 1082 || oid == 1114 || oid == 1700;
}

struct ExactDecimal {
    bool negative = false;
    std::string digits;
    std::size_t scale = 0;
};

[[nodiscard]] ExactDecimal parseExactDecimal(const std::string& text) {
    if (text.empty() || text.size() > kMaxExactNumericDigits + 4) {
        throw std::invalid_argument("Numeric value exceeds the bounded precision");
    }
    std::size_t offset = 0;
    bool negative = false;
    if (text[offset] == '+' || text[offset] == '-') {
        negative = text[offset] == '-';
        ++offset;
    }
    std::string digits;
    bool saw_digit = false;
    while (offset < text.size() && text[offset] >= '0' &&
           text[offset] <= '9') {
        digits.push_back(text[offset++]);
        saw_digit = true;
    }
    std::size_t scale = 0;
    if (offset < text.size() && text[offset] == '.') {
        ++offset;
        while (offset < text.size() && text[offset] >= '0' &&
               text[offset] <= '9') {
            digits.push_back(text[offset++]);
            ++scale;
            saw_digit = true;
        }
        if (scale == 0) {
            throw std::invalid_argument("Invalid exact decimal parameter");
        }
    }
    if (!saw_digit || offset != text.size()) {
        throw std::invalid_argument("Invalid exact decimal parameter");
    }
    while (digits.size() > 1 && digits.front() == '0') {
        digits.erase(digits.begin());
    }
    if (digits.size() > kMaxExactNumericDigits || scale > kMaxExactNumericScale) {
        throw std::invalid_argument("Numeric value exceeds the bounded precision");
    }
    if (std::all_of(
            digits.begin(), digits.end(),
            [](char digit) { return digit == '0'; })) {
        negative = false;
    }
    return {negative, std::move(digits), scale};
}

[[nodiscard]] std::string renderExactDecimal(const ExactDecimal& value) {
    std::string digits = value.digits;
    std::string rendered;
    if (value.scale == 0) {
        rendered = std::move(digits);
    } else if (value.scale >= digits.size()) {
        rendered = "0.";
        rendered.append(value.scale - digits.size(), '0');
        rendered += digits;
    } else {
        const auto point = digits.size() - value.scale;
        rendered = digits.substr(0, point);
        rendered.push_back('.');
        rendered += digits.substr(point);
    }
    if (value.negative) {
        rendered.insert(rendered.begin(), '-');
    }
    return rendered;
}

[[nodiscard]] bool isExactDecimal(const Json& value) {
    return value.is_object() && value.size() == 1 &&
        value.contains(std::string(kExactDecimalTag)) &&
        value.at(std::string(kExactDecimalTag)).is_string();
}

[[nodiscard]] ExactDecimal exactDecimalValue(const Json& value) {
    if (isExactDecimal(value)) {
        return parseExactDecimal(
            value.at(std::string(kExactDecimalTag)).get<std::string>());
    }
    if (value.is_number_integer()) {
        return parseExactDecimal(std::to_string(value.get<std::int64_t>()));
    }
    if (value.is_number_unsigned()) {
        return parseExactDecimal(std::to_string(value.get<std::uint64_t>()));
    }
    if (value.is_number_float()) {
        std::ostringstream stream;
        stream.imbue(std::locale::classic());
        stream << std::setprecision(
            std::numeric_limits<double>::max_digits10)
               << value.get<double>();
        return parseExactDecimal(stream.str());
    }
    if (value.is_string()) {
        return parseExactDecimal(value.get<std::string>());
    }
    throw std::invalid_argument("Expression requires exact numeric values");
}

[[nodiscard]] Json exactDecimalJson(ExactDecimal value) {
    return Json::object({
        {std::string(kExactDecimalTag), renderExactDecimal(value)}
    });
}

void incrementDigits(std::string& digits) {
    for (std::size_t index = digits.size(); index > 0; --index) {
        if (digits[index - 1] != '9') {
            ++digits[index - 1];
            return;
        }
        digits[index - 1] = '0';
    }
    digits.insert(digits.begin(), '1');
}

[[nodiscard]] int compareMagnitude(
    const std::string& left,
    const std::string& right) {
    if (left.size() != right.size()) {
        return left.size() < right.size() ? -1 : 1;
    }
    if (left == right) {
        return 0;
    }
    return left < right ? -1 : 1;
}

[[nodiscard]] ExactDecimal roundDecimal(
    ExactDecimal value,
    std::size_t scale) {
    if (scale > kMaxExactNumericScale) {
        throw std::invalid_argument("Numeric value exceeds the bounded scale");
    }
    if (value.scale < scale) {
        if (value.digits.size() > kMaxExactNumericDigits - (scale - value.scale)) {
            throw std::invalid_argument("Numeric value exceeds the bounded precision");
        }
        value.digits.append(scale - value.scale, '0');
        value.scale = scale;
        return value;
    }
    if (value.scale == scale) {
        return value;
    }
    const auto removed = value.scale - scale;
    const auto keep = value.digits.size() > removed
        ? value.digits.size() - removed
        : 0;
    const bool round_up = value.digits.size() >= removed &&
        removed > 0 &&
        value.digits[value.digits.size() - removed] >= '5';
    std::string retained =
        keep == 0 ? "0" : value.digits.substr(0, keep);
    if (round_up) {
        incrementDigits(retained);
    }
    while (retained.size() > 1 && retained.front() == '0') {
        retained.erase(retained.begin());
    }
    if (retained == "0") {
        value.negative = false;
    }
    value.digits = std::move(retained);
    value.scale = scale;
    return value;
}

[[nodiscard]] std::pair<std::string, std::string> alignedDecimalStrings(
    ExactDecimal left,
    ExactDecimal right) {
    const auto scale = std::max(left.scale, right.scale);
    if (scale > kMaxExactNumericScale) {
        throw std::invalid_argument("Numeric operation exceeds the bounded scale");
    }
    left.digits.append(scale - left.scale, '0');
    right.digits.append(scale - right.scale, '0');
    const auto width = std::max(left.digits.size(), right.digits.size());
    if (width > kMaxExactNumericDigits) {
        throw std::invalid_argument("Numeric operation exceeds the bounded precision");
    }
    left.digits.insert(0, width - left.digits.size(), '0');
    right.digits.insert(0, width - right.digits.size(), '0');
    return {std::move(left.digits), std::move(right.digits)};
}

[[nodiscard]] std::string addDigitStrings(
    const std::string& left,
    const std::string& right) {
    std::string result;
    result.reserve(std::max(left.size(), right.size()) + 1);
    int carry = 0;
    for (std::size_t index = left.size(); index > 0; --index) {
        const auto sum = (left[index - 1] - '0') +
            (right[index - 1] - '0') + carry;
        result.push_back(static_cast<char>('0' + (sum % 10)));
        carry = sum / 10;
    }
    if (carry != 0) {
        result.push_back(static_cast<char>('0' + carry));
    }
    std::reverse(result.begin(), result.end());
    if (result.size() > kMaxExactNumericDigits) {
        throw std::invalid_argument("Numeric operation exceeds the bounded precision");
    }
    return result;
}

[[nodiscard]] std::string subtractDigitStrings(
    const std::string& left,
    const std::string& right) {
    std::string result(left.size(), '0');
    int borrow = 0;
    for (std::size_t index = left.size(); index > 0; --index) {
        int difference = (left[index - 1] - '0') -
            (right[index - 1] - '0') - borrow;
        if (difference < 0) {
            difference += 10;
            borrow = 1;
        } else {
            borrow = 0;
        }
        result[index - 1] = static_cast<char>('0' + difference);
    }
    const auto nonzero = result.find_first_not_of('0');
    return nonzero == std::string::npos ? "0" : result.substr(nonzero);
}

[[nodiscard]] ExactDecimal addExactDecimals(
    ExactDecimal left,
    const ExactDecimal& right,
    bool subtract = false) {
    const auto scale = std::max(left.scale, right.scale);
    auto [left_digits, right_digits] =
        alignedDecimalStrings(left, right);
    const bool right_negative = right.negative != subtract;
    if (left.negative == right_negative) {
        left.digits = addDigitStrings(left_digits, right_digits);
        left.negative = left.negative && left.digits != "0";
    } else {
        const auto magnitude = compareMagnitude(left_digits, right_digits);
        if (magnitude >= 0) {
            left.digits = subtractDigitStrings(left_digits, right_digits);
        } else {
            left.digits = subtractDigitStrings(right_digits, left_digits);
            left.negative = right_negative;
        }
        if (left.digits == "0") {
            left.negative = false;
        }
    }
    left.scale = scale;
    return left;
}

[[nodiscard]] int compareExactDecimals(
    const ExactDecimal& left,
    const ExactDecimal& right) {
    if (left.negative != right.negative) {
        return left.negative ? -1 : 1;
    }
    const auto [left_digits, right_digits] =
        alignedDecimalStrings(left, right);
    const auto magnitude = compareMagnitude(left_digits, right_digits);
    return left.negative ? -magnitude : magnitude;
}

[[nodiscard]] std::string renderValue(const Json& value) {
    if (isExactDecimal(value)) {
        return renderExactDecimal(exactDecimalValue(value));
    }
    if (value.is_null()) {
        return "";
    }
    if (value.is_string()) {
        return value.get<std::string>();
    }
    if (value.is_boolean()) {
        return value.get<bool>() ? "true" : "false";
    }
    return value.dump();
}

[[nodiscard]] std::optional<std::string> nullableValue(const Json& value) {
    if (value.is_null()) {
        return std::nullopt;
    }
    return renderValue(value);
}

[[nodiscard]] bool isNumeric(const Json& value) {
    return isExactDecimal(value) || value.is_number_integer() ||
           value.is_number_unsigned() || value.is_number_float();
}

[[nodiscard]] long double numericValue(const Json& value) {
    if (isExactDecimal(value)) {
        throw std::invalid_argument(
            "Exact numeric values cannot be converted through floating point");
    }
    if (value.is_number_integer()) {
        return static_cast<long double>(value.get<int64_t>());
    }
    if (value.is_number_unsigned()) {
        return static_cast<long double>(value.get<uint64_t>());
    }
    if (value.is_number_float()) {
        return static_cast<long double>(value.get<double>());
    }
    throw std::invalid_argument("Expression requires numeric values");
}

[[nodiscard]] bool decimalDigits(
    const std::string& text,
    std::size_t offset,
    std::size_t length) {
    if (offset + length > text.size()) {
        return false;
    }
    return std::all_of(
        text.begin() + static_cast<std::ptrdiff_t>(offset),
        text.begin() + static_cast<std::ptrdiff_t>(offset + length),
        [](unsigned char ch) { return std::isdigit(ch) != 0; });
}

[[nodiscard]] int decimalNumber(
    const std::string& text,
    std::size_t offset,
    std::size_t length) {
    int value = 0;
    for (std::size_t index = offset; index < offset + length; ++index) {
        value = value * 10 + (text[index] - '0');
    }
    return value;
}

[[nodiscard]] bool isLeapYear(int year) {
    return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
}

[[nodiscard]] bool isValidIsoDate(const std::string& text) {
    if (text.size() != 10 || text[4] != '-' || text[7] != '-' ||
        !decimalDigits(text, 0, 4) ||
        !decimalDigits(text, 5, 2) ||
        !decimalDigits(text, 8, 2)) {
        return false;
    }
    const auto year = decimalNumber(text, 0, 4);
    const auto month = decimalNumber(text, 5, 2);
    const auto day = decimalNumber(text, 8, 2);
    if (year == 0 || month < 1 || month > 12) {
        return false;
    }
    static constexpr std::array<int, 12> month_lengths{
        31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    auto maximum =
        month_lengths[static_cast<std::size_t>(month - 1)];
    if (month == 2 && isLeapYear(year)) {
        ++maximum;
    }
    return day >= 1 && day <= maximum;
}

[[nodiscard]] bool isValidIsoTimestamp(const std::string& text) {
    if (text.size() < 19 || text[10] != 'T' && text[10] != ' ' ||
        text[13] != ':' || text[16] != ':' ||
        !decimalDigits(text, 11, 2) ||
        !decimalDigits(text, 14, 2) ||
        !decimalDigits(text, 17, 2) ||
        !isValidIsoDate(text.substr(0, 10))) {
        return false;
    }
    if (decimalNumber(text, 11, 2) > 23 ||
        decimalNumber(text, 14, 2) > 59 ||
        decimalNumber(text, 17, 2) > 59) {
        return false;
    }
    if (text.size() == 19) {
        return true;
    }
    if (text[19] != '.' || text.size() < 21 || text.size() > 29) {
        return false;
    }
    return decimalDigits(text, 20, text.size() - 20);
}

[[nodiscard]] Json parameterJson(const RelationalSqlParameter& parameter) {
    if (!parameter.text) {
        return nullptr;
    }
    const std::string& text = *parameter.text;
    switch (parameter.type_oid) {
        case 0:
        case 25:
        case 1043:
            return text;
        case 16:
            if (text == "t" || text == "true" || text == "1" ||
                text == "TRUE") {
                return true;
            }
            if (text == "f" || text == "false" || text == "0" ||
                text == "FALSE") {
                return false;
            }
            throw std::invalid_argument("Invalid boolean parameter");
        case 20:
        case 21:
        case 23: {
            int64_t value = 0;
            const auto result = std::from_chars(
                text.data(), text.data() + text.size(), value);
            if (result.ec != std::errc{} ||
                result.ptr != text.data() + text.size()) {
                throw std::invalid_argument("Invalid integer parameter");
            }
            if (parameter.type_oid == 21 &&
                (value < std::numeric_limits<int16_t>::min() ||
                 value > std::numeric_limits<int16_t>::max())) {
                throw std::invalid_argument("smallint parameter is out of range");
            }
            if (parameter.type_oid == 23 &&
                (value < std::numeric_limits<int32_t>::min() ||
                 value > std::numeric_limits<int32_t>::max())) {
                throw std::invalid_argument("integer parameter is out of range");
            }
            return value;
        }
        case 700:
        case 701: {
            std::size_t consumed = 0;
            double value = 0.0;
            try {
                value = std::stod(text, &consumed);
            } catch (const std::exception&) {
                throw std::invalid_argument("Invalid numeric parameter");
            }
            if (consumed != text.size() || !std::isfinite(value)) {
                throw std::invalid_argument("Invalid numeric parameter");
            }
            return value;
        }
        case 1700:
            return exactDecimalJson(parseExactDecimal(text));
        case 1082:
        case 1114:
            if ((parameter.type_oid == 1082 && !isValidIsoDate(text)) ||
                (parameter.type_oid == 1114 && !isValidIsoTimestamp(text))) {
                throw std::invalid_argument(
                    parameter.type_oid == 1082
                        ? "Invalid date parameter; expected YYYY-MM-DD"
                        : "Invalid timestamp parameter; expected "
                          "YYYY-MM-DD[ T]HH:MM:SS[.fraction]");
            }
            return text;
        default:
            throw std::invalid_argument(
                "Unsupported PostgreSQL parameter OID " +
                std::to_string(parameter.type_oid));
    }
}

[[nodiscard]] std::optional<int> decimalScale(
    const std::string& type_name) {
    const auto open = type_name.find('(');
    const auto comma = type_name.find(',', open);
    const auto close = type_name.find(')', comma);
    if (open == std::string::npos || comma == std::string::npos ||
        close == std::string::npos) {
        return std::nullopt;
    }
    int scale = 0;
    const std::string text = type_name.substr(
        comma + 1, close - comma - 1);
    const auto result = std::from_chars(
        text.data(), text.data() + text.size(), scale);
    if (result.ec != std::errc{} ||
        result.ptr != text.data() + text.size() ||
        scale < 0 || scale > 9) {
        throw std::invalid_argument(
            "Unsupported numeric scale '" + type_name + "'");
    }
    return scale;
}

[[nodiscard]] std::optional<int> decimalPrecision(
    const std::string& type_name) {
    const auto open = type_name.find('(');
    const auto comma = type_name.find(',', open);
    const auto close = type_name.find(')', comma);
    if (open == std::string::npos || comma == std::string::npos ||
        close == std::string::npos) {
        return std::nullopt;
    }
    int precision = 0;
    const std::string text = type_name.substr(open + 1, comma - open - 1);
    const auto result = std::from_chars(
        text.data(), text.data() + text.size(), precision);
    if (result.ec != std::errc{} ||
        result.ptr != text.data() + text.size() ||
        precision < 1 || precision > static_cast<int>(kMaxExactNumericDigits)) {
        throw std::invalid_argument(
            "Unsupported numeric precision '" + type_name + "'");
    }
    return precision;
}

[[nodiscard]] Json coerceSchemaValue(
    const Json& value,
    int32_t oid,
    std::optional<int> scale = std::nullopt,
    std::optional<int> precision = std::nullopt) {
    if (value.is_null()) {
        return value;
    }
    if (value.is_string() && (oid == 25 || oid == 1043)) {
        return value;
    }
    if (oid == 16) {
        if (value.is_boolean()) {
            return value;
        }
        if (value.is_string()) {
            return parameterJson({16, value.get<std::string>()});
        }
        if (value.is_number_integer()) {
            return value.get<int64_t>() != 0;
        }
        throw std::invalid_argument("Expected boolean column value");
    }
    if (oid == 20 || oid == 21 || oid == 23) {
        if (value.is_number_integer()) {
            const auto integer = value.get<int64_t>();
            if (oid == 21 &&
                (integer < std::numeric_limits<int16_t>::min() ||
                 integer > std::numeric_limits<int16_t>::max())) {
                throw std::invalid_argument("smallint value is out of range");
            }
            if (oid == 23 &&
                (integer < std::numeric_limits<int32_t>::min() ||
                 integer > std::numeric_limits<int32_t>::max())) {
                throw std::invalid_argument("integer value is out of range");
            }
            return integer;
        }
        if (value.is_string()) {
            return parameterJson({oid, value.get<std::string>()});
        }
        throw std::invalid_argument("Expected integer column value");
    }
    if (oid == 700 || oid == 701) {
        double coerced = 0.0;
        if (isNumeric(value)) {
            coerced = static_cast<double>(numericValue(value));
        } else if (value.is_string()) {
            coerced = parameterJson(
                {oid, value.get<std::string>()}).get<double>();
        } else {
            throw std::invalid_argument("Expected numeric column value");
        }
        return coerced;
    }
    if (oid == 1700) {
        ExactDecimal decimal;
        if (isNumeric(value)) {
            decimal = exactDecimalValue(value);
        } else if (value.is_string()) {
            decimal = parseExactDecimal(value.get<std::string>());
        } else {
            throw std::invalid_argument("Expected numeric column value");
        }
        if (scale) {
            decimal = roundDecimal(std::move(decimal), *scale);
        }
        const auto integer_digits =
            decimal.digits.size() > decimal.scale
                ? decimal.digits.size() - decimal.scale
                : 0;
        if (precision && static_cast<std::int64_t>(integer_digits) >
                static_cast<std::int64_t>(*precision) -
                    static_cast<std::int64_t>(scale.value_or(0))) {
            throw std::invalid_argument("Numeric value exceeds column precision");
        }
        return exactDecimalJson(std::move(decimal));
    }
    if ((oid == 25 || oid == 1043) && !value.is_structured()) {
        return renderValue(value);
    }
    if (oid == 1082 || oid == 1114) {
        if (value.is_string()) {
            return parameterJson({oid, value.get<std::string>()});
        }
        throw std::invalid_argument("Expected date/timestamp text");
    }
    throw std::invalid_argument("Unsupported schema type coercion");
}

[[nodiscard]] std::int32_t postgresNumericTypeModifier(
    const std::string& type_name) {
    const auto precision = decimalPrecision(type_name);
    const auto scale = decimalScale(type_name);
    if (!precision || !scale) {
        return -1;
    }
    if (*scale > *precision) {
        throw std::invalid_argument(
            "Numeric scale exceeds declared precision '" + type_name + "'");
    }
    return static_cast<std::int32_t>(
        ((*precision << 16) | *scale) + 4);
}

[[nodiscard]] Json schemaValue(const SQLValue& value) {
    return std::visit(
        [](const auto& entry) -> Json {
            using T = std::decay_t<decltype(entry)>;
            if constexpr (std::is_same_v<T, std::nullptr_t>) {
                return nullptr;
            } else if constexpr (std::is_same_v<T, bool>) {
                return entry;
            } else if constexpr (std::is_same_v<T, int64_t>) {
                return entry;
            } else if constexpr (std::is_same_v<T, double>) {
                return entry;
            } else if constexpr (std::is_same_v<T, std::string>) {
                return entry;
            } else {
                throw std::invalid_argument(
                    "SQL parameter requires an execution parameter context");
            }
        },
        value);
}

struct SchemaColumn {
    std::string name;
    std::string type_name;
    int32_t type_oid = 25;
    int16_t type_size = -1;
    bool nullable = true;
    bool primary = false;
    bool unique = false;
};

struct SchemaForeignKey {
    std::vector<std::string> columns;
    std::string table;
    std::vector<std::string> referenced_columns;
};

struct SchemaIndex {
    std::string name;
    std::vector<std::string> columns;
    bool unique = false;
};

struct TableSchema {
    std::string name;
    std::vector<SchemaColumn> columns;
    std::vector<std::string> primary_key;
    std::vector<std::vector<std::string>> unique_constraints;
    std::vector<SchemaForeignKey> foreign_keys;
    std::vector<SchemaIndex> indexes;

    [[nodiscard]] const SchemaColumn* findColumn(
        const std::string& target_name) const {
        const auto it = std::find_if(
            columns.begin(), columns.end(),
            [&](const SchemaColumn& column) {
                return column.name == target_name;
            });
        return it == columns.end() ? nullptr : &*it;
    }
};

[[nodiscard]] Json schemaToJson(const TableSchema& schema) {
    Json columns = Json::array();
    for (const auto& column : schema.columns) {
        columns.push_back({
            {"name", column.name},
            {"type_name", column.type_name},
            {"type_oid", column.type_oid},
            {"type_size", column.type_size},
            {"nullable", column.nullable},
            {"primary", column.primary},
            {"unique", column.unique}});
    }
    Json foreign_keys = Json::array();
    for (const auto& key : schema.foreign_keys) {
        foreign_keys.push_back({
            {"columns", key.columns},
            {"table", key.table},
            {"referenced_columns", key.referenced_columns}});
    }
    Json indexes = Json::array();
    for (const auto& index : schema.indexes) {
        indexes.push_back({
            {"name", index.name},
            {"columns", index.columns},
            {"unique", index.unique}});
    }
    return {
        {"version", 1},
        {"name", schema.name},
        {"columns", std::move(columns)},
        {"primary_key", schema.primary_key},
        {"unique_constraints", schema.unique_constraints},
        {"foreign_keys", std::move(foreign_keys)},
        {"indexes", std::move(indexes)}};
}

[[nodiscard]] TableSchema schemaFromJson(const Json& json) {
    if (!json.is_object() || json.value("version", 0) != 1 ||
        !json.contains("columns") || !json["columns"].is_array()) {
        throw std::runtime_error("Persisted relational schema is malformed");
    }
    TableSchema schema;
    schema.name = json.at("name").get<std::string>();
    for (const auto& entry : json.at("columns")) {
        SchemaColumn column;
        column.name = entry.at("name").get<std::string>();
        column.type_name = entry.at("type_name").get<std::string>();
        column.type_oid = entry.at("type_oid").get<int32_t>();
        column.type_size = entry.at("type_size").get<int16_t>();
        column.nullable = entry.at("nullable").get<bool>();
        column.primary = entry.at("primary").get<bool>();
        column.unique = entry.at("unique").get<bool>();
        schema.columns.push_back(std::move(column));
    }
    schema.primary_key =
        json.value("primary_key", std::vector<std::string>{});
    schema.unique_constraints =
        json.value(
            "unique_constraints", std::vector<std::vector<std::string>>{});
    for (const auto& entry :
         json.value("foreign_keys", Json::array())) {
        SchemaForeignKey key;
        key.columns = entry.at("columns").get<std::vector<std::string>>();
        key.table = entry.at("table").get<std::string>();
        key.referenced_columns =
            entry.at("referenced_columns").get<std::vector<std::string>>();
        schema.foreign_keys.push_back(std::move(key));
    }
    for (const auto& entry : json.value("indexes", Json::array())) {
        SchemaIndex index;
        index.name = entry.at("name").get<std::string>();
        index.columns =
            entry.at("columns").get<std::vector<std::string>>();
        index.unique = entry.at("unique").get<bool>();
        schema.indexes.push_back(std::move(index));
    }
    return schema;
}

[[nodiscard]] std::string schemaKey(const std::string& table) {
    return std::string(kSchemaPrefix) + table;
}

[[nodiscard]] bool sameJsonValue(const Json& left, const Json& right) {
    if (isExactDecimal(left) || isExactDecimal(right)) {
        return compareExactDecimals(
            exactDecimalValue(left), exactDecimalValue(right)) == 0;
    }
    if (isNumeric(left) && isNumeric(right)) {
        return numericValue(left) == numericValue(right);
    }
    return left == right;
}

[[nodiscard]] int compareJson(const Json& left, const Json& right) {
    if (isExactDecimal(left) || isExactDecimal(right)) {
        return compareExactDecimals(
            exactDecimalValue(left), exactDecimalValue(right));
    }
    if (isNumeric(left) && isNumeric(right)) {
        const auto a = numericValue(left);
        const auto b = numericValue(right);
        return a < b ? -1 : (a > b ? 1 : 0);
    }
    if (left.is_string() && right.is_string()) {
        const auto a = left.get<std::string>();
        const auto b = right.get<std::string>();
        return a < b ? -1 : (a > b ? 1 : 0);
    }
    if (left.is_boolean() && right.is_boolean()) {
        return left.get<bool>() == right.get<bool>()
            ? 0
            : (left.get<bool>() ? 1 : -1);
    }
    if (left.is_null() && right.is_null()) {
        return 0;
    }
    return renderValue(left) < renderValue(right)
        ? -1
        : (renderValue(left) > renderValue(right) ? 1 : 0);
}

[[nodiscard]] std::int64_t checkedIntegerAdd(
    std::int64_t left,
    std::int64_t right) {
    if ((right > 0 &&
         left > std::numeric_limits<std::int64_t>::max() - right) ||
        (right < 0 &&
         left < std::numeric_limits<std::int64_t>::min() - right)) {
        throw std::invalid_argument("Integer addition is out of range");
    }
    return left + right;
}

[[nodiscard]] std::int64_t checkedIntegerSubtract(
    std::int64_t left,
    std::int64_t right) {
    if ((right > 0 &&
         left < std::numeric_limits<std::int64_t>::min() + right) ||
        (right < 0 &&
         left > std::numeric_limits<std::int64_t>::max() + right)) {
        throw std::invalid_argument("Integer subtraction is out of range");
    }
    return left - right;
}

void collectParameterIndices(
    const std::shared_ptr<SQLExpr>& expression,
    std::set<std::size_t>& indices) {
    if (!expression) {
        return;
    }
    if (const auto literal = std::dynamic_pointer_cast<SQLLiteralExpr>(
            expression)) {
        if (const auto parameter =
                std::get_if<SQLParameter>(&literal->value)) {
            indices.insert(parameter->index);
        }
        return;
    }
    if (const auto binary = std::dynamic_pointer_cast<SQLBinaryOpExpr>(
            expression)) {
        collectParameterIndices(binary->left, indices);
        collectParameterIndices(binary->right, indices);
        return;
    }
    if (const auto unary = std::dynamic_pointer_cast<SQLUnaryOpExpr>(
            expression)) {
        collectParameterIndices(unary->operand, indices);
        return;
    }
    if (const auto list = std::dynamic_pointer_cast<SQLListExpr>(
            expression)) {
        for (const auto& element : list->elements) {
            collectParameterIndices(element, indices);
        }
    }
}

[[nodiscard]] std::set<std::size_t> parameterIndices(const SQLASTNode& ast) {
    std::set<std::size_t> indices;
    if (ast.insert) {
        for (const auto& value : ast.insert->values) {
            if (const auto parameter = std::get_if<SQLParameter>(&value)) {
                indices.insert(parameter->index);
            }
        }
    }
    if (ast.update) {
        for (const auto& assignment : ast.update->assignments) {
            collectParameterIndices(assignment.expression, indices);
            if (const auto parameter =
                    std::get_if<SQLParameter>(&assignment.value)) {
                indices.insert(parameter->index);
            }
        }
        collectParameterIndices(
            ast.update->where.value_or(nullptr), indices);
    }
    if (ast.select) {
        collectParameterIndices(
            ast.select->where.value_or(nullptr), indices);
        for (const auto& join : ast.select->joins) {
            collectParameterIndices(join.condition, indices);
        }
    }
    if (ast.del) {
        collectParameterIndices(ast.del->where.value_or(nullptr), indices);
    }
    return indices;
}

void validateBoundParameters(
    const SQLASTNode& ast,
    const std::vector<RelationalSqlParameter>& parameters) {
    const auto indices = parameterIndices(ast);
    std::size_t expected = 0;
    if (!indices.empty()) {
        expected = *indices.rbegin();
    }
    if (parameters.size() != expected) {
        throw std::invalid_argument(
            "Parameter count mismatch: expected " +
            std::to_string(expected) + ", got " +
            std::to_string(parameters.size()));
    }
    for (std::size_t index = 1; index <= expected; ++index) {
        if (!indices.contains(index)) {
            throw std::invalid_argument(
                "SQL parameter $" + std::to_string(index) +
                " is absent from the prepared statement");
        }
    }
    for (const auto& parameter : parameters) {
        if (!supportedParameterOid(parameter.type_oid)) {
            throw std::invalid_argument(
                "Unsupported PostgreSQL parameter OID " +
                std::to_string(parameter.type_oid));
        }
        static_cast<void>(parameterJson(parameter));
    }
}

[[nodiscard]] Json literalJson(
    const SQLValue& value,
    const ParameterContext& parameters) {
    if (const auto parameter = std::get_if<SQLParameter>(&value)) {
        if (parameter->index == 0 ||
            parameter->index > parameters.values.size()) {
            throw std::invalid_argument(
                "Missing bound parameter $" +
                std::to_string(parameter->index));
        }
        return parameterJson(parameters.values[parameter->index - 1]);
    }
    return schemaValue(value);
}

[[nodiscard]] Json expressionValue(
    const std::shared_ptr<SQLExpr>& expression,
    const RowContext& row,
    const ParameterContext& parameters);

[[nodiscard]] Json columnValue(
    const SQLColumnExpr& column,
    const RowContext& row) {
    if (!column.table.empty()) {
        const auto table = row.find(column.table);
        if (table == row.end()) {
            throw std::invalid_argument(
                "Unknown table qualifier '" + column.table + "'");
        }
        const auto it = table->second.find(column.column);
        if (it == table->second.end()) {
            throw std::invalid_argument(
                "Unknown column '" + column.column + "'");
        }
        return *it;
    }
    Json found = nullptr;
    bool matched = false;
    for (const auto& [alias, value] : row) {
        static_cast<void>(alias);
        if (value.contains(column.column)) {
            if (matched) {
                throw std::invalid_argument(
                    "Ambiguous column '" + column.column + "'");
            }
            found = value.at(column.column);
            matched = true;
        }
    }
    if (!matched) {
        throw std::invalid_argument(
            "Unknown column '" + column.column + "'");
    }
    return found;
}

[[nodiscard]] bool likeMatch(const std::string& text, const std::string& pattern) {
    std::string regex = "^";
    regex.reserve(pattern.size() * 2);
    for (char ch : pattern) {
        if (ch == '%') {
            regex += ".*";
        } else if (ch == '_') {
            regex += '.';
        } else {
            if (ch == '.' || ch == '+' || ch == '*' || ch == '?' ||
                ch == '^' || ch == '$' || ch == '(' || ch == ')' ||
                ch == '[' || ch == ']' || ch == '{' || ch == '}' ||
                ch == '\\' || ch == '|') {
                regex.push_back('\\');
            }
            regex.push_back(ch);
        }
    }
    regex.push_back('$');
    try {
        return std::regex_match(text, std::regex(regex));
    } catch (const std::regex_error&) {
        throw std::invalid_argument("LIKE pattern cannot be evaluated");
    }
}

[[nodiscard]] Json expressionValue(
    const std::shared_ptr<SQLExpr>& expression,
    const RowContext& row,
    const ParameterContext& parameters) {
    if (const auto literal = std::dynamic_pointer_cast<SQLLiteralExpr>(
            expression)) {
        return literalJson(literal->value, parameters);
    }
    if (const auto column = std::dynamic_pointer_cast<SQLColumnExpr>(
            expression)) {
        return columnValue(*column, row);
    }
    if (const auto list = std::dynamic_pointer_cast<SQLListExpr>(
            expression)) {
        Json values = Json::array();
        for (const auto& entry : list->elements) {
            values.push_back(expressionValue(entry, row, parameters));
        }
        return values;
    }
    if (const auto unary = std::dynamic_pointer_cast<SQLUnaryOpExpr>(
            expression)) {
        const auto value =
            expressionValue(unary->operand, row, parameters);
        if (unary->op == "NOT") {
            return !value.get<bool>();
        }
        if (unary->op == "IS_NULL") {
            return value.is_null();
        }
        if (unary->op == "IS_NOT_NULL") {
            return !value.is_null();
        }
        throw std::invalid_argument(
            "Unsupported unary SQL operator '" + unary->op + "'");
    }
    if (const auto binary = std::dynamic_pointer_cast<SQLBinaryOpExpr>(
            expression)) {
        if (binary->op == "AND") {
            return expressionValue(binary->left, row, parameters).get<bool>() &&
                   expressionValue(binary->right, row, parameters).get<bool>();
        }
        if (binary->op == "OR") {
            return expressionValue(binary->left, row, parameters).get<bool>() ||
                   expressionValue(binary->right, row, parameters).get<bool>();
        }
        const auto left =
            expressionValue(binary->left, row, parameters);
        const auto right =
            expressionValue(binary->right, row, parameters);
        if (binary->op == "+") {
            if (left.is_number_integer() && right.is_number_integer()) {
                return checkedIntegerAdd(
                    left.get<std::int64_t>(),
                    right.get<std::int64_t>());
            }
            if (isExactDecimal(left) || isExactDecimal(right)) {
                return exactDecimalJson(addExactDecimals(
                    exactDecimalValue(left), exactDecimalValue(right)));
            }
            return static_cast<double>(
                numericValue(left) + numericValue(right));
        }
        if (binary->op == "-") {
            if (left.is_number_integer() && right.is_number_integer()) {
                return checkedIntegerSubtract(
                    left.get<std::int64_t>(),
                    right.get<std::int64_t>());
            }
            if (isExactDecimal(left) || isExactDecimal(right)) {
                return exactDecimalJson(addExactDecimals(
                    exactDecimalValue(left), exactDecimalValue(right), true));
            }
            return static_cast<double>(
                numericValue(left) - numericValue(right));
        }
        if (binary->op == "IN") {
            if (!right.is_array()) {
                throw std::invalid_argument("IN requires a value list");
            }
            return std::any_of(
                right.begin(), right.end(),
                [&](const Json& candidate) {
                    return sameJsonValue(left, candidate);
                });
        }
        if (binary->op == "LIKE") {
            return likeMatch(
                renderValue(left), renderValue(right));
        }
        if (left.is_null() || right.is_null()) {
            return false;
        }
        const int compared = compareJson(left, right);
        if (binary->op == "==") {
            return compared == 0;
        }
        if (binary->op == "!=") {
            return compared != 0;
        }
        if (binary->op == "<") {
            return compared < 0;
        }
        if (binary->op == "<=") {
            return compared <= 0;
        }
        if (binary->op == ">") {
            return compared > 0;
        }
        if (binary->op == ">=") {
            return compared >= 0;
        }
        throw std::invalid_argument(
            "Unsupported binary SQL operator '" + binary->op + "'");
    }
    throw std::invalid_argument("Unsupported SQL expression");
}

[[nodiscard]] bool expressionMatches(
    const std::shared_ptr<SQLExpr>& expression,
    const RowContext& row,
    const ParameterContext& parameters) {
    if (!expression) {
        return true;
    }
    const auto value = expressionValue(expression, row, parameters);
    if (!value.is_boolean()) {
        throw std::invalid_argument("SQL predicate does not return boolean");
    }
    return value.get<bool>();
}

[[nodiscard]] std::string primaryKey(
    const TableSchema& schema,
    const Json& row) {
    if (schema.primary_key.empty()) {
        throw std::invalid_argument(
            "Table '" + schema.name +
            "' has no PRIMARY KEY for persisted rows");
    }
    std::string encoded;
    for (const auto& column : schema.primary_key) {
        const auto it = row.find(column);
        if (it == row.end() || it->is_null()) {
            throw std::invalid_argument(
                "Primary-key column '" + column + "' is NULL or absent");
        }
        const auto value = renderValue(*it);
        if (schema.primary_key.size() == 1) {
            encoded = value;
            break;
        }
        encoded += std::to_string(value.size()) + "|" + value;
    }
    if (!KeySchema::isValidNamespaceComponent(encoded)) {
        throw std::invalid_argument(
            "Primary-key encoding is not a valid storage component");
    }
    return encoded;
}

[[nodiscard]] RowContext bindRow(
    const std::string& table,
    const std::string& alias,
    const Json& row) {
    RowContext context;
    context.emplace(table, row);
    if (!alias.empty()) {
        context.emplace(alias, row);
    }
    return context;
}

void validateExpressionColumns(
    const std::shared_ptr<SQLExpr>& expression,
    const std::unordered_map<std::string, TableSchema>& schemas) {
    if (!expression) {
        return;
    }
    if (const auto column =
            std::dynamic_pointer_cast<SQLColumnExpr>(expression)) {
        if (!column->table.empty()) {
            const auto table = schemas.find(column->table);
            if (table == schemas.end()) {
                throw std::invalid_argument(
                    "Unknown table qualifier '" + column->table + "'");
            }
            if (!table->second.findColumn(column->column)) {
                throw std::invalid_argument(
                    "Unknown column '" + column->column +
                    "' in table '" + column->table + "'");
            }
            return;
        }
        std::set<std::string> matches;
        for (const auto& [name, schema] : schemas) {
            static_cast<void>(name);
            if (schema.findColumn(column->column)) {
                matches.insert(schema.name);
            }
        }
        if (matches.empty()) {
            throw std::invalid_argument(
                "Unknown column '" + column->column + "'");
        }
        if (matches.size() > 1) {
            throw std::invalid_argument(
                "Ambiguous column '" + column->column + "'");
        }
        return;
    }
    if (const auto binary =
            std::dynamic_pointer_cast<SQLBinaryOpExpr>(expression)) {
        validateExpressionColumns(binary->left, schemas);
        validateExpressionColumns(binary->right, schemas);
        return;
    }
    if (const auto unary =
            std::dynamic_pointer_cast<SQLUnaryOpExpr>(expression)) {
        validateExpressionColumns(unary->operand, schemas);
        return;
    }
    if (const auto list =
            std::dynamic_pointer_cast<SQLListExpr>(expression)) {
        for (const auto& element : list->elements) {
            validateExpressionColumns(element, schemas);
        }
    }
}

}  // namespace

struct RelationalSqlExecutor::Impl {
    std::shared_ptr<RocksDBWrapper> storage;
    std::shared_ptr<SecondaryIndexManager> indexes;
    std::shared_ptr<TransactionManager> transactions;
    mutable std::mutex mutex;
    std::optional<std::uint64_t> active_serializable_transaction;

    [[nodiscard]] TableSchema loadSchema(const std::string& table) const {
        if (!isIdentifier(table)) {
            throw std::invalid_argument("Invalid table identifier '" + table + "'");
        }
        const auto stored = storage->getString(schemaKey(table));
        if (!stored) {
            throw std::runtime_error(
                stored.error().context().empty()
                    ? "Failed to read relational schema"
                    : stored.error().context());
        }
        if (!stored.value()) {
            throw std::invalid_argument("Table '" + table + "' does not exist");
        }
        return schemaFromJson(Json::parse(*stored.value()));
    }

    [[nodiscard]] std::vector<Json> loadRows(
        const std::string& table,
        std::size_t* byte_count = nullptr,
        TransactionManager::Transaction* transaction = nullptr) const {
        static_cast<void>(loadSchema(table));
        std::vector<Json> rows;
        std::size_t bytes = 0;
        std::string scan_error;
        const auto consume = [&](std::string_view key,
                                 std::string_view value) {
            if (rows.size() >= kMaxRowsPerStatement) {
                scan_error = "Relational scan row limit exceeded";
                return false;
            }
            bytes += value.size();
            if (bytes > kMaxResultBytes) {
                scan_error = "Relational scan byte limit exceeded";
                return false;
            }
            try {
                const auto parsed_key = KeySchema::parseKey(key);
                if (!parsed_key) {
                    scan_error = "Relational scan encountered a non-canonical key";
                    return false;
                }
                const std::string pk(parsed_key->primary_key);
                BaseEntity::Blob blob(value.begin(), value.end());
                const auto entity = BaseEntity::deserialize(pk, blob);
                if (!entity.isParseSuccessful()) {
                    scan_error = "Stored row cannot be decoded";
                    return false;
                }
                rows.push_back(Json::parse(entity.toJson()));
            } catch (const std::exception& exception) {
                scan_error = exception.what();
                return false;
            }
            return true;
        };
        const auto prefix = KeySchema::makeRelationalKey(table, "");
        const auto result = transaction
            ? transaction->scanPrefix(prefix, consume)
            : storage->scanPrefix(prefix, consume);
        if (!result) {
            throw std::runtime_error(result.error().context());
        }
        if (!scan_error.empty()) {
            throw std::runtime_error(scan_error);
        }
        if (byte_count) {
            *byte_count = bytes;
        }
        return rows;
    }

    [[nodiscard]] const SchemaColumn* resolveColumn(
        const SQLColumnExpr& column,
        const std::unordered_map<std::string, TableSchema>& schemas) const {
        if (!column.table.empty()) {
            const auto selected = schemas.find(column.table);
            if (selected == schemas.end()) {
                throw std::invalid_argument(
                    "Unknown table qualifier '" + column.table + "'");
            }
            const auto result = selected->second.findColumn(column.column);
            if (!result) {
                throw std::invalid_argument(
                    "Unknown column '" + column.column + "' in table '" +
                    column.table + "'");
            }
            return result;
        }
        const SchemaColumn* found = nullptr;
        std::set<std::string> matched_tables;
        for (const auto& [qualifier, schema] : schemas) {
            static_cast<void>(qualifier);
            const auto candidate = schema.findColumn(column.column);
            if (!candidate) {
                continue;
            }
            if (matched_tables.insert(schema.name).second) {
                found = candidate;
            }
        }
        if (matched_tables.empty()) {
            throw std::invalid_argument(
                "Unknown column '" + column.column + "'");
        }
        if (matched_tables.size() > 1) {
            throw std::invalid_argument(
                "Ambiguous column '" + column.column + "'");
        }
        return found;
    }

    [[nodiscard]] std::int32_t expressionOid(
        const std::shared_ptr<SQLExpr>& expression,
        const std::unordered_map<std::string, TableSchema>& schemas,
        const std::vector<std::int32_t>& inferred) const {
        if (const auto literal =
                std::dynamic_pointer_cast<SQLLiteralExpr>(expression)) {
            if (const auto parameter =
                    std::get_if<SQLParameter>(&literal->value)) {
                return parameter->index > 0 &&
                               parameter->index <= inferred.size()
                    ? inferred[parameter->index - 1]
                    : 0;
            }
            if (std::holds_alternative<bool>(literal->value)) {
                return 16;
            }
            if (std::holds_alternative<std::int64_t>(literal->value)) {
                return 23;
            }
            if (std::holds_alternative<double>(literal->value)) {
                return 701;
            }
            if (std::holds_alternative<std::string>(literal->value)) {
                return 25;
            }
            return 0;
        }
        if (const auto column =
                std::dynamic_pointer_cast<SQLColumnExpr>(expression)) {
            return resolveColumn(*column, schemas)->type_oid;
        }
        if (const auto unary =
                std::dynamic_pointer_cast<SQLUnaryOpExpr>(expression)) {
            return 16;
        }
        if (const auto binary =
                std::dynamic_pointer_cast<SQLBinaryOpExpr>(expression)) {
            if (binary->op == "AND" || binary->op == "OR" ||
                binary->op == "==" || binary->op == "!=" ||
                binary->op == "<" || binary->op == "<=" ||
                binary->op == ">" || binary->op == ">=" ||
                binary->op == "IN" || binary->op == "LIKE") {
                return 16;
            }
            const auto left = expressionOid(
                binary->left, schemas, inferred);
            const auto right = expressionOid(
                binary->right, schemas, inferred);
            if (left == 0) {
                return right;
            }
            if (right == 0) {
                return left;
            }
            if (left == 1700 || right == 1700) {
                return 1700;
            }
            if (left == 701 || right == 701 ||
                left == 700 || right == 700) {
                return 701;
            }
            if (left == 20 || right == 20) {
                return 20;
            }
            return left;
        }
        return 0;
    }

    void inferExpressionParameterTypes(
        const std::shared_ptr<SQLExpr>& expression,
        std::int32_t expected_oid,
        const std::unordered_map<std::string, TableSchema>& schemas,
        const std::vector<std::int32_t>& declared,
        std::vector<std::int32_t>& inferred) const {
        if (!expression) {
            return;
        }
        const auto assign = [&](std::size_t index) {
            if (index == 0 || index > inferred.size()) {
                throw std::invalid_argument(
                    "SQL parameter index is outside the declared range");
            }
            if (declared[index - 1] != 0 || expected_oid == 0) {
                return;
            }
            if (inferred[index - 1] != 0 &&
                inferred[index - 1] != expected_oid) {
                throw std::invalid_argument(
                    "Cannot infer one PostgreSQL type for parameter $" +
                    std::to_string(index));
            }
            inferred[index - 1] = expected_oid;
        };
        if (const auto literal =
                std::dynamic_pointer_cast<SQLLiteralExpr>(expression)) {
            if (const auto parameter =
                    std::get_if<SQLParameter>(&literal->value)) {
                assign(parameter->index);
            }
            return;
        }
        if (std::dynamic_pointer_cast<SQLColumnExpr>(expression)) {
            return;
        }
        if (const auto unary =
                std::dynamic_pointer_cast<SQLUnaryOpExpr>(expression)) {
            inferExpressionParameterTypes(
                unary->operand, 16, schemas, declared, inferred);
            return;
        }
        if (const auto list =
                std::dynamic_pointer_cast<SQLListExpr>(expression)) {
            for (const auto& entry : list->elements) {
                inferExpressionParameterTypes(
                    entry, expected_oid, schemas, declared, inferred);
            }
            return;
        }
        const auto binary =
            std::dynamic_pointer_cast<SQLBinaryOpExpr>(expression);
        if (!binary) {
            throw std::invalid_argument("Unsupported SQL expression");
        }
        if (binary->op == "AND" || binary->op == "OR") {
            inferExpressionParameterTypes(
                binary->left, 16, schemas, declared, inferred);
            inferExpressionParameterTypes(
                binary->right, 16, schemas, declared, inferred);
            return;
        }
        auto operand_oid = expected_oid;
        if (binary->op != "+" && binary->op != "-") {
            operand_oid = 0;
        }
        const auto left_oid =
            expressionOid(binary->left, schemas, inferred);
        const auto right_oid =
            expressionOid(binary->right, schemas, inferred);
        if (binary->op == "LIKE") {
            operand_oid = 25;
        } else if (operand_oid == 0) {
            operand_oid = left_oid != 0 ? left_oid : right_oid;
        }
        if (binary->op == "IN" && right_oid == 0) {
            inferExpressionParameterTypes(
                binary->left, left_oid, schemas, declared, inferred);
            inferExpressionParameterTypes(
                binary->right,
                left_oid != 0 ? left_oid : right_oid,
                schemas,
                declared,
                inferred);
            return;
        }
        inferExpressionParameterTypes(
            binary->left, operand_oid, schemas, declared, inferred);
        inferExpressionParameterTypes(
            binary->right, operand_oid, schemas, declared, inferred);
    }

    [[nodiscard]] std::vector<std::int32_t> inferParameterTypes(
        const SQLASTNode& ast,
        const std::vector<std::int32_t>& declared_types) const {
        const auto indices = parameterIndices(ast);
        const auto expected = indices.empty() ? 0 : *indices.rbegin();
        if (!declared_types.empty() &&
            declared_types.size() != expected) {
            throw std::invalid_argument(
                "Parameter type count mismatch: expected " +
                std::to_string(expected) + ", got " +
                std::to_string(declared_types.size()));
        }
        auto declared = declared_types;
        if (declared.empty()) {
            declared.resize(expected, 0);
        }
        for (const auto oid : declared) {
            if (!supportedParameterOid(oid)) {
                throw std::invalid_argument(
                    "Unsupported PostgreSQL parameter OID " +
                    std::to_string(oid));
            }
        }
        auto inferred = declared;
        std::unordered_map<std::string, TableSchema> visible;
        if (ast.insert) {
            const auto schema = loadSchema(ast.insert->table);
            for (std::size_t index = 0;
                 index < ast.insert->values.size();
                 ++index) {
                const auto parameter =
                    std::get_if<SQLParameter>(&ast.insert->values[index]);
                if (!parameter) {
                    continue;
                }
                const auto column = schema.findColumn(
                    ast.insert->columns[index]);
                if (!column) {
                    throw std::invalid_argument(
                        "Unknown INSERT column '" +
                        ast.insert->columns[index] + "'");
                }
                if (parameter->index == 0 ||
                    parameter->index > inferred.size()) {
                    throw std::invalid_argument(
                        "SQL parameter index is outside the declared range");
                }
                const auto slot = parameter->index - 1;
                if (declared[slot] == 0) {
                    if (inferred[slot] != 0 &&
                        inferred[slot] != column->type_oid) {
                        throw std::invalid_argument(
                            "Cannot infer one PostgreSQL type for parameter $" +
                            std::to_string(parameter->index));
                    }
                    inferred[slot] = column->type_oid;
                }
            }
        }
        if (ast.update) {
            const auto schema = loadSchema(ast.update->table);
            visible.emplace(ast.update->table, schema);
            for (const auto& assignment : ast.update->assignments) {
                const auto target =
                    schema.findColumn(assignment.column);
                if (!target) {
                    throw std::invalid_argument(
                        "Unknown UPDATE column '" +
                        assignment.column + "'");
                }
                if (const auto parameter =
                        std::get_if<SQLParameter>(&assignment.value)) {
                    if (parameter->index == 0 ||
                        parameter->index > inferred.size()) {
                        throw std::invalid_argument(
                            "SQL parameter index is outside the declared range");
                    }
                    const auto slot = parameter->index - 1;
                    if (declared[slot] == 0) {
                        if (inferred[slot] != 0 &&
                            inferred[slot] != target->type_oid) {
                            throw std::invalid_argument(
                                "Cannot infer one PostgreSQL type for parameter $" +
                                std::to_string(parameter->index));
                        }
                        inferred[slot] = target->type_oid;
                    }
                }
                inferExpressionParameterTypes(
                    assignment.expression,
                    target->type_oid,
                    visible,
                    declared,
                    inferred);
            }
            inferExpressionParameterTypes(
                ast.update->where.value_or(nullptr),
                0,
                visible,
                declared,
                inferred);
        }
        if (ast.del) {
            const auto schema = loadSchema(ast.del->table);
            visible.emplace(ast.del->table, schema);
            inferExpressionParameterTypes(
                ast.del->where.value_or(nullptr),
                0,
                visible,
                declared,
                inferred);
        }
        if (ast.select) {
            const auto schema = loadSchema(ast.select->table);
            visible.emplace(ast.select->table, schema);
            if (!ast.select->table_alias.empty()) {
                visible.emplace(ast.select->table_alias, schema);
            }
            for (const auto& join : ast.select->joins) {
                const auto joined = loadSchema(join.table);
                visible.emplace(join.table, joined);
                if (!join.alias.empty()) {
                    visible.emplace(join.alias, joined);
                }
                inferExpressionParameterTypes(
                    join.condition, 0, visible, declared, inferred);
            }
            inferExpressionParameterTypes(
                ast.select->where.value_or(nullptr),
                0,
                visible,
                declared,
                inferred);
        }
        for (std::size_t index = 0; index < inferred.size(); ++index) {
            if (inferred[index] == 0) {
                throw std::invalid_argument(
                    "PostgreSQL parameter $" +
                    std::to_string(index + 1) +
                    " cannot be inferred from SQL context");
            }
        }
        return inferred;
    }

    void validateForeignKeyDefinitions(
        const TableSchema& schema) const {
        for (const auto& foreign_key : schema.foreign_keys) {
            if (foreign_key.columns.empty() ||
                foreign_key.columns.size() !=
                    foreign_key.referenced_columns.size()) {
                throw std::invalid_argument(
                    "Foreign-key column count does not match references");
            }
            TableSchema loaded_reference;
            const TableSchema* referenced = &schema;
            if (foreign_key.table != schema.name) {
                loaded_reference = loadSchema(foreign_key.table);
                referenced = &loaded_reference;
            }
            for (std::size_t index = 0;
                 index < foreign_key.columns.size();
                 ++index) {
                const auto local = schema.findColumn(
                    foreign_key.columns[index]);
                const auto remote = referenced->findColumn(
                    foreign_key.referenced_columns[index]);
                if (!local) {
                    throw std::invalid_argument(
                        "Foreign key references unknown local column '" +
                        foreign_key.columns[index] + "'");
                }
                if (!remote) {
                    throw std::invalid_argument(
                        "Foreign key references unknown column '" +
                        foreign_key.referenced_columns[index] +
                        "' in table '" + referenced->name + "'");
                }
                if (local->type_oid != remote->type_oid) {
                    throw std::invalid_argument(
                        "Foreign-key column types do not match for '" +
                        local->name + "' and '" + remote->name + "'");
                }
            }
            const bool primary_match =
                referenced->primary_key ==
                    foreign_key.referenced_columns;
            const bool constraint_match = std::any_of(
                referenced->unique_constraints.begin(),
                referenced->unique_constraints.end(),
                [&](const auto& columns) {
                    return columns ==
                        foreign_key.referenced_columns;
                });
            const bool index_match = std::any_of(
                referenced->indexes.begin(),
                referenced->indexes.end(),
                [&](const SchemaIndex& index) {
                    return index.unique &&
                        index.columns ==
                            foreign_key.referenced_columns;
                });
            if (!primary_match && !constraint_match && !index_match) {
                throw std::invalid_argument(
                    "Foreign key referenced columns must exactly match a "
                    "PRIMARY KEY or UNIQUE key in table '" +
                    referenced->name + "'");
            }
        }
    }

    void validateIncomingForeignKeys(
        const TableSchema& schema,
        const std::vector<Json>& remaining_rows,
        TransactionManager::Transaction* transaction = nullptr) const {
        std::vector<std::string> table_names;
        const auto schema_scan = storage->scanPrefix(
            kSchemaPrefix,
            [&](std::string_view key, std::string_view) {
                table_names.emplace_back(key.substr(kSchemaPrefix.size()));
                return true;
            });
        if (!schema_scan) {
            throw std::runtime_error(schema_scan.error().context());
        }
        for (const auto& table : table_names) {
            const auto child = loadSchema(table);
            for (const auto& foreign_key : child.foreign_keys) {
                if (foreign_key.table != schema.name) {
                    continue;
                }
                if (foreign_key.columns.size() !=
                    foreign_key.referenced_columns.size()) {
                    throw std::runtime_error(
                        "Persisted foreign-key metadata has invalid arity");
                }
                const auto child_rows =
                    child.name == schema.name
                        ? remaining_rows
                        : loadRows(
                              child.name, nullptr, transaction);
                for (const auto& child_row : child_rows) {
                    bool any_null = false;
                    for (const auto& column : foreign_key.columns) {
                        if (!child_row.contains(column) ||
                            child_row.at(column).is_null()) {
                            any_null = true;
                            break;
                        }
                    }
                    if (any_null) {
                        continue;
                    }
                    const bool found = std::any_of(
                        remaining_rows.begin(), remaining_rows.end(),
                        [&](const Json& candidate) {
                            for (std::size_t index = 0;
                                 index < foreign_key.columns.size();
                                 ++index) {
                                if (!candidate.contains(
                                        foreign_key.referenced_columns[index]) ||
                                    !sameJsonValue(
                                        child_row.at(
                                            foreign_key.columns[index]),
                                        candidate.at(
                                            foreign_key.referenced_columns[
                                                index]))) {
                                    return false;
                                }
                            }
                            return true;
                        });
                    if (!found) {
                        throw std::invalid_argument(
                            "Operation violates foreign key from '" +
                            child.name + "' into '" + schema.name + "'");
                    }
                }
            }
        }
    }

    void validateOutgoingForeignKeys(
        const TableSchema& schema,
        const std::vector<Json>& rows,
        const std::vector<Json>* final_self_rows = nullptr,
        TransactionManager::Transaction* transaction = nullptr) const {
        std::unordered_map<std::string, std::vector<Json>>
            referenced_rows_by_table;
        for (const auto& foreign_key : schema.foreign_keys) {
            if (foreign_key.table == schema.name && final_self_rows) {
                continue;
            }
            if (!referenced_rows_by_table.contains(foreign_key.table)) {
                referenced_rows_by_table.emplace(
                    foreign_key.table,
                    loadRows(
                        foreign_key.table, nullptr, transaction));
            }
        }
        for (const auto& row : rows) {
            for (const auto& foreign_key : schema.foreign_keys) {
                std::vector<Json> values;
                values.reserve(foreign_key.columns.size());
                bool any_null = false;
                for (const auto& column : foreign_key.columns) {
                    if (!row.contains(column)) {
                        throw std::invalid_argument(
                            "Foreign-key column '" + column + "' is absent");
                    }
                    values.push_back(row.at(column));
                    any_null =
                        any_null || values.back().is_null();
                }
                if (any_null) {
                    continue;
                }
                const auto& referenced_rows =
                    foreign_key.table == schema.name && final_self_rows
                        ? *final_self_rows
                        : referenced_rows_by_table.at(
                              foreign_key.table);
                const bool found = std::any_of(
                    referenced_rows.begin(), referenced_rows.end(),
                    [&](const Json& candidate) {
                        for (std::size_t index = 0;
                             index < foreign_key.referenced_columns.size();
                             ++index) {
                            if (!candidate.contains(
                                    foreign_key.referenced_columns[index]) ||
                                !sameJsonValue(
                                    values[index],
                                    candidate.at(
                                        foreign_key.referenced_columns[
                                            index]))) {
                                return false;
                            }
                        }
                        return true;
                    });
                if (!found) {
                    throw std::invalid_argument(
                        "Foreign-key reference from table '" + schema.name +
                        "' into '" + foreign_key.table +
                        "' was not found");
                }
            }
        }
    }

    [[nodiscard]] void validateRow(
        const TableSchema& schema,
        Json& row,
        const std::optional<Json>& previous = std::nullopt,
        bool validate_foreign_keys = true,
        TransactionManager::Transaction* transaction = nullptr) const {
        for (const auto& column : schema.columns) {
            const auto it = row.find(column.name);
            if (it == row.end() || it->is_null()) {
                if (!column.nullable && !column.primary) {
                    throw std::invalid_argument(
                        "Column '" + column.name + "' is NOT NULL");
                }
                row[column.name] = nullptr;
                continue;
            }
            *it = coerceSchemaValue(
                *it,
                column.type_oid,
                decimalScale(column.type_name),
                decimalPrecision(column.type_name));
        }
        for (const auto& column : schema.primary_key) {
            if (!row.contains(column) || row.at(column).is_null()) {
                throw std::invalid_argument(
                    "Primary-key column '" + column + "' is required");
            }
        }
        if (validate_foreign_keys) {
            validateOutgoingForeignKeys(
                schema, {row}, nullptr, transaction);
        }
        static_cast<void>(previous);
    }

    [[nodiscard]] TableSchema buildSchema(
        const SQLCreateTableStatement& statement) const {
        if (!isIdentifier(statement.table)) {
            throw std::invalid_argument("Invalid table identifier");
        }
        TableSchema schema;
        schema.name = statement.table;
        std::set<std::string> names;
        for (const auto& definition : statement.columns) {
            if (!isIdentifier(definition.name) ||
                !names.insert(definition.name).second) {
                throw std::invalid_argument(
                    "Duplicate or invalid column '" + definition.name + "'");
            }
            SchemaColumn column;
            column.name = definition.name;
            column.type_name = upper(definition.type_name);
            column.type_oid = postgresOid(column.type_name);
            column.type_size = postgresTypeSize(column.type_oid);
            column.nullable = definition.nullable;
            column.primary = definition.primary_key;
            column.unique = definition.unique;
            if (column.primary) {
                column.nullable = false;
                schema.primary_key.push_back(column.name);
            }
            if (column.unique) {
                schema.unique_constraints.push_back({column.name});
            }
            if (!definition.referenced_table.empty()) {
                schema.foreign_keys.push_back({
                    {column.name},
                    definition.referenced_table,
                    {definition.referenced_column}});
            }
            schema.columns.push_back(std::move(column));
        }
        for (const auto& constraint : statement.constraints) {
            for (const auto& column : constraint.columns) {
                if (!schema.findColumn(column)) {
                    throw std::invalid_argument(
                        "Constraint references unknown column '" + column + "'");
                }
            }
            switch (constraint.kind) {
                case SQLTableConstraint::Kind::PrimaryKey:
                    if (!schema.primary_key.empty()) {
                        throw std::invalid_argument(
                            "Table defines more than one primary key");
                    }
                    schema.primary_key = constraint.columns;
                    for (const auto& column : constraint.columns) {
                        const auto column_ptr =
                            std::find_if(
                                schema.columns.begin(), schema.columns.end(),
                                [&](const SchemaColumn& candidate) {
                                    return candidate.name == column;
                                });
                        column_ptr->primary = true;
                        column_ptr->nullable = false;
                    }
                    break;
                case SQLTableConstraint::Kind::Unique:
                    schema.unique_constraints.push_back(
                        constraint.columns);
                    break;
                case SQLTableConstraint::Kind::ForeignKey:
                    schema.foreign_keys.push_back({
                        constraint.columns,
                        constraint.referenced_table,
                        constraint.referenced_columns});
                    break;
            }
        }
        if (schema.primary_key.empty()) {
            throw std::invalid_argument(
                "CREATE TABLE requires a PRIMARY KEY");
        }
        validateForeignKeyDefinitions(schema);
        return schema;
    }

    void persistSchema(const TableSchema& schema) const {
        const auto encoded = schemaToJson(schema).dump();
        if (!storage->put(schemaKey(schema.name), encoded)) {
            throw std::runtime_error(
                "Failed to persist relational table schema");
        }
    }

    [[nodiscard]] RelationalSqlResult createTable(
        const SQLCreateTableStatement& statement) {
        const auto existing = storage->getString(schemaKey(statement.table));
        if (!existing) {
            throw std::runtime_error(existing.error().context());
        }
        if (existing.value()) {
            if (statement.if_not_exists) {
                return {"CREATE TABLE", {}, {}};
            }
            throw std::invalid_argument(
                "Table '" + statement.table + "' already exists");
        }
        auto schema = buildSchema(statement);
        std::vector<std::vector<std::string>> created_constraints;
        try {
            for (const auto& columns : schema.unique_constraints) {
                SecondaryIndexManager::Status result;
                if (columns.size() == 1) {
                    result = indexes->createIndex(
                        schema.name, columns.front(), true);
                } else {
                    result = indexes->createCompositeIndex(
                        schema.name, columns, true);
                }
                if (!result.ok) {
                    throw std::runtime_error(result.message);
                }
                created_constraints.push_back(columns);
                schema.indexes.push_back({
                    "__unique_" + std::to_string(schema.indexes.size()),
                    columns,
                    true});
            }
            persistSchema(schema);
        } catch (...) {
            for (const auto& columns : created_constraints) {
                if (columns.size() == 1) {
                    static_cast<void>(
                        indexes->dropIndex(schema.name, columns.front()));
                } else {
                    static_cast<void>(
                        indexes->dropCompositeIndex(
                            schema.name, columns));
                }
            }
            throw;
        }
        return {"CREATE TABLE", {}, {}};
    }

    [[nodiscard]] RelationalSqlResult createIndex(
        const SQLCreateIndexStatement& statement) {
        auto schema = loadSchema(statement.table);
        if (std::any_of(
                schema.indexes.begin(), schema.indexes.end(),
                [&](const SchemaIndex& index) {
                    return index.name == statement.name;
                })) {
            if (statement.if_not_exists) {
                return {"CREATE INDEX", {}, {}};
            }
            throw std::invalid_argument(
                "Index '" + statement.name + "' already exists");
        }
        for (const auto& column : statement.columns) {
            if (!schema.findColumn(column)) {
                throw std::invalid_argument(
                    "Index references unknown column '" + column + "'");
            }
        }
        const auto conflicting = std::find_if(
            schema.indexes.begin(), schema.indexes.end(),
            [&](const SchemaIndex& index) {
                return index.columns == statement.columns &&
                    index.unique != statement.unique;
            });
        if (conflicting != schema.indexes.end()) {
            throw std::invalid_argument(
                "Index on the same columns already has incompatible "
                "UNIQUE semantics");
        }
        SecondaryIndexManager::Status status;
        if (statement.columns.size() == 1) {
            status = indexes->createIndex(
                statement.table,
                statement.columns.front(),
                statement.unique);
        } else {
            status = indexes->createCompositeIndex(
                statement.table, statement.columns, statement.unique);
        }
        if (!status.ok) {
            throw std::runtime_error(status.message);
        }
        schema.indexes.push_back({
            statement.name, statement.columns, statement.unique});
        try {
            persistSchema(schema);
        } catch (...) {
            if (statement.columns.size() == 1) {
                static_cast<void>(indexes->dropIndex(
                    statement.table, statement.columns.front()));
            } else {
                static_cast<void>(indexes->dropCompositeIndex(
                    statement.table, statement.columns));
            }
            throw;
        }
        return {"CREATE INDEX", {}, {}};
    }

    [[nodiscard]] RelationalSqlResult insertRow(
        const SQLInsertStatement& statement,
        const ParameterContext& parameters,
        TransactionManager::Transaction& transaction) {
        const auto schema = loadSchema(statement.table);
        Json row = Json::object();
        std::set<std::string> inserted_columns;
        for (std::size_t index = 0; index < statement.columns.size();
             ++index) {
            const auto column = schema.findColumn(statement.columns[index]);
            if (!column) {
                throw std::invalid_argument(
                    "Unknown INSERT column '" +
                    statement.columns[index] + "'");
            }
            if (!inserted_columns.insert(column->name).second) {
                throw std::invalid_argument(
                    "Duplicate INSERT column '" + column->name + "'");
            }
            row[column->name] =
                coerceSchemaValue(
                    literalJson(statement.values[index], parameters),
                    column->type_oid,
                    decimalScale(column->type_name),
                    decimalPrecision(column->type_name));
        }
        validateRow(
            schema, row, std::nullopt, true, &transaction);
        const auto pk = primaryKey(schema, row);
        const auto current =
            transaction.readEntityJsonChecked(
                schema.name, pk, kMaxResultBytes);
        if (!current) {
            throw std::runtime_error(current.error().context());
        }
        if (current.value()) {
            throw std::invalid_argument(
                "Primary key '" + pk + "' already exists");
        }
        BaseEntity entity = BaseEntity::fromJson(pk, row.dump());
        const auto status = transaction.putEntity(schema.name, entity);
        if (!status.ok) {
            throw std::runtime_error(status.message);
        }
        return {"INSERT 0 1", {}, {}};
    }

    [[nodiscard]] RelationalSqlResult updateRows(
        const SQLUpdateStatement& statement,
        const ParameterContext& parameters,
        TransactionManager::Transaction& transaction) {
        const auto schema = loadSchema(statement.table);
        auto rows = loadRows(
            statement.table, nullptr, &transaction);
        std::vector<std::pair<Json, Json>> updates;
        for (const auto& row : rows) {
            auto context = bindRow(
                schema.name, schema.name, row);
            if (!expressionMatches(statement.where.value_or(nullptr),
                                   context, parameters)) {
                continue;
            }
            Json changed = row;
            for (const auto& assignment : statement.assignments) {
                const auto column = schema.findColumn(assignment.column);
                if (!column) {
                    throw std::invalid_argument(
                        "Unknown UPDATE column '" +
                        assignment.column + "'");
                }
                const auto expression =
                    assignment.expression
                        ? expressionValue(
                              assignment.expression, context, parameters)
                        : literalJson(assignment.value, parameters);
                changed[column->name] =
                    coerceSchemaValue(
                        expression,
                        column->type_oid,
                        decimalScale(column->type_name),
                        decimalPrecision(column->type_name));
            }
            validateRow(schema, changed, row, false);
            if (primaryKey(schema, changed) != primaryKey(schema, row)) {
                throw std::invalid_argument(
                    "Updating primary-key columns is unsupported");
            }
            updates.emplace_back(row, std::move(changed));
        }
        if (!updates.empty()) {
            std::unordered_map<std::string, Json> changed_by_key;
            for (const auto& [old_row, new_row] : updates) {
                changed_by_key.emplace(
                    primaryKey(schema, old_row), new_row);
            }
            std::vector<Json> remaining;
            remaining.reserve(rows.size());
            for (const auto& row : rows) {
                const auto changed =
                    changed_by_key.find(primaryKey(schema, row));
                remaining.push_back(
                    changed == changed_by_key.end()
                        ? row
                        : changed->second);
            }
            validateOutgoingForeignKeys(
                schema, remaining, &remaining, &transaction);
            validateIncomingForeignKeys(
                schema, remaining, &transaction);
        }
        for (const auto& [old_row, new_row] : updates) {
            static_cast<void>(old_row);
            const auto pk = primaryKey(schema, new_row);
            BaseEntity entity = BaseEntity::fromJson(pk, new_row.dump());
            const auto status =
                transaction.putEntity(schema.name, entity);
            if (!status.ok) {
                throw std::runtime_error(status.message);
            }
        }
        return {
            "UPDATE " + std::to_string(updates.size()), {}, {}};
    }

    [[nodiscard]] RelationalSqlResult deleteRows(
        const SQLDeleteStatement& statement,
        const ParameterContext& parameters,
        TransactionManager::Transaction& transaction) {
        const auto schema = loadSchema(statement.table);
        auto rows = loadRows(
            statement.table, nullptr, &transaction);
        std::vector<Json> deletes;
        for (const auto& row : rows) {
            auto context = bindRow(
                schema.name, schema.name, row);
            if (expressionMatches(
                    statement.where.value_or(nullptr),
                    context, parameters)) {
                deletes.push_back(row);
            }
        }
        if (deletes.empty()) {
            return {"DELETE 0", {}, {}};
        }
        std::set<std::string> deleted_keys;
        for (const auto& row : deletes) {
            deleted_keys.insert(primaryKey(schema, row));
        }
        std::vector<Json> remaining;
        for (const auto& row : rows) {
            if (!deleted_keys.contains(primaryKey(schema, row))) {
                remaining.push_back(row);
            }
        }
        validateIncomingForeignKeys(
            schema, remaining, &transaction);
        for (const auto& row : deletes) {
            const auto pk = primaryKey(schema, row);
            const auto status =
                transaction.eraseEntity(schema.name, pk);
            if (!status.ok) {
                throw std::runtime_error(status.message);
            }
        }
        return {
            "DELETE " + std::to_string(deletes.size()), {}, {}};
    }

    void validateStatement(const SQLASTNode& ast) const {
        switch (ast.statement_type) {
            case SQLStatementType::Select: {
                if (!ast.select) {
                    throw std::invalid_argument("Missing SELECT AST");
                }
                if (!ast.select->group_by.empty()) {
                    throw std::invalid_argument(
                        "GROUP BY is not admitted by the relational provider");
                }
                const bool has_aggregate = std::any_of(
                    ast.select->items.begin(),
                    ast.select->items.end(),
                    [](const SQLSelectItem& item) {
                        return !item.aggregate.empty();
                    });
                const bool has_nonaggregate = std::any_of(
                    ast.select->items.begin(),
                    ast.select->items.end(),
                    [](const SQLSelectItem& item) {
                        return item.aggregate.empty();
                    });
                if (has_aggregate && has_nonaggregate) {
                    throw std::invalid_argument(
                        "Mixed aggregate and non-aggregate SELECT without "
                        "GROUP BY is unsupported");
                }
                static_cast<void>(selectColumns(*ast.select));
                const auto schema = loadSchema(ast.select->table);
                std::unordered_map<std::string, TableSchema> visible;
                visible.emplace(ast.select->table, schema);
                if (!ast.select->table_alias.empty()) {
                    visible.emplace(ast.select->table_alias, schema);
                }
                for (const auto& join : ast.select->joins) {
                    const auto joined = loadSchema(join.table);
                    visible.emplace(join.table, joined);
                    if (!join.alias.empty()) {
                        visible.emplace(join.alias, joined);
                    }
                    validateExpressionColumns(join.condition, visible);
                }
                for (const auto& item : ast.select->items) {
                    if (!item.aggregate.empty() && !item.column.empty()) {
                        validateExpressionColumns(
                            std::make_shared<SQLColumnExpr>(
                                item.table, item.column),
                            visible);
                    }
                }
                validateExpressionColumns(
                    ast.select->where.value_or(nullptr), visible);
                for (const auto& order : ast.select->order_by) {
                    validateExpressionColumns(
                        std::make_shared<SQLColumnExpr>(
                            order.table, order.column),
                        visible);
                }
                for (const auto& column : ast.select->group_by) {
                    validateExpressionColumns(
                        std::make_shared<SQLColumnExpr>(column),
                        visible);
                }
                return;
            }
            case SQLStatementType::Insert: {
                if (!ast.insert) {
                    throw std::invalid_argument("Missing INSERT AST");
                }
                const auto schema = loadSchema(ast.insert->table);
                for (const auto& column : ast.insert->columns) {
                    if (!schema.findColumn(column)) {
                        throw std::invalid_argument(
                            "Unknown INSERT column '" + column + "'");
                    }
                }
                return;
            }
            case SQLStatementType::Update: {
                if (!ast.update) {
                    throw std::invalid_argument("Missing UPDATE AST");
                }
                const auto schema = loadSchema(ast.update->table);
                std::unordered_map<std::string, TableSchema> visible;
                visible.emplace(ast.update->table, schema);
                for (const auto& assignment : ast.update->assignments) {
                    if (!schema.findColumn(assignment.column)) {
                        throw std::invalid_argument(
                            "Unknown UPDATE column '" +
                            assignment.column + "'");
                    }
                    validateExpressionColumns(
                        assignment.expression, visible);
                }
                validateExpressionColumns(
                    ast.update->where.value_or(nullptr), visible);
                return;
            }
            case SQLStatementType::Delete: {
                if (!ast.del) {
                    throw std::invalid_argument("Missing DELETE AST");
                }
                const auto schema = loadSchema(ast.del->table);
                std::unordered_map<std::string, TableSchema> visible;
                visible.emplace(ast.del->table, schema);
                validateExpressionColumns(
                    ast.del->where.value_or(nullptr), visible);
                return;
            }
            case SQLStatementType::CreateTable:
                if (!ast.create_table) {
                    throw std::invalid_argument("Missing CREATE TABLE AST");
                }
                static_cast<void>(buildSchema(*ast.create_table));
                return;
            case SQLStatementType::CreateIndex: {
                if (!ast.create_index) {
                    throw std::invalid_argument("Missing CREATE INDEX AST");
                }
                const auto schema =
                    loadSchema(ast.create_index->table);
                for (const auto& column : ast.create_index->columns) {
                    if (!schema.findColumn(column)) {
                        throw std::invalid_argument(
                            "Index references unknown column '" +
                            column + "'");
                    }
                }
                if (std::any_of(
                        schema.indexes.begin(), schema.indexes.end(),
                        [&](const SchemaIndex& index) {
                            return index.columns ==
                                    ast.create_index->columns &&
                                index.unique !=
                                    ast.create_index->unique;
                        })) {
                    throw std::invalid_argument(
                        "Index on the same columns already has incompatible "
                        "UNIQUE semantics");
                }
                return;
            }
        }
        throw std::invalid_argument("Unsupported relational SQL statement");
    }

    [[nodiscard]] std::vector<RelationalSqlColumn> selectColumns(
        const SQLSelectStatement& statement) const {
        const auto schema = loadSchema(statement.table);
        std::vector<RelationalSqlColumn> columns;
        for (const auto& item : statement.items) {
            if (!item.aggregate.empty()) {
                const bool count = item.aggregate == "COUNT";
                columns.push_back({
                    item.alias.empty()
                        ? (item.aggregate == "COUNT"
                            ? "count"
                            : lower(item.aggregate))
                        : item.alias,
                    count ? 20 : 1700,
                    count ? int16_t{8} : int16_t{-1},
                    -1});
                continue;
            }
            if (item.star) {
                const TableSchema* selected = &schema;
                if (!item.table.empty() &&
                    item.table != statement.table &&
                    item.table != statement.table_alias) {
                    auto join = std::find_if(
                        statement.joins.begin(), statement.joins.end(),
                        [&](const SQLJoin& candidate) {
                            return candidate.table == item.table ||
                                   candidate.alias == item.table;
                        });
                    if (join == statement.joins.end()) {
                        throw std::invalid_argument(
                            "Unknown table qualifier '" + item.table + "'");
                    }
                    selected = nullptr;
                    const auto joined_schema =
                        loadSchema(join->table);
                    for (const auto& column : joined_schema.columns) {
                        columns.push_back({
                            column.name,
                            column.type_oid,
                            column.type_size,
                            column.type_oid == 1700
                                ? postgresNumericTypeModifier(column.type_name)
                                : -1});
                    }
                }
                if (selected) {
                    for (const auto& column : selected->columns) {
                        columns.push_back({
                            column.name,
                            column.type_oid,
                            column.type_size,
                            column.type_oid == 1700
                                ? postgresNumericTypeModifier(column.type_name)
                                : -1});
                    }
                }
                continue;
            }
            const TableSchema* selected = &schema;
            if (!item.table.empty() &&
                item.table != statement.table &&
                item.table != statement.table_alias) {
                const auto join = std::find_if(
                    statement.joins.begin(), statement.joins.end(),
                    [&](const SQLJoin& candidate) {
                        return candidate.table == item.table ||
                               candidate.alias == item.table;
                    });
                if (join == statement.joins.end()) {
                    throw std::invalid_argument(
                        "Unknown table qualifier '" + item.table + "'");
                }
                const auto joined_schema = loadSchema(join->table);
                const auto column = joined_schema.findColumn(item.column);
                if (!column) {
                    throw std::invalid_argument(
                        "Unknown SELECT column '" + item.column + "'");
                }
                columns.push_back({
                    item.alias.empty() ? column->name : item.alias,
                    column->type_oid,
                    column->type_size,
                    column->type_oid == 1700
                        ? postgresNumericTypeModifier(column->type_name)
                        : -1});
                continue;
            }
            const auto column = selected->findColumn(item.column);
            if (!column) {
                throw std::invalid_argument(
                    "Unknown SELECT column '" + item.column + "'");
            }
            columns.push_back({
                item.alias.empty() ? column->name : item.alias,
                column->type_oid,
                column->type_size,
                column->type_oid == 1700
                    ? postgresNumericTypeModifier(column->type_name)
                    : -1});
        }
        return columns;
    }

    [[nodiscard]] RelationalSqlResult selectRows(
        const SQLSelectStatement& statement,
        const ParameterContext& parameters,
        TransactionManager::Transaction* transaction = nullptr) {
        auto descriptions = selectColumns(statement);
        const auto schema = loadSchema(statement.table);
        std::unordered_map<std::string, TableSchema> visible_schemas;
        visible_schemas.emplace(statement.table, schema);
        if (!statement.table_alias.empty()) {
            visible_schemas.emplace(statement.table_alias, schema);
        }
        auto base_rows =
            loadRows(statement.table, nullptr, transaction);
        std::vector<RowContext> contexts;
        contexts.reserve(base_rows.size());
        for (const auto& row : base_rows) {
            contexts.push_back(bindRow(
                statement.table, statement.table_alias, row));
        }
        for (const auto& join : statement.joins) {
            const auto joined_schema = loadSchema(join.table);
            visible_schemas.emplace(join.table, joined_schema);
            if (!join.alias.empty()) {
                visible_schemas.emplace(join.alias, joined_schema);
            }
            const auto joined_rows =
                loadRows(join.table, nullptr, transaction);
            std::vector<RowContext> next;
            for (const auto& context : contexts) {
                for (const auto& joined : joined_rows) {
                    auto candidate = context;
                    candidate.emplace(join.table, joined);
                    if (!join.alias.empty()) {
                        candidate.emplace(join.alias, joined);
                    }
                    if (expressionMatches(
                            join.condition, candidate, parameters)) {
                        next.push_back(std::move(candidate));
                    }
                    if (next.size() > kMaxRowsPerStatement) {
                        throw std::runtime_error(
                            "JOIN row limit exceeded");
                    }
                }
            }
            contexts = std::move(next);
        }
        contexts.erase(
            std::remove_if(
                contexts.begin(), contexts.end(),
                [&](const RowContext& context) {
                    return !expressionMatches(
                        statement.where.value_or(nullptr),
                        context, parameters);
                }),
            contexts.end());

        const bool aggregate = std::any_of(
            statement.items.begin(), statement.items.end(),
            [](const SQLSelectItem& item) {
                return !item.aggregate.empty();
            });
        std::vector<std::vector<Json>> projected;
        std::size_t result_bytes = 0;
        const auto projectOne = [&](const RowContext& context,
                                    std::optional<std::size_t> aggregate_size)
            -> std::vector<Json> {
            static_cast<void>(aggregate_size);
            std::vector<Json> values;
            for (const auto& item : statement.items) {
                if (!item.aggregate.empty()) {
                    if (item.aggregate == "COUNT") {
                        values.push_back(static_cast<int64_t>(0));
                    } else {
                        if (!item.table.empty() &&
                            context.find(item.table) == context.end()) {
                            throw std::invalid_argument(
                                "Unknown aggregate table qualifier");
                        }
                        values.push_back(
                            item.column.empty()
                                ? nullptr
                                : columnValue(
                                    SQLColumnExpr(
                                        item.table, item.column),
                                    context));
                    }
                    continue;
                }
                if (item.star) {
                    const auto table_name =
                        item.table.empty() ? statement.table : item.table;
                    const auto document = context.at(table_name);
                    const auto selected_schema = visible_schemas.find(table_name);
                    if (selected_schema == visible_schemas.end()) {
                        throw std::invalid_argument(
                            "Unknown SELECT * table qualifier");
                    }
                    for (const auto& column :
                         selected_schema->second.columns) {
                        values.push_back(
                            document.contains(column.name)
                                ? document.at(column.name)
                                : Json{nullptr});
                    }
                } else {
                    values.push_back(columnValue(
                        SQLColumnExpr(item.table, item.column), context));
                }
            }
            return values;
        };

        if (aggregate) {
            if (statement.group_by.empty()) {
                RowContext representative =
                    contexts.empty() ? RowContext{} : contexts.front();
                auto values = projectOne(
                    representative,
                    contexts.size());
                for (std::size_t index = 0;
                     index < statement.items.size();
                     ++index) {
                    const auto& item = statement.items[index];
                    if (item.aggregate.empty()) {
                        continue;
                    }
                    if (item.aggregate == "COUNT") {
                        std::int64_t count = 0;
                        if (item.star) {
                            count = static_cast<std::int64_t>(
                                contexts.size());
                        } else {
                            for (const auto& context : contexts) {
                                if (!columnValue(
                                        SQLColumnExpr(
                                            item.table, item.column),
                                        context).is_null()) {
                                    ++count;
                                }
                            }
                        }
                        values[index] = count;
                        continue;
                    }
                    if (contexts.empty()) {
                        values[index] = nullptr;
                        continue;
                    }
                    long double number = 0;
                    std::optional<ExactDecimal> exact_number;
                    std::size_t value_count = 0;
                    for (const auto& context : contexts) {
                        const auto value = columnValue(
                            SQLColumnExpr(item.table, item.column), context);
                        if (value.is_null()) {
                            continue;
                        }
                        ++value_count;
                        if (isExactDecimal(value) || exact_number) {
                            if (item.aggregate == "AVG") {
                                throw std::invalid_argument(
                                    "Exact NUMERIC AVG is not admitted by this "
                                    "bounded provider");
                            }
                            const auto numeric = exactDecimalValue(value);
                            if (!exact_number) {
                                exact_number = numeric;
                                continue;
                            }
                            if (item.aggregate == "SUM") {
                                exact_number = addExactDecimals(
                                    *exact_number, numeric);
                            } else if (item.aggregate == "MIN") {
                                if (compareExactDecimals(
                                        numeric, *exact_number) < 0) {
                                    exact_number = numeric;
                                }
                            } else if (item.aggregate == "MAX") {
                                if (compareExactDecimals(
                                        numeric, *exact_number) > 0) {
                                    exact_number = numeric;
                                }
                            }
                            continue;
                        }
                        const auto numeric = numericValue(value);
                        if (item.aggregate == "SUM" ||
                            item.aggregate == "AVG") {
                            number += numeric;
                        } else if (item.aggregate == "MIN") {
                            if (value_count == 1 || numeric < number) {
                                number = numeric;
                            }
                        } else if (item.aggregate == "MAX") {
                            if (value_count == 1 || numeric > number) {
                                number = numeric;
                            }
                        }
                    }
                    if (value_count == 0) {
                        values[index] = nullptr;
                        continue;
                    }
                    if (item.aggregate == "AVG") {
                        number /=
                            static_cast<long double>(value_count);
                    }
                    values[index] = exact_number
                        ? exactDecimalJson(*exact_number)
                        : Json{static_cast<double>(number)};
                }
                projected.push_back(std::move(values));
            } else {
                throw std::invalid_argument(
                    "GROUP BY aggregates are not yet admitted");
            }
        } else {
            for (const auto& context : contexts) {
                projected.push_back(projectOne(context, std::nullopt));
            }
        }

        if (statement.distinct) {
            std::unordered_set<std::string> seen;
            std::vector<std::vector<Json>> unique_rows;
            unique_rows.reserve(projected.size());
            std::vector<RowContext> unique_contexts;
            if (!aggregate) {
                unique_contexts.reserve(contexts.size());
            }
            for (std::size_t index = 0; index < projected.size(); ++index) {
                std::string key;
                for (const auto& value : projected[index]) {
                    const auto encoded = value.dump();
                    key += std::to_string(encoded.size());
                    key.push_back(':');
                    key += encoded;
                    key.push_back('|');
                }
                if (!seen.insert(std::move(key)).second) {
                    continue;
                }
                unique_rows.push_back(std::move(projected[index]));
                if (!aggregate) {
                    unique_contexts.push_back(
                        std::move(contexts[index]));
                }
            }
            projected = std::move(unique_rows);
            if (!aggregate) {
                contexts = std::move(unique_contexts);
            }
        }

        if (!statement.order_by.empty()) {
            std::vector<std::size_t> permutation(contexts.size());
            for (std::size_t index = 0; index < permutation.size(); ++index) {
                permutation[index] = index;
            }
            if (aggregate) {
                throw std::invalid_argument(
                    "ORDER BY aggregate result is unsupported");
            }
            std::sort(
                permutation.begin(), permutation.end(),
                [&](std::size_t left_index, std::size_t right_index) {
                    for (const auto& order : statement.order_by) {
                        const auto comparison = compareJson(
                            columnValue(
                                SQLColumnExpr(
                                    order.table, order.column),
                                contexts[left_index]),
                            columnValue(
                                SQLColumnExpr(
                                    order.table, order.column),
                                contexts[right_index]));
                        if (comparison != 0) {
                            return order.ascending
                                ? comparison < 0
                                : comparison > 0;
                        }
                    }
                    return left_index < right_index;
                });
            std::vector<std::vector<Json>> sorted;
            sorted.reserve(projected.size());
            for (const auto index : permutation) {
                sorted.push_back(std::move(projected[index]));
            }
            projected = std::move(sorted);
        }

        const auto offset = statement.offset.value_or(0);
        const auto limit = statement.limit.value_or(
            static_cast<int64_t>(projected.size()));
        if (offset < 0 || limit < 0) {
            throw std::invalid_argument("LIMIT/OFFSET must be non-negative");
        }
        const auto begin = std::min<std::size_t>(
            projected.size(), static_cast<std::size_t>(offset));
        const auto count = std::min<std::size_t>(
            projected.size() - begin, static_cast<std::size_t>(limit));
        RelationalSqlResult result;
        result.columns = std::move(descriptions);
        result.rows.reserve(count);
        for (std::size_t index = begin; index < begin + count; ++index) {
            std::vector<std::optional<std::string>> output;
            output.reserve(projected[index].size());
            for (const auto& value : projected[index]) {
                output.push_back(nullableValue(value));
                result_bytes += output.back()
                    ? output.back()->size()
                    : 0;
                if (result_bytes > kMaxResultBytes) {
                    throw std::runtime_error(
                        "Relational SELECT result byte limit exceeded");
                }
            }
            if (output.size() != result.columns.size()) {
                throw std::runtime_error(
                    "SELECT projection metadata mismatch");
            }
            result.rows.push_back(std::move(output));
        }
        result.command_tag =
            "SELECT " + std::to_string(result.rows.size());
        return result;
    }

    [[nodiscard]] Result<RelationalSqlResult> executeAst(
        const SQLASTNode& ast,
        const std::vector<RelationalSqlParameter>& parameters,
        TransactionManager::Transaction* transaction = nullptr,
        bool explicit_transaction = false) {
        if (explicit_transaction &&
            (ast.statement_type == SQLStatementType::CreateTable ||
             ast.statement_type == SQLStatementType::CreateIndex)) {
            return Err<RelationalSqlResult>(
                errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
                "DDL is not allowed inside an explicit transaction; "
                "commit or roll back the transaction first");
        }
        const ParameterContext context{parameters};
        validateBoundParameters(ast, parameters);
        validateStatement(ast);
        switch (ast.statement_type) {
            case SQLStatementType::Select:
                if (!ast.select) {
                    return Err<RelationalSqlResult>(
                        errors::ErrorCode::ERR_QUERY_INVALID,
                        "Missing SELECT AST");
                }
                return Ok(selectRows(
                    *ast.select, context, transaction));
            case SQLStatementType::Insert:
                if (!ast.insert) {
                    return Err<RelationalSqlResult>(
                        errors::ErrorCode::ERR_QUERY_INVALID,
                        "Missing INSERT AST");
                }
                if (!transaction) {
                    return Err<RelationalSqlResult>(
                        errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                        "INSERT requires an active transaction provider");
                }
                return Ok(insertRow(
                    *ast.insert, context, *transaction));
            case SQLStatementType::Update:
                if (!ast.update) {
                    return Err<RelationalSqlResult>(
                        errors::ErrorCode::ERR_QUERY_INVALID,
                        "Missing UPDATE AST");
                }
                if (!transaction) {
                    return Err<RelationalSqlResult>(
                        errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                        "UPDATE requires an active transaction provider");
                }
                return Ok(updateRows(
                    *ast.update, context, *transaction));
            case SQLStatementType::Delete:
                if (!ast.del) {
                    return Err<RelationalSqlResult>(
                        errors::ErrorCode::ERR_QUERY_INVALID,
                        "Missing DELETE AST");
                }
                if (!transaction) {
                    return Err<RelationalSqlResult>(
                        errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                        "DELETE requires an active transaction provider");
                }
                return Ok(deleteRows(
                    *ast.del, context, *transaction));
            case SQLStatementType::CreateTable:
                if (!ast.create_table) {
                    return Err<RelationalSqlResult>(
                        errors::ErrorCode::ERR_QUERY_INVALID,
                        "Missing CREATE TABLE AST");
                }
                return Ok(createTable(*ast.create_table));
            case SQLStatementType::CreateIndex:
                if (!ast.create_index) {
                    return Err<RelationalSqlResult>(
                        errors::ErrorCode::ERR_QUERY_INVALID,
                        "Missing CREATE INDEX AST");
                }
                return Ok(createIndex(*ast.create_index));
        }
        return Err<RelationalSqlResult>(
            errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
            "Unsupported relational SQL statement");
    }

    [[nodiscard]] Result<SQLASTNode> parse(const std::string& sql) const {
        SQLParser parser;
        return parser.parse(sql);
    }

    [[nodiscard]] static std::string lower(std::string value) {
        std::transform(
            value.begin(), value.end(), value.begin(),
            [](unsigned char ch) {
                return static_cast<char>(std::tolower(ch));
            });
        return value;
    }
};

RelationalSqlExecutor::RelationalSqlExecutor(
    std::shared_ptr<RocksDBWrapper> storage,
    std::shared_ptr<SecondaryIndexManager> secondary_index,
    std::shared_ptr<TransactionManager> transaction_manager)
    : impl_(std::make_unique<Impl>()) {
    if (!storage || !secondary_index || !transaction_manager) {
        throw std::invalid_argument(
            "RelationalSqlExecutor requires storage, secondary-index, and "
            "transaction providers");
    }
    impl_->storage = std::move(storage);
    impl_->indexes = std::move(secondary_index);
    impl_->transactions = std::move(transaction_manager);
}

RelationalSqlExecutor::~RelationalSqlExecutor() = default;

Result<void> RelationalSqlExecutor::prepare(
    const std::string& sql,
    const std::vector<int32_t>& parameter_types) const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    auto parsed = impl_->parse(sql);
    if (!parsed) {
        return ErrVoid(parsed.error().code(), parsed.error().context());
    }
    try {
        impl_->validateStatement(parsed.value());
        const auto inferred =
            impl_->inferParameterTypes(parsed.value(), parameter_types);
        std::vector<RelationalSqlParameter> placeholders;
        placeholders.reserve(inferred.size());
        for (const auto oid : inferred) {
            placeholders.push_back({oid, std::nullopt});
        }
        validateBoundParameters(parsed.value(), placeholders);
    } catch (const std::exception& exception) {
        return ErrVoid(
            errors::ErrorCode::ERR_QUERY_INVALID_SYNTAX,
            exception.what());
    }
    return OkVoid();
}

Result<std::vector<RelationalSqlParameter>> RelationalSqlExecutor::bind(
    const std::string& sql,
    const std::vector<std::int32_t>& parameter_types,
    const std::vector<std::optional<std::string>>& values) const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    auto parsed = impl_->parse(sql);
    if (!parsed) {
        return Err<std::vector<RelationalSqlParameter>>(
            parsed.error().code(), parsed.error().context());
    }
    try {
        impl_->validateStatement(parsed.value());
        const auto inferred =
            impl_->inferParameterTypes(parsed.value(), parameter_types);
        if (values.size() != inferred.size()) {
            throw std::invalid_argument(
                "Parameter value count mismatch: expected " +
                std::to_string(inferred.size()) + ", got " +
                std::to_string(values.size()));
        }
        std::vector<RelationalSqlParameter> bound;
        bound.reserve(values.size());
        for (std::size_t index = 0; index < values.size(); ++index) {
            bound.push_back({inferred[index], values[index]});
        }
        validateBoundParameters(parsed.value(), bound);
        return Ok(std::move(bound));
    } catch (const std::exception& exception) {
        return Err<std::vector<RelationalSqlParameter>>(
            errors::ErrorCode::ERR_QUERY_INVALID,
            exception.what());
    }
}

Result<std::vector<std::int32_t>>
RelationalSqlExecutor::describeParameterTypes(
    const std::string& sql,
    const std::vector<std::int32_t>& parameter_types) const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    auto parsed = impl_->parse(sql);
    if (!parsed) {
        return Err<std::vector<std::int32_t>>(
            parsed.error().code(), parsed.error().context());
    }
    try {
        impl_->validateStatement(parsed.value());
        const auto inferred =
            impl_->inferParameterTypes(parsed.value(), parameter_types);
        std::vector<RelationalSqlParameter> placeholders;
        placeholders.reserve(inferred.size());
        for (const auto oid : inferred) {
            placeholders.push_back({oid, std::nullopt});
        }
        validateBoundParameters(parsed.value(), placeholders);
        return Ok(inferred);
    } catch (const std::exception& exception) {
        return Err<std::vector<std::int32_t>>(
            errors::ErrorCode::ERR_QUERY_INVALID,
            exception.what());
    }
}

Result<std::vector<RelationalSqlColumn>>
RelationalSqlExecutor::describe(
    const std::string& sql,
    const std::vector<RelationalSqlParameter>& parameters) const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    auto parsed = impl_->parse(sql);
    if (!parsed) {
        return Err<std::vector<RelationalSqlColumn>>(
            parsed.error().code(), parsed.error().context());
    }
    try {
        validateBoundParameters(parsed.value(), parameters);
        impl_->validateStatement(parsed.value());
        if (parsed->statement_type != SQLStatementType::Select) {
            return Ok(std::vector<RelationalSqlColumn>{});
        }
        return Ok(impl_->selectColumns(*parsed->select));
    } catch (const std::exception& exception) {
        return Err<std::vector<RelationalSqlColumn>>(
            errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
            exception.what());
    }
}

Result<RelationalSqlResult> RelationalSqlExecutor::execute(
    const std::string& sql,
    const std::vector<RelationalSqlParameter>& parameters) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    auto parsed = impl_->parse(sql);
    if (!parsed) {
        return Err<RelationalSqlResult>(
            parsed.error().code(), parsed.error().context());
    }
    TransactionId autocommit_transaction_id = 0;
    try {
        if (parsed->statement_type != SQLStatementType::Insert &&
            parsed->statement_type != SQLStatementType::Update &&
            parsed->statement_type != SQLStatementType::Delete) {
            return impl_->executeAst(parsed.value(), parameters);
        }

        if (impl_->active_serializable_transaction &&
            !impl_->transactions->getTransaction(
                *impl_->active_serializable_transaction)) {
            impl_->active_serializable_transaction.reset();
        }
        if (impl_->active_serializable_transaction) {
            return Err<RelationalSqlResult>(
                errors::ErrorCode::ERR_CONCURRENCY_CONFLICT,
                "Autocommit INSERT, UPDATE, and DELETE are blocked while "
                "an explicit PostgreSQL SERIALIZABLE transaction is "
                "active; retry after that transaction finalizes");
        }

        const auto transaction_id =
            impl_->transactions->beginTransaction(
                IsolationLevel::READ_COMMITTED);
        autocommit_transaction_id = transaction_id;
        if (transaction_id == 0) {
            return Err<RelationalSqlResult>(
                errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                "Failed to begin statement transaction");
        }
        auto transaction =
            impl_->transactions->getTransaction(transaction_id);
        if (!transaction) {
            static_cast<void>(
                impl_->transactions->rollbackTransactionOutcome(
                    transaction_id));
            return Err<RelationalSqlResult>(
                errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                "Statement transaction is not active");
        }
        auto result =
            impl_->executeAst(
                parsed.value(), parameters, transaction.get());
        if (!result) {
            static_cast<void>(
                impl_->transactions->rollbackTransactionOutcome(
                    transaction_id));
            return result;
        }
        const auto commit =
            impl_->transactions->commitTransaction(transaction_id);
        if (!commit.ok) {
            static_cast<void>(
                impl_->transactions->rollbackTransactionOutcome(
                    transaction_id));
            return Err<RelationalSqlResult>(
                errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                commit.message.empty()
                    ? "Statement transaction commit failed"
                    : commit.message);
        }
        return result;
    } catch (const std::exception& exception) {
        if (autocommit_transaction_id != 0) {
            static_cast<void>(
                impl_->transactions->rollbackTransactionOutcome(
                    autocommit_transaction_id));
        }
        return Err<RelationalSqlResult>(
            errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
            exception.what());
    }
}

Result<RelationalSqlResult> RelationalSqlExecutor::execute(
    const std::string& sql,
    const std::vector<RelationalSqlParameter>& parameters,
    TransactionId transaction_id) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    auto parsed = impl_->parse(sql);
    if (!parsed) {
        return Err<RelationalSqlResult>(
            parsed.error().code(), parsed.error().context());
    }
    auto transaction =
        impl_->transactions->getTransaction(transaction_id);
    if (!transaction) {
        return Err<RelationalSqlResult>(
            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
            "Explicit transaction is not active");
    }
    try {
        return impl_->executeAst(
            parsed.value(), parameters, transaction.get(), true);
    } catch (const std::exception& exception) {
        return Err<RelationalSqlResult>(
            errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
            exception.what());
    }
}

Result<RelationalSqlExecutor::TransactionId>
RelationalSqlExecutor::beginTransaction(IsolationLevel isolation) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (isolation != IsolationLevel::READ_COMMITTED &&
        isolation != IsolationLevel::SERIALIZABLE) {
        return Err<TransactionId>(
            errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
            "The PostgreSQL compatibility adapter supports only "
            "READ_COMMITTED autocommit and SERIALIZABLE explicit "
            "transactions");
    }
    if (isolation == IsolationLevel::SERIALIZABLE &&
        !impl_->transactions->getSSIConfig().enable_predicate_locking) {
        return Err<TransactionId>(
            errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
            "SERIALIZABLE is unavailable because canonical predicate "
            "locking is disabled");
    }
    if (isolation == IsolationLevel::SERIALIZABLE &&
        impl_->active_serializable_transaction &&
        !impl_->transactions->getTransaction(
            *impl_->active_serializable_transaction)) {
        impl_->active_serializable_transaction.reset();
    }
    if (isolation == IsolationLevel::SERIALIZABLE &&
        impl_->active_serializable_transaction) {
        return Err<TransactionId>(
            errors::ErrorCode::ERR_QUERY_EXECUTION_FAILED,
            "Another explicit PostgreSQL SERIALIZABLE transaction is "
            "already active; full overlapping SSI is unavailable and "
            "the compatibility adapter fails closed");
    }
    try {
        const auto transaction_id =
            impl_->transactions->beginTransaction(isolation);
        if (transaction_id == 0) {
            return Err<TransactionId>(
                errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                "TransactionManager rejected transaction creation");
        }
        if (isolation == IsolationLevel::SERIALIZABLE) {
            impl_->active_serializable_transaction = transaction_id;
        }
        return Ok(transaction_id);
    } catch (const std::exception& exception) {
        return Err<TransactionId>(
            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
            exception.what());
    }
}

Result<void> RelationalSqlExecutor::commitTransaction(
    TransactionId transaction_id) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    const auto status =
        impl_->transactions->commitTransaction(transaction_id);
    if (!status.ok) {
        if (impl_->active_serializable_transaction == transaction_id &&
            !impl_->transactions->getTransaction(transaction_id)) {
            impl_->active_serializable_transaction.reset();
        }
        return ErrVoid(
            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
            status.message.empty()
                ? "Transaction commit failed"
                : status.message);
    }
    if (impl_->active_serializable_transaction == transaction_id) {
        impl_->active_serializable_transaction.reset();
    }
    return OkVoid();
}

Result<void> RelationalSqlExecutor::rollbackTransaction(
    TransactionId transaction_id) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    const auto outcome =
        impl_->transactions->rollbackTransactionOutcome(transaction_id);
    if (outcome ==
            TransactionManager::RollbackOutcome::RolledBack ||
        outcome ==
            TransactionManager::RollbackOutcome::
                RolledBackCompensationPending ||
        outcome ==
            TransactionManager::RollbackOutcome::AlreadyCompleted) {
        if (impl_->active_serializable_transaction == transaction_id) {
            impl_->active_serializable_transaction.reset();
        }
        return OkVoid();
    }
    return ErrVoid(
        errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
        "Transaction rollback was not confirmed (outcome " +
            std::to_string(static_cast<int>(outcome)) + ")");
}

}  // namespace themis::query

