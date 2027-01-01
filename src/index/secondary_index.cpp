/**
 * @file secondary_index.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "utils/normalizer.h"
#include <stdexcept>
// Secondary index implementation

#include "index/secondary_index.h"
#include "index/index_compression.h"
#include "index/secondary_index_metadata_cache.h"
#include "index/spatial_index.h"
#include "storage/rocksdb_wrapper.h"
#include "storage/key_schema.h"
#include "storage/base_entity.h"
#include "utils/logger.h"
#include "utils/stemmer.h"
#include "utils/stopwords.h"
#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>
#include <memory>
#include <unordered_set>
#include <unordered_map>
#include <cmath>
#include <cstdio>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <thread>
#include <variant>
#include "utils/geometric_distances.h"

namespace themis {

namespace {
std::optional<std::vector<uint8_t>> checkedSecondaryRead(
	RocksDBWrapper& db, std::string_view key) {
	auto read = db.get(key);
	if (!read) {
		throw StorageReadException(read.error());
	}
	return std::move(read.value());
}

SecondaryIndexManager::Status secondaryStorageReadFailure(
	std::string_view operation, const StorageReadException& error) {
	return SecondaryIndexManager::Status::StorageError(
		std::string(operation) + ": storage read failed", error.error());
}

std::optional<int64_t> checkedExpiry(int64_t now, int64_t ttl_seconds) {
	if (ttl_seconds <= 0 || now > std::numeric_limits<int64_t>::max() - ttl_seconds) {
		return std::nullopt;
	}
	return now + ttl_seconds;
}

/**
 * @brief Convert bytes to vector<uint8_t>
 * @param[in] sv Input parameter.
 * @return Return value.
 * @details Calls: begin(), end().
 */
inline std::vector<uint8_t> toBytes(std::string_view sv) {
	return std::vector<uint8_t>(sv.begin(), sv.end());
}

std::string canonicalScalarIndexLookupValue(std::string_view value) {
	if (value.size() >= 2 && value[1] == ':' &&
	    (value[0] == 's' || value[0] == 'i' ||
	     value[0] == 'd' || value[0] == 'b')) {
		return std::string(value);
	}
	return "s:" + std::string(value);
}

std::optional<std::string> decodeIndexPrimaryKeySuffix(
	std::string_view prefix, std::string_view key) {
	if (!key.starts_with(prefix) || key.size() == prefix.size()) {
		return std::nullopt;
	}
	return std::string(key.substr(prefix.size()));
}

std::optional<std::string> decodeTTLPrimaryKeySuffix(
	std::string_view prefix, std::string_view key) {
	constexpr std::size_t kTimestampWidth = 20;
	if (!key.starts_with(prefix) ||
		key.size() <= prefix.size() + kTimestampWidth ||
		key[prefix.size() + kTimestampWidth] != ':') {
		return std::nullopt;
	}
	const auto timestamp = key.substr(prefix.size(), kTimestampWidth);
	uint64_t parsed = 0;
	const auto parse = std::from_chars(
		timestamp.data(), timestamp.data() + timestamp.size(), parsed);
	if (parse.ec != std::errc{} ||
		parse.ptr != timestamp.data() + timestamp.size() ||
		parsed > static_cast<uint64_t>(
			std::numeric_limits<int64_t>::max()) ||
		!std::all_of(timestamp.begin(), timestamp.end(),
			[](unsigned char ch) { return ch >= '0' && ch <= '9'; })) {
		return std::nullopt;
	}
	return std::string(
		key.substr(prefix.size() + kTimestampWidth + 1));
}

bool indexKeyEndsWithPrimaryKey(std::string_view key, std::string_view pk) {
	return !pk.empty() &&
		key.size() > pk.size() &&
		key[key.size() - pk.size() - 1] == ':' &&
		key.substr(key.size() - pk.size()) == pk;
}

std::string scalarIndexText(std::string_view value) {
	if (value.size() >= 2 && value[1] == ':' &&
	    (value[0] == 's' || value[0] == 'i' ||
	     value[0] == 'd' || value[0] == 'b')) {
		return std::string(value.substr(2));
	}
	return std::string(value);
}

std::string secondaryMetadataTable(std::string_view table) {
	if (!table.starts_with("tenant:")) return std::string(table);
	const auto second_separator = table.find(':', std::string_view("tenant:").size());
	if (second_separator == std::string_view::npos ||
		second_separator + 1 >= table.size()) {
		return std::string(table);
	}
	return std::string(table.substr(second_separator + 1));
}

std::string makeTransactionRelationalKey(
	std::string_view table, std::string_view pk) {
	if (!table.starts_with("tenant:")) {
		return KeySchema::makeRelationalKey(table, pk);
	}
	return "rel:" + std::string(table) + ":" + std::string(pk);
}

std::string makeSecondaryIndexStateKey(std::string_view type, std::string_view table,
									   std::string_view column) {
	return "idxstate:" + std::string(type) + ":" + std::string(table) + ":" +
		   std::string(column);
}

struct SecondaryDefinitionCheck {
	SecondaryIndexManager::Status status = SecondaryIndexManager::Status::OK();
	bool exact = false;
};

std::vector<std::string> splitSecondaryDefinitionColumns(std::string_view encoded) {
	std::vector<std::string> columns;
	std::size_t begin = 0;
	while (begin <= encoded.size()) {
		const std::size_t separator = encoded.find('+', begin);
		columns.emplace_back(encoded.substr(
			begin, separator == std::string_view::npos ? encoded.size() - begin
													   : separator - begin));
		if (separator == std::string_view::npos) break;
		begin = separator + 1;
	}
	return columns;
}

bool secondaryDefinitionSharesSlot(const std::vector<std::string>& active,
								   const std::vector<std::string>& expected) {
	if (active.empty() || expected.empty()) return false;
	if (active == expected) return true;
	if (active.front() == expected.front()) return true;
	if (active.size() == expected.size()) {
		auto sorted_active = active;
		auto sorted_expected = expected;
		std::sort(sorted_active.begin(), sorted_active.end());
		std::sort(sorted_expected.begin(), sorted_expected.end());
		if (sorted_active == sorted_expected) return true;
	}
	return false;
}

std::string secondaryDefinitionMetadataKey(
	std::string_view type, std::string_view table, std::string_view encoded_columns) {
	if (type == "regular") {
		return "idxmeta:" + std::string(table) + ":" + std::string(encoded_columns);
	}
	if (type == "range") {
		return "ridxmeta:" + std::string(table) + ":" + std::string(encoded_columns);
	}
	if (type == "sparse") {
		return "sidxmeta:" + std::string(table) + ":" + std::string(encoded_columns);
	}
	if (type == "geo") {
		return "gidxmeta:" + std::string(table) + ":" + std::string(encoded_columns);
	}
	if (type == "ttl") {
		return "ttlidxmeta:" + std::string(table) + ":" + std::string(encoded_columns);
	}
	if (type == "fulltext") {
		return "ftidxmeta:" + std::string(table) + ":" + std::string(encoded_columns);
	}
	return "pidxmeta:" + std::string(table) + ":" + std::string(encoded_columns);
}

SecondaryDefinitionCheck checkSecondaryIndexDefinition(
	RocksDBWrapper& db, std::string_view operation, std::string_view table,
	std::string_view expected_type,
	const std::vector<std::string>& expected_columns,
	const std::vector<uint8_t>& expected_metadata) {
	bool exact = false;
	bool mismatch = false;
	std::optional<Error> read_error;
	const auto inspect = [&](std::string_view active_type,
							 std::string_view encoded_columns,
							 std::string_view state) {
		if (state != "active") return true;
		const auto active_columns =
			splitSecondaryDefinitionColumns(encoded_columns);
		if (!secondaryDefinitionSharesSlot(active_columns, expected_columns)) {
			return true;
		}
		const auto metadata_read = db.get(secondaryDefinitionMetadataKey(
			active_type, table, encoded_columns));
		if (!metadata_read) {
			read_error = metadata_read.error();
			return false;
		}
		if (!metadata_read.value()) {
			read_error = Error(
				errors::ErrorCode::ERR_STORAGE_CORRUPTION,
				"active state is missing its index definition");
			return false;
		}
		if (active_type == expected_type &&
			active_columns == expected_columns &&
			metadata_read.value().value() == expected_metadata) {
			exact = true;
		} else {
			mismatch = true;
		}
		return true;
	};

	const auto scanStateFamily = [&](std::string_view type) {
		const std::string prefix =
			"idxstate:" + std::string(type) + ":" + std::string(table) + ":";
		return db.scanPrefix(prefix, [&](std::string_view key, std::string_view value) {
			if (!read_error) {
				inspect(type, key.substr(prefix.size()), value);
			}
			return !read_error;
		});
	};

	for (const std::string_view type :
		 {"regular", "sparse", "geo", "ttl", "fulltext", "partial"}) {
		const auto scan = scanStateFamily(type);
		if (!scan || read_error) {
			return {
				read_error
					? SecondaryIndexManager::Status::StorageError(
						std::string(operation) + ": active definition check failed",
						*read_error)
					: SecondaryIndexManager::Status::StorageError(
						std::string(operation) + ": active definition scan failed",
						scan.error()),
				false
			};
		}
	}
	const std::string range_prefix = "ridxstate:" + std::string(table) + ":";
	const auto range_scan = db.scanPrefix(
		range_prefix, [&](std::string_view key, std::string_view value) {
			if (!read_error) {
				inspect("range", key.substr(range_prefix.size()), value);
			}
			return !read_error;
		});
	if (!range_scan || read_error) {
		return {
			read_error
				? SecondaryIndexManager::Status::StorageError(
					std::string(operation) + ": active definition check failed",
					*read_error)
				: SecondaryIndexManager::Status::StorageError(
					std::string(operation) + ": active definition scan failed",
					range_scan.error()),
			false
		};
	}

	if (mismatch) {
		return {
			SecondaryIndexManager::Status::Error(
				std::string(operation) +
				": active index definition differs from the requested definition"),
			false
		};
	}
	return {SecondaryIndexManager::Status::OK(), exact};
}

bool hasActiveSecondaryIndexState(RocksDBWrapper& db, std::string_view type,
								  std::string_view table, std::string_view column) {
	const auto state = checkedSecondaryRead(
		db, makeSecondaryIndexStateKey(type, table, column));
	return state.has_value() && state->size() == 6 &&
		   std::equal(state->begin(), state->end(), "active");
}

inline std::string encodeRangeDecimal_(std::string_view raw) {
	if (raw.size() >= 2 && raw[1] == ':' &&
	    (raw[0] == 's' || raw[0] == 'b')) {
		return {};
	}
	if (raw.size() >= 2 && raw[1] == ':' &&
	    (raw[0] == 'i' || raw[0] == 'd')) {
		raw.remove_prefix(2);
	}
	std::string_view text = raw;
	while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.remove_prefix(1);
	while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.remove_suffix(1);
	if (text.empty()) return {};

	bool negative = false;
	if (text.front() == '+' || text.front() == '-') {
		negative = text.front() == '-';
		text.remove_prefix(1);
	}

	const std::size_t exponent_pos = [&]() {
		const std::size_t e = text.find_first_of("eE");
		return e;
	}();
	std::string_view mantissa = exponent_pos == std::string_view::npos ? text : text.substr(0, exponent_pos);
	int64_t explicit_exponent = 0;
	if (exponent_pos != std::string_view::npos) {
		std::string exponent_text(text.substr(exponent_pos + 1));
		size_t consumed = 0;
		try {
			explicit_exponent = std::stoll(exponent_text, &consumed);
			if (consumed != exponent_text.size()) return {};
		} catch (...) {
			return {};
		}
	}

	std::string digits;
	digits.reserve(mantissa.size());
	std::size_t fractional_digits = 0;
	bool seen_dot = false;
	bool has_digit = false;
	for (char ch : mantissa) {
		if (ch == '.' && !seen_dot) {
			seen_dot = true;
			continue;
		}
		if (ch < '0' || ch > '9') return {};
		has_digit = true;
		digits.push_back(ch);
		if (seen_dot) ++fractional_digits;
	}
	if (!has_digit) return {};

	const std::size_t leading = digits.find_first_not_of('0');
	if (leading == std::string::npos) return "N0";
	digits.erase(0, leading);

	if (fractional_digits > static_cast<std::size_t>(std::numeric_limits<int64_t>::max()) ||
		digits.size() > static_cast<std::size_t>(std::numeric_limits<int64_t>::max())) {
		return {};
	}
	const auto fractional_count = static_cast<int64_t>(fractional_digits);
	if (explicit_exponent < std::numeric_limits<int64_t>::min() + fractional_count) {
		return {};
	}
	int64_t decimal_exponent = explicit_exponent - fractional_count;
	const auto exponent_adjustment = static_cast<int64_t>(digits.size()) - 1;
	if (decimal_exponent > std::numeric_limits<int64_t>::max() - exponent_adjustment) {
		return {};
	}
	decimal_exponent += exponent_adjustment;
	constexpr int64_t kMaxExactDecimalExponent = 9007199254740991LL;
	if (decimal_exponent < -kMaxExactDecimalExponent ||
		decimal_exponent > kMaxExactDecimalExponent) {
		return {};
	}

	while (digits.size() > 1 && digits.back() == '0') {
		digits.pop_back();
	}

	const int64_t adjusted = decimal_exponent;
	uint64_t biased = static_cast<uint64_t>(adjusted) ^ (uint64_t{1} << 63);
	if (negative) {
		biased = ~biased;
	}
	char exponent_hex[17];
	for (size_t i = 0; i < 16; ++i) {
		const unsigned nibble = static_cast<unsigned>((biased >> ((15 - i) * 4)) & 0x0F);
		exponent_hex[i] = nibble < 10 ? static_cast<char>('0' + nibble) : static_cast<char>('a' + nibble - 10);
	}
	exponent_hex[16] = '\0';

	std::string encoded;
	encoded.reserve(19 + digits.size());
	encoded.push_back('N');
	encoded.push_back(negative ? '0' : '1');
	encoded.append(exponent_hex);
	if (negative) {
		for (char ch : digits) {
			encoded.push_back(static_cast<char>('9' - (ch - '0')));
		}
	} else {
		encoded.append(digits);
	}
	return encoded;
}

inline bool tryParseRangeDecimal_(std::string_view raw, std::string& encoded) {
	encoded = encodeRangeDecimal_(raw);
	return !encoded.empty();
}

struct RangeDecimalParts {
	bool numeric = false;
	bool negative = false;
	int64_t adjusted_exponent = 0;
	std::string digits;
};

RangeDecimalParts parseRangeDecimalParts_(std::string_view raw) {
	RangeDecimalParts parts;
	const bool tagged_non_numeric =
		raw.size() >= 2 && raw[1] == ':' && (raw[0] == 's' || raw[0] == 'b');
	if (tagged_non_numeric) {
		return parts;
	}
	if (raw.size() >= 2 && raw[1] == ':' &&
	    (raw[0] == 'i' || raw[0] == 'd')) {
		raw.remove_prefix(2);
	}
	std::string encoded;
	if (!tryParseRangeDecimal_(raw, encoded) || encoded == "N0") {
		if (encoded == "N0") {
			parts.numeric = true;
			parts.digits = "0";
		}
		return parts;
	}
	if (encoded.empty() || encoded[0] != 'N') return parts;

	std::string_view text = raw;
	while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.remove_prefix(1);
	while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.remove_suffix(1);
	if (text.empty()) return parts;
	if (text.front() == '+' || text.front() == '-') {
		parts.negative = text.front() == '-';
		text.remove_prefix(1);
	}
	const std::size_t exponent_pos = text.find_first_of("eE");
	std::string_view mantissa = exponent_pos == std::string_view::npos ? text : text.substr(0, exponent_pos);
	int64_t explicit_exponent = 0;
	if (exponent_pos != std::string_view::npos) {
		try {
			std::string exponent_text(text.substr(exponent_pos + 1));
			std::size_t consumed = 0;
			explicit_exponent = std::stoll(exponent_text, &consumed);
			if (consumed != exponent_text.size()) return RangeDecimalParts{};
		} catch (...) {
			return RangeDecimalParts{};
		}
	}
	std::string digits;
	std::size_t fractional_digits = 0;
	bool seen_dot = false;
	bool has_digit = false;
	for (char ch : mantissa) {
		if (ch == '.' && !seen_dot) {
			seen_dot = true;
			continue;
		}
		if (ch < '0' || ch > '9') return RangeDecimalParts{};
		has_digit = true;
		digits.push_back(ch);
		if (seen_dot) ++fractional_digits;
	}
	if (!has_digit) return RangeDecimalParts{};
	const std::size_t leading = digits.find_first_not_of('0');
	if (leading == std::string::npos) {
		parts.numeric = true;
		parts.digits = "0";
		return parts;
	}
	digits.erase(0, leading);
	if (fractional_digits > static_cast<std::size_t>(std::numeric_limits<int64_t>::max()) ||
	    digits.size() > static_cast<std::size_t>(std::numeric_limits<int64_t>::max())) {
		return RangeDecimalParts{};
	}
	const int64_t fractional_count = static_cast<int64_t>(fractional_digits);
	if (explicit_exponent < std::numeric_limits<int64_t>::min() + fractional_count) return RangeDecimalParts{};
	int64_t exponent = explicit_exponent - fractional_count;
	const int64_t adjustment = static_cast<int64_t>(digits.size()) - 1;
	if (exponent > std::numeric_limits<int64_t>::max() - adjustment) return RangeDecimalParts{};
	exponent += adjustment;
	while (digits.size() > 1 && digits.back() == '0') {
		digits.pop_back();
	}
	parts.numeric = true;
	parts.adjusted_exponent = exponent;
	parts.digits = std::move(digits);
	return parts;
}

int compareRangeDecimalParts_(const RangeDecimalParts& lhs, const RangeDecimalParts& rhs) {
	if (!lhs.numeric && rhs.numeric) return 1;
	if (lhs.numeric && !rhs.numeric) return -1;
	if (!lhs.numeric || !rhs.numeric) return 0;
	if (lhs.digits == "0" && rhs.digits == "0") return 0;
	if (lhs.digits == "0") return lhs.negative ? 1 : -1;
	if (rhs.digits == "0") return rhs.negative ? -1 : 1;
	if (lhs.negative != rhs.negative) return lhs.negative ? -1 : 1;
	int magnitude = 0;
	if (lhs.adjusted_exponent != rhs.adjusted_exponent) {
		magnitude = lhs.adjusted_exponent < rhs.adjusted_exponent ? -1 : 1;
	} else {
		const std::size_t width = std::max(lhs.digits.size(), rhs.digits.size());
		std::string lhs_padded = lhs.digits;
		std::string rhs_padded = rhs.digits;
		lhs_padded.append(width - lhs_padded.size(), '0');
		rhs_padded.append(width - rhs_padded.size(), '0');
		magnitude = lhs_padded == rhs_padded ? 0 : (lhs_padded < rhs_padded ? -1 : 1);
	}
	return lhs.negative ? -magnitude : magnitude;
}

int compareRangeValue_(std::string_view lhs, std::string_view rhs) {
	const auto lhs_parts = parseRangeDecimalParts_(lhs);
	const auto rhs_parts = parseRangeDecimalParts_(rhs);
	if (lhs_parts.numeric && rhs_parts.numeric) {
		return compareRangeDecimalParts_(lhs_parts, rhs_parts);
	}
	if (lhs_parts.numeric != rhs_parts.numeric) {
		return lhs_parts.numeric ? -1 : 1;
	}
	if (lhs.size() >= 2 && lhs[1] == ':') lhs.remove_prefix(2);
	if (rhs.size() >= 2 && rhs[1] == ':') rhs.remove_prefix(2);
	return lhs == rhs ? 0 : (lhs < rhs ? -1 : 1);
}

SecondaryIndexManager::Status stageSecondaryIndexDropPrefixDeletes(
	std::string_view operation,
	RocksDBWrapper& db,
	RocksDBWrapper::WriteBatchWrapper& batch,
	std::initializer_list<std::string_view> prefixes) {
	for (const auto prefix : prefixes) {
		bool staging_failed = false;
		const auto scan = db.scanPrefix(
			prefix, [&batch, &staging_failed](
						std::string_view key, std::string_view) {
				if (!batch.delChecked(key)) {
					staging_failed = true;
					return false;
				}
				return true;
			});
		if (!scan) {
			return SecondaryIndexManager::Status::Error(
				std::string(operation) + ": index scan failed for prefix '" +
				std::string(prefix) + "': " + scan.error().context());
		}
		if (staging_failed) {
			return SecondaryIndexManager::Status::Error(
				std::string(operation) +
				": failed to stage index deletion for prefix '" +
				std::string(prefix) + "'");
		}
	}
	return SecondaryIndexManager::Status::OK();
}

SecondaryIndexManager::Status stageSecondaryIndexDropKeyDeletes(
	std::string_view operation,
	RocksDBWrapper::WriteBatchWrapper& batch,
	std::initializer_list<std::string_view> keys) {
	for (const auto key : keys) {
		if (!batch.delChecked(key)) {
			return SecondaryIndexManager::Status::Error(
				std::string(operation) +
				": failed to stage deletion for key '" + std::string(key) + "'");
		}
	}
	return SecondaryIndexManager::Status::OK();
}
} // namespace
/**
 * @brief static
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @param[in] token Input parameter.
 * @param[in] pk Input parameter.
 * @return Return value.
 * @details Calls: reserve(), size(), append(), data().
 */
std::string SecondaryIndexManager::makeFulltextTFKey(std::string_view table, std::string_view column, std::string_view token, std::string_view pk) {
	std::string key = {};
	key.reserve(5 + table.size() + 1 + column.size() + 1 + token.size() + 1 + pk.size() );
	key += "fttf:";
	key.append(table.data(),table.size());
	key += ":";
	key.append(column.data(),column.size());
	key += ":";
	key.append(token.data(),token.size());
	key += ":";
	key.append(pk.data(),pk.size());
	return key;
}

/**
 * @brief static
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @param[in] pk Input parameter.
 * @return Return value.
 * @details Calls: reserve(), size(), append(), data().
 */
std::string SecondaryIndexManager::makeFulltextDocLenKey(std::string_view table, std::string_view column, std::string_view pk) {
	std::string key = {};
	key.reserve(7 + table.size() + 1 + column.size() + 1 + pk.size() );
	key += "ftdlen:";
	key.append(table.data(),table.size());
	key += ":";
	key.append(column.data(),column.size());
	key += ":";
	key.append(pk.data(),pk.size());
	return key;
}

/**
 * @brief static
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @return Return value.
 * @details Calls: reserve(), size(), append(), data().
 */
std::string SecondaryIndexManager::makeFulltextDocLenPrefix(std::string_view table, std::string_view column) {
	std::string key = {};
	key.reserve(7 + table.size() + 1 + column.size() + 1);
	key += "ftdlen:";
	key.append(table.data(),table.size());
	key += ":";
	key.append(column.data(),column.size());
	key += ":";
	return key;
}

SecondaryIndexManager::SecondaryIndexManager(RocksDBWrapper& db) : db_(db) {
	// Default codec — all compression features disabled (opt-in via Config constructor)
	compression_codec_ = std::make_unique<index::IndexCompressionCodec>();
	transactional_put_batch_size_ = 64;
}

SecondaryIndexManager::SecondaryIndexManager(RocksDBWrapper& db, const Config& config)
	: db_(db), compression_config_(config)
{
	index::IndexCompressionCodec::Config codec_cfg;
	if (config.enable_compression) {
		codec_cfg.enable_prefix_compression = config.enable_prefix_compression;
		codec_cfg.enable_delta_encoding     = config.enable_delta_encoding;
		codec_cfg.enable_rle                = config.enable_rle;
		codec_cfg.enable_dict_encoding      = config.enable_dict_encoding;
		codec_cfg.enable_bloom_filter       = config.enable_bloom_filter;
		codec_cfg.algorithm                 = config.compression_algorithm;
		codec_cfg.compression_level         = config.compression_level;
	}
	compression_codec_ = std::make_unique<index::IndexCompressionCodec>(codec_cfg);
	transactional_put_batch_size_ = std::max<size_t>(size_t{1}, config.transactional_put_batch_size);
}

/**
 * @brief Phase 4: Set expression evaluator for advanced filtering
 * @param[in] evaluator Input parameter.
 * @details Calls: std::move().
 */
void SecondaryIndexManager::setExpressionEvaluator(std::shared_ptr<IExpressionEvaluator> evaluator) {
	expression_evaluator_ = std::move(evaluator);
}

std::shared_ptr<IExpressionEvaluator> SecondaryIndexManager::getExpressionEvaluator() const {
	return expression_evaluator_;
}

/**
 * @brief Phase 2: Set spatial index manager for atomic geo index updates
 * @param[in,out] spatial_mgr Input/output parameter.
 * @details Implements setSpatialIndexManager without additional internal calls.
 */
void SecondaryIndexManager::setSpatialIndexManager(index::SpatialIndexManager* spatial_mgr) {
	spatial_index_mgr_ = spatial_mgr;
}

index::SpatialIndexManager* SecondaryIndexManager::getSpatialIndexManager() const {
	return spatial_index_mgr_;
}

/**
 * @brief static
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @return Return value.
 * @details Calls: reserve(), size(), append(), data().
 */
std::string SecondaryIndexManager::makeIndexMetaKey(std::string_view table, std::string_view column) {
	std::string key = {};
	key.reserve(8 + table.size() + 1 + column.size() );
	key += "idxmeta:";
	key.append(table.data(),table.size());
	key += ":";
	key.append(column.data(),column.size());
	return key;
}

/**
 * @brief static
 * @param[in] table Input parameter.
 * @param[in] columns Input parameter.
 * @return Return value.
 * @details Calls: size(), reserve(), append(), data().
 */
std::string SecondaryIndexManager::makeCompositeIndexMetaKey(std::string_view table, const std::vector<std::string>& columns) {
	size_t total = 8 + table.size() + 1;
	for (size_t i = 0; i < columns.size(); ++i) {
		total += columns[i].size();
		if (i > 0) {
			total += 1;
		}
	}
	std::string key = {};
	key.reserve(total);
	key += "idxmeta:";
	key.append(table.data(),table.size());
	key += ":";
	for (size_t i = 0; i < columns.size(); ++i) {
		if (i > 0) {
		  key += "+";
		}
		key += columns[i];
	}
	return key;
}

/**
 * @brief static
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @param[in] value Input parameter.
 * @param[in] pk Input parameter.
 * @return Return value.
 * @details Calls: KeySchema::makeSecondaryIndexKey().
 */
std::string SecondaryIndexManager::makeIndexKey(std::string_view table, std::string_view column, std::string_view value, std::string_view pk) {
	if (table.starts_with("tenant:")) {
		return "idx:" + std::string(table) + ":" + std::string(column) + ":" +
			std::string(value) + ":" + std::string(pk);
	}
	return KeySchema::makeSecondaryIndexKey(table, column, value, pk);
}

/**
 * @brief static
 * @param[in] table Input parameter.
 * @param[in] columns Input parameter.
 * @param[in] values Input parameter.
 * @param[in] pk Input parameter.
 * @return Return value.
 * @details Calls: reserve(), size(), emplace_back(), encodeKeyComponent(), back(), append(), data().
 */
std::string SecondaryIndexManager::makeCompositeIndexKey(std::string_view table, const std::vector<std::string>& columns, const std::vector<std::string>& values, std::string_view pk) {
	// Format: idx:table:col1+col2:val1:val2:PK
	std::vector<std::string> encoded_values = {};

	encoded_values.reserve(values.size());
	size_t total = 4 + table.size() + 1 + pk.size() ;
	for (size_t i = 0; i < columns.size(); ++i) {
		total += columns[i].size();
		if (i > 0) {
			total += 1;
		}
	}
	for (const auto& value : values) {
		encoded_values.emplace_back(encodeKeyComponent(value));
		total += encoded_values.back().size() + 1;
	}
	std::string key = {};
	key.reserve(total);
	key += "idx:";
	key.append(table.data(),table.size());
	key += ":";
	for (size_t i = 0; i < columns.size(); ++i) {
		if (i > 0) {
		  key += "+";
		}
		key += columns[i];
	}
	key += ":";
	for (const auto& encoded : encoded_values) {
		key += encoded;
		key += ":";
	}
	key.append(pk.data(),pk.size());
	return key;
}

/**
 * @brief static
 * @param[in] table Input parameter.
 * @param[in] columns Input parameter.
 * @param[in] values Input parameter.
 * @return Return value.
 * @details Calls: reserve(), size(), emplace_back(), encodeKeyComponent(), back(), append(), data().
 */
std::string SecondaryIndexManager::makeCompositeIndexPrefix(std::string_view table, const std::vector<std::string>& columns, const std::vector<std::string>& values) {
	// Gleich wie makeCompositeIndexKey aber ohne PK am Ende
	std::vector<std::string> encoded_values = {};

	encoded_values.reserve(values.size());
	size_t total = 4 + table.size() + 1;
	for (size_t i = 0; i < columns.size(); ++i) {
		total += columns[i].size();
		if (i > 0) {
			total += 1;
		}
	}
	for (const auto& value : values) {
		encoded_values.emplace_back(encodeKeyComponent(value));
		total += encoded_values.back().size() + 1;
	}
	std::string key = {};
	key.reserve(total);
	key += "idx:";
	key.append(table.data(),table.size());
	key += ":";
	for (size_t i = 0; i < columns.size(); ++i) {
		if (i > 0) {
		  key += "+";
		}
		key += columns[i];
	}
	key += ":";
	for (const auto& encoded : encoded_values) {
		key += encoded;
		key += ":";
	}
	return key;
}

/**
 * @brief static — unique-constraint sentinel keys for GetForUpdate locking Format: "uidx:table:col:encodedVal" (single-column)
 * @param[in] table Input parameter.
 * @param[in] col Input parameter.
 * @param[in] encodedVal Input parameter.
 * @return Return value.
 * @details Calls: reserve(), size().
 */
std::string SecondaryIndexManager::makeUniqueSentinelKey_(
		std::string_view table, std::string_view col, std::string_view encodedVal) {
	std::string key = {};
	key.reserve(5 + table.size() + col.size() + encodedVal.size() );
	key += "uidx:";
	key += table;
	key += ":";
	key += col;
	key += ":";
	key += encodedVal;
	return key;
}

/**
 * @brief static — composite unique-constraint sentinel key for GetForUpdate locking Format: "uidx:table:col1+col2:encVal1:encVal2"
 * @param[in] table Input parameter.
 * @param[in] columns Input parameter.
 * @param[in] values Input parameter.
 * @return Return value.
 * @details Calls: reserve(), size(), emplace_back(), encodeKeyComponent(), back().
 */
std::string SecondaryIndexManager::makeCompositeUniqueSentinelKey_(
		std::string_view table,
		const std::vector<std::string>& columns,
		const std::vector<std::string>& values) {
	// Encode values once so we use them for both the reserve hint and the build.
	std::vector<std::string> encodedVals = {};

	encodedVals.reserve(values.size());
	size_t total = 5 + table.size() + 1; // "uidx:" + table + ":"
	for (size_t i = 0; i < columns.size(); ++i) {
		if (i > 0) total += 1; // "+"
		total += columns[i].size();
	}
	for (const auto& v : values) {
		encodedVals.emplace_back(encodeKeyComponent(v));
		total += 1 + encodedVals.back().size(); // ":" + encoded
	}

	std::string key = {};
	key.reserve(total);
	key += "uidx:";
	key += table;
	key += ":";
	for (size_t i = 0; i < columns.size(); ++i) {
		if (i > 0) {
		  key += "+";
		}
		key += columns[i];
	}
	for (const auto& ev : encodedVals) {
		key += ":";
		key += ev;
	}
	return key;
}

/**
 * @brief static
 * @param[in] raw Input parameter.
 * @return Return value.
 * @details Calls: reserve(), size(), empty(), std::isdigit(), append(), data(), push_back().
 */
std::string SecondaryIndexManager::encodeKeyComponent(std::string_view raw) {
	std::string out = {};
	out.reserve(raw.size());
	// Heuristic: if the component is a positive integer (digits only),
	// encode it as a fixed-width zero-padded field so lexicographic
	// ordering matches numeric ordering for ORDER BY on range indices.
	bool all_digits = !raw.empty();
	for (char ch : raw) { if (!std::isdigit(static_cast<unsigned char>(ch))) { all_digits = false; break; } }
	if (all_digits && raw.size() <= 20) {
		// Pad to 20 characters (large enough for typical integers)
		const size_t width = 20;
		if (raw.size() < width) {
		  out.append(width - raw.size() , '0');
		}
		out.append(raw.data(),raw.size());
		return out;
	}

	for (unsigned char c : raw) {
		if (c == ':' || c == '%') {
			constexpr char kHex[] = "0123456789ABCDEF";
			out.push_back('%');
			out.push_back(kHex[c >> 4]);
			out.push_back(kHex[c & 0x0F]);
		} else {
			out.push_back(static_cast<char>(c));
		}
	}
	return out;
}

/**
 * @brief --------------------------------------------------------------------------- Backward-compatibility API: createIndex with IndexType enum ---------------------------------------------------------------------------
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @param[in] type Input parameter.
 * @return Return value.
 * @details Calls: createRangeIndex(), createSparseIndex(), createGeoIndex(), Status::Error(), createFulltextIndex().
 */
SecondaryIndexManager::Status SecondaryIndexManager::createIndex(std::string_view table, std::string_view column, IndexType type) {
	switch (type) {
		case IndexType::REGULAR:
			return createIndex(table, column, false);
		case IndexType::RANGE:
			return createRangeIndex(table, column);
		case IndexType::SPARSE:
			return createSparseIndex(table, column, false);
		case IndexType::GEO:
			return createGeoIndex(table, column);
		case IndexType::TTL:
			// TTL requires ttl_seconds, cannot infer via this overload
			return Status::Error("createIndex(table,column,TTL) requires TTL seconds; use createTTLIndex(table,column,ttl_seconds)");
		case IndexType::FULLTEXT:
			return createFulltextIndex(table, column);
		case IndexType::PARTIAL:
			// PARTIAL requires a predicate; use createPartialIndex(table, column, predicate) directly
			return Status::Error("createIndex(table,column,PARTIAL) requires a predicate; use createPartialIndex(table,column,predicate)");
		default:
			return Status::Error("Unknown IndexType");
	}
}

/**
 * @brief static
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @return Return value.
 * @details Calls: std::string().
 */
std::string SecondaryIndexManager::makeRangeIndexMetaKey(std::string_view table, std::string_view column) {
	return std::string("ridxmeta:") + std::string(table) + ":" + std::string(column);
}

std::string SecondaryIndexManager::makeRangeIndexStateKey(std::string_view table, std::string_view column) {
	return std::string("ridxstate:") + std::string(table) + ":" + std::string(column);
}

/**
 * @brief static
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @return Return value.
 * @details Calls: std::string().
 */
std::string SecondaryIndexManager::makeSparseIndexMetaKey(std::string_view table, std::string_view column) {
	return std::string("sidxmeta:") + std::string(table) + ":" + std::string(column);
}

/**
 * @brief static
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @return Return value.
 * @details Calls: std::string().
 */
std::string SecondaryIndexManager::makeGeoIndexMetaKey(std::string_view table, std::string_view column) {
	return std::string("gidxmeta:") + std::string(table) + ":" + std::string(column);
}

/**
 * @brief static
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @return Return value.
 * @details Calls: std::string().
 */
std::string SecondaryIndexManager::makeTTLIndexMetaKey(std::string_view table, std::string_view column) {
	return std::string("ttlidxmeta:") + std::string(table) + ":" + std::string(column);
}

/**
 * @brief static
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @return Return value.
 * @details Calls: std::string().
 */
std::string SecondaryIndexManager::makeFulltextIndexMetaKey(std::string_view table, std::string_view column) {
	return std::string("ftidxmeta:") + std::string(table) + ":" + std::string(column);
}

/**
 * @brief static
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @param[in] value Input parameter.
 * @param[in] pk Input parameter.
 * @return Return value.
 * @details Calls: std::string(), encodeKeyComponent().
 */
std::string SecondaryIndexManager::makeRangeIndexKey(std::string_view table, std::string_view column, std::string_view value, std::string_view pk) {
	std::string key = "ridx:v1:" + std::string(table) + ":" + std::string(column) + ":";
	std::string encoded;
	if (tryParseRangeDecimal_(value, encoded)) {
		key += encoded;
	} else {
		key.push_back('T');
		key += encodeKeyComponent(value);
	}
	key += ":";
	key += std::string(pk);
	return key;
}

/**
 * @brief static
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @param[in] valuePrefix Input parameter.
 * @return Return value.
 * @details Calls: std::string(), empty(), encodeKeyComponent().
 */
std::string SecondaryIndexManager::makeRangeIndexPrefix(std::string_view table, std::string_view column, std::string_view valuePrefix) {
	std::string key = "ridx:v1:" + std::string(table) + ":" + std::string(column) + ":";
	if (!valuePrefix.empty()) {
		std::string encoded;
		if (tryParseRangeDecimal_(valuePrefix, encoded)) {
			key += encoded;
		} else {
			key.push_back('T');
			key += encodeKeyComponent(valuePrefix);
		}
		key += ":";
	}
	return key;
}

/**
 * @brief static
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @param[in] value Input parameter.
 * @param[in] pk Input parameter.
 * @return Return value.
 * @details Calls: std::string(), encodeKeyComponent().
 */
std::string SecondaryIndexManager::makeSparseIndexKey(std::string_view table, std::string_view column, std::string_view value, std::string_view pk) {
	std::string key = "sidx:" + std::string(table) + ":" + std::string(column) + ":";
	key += encodeKeyComponent(value);
	key += ":";
	key += std::string(pk);
	return key;
}

/**
 * @brief static
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @param[in] geohash Input parameter.
 * @param[in] pk Input parameter.
 * @return Return value.
 * @details Calls: std::string().
 */
std::string SecondaryIndexManager::makeGeoIndexKey(std::string_view table, std::string_view column, std::string_view geohash, std::string_view pk) {
	std::string key = "gidx:" + std::string(table) + ":" + std::string(column) + ":";
	key += std::string(geohash);
	key += ":";
	key += std::string(pk);
	return key;
}

/**
 * @brief static
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @param[in] geohashPrefix Input parameter.
 * @return Return value.
 * @details Calls: std::string(), empty().
 */
std::string SecondaryIndexManager::makeGeoIndexPrefix(std::string_view table, std::string_view column, std::string_view geohashPrefix) {
	std::string key = "gidx:" + std::string(table) + ":" + std::string(column) + ":";
	if (!geohashPrefix.empty()) {
		key += std::string(geohashPrefix);
	}
	return key;
}

/**
 * @brief static
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @param[in] expireTimestamp Input parameter.
 * @param[in] pk Input parameter.
 * @return Return value.
 * @details Calls: snprintf(), std::string().
 */
std::string SecondaryIndexManager::makeTTLIndexKey(std::string_view table, std::string_view column, int64_t expireTimestamp, std::string_view pk) {
	// Format: ttlidx:table:column:timestamp:PK
	// timestamp wird mit führenden Nullen auf 20 Zeichen padded für lexikografische Sortierung
	char buf[32];
	snprintf(buf, sizeof(buf), "%020lld", (long long)expireTimestamp);
	std::string key = "ttlidx:" + std::string(table) + ":" + std::string(column) + ":" + buf + ":" + std::string(pk);
	return key;
}

/**
 * @brief static
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @return Return value.
 * @details Calls: std::string().
 */
std::string SecondaryIndexManager::makeTTLIndexPrefix(std::string_view table, std::string_view column) {
	return "ttlidx:" + std::string(table) + ":" + std::string(column) + ":";
}

/**
 * @brief static
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @param[in] token Input parameter.
 * @param[in] pk Input parameter.
 * @return Return value.
 * @details Calls: std::string(), encodeKeyComponent().
 */
std::string SecondaryIndexManager::makeFulltextIndexKey(std::string_view table, std::string_view column, std::string_view token, std::string_view pk) {
	std::string key = "ftidx:" + std::string(table) + ":" + std::string(column) + ":";
	key += encodeKeyComponent(token);
	key += ":";
	key += std::string(pk);
	return key;
}

/**
 * @brief static
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @param[in] token Input parameter.
 * @return Return value.
 * @details Calls: std::string(), empty(), encodeKeyComponent().
 */
std::string SecondaryIndexManager::makeFulltextIndexPrefix(std::string_view table, std::string_view column, std::string_view token) {
	std::string key = "ftidx:" + std::string(table) + ":" + std::string(column) + ":";
	if (!token.empty()) {
		key += encodeKeyComponent(token) + ":";
	}
	return key;
}

// ────────────────────────────────────────────────────────────────────────────
// Partial (Filtered) Index: Key-Builder
// ────────────────────────────────────────────────────────────────────────────

/**
 * @brief static
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @return Return value.
 * @details Calls: std::string().
 */
std::string SecondaryIndexManager::makePartialIndexMetaKey(std::string_view table, std::string_view column) {
	return "pidxmeta:" + std::string(table) + ":" + std::string(column);
}

/**
 * @brief static
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @param[in] value Input parameter.
 * @param[in] pk Input parameter.
 * @return Return value.
 * @details Calls: std::string(), encodeKeyComponent().
 */
std::string SecondaryIndexManager::makePartialIndexKey(std::string_view table, std::string_view column, std::string_view value, std::string_view pk) {
	std::string key = "pidx:" + std::string(table) + ":" + std::string(column) + ":";
	key += encodeKeyComponent(value);
	key += ":";
	key += std::string(pk);
	return key;
}

/**
 * @brief static
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @param[in] valuePrefix Input parameter.
 * @return Return value.
 * @details Calls: std::string(), empty(), encodeKeyComponent().
 */
std::string SecondaryIndexManager::makePartialIndexPrefix(std::string_view table, std::string_view column, std::string_view valuePrefix) {
	std::string key = "pidx:" + std::string(table) + ":" + std::string(column) + ":";
	if (!valuePrefix.empty()) {
		key += encodeKeyComponent(valuePrefix);
		key += ":";
	}
	return key;
}

/**
 * @brief Create Index.
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @param[in] unique Input parameter.
 * @return Return value.
 * @details Calls: empty(), Status::Error(), std::string(), find(), makeIndexMetaKey(), marker(), begin(), end().
 */
SecondaryIndexManager::Status SecondaryIndexManager::createIndex(std::string_view table, std::string_view column, bool unique) {
	if (table.empty() || column.empty()) {
		return Status::Error("createIndex: table/column darf nicht leer sein");
	}
	if (std::string(table).find(':') != std::string::npos || std::string(column).find(':') != std::string::npos) {
		return Status::Error("createIndex: ':' ist in table/column nicht erlaubt");
	}

	std::string metaKey = makeIndexMetaKey(table, column);
	std::string metaValue = unique ? "unique" : "regular";
	std::vector<uint8_t> marker(metaValue.begin(), metaValue.end());
	auto batch = db_.createWriteBatch();
	if (!batch) {
		return Status::Error("createIndex: Write-Batch konnte nicht erzeugt werden");
	}
	// Keep entity/index writers out for the complete scan-to-publication
	// interval. Direct, batch and MVCC secondary-index writers use the same
	// RocksDB-owned gate, so a successful publication cannot miss a later
	// writer: each writer retries its normal path after this batch releases it.
	if (!batch->acquireSecondaryIndexWriteLock()) {
		return Status::InProgress(
			"createIndex: another secondary-index create, rebuild or writer is in progress");
	}
	const auto definition = checkSecondaryIndexDefinition(
		db_, "createIndex", table, "regular", {std::string(column)}, marker);
	if (!definition.status.ok) {
		return definition.status;
	}
	if (definition.exact) {
		batch->releaseSecondaryIndexWriteLock();
		return Status::OK();
	}
	const std::string oldIndexPrefix =
		"idx:" + std::string(table) + ":" + std::string(column) + ":";
	auto oldIndexScan = db_.scanPrefix(
		oldIndexPrefix, [&batch](std::string_view key, std::string_view) {
			batch->del(key);
			return true;
		});
	if (!oldIndexScan) {
		batch->rollback();
		return Status::StorageError(
			"createIndex: existing index scan failed",
			oldIndexScan.error());
	}
	std::unordered_set<std::string> indexed_values;
	bool duplicate = false;
	bool malformed = false;
	const std::string entityPrefix = KeySchema::makeRelationalKey(table, "");
	auto scan = db_.scanPrefix(entityPrefix, [&](std::string_view key, std::string_view value) {
		const auto separator = key.rfind(':');
		if (separator == std::string_view::npos) return true;
		const std::string pk(key.substr(separator + 1));
		BaseEntity entity;
		try {
			entity = BaseEntity::deserialize(pk, BaseEntity::Blob(value.begin(), value.end()));
		} catch (...) {
			malformed = true;
			return false;
		}
		if (!entity.isParseSuccessful()) {
			malformed = true;
			return false;
		}
		const auto field = entity.extractField(column);
		if (!field) return true;
		const std::string encoded = encodeKeyComponent(*field);
		if (unique && !indexed_values.insert(encoded).second) {
			duplicate = true;
			return false;
		}
		batch->put(KeySchema::makeSecondaryIndexKey(table, column, encoded, pk), toBytes(pk));
		return true;
	});
	if (!scan || malformed) {
		batch->rollback();
		return scan
			? Status::StorageError(
				"createIndex: entity scan encountered malformed data",
				Error(
					errors::ErrorCode::ERR_STORAGE_CORRUPTION,
					"entity could not be deserialized during index creation"))
			: Status::StorageError(
				"createIndex: entity scan failed", scan.error());
	}
	if (duplicate) {
		batch->rollback();
		return Status::Error("createIndex: Unique-Index würde bestehende Duplikate enthalten");
	}
	uint64_t ddl_generation = 1;
	std::optional<std::vector<uint8_t>> current;
	try {
		current = checkedSecondaryRead(db_, "idxddl:generation");
	} catch (const StorageReadException& error) {
		batch->rollback();
		return secondaryStorageReadFailure(
			"createIndex: DDL generation read", error);
	}
	if (current) {
		try {
			ddl_generation = std::stoull(
				std::string(current->begin(), current->end())) + 1;
		} catch (...) {
			batch->rollback();
			return Status::Error("createIndex: malformed DDL generation fence");
		}
	}
	batch->put("idxddl:generation",
			   toBytes(std::to_string(ddl_generation)));
	batch->put(metaKey, marker);
	batch->put(makeSecondaryIndexStateKey("regular", table, column), toBytes("active"));
	if (!batch->commitSecondaryIndexPublication()) {
		return Status::Error("createIndex: Schreiben des Metaschlüssels fehlgeschlagen: " + metaKey);
	}
	// Keep the gate through cache publication. A later writer must observe the
	// committed definition rather than repopulate a pre-create cache entry.
	db_.secondaryIndexMetadataCache().invalidate(table);
	batch->releaseSecondaryIndexWriteLock();
	
	THEMIS_INFO("Index erstellt: {}.{} (unique={})", table, column, unique);
	return Status::OK();
}

/**
 * @brief Create Composite Index.
 * @param[in] table Input parameter.
 * @param[in] columns Input parameter.
 * @param[in] unique Input parameter.
 * @return Return value.
 * @details Calls: empty(), Status::Error(), size(), find(), makeCompositeIndexMetaKey(), marker(), begin(), end().
 */
SecondaryIndexManager::Status SecondaryIndexManager::createCompositeIndex(std::string_view table, const std::vector<std::string>& columns, bool unique) {
	if (table.empty() || columns.empty()) {
		return Status::Error("createCompositeIndex: table/columns darf nicht leer sein");
	}
	if (columns.size() < 2) {
		return Status::Error("createCompositeIndex: mindestens 2 Spalten erforderlich (nutze createIndex für Single-Column)");
	}
	for (const auto& col : columns) {
		if (col.empty() || col.find(':') != std::string::npos || col.find('+') != std::string::npos) {
			return Status::Error("createCompositeIndex: ungültiger Spaltenname: " + col);
		}
	}
	
	std::string metaKey = makeCompositeIndexMetaKey(table, columns);
	std::string metaValue = unique ? "unique" : "regular";
	std::vector<uint8_t> marker(metaValue.begin(), metaValue.end());
	auto batch = db_.createWriteBatch();
	if (!batch) {
		return Status::Error("createCompositeIndex: Write-Batch konnte nicht erzeugt werden");
	}
	if (!batch->acquireSecondaryIndexWriteLock()) {
		return Status::InProgress(
			"createCompositeIndex: another secondary-index create, rebuild or writer is in progress");
	}
	const auto definition = checkSecondaryIndexDefinition(
		db_, "createCompositeIndex", table, "regular", columns, marker);
	if (!definition.status.ok) {
		return definition.status;
	}
	if (definition.exact) {
		batch->releaseSecondaryIndexWriteLock();
		return Status::OK();
	}
	const std::string joined_columns = [&columns]() {
		std::string result;
		for (const auto& column : columns) {
			if (!result.empty()) result += '+';
			result += column;
		}
		return result;
	}();
	const std::string oldIndexPrefix =
		"idx:" + std::string(table) + ":" + joined_columns + ":";
	auto oldIndexScan = db_.scanPrefix(
		oldIndexPrefix, [&batch](std::string_view key, std::string_view) {
			batch->del(key);
			return true;
		});
	if (!oldIndexScan) {
		batch->rollback();
		return Status::Error("createCompositeIndex: Bestehender Index-Scan fehlgeschlagen: " +
							 oldIndexScan.error().context());
	}
	std::unordered_set<std::string> indexed_values;
	bool duplicate = false;
	bool malformed = false;
	const std::string entityPrefix = KeySchema::makeRelationalKey(table, "");
	auto scan = db_.scanPrefix(entityPrefix, [&](std::string_view key, std::string_view value) {
		const auto separator = key.rfind(':');
		if (separator == std::string_view::npos) return true;
		const std::string pk(key.substr(separator + 1));
		BaseEntity entity;
		try {
			entity = BaseEntity::deserialize(pk, BaseEntity::Blob(value.begin(), value.end()));
		} catch (...) {
			malformed = true;
			return false;
		}
		if (!entity.isParseSuccessful()) {
			malformed = true;
			return false;
		}
		std::vector<std::string> values;
		values.reserve(columns.size());
		for (const auto& field_name : columns) {
			const auto field = entity.extractField(field_name);
			if (!field) return true;
			values.emplace_back(*field);
		}
		const auto tuple_key = makeCompositeIndexPrefix(table, columns, values);
		if (unique && !indexed_values.insert(tuple_key).second) {
			duplicate = true;
			return false;
		}
		batch->put(makeCompositeIndexKey(table, columns, values, pk), toBytes(pk));
		return true;
	});
	if (!scan || malformed) {
		batch->rollback();
		return Status::Error("createCompositeIndex: Entity-Scan unvollständig" +
							 (scan ? std::string() : std::string(": ") + scan.error().context()));
	}
	if (duplicate) {
		batch->rollback();
		return Status::Error("createCompositeIndex: Unique-Index würde bestehende Duplikate enthalten");
	}
	batch->put(metaKey, marker);
	batch->put(makeSecondaryIndexStateKey("regular", table, joined_columns), toBytes("active"));
	if (!batch->commitSecondaryIndexPublication()) {
		return Status::Error("createCompositeIndex: Schreiben des Metaschlüssels fehlgeschlagen: " + metaKey);
	}
	db_.secondaryIndexMetadataCache().invalidate(table);
	batch->releaseSecondaryIndexWriteLock();
	std::string colList = {};
	for (size_t i = 0; i < columns.size(); ++i) {
		if (i > 0) {
		  colList += ", ";
		}
		colList += columns[i];
	}
	THEMIS_INFO("Composite Index erstellt: {}.{{{}}} (unique={})", table, colList, unique);
	return Status::OK();
}

/**
 * @brief Drop Index.
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @return Return value.
 * @details Calls: empty(), Status::Error(), makeIndexMetaKey(), del(), db_.secondaryIndexMetadataCache(), invalidate(), THEMIS_INFO(), Status::OK().
 */
SecondaryIndexManager::Status SecondaryIndexManager::dropIndex(std::string_view table, std::string_view column) {
	if (table.empty() || column.empty()) {
		return Status::Error("dropIndex: table/column darf nicht leer sein");
	}
	std::string metaKey = makeIndexMetaKey(table, column);
	auto batch = db_.createWriteBatch();
	if (!batch) {
		return Status::Error("dropIndex: Write-Batch konnte nicht erzeugt werden");
	}
	const std::string entryPrefix =
		"idx:" + std::string(table) + ":" + std::string(column) + ":";
	const std::string shadowPrefix = "__rb__:" + entryPrefix;
	auto cleanup = stageSecondaryIndexDropPrefixDeletes(
		"dropIndex", db_, *batch, {entryPrefix, shadowPrefix});
	if (!cleanup.ok) {
		batch->rollback();
		return cleanup;
	}
	cleanup = stageSecondaryIndexDropKeyDeletes(
		"dropIndex", *batch,
		{metaKey, makeSecondaryIndexStateKey("regular", table, column)});
	if (!cleanup.ok) {
		batch->rollback();
		return cleanup;
	}
	if (!batch->commit()) {
		return Status::Error(
			"dropIndex: atomic cleanup commit failed for " +
			std::string(table) + "." + std::string(column));
	}
	
	// v1.3.4: Invalidate cache when index structure changes
	db_.secondaryIndexMetadataCache().invalidate(table);
	
	THEMIS_INFO("Index gelöscht: {}.{}", table, column);
	return Status::OK();
}

/**
 * @brief Drop Composite Index.
 * @param[in] table Input parameter.
 * @param[in] columns Input parameter.
 * @return Return value.
 * @details Calls: empty(), Status::Error(), makeCompositeIndexMetaKey(), del(), db_.secondaryIndexMetadataCache(), invalidate(), size(), THEMIS_INFO().
 */
SecondaryIndexManager::Status SecondaryIndexManager::dropCompositeIndex(std::string_view table, const std::vector<std::string>& columns) {
	if (table.empty() || columns.empty()) {
		return Status::Error("dropCompositeIndex: table/columns darf nicht leer sein");
	}
	std::string metaKey = makeCompositeIndexMetaKey(table, columns);
	auto batch = db_.createWriteBatch();
	if (!batch) {
		return Status::Error("dropCompositeIndex: Write-Batch konnte nicht erzeugt werden");
	}
	std::string joined_columns;
	for (const auto& column : columns) {
		if (!joined_columns.empty()) joined_columns += '+';
		joined_columns += column;
	}
	const std::string entryPrefix =
		"idx:" + std::string(table) + ":" + joined_columns + ":";
	const std::string shadowPrefix = "__rb__:" + entryPrefix;
	auto cleanup = stageSecondaryIndexDropPrefixDeletes(
		"dropCompositeIndex", db_, *batch, {entryPrefix, shadowPrefix});
	if (!cleanup.ok) {
		batch->rollback();
		return cleanup;
	}
	cleanup = stageSecondaryIndexDropKeyDeletes(
		"dropCompositeIndex", *batch,
		{metaKey, makeSecondaryIndexStateKey("regular", table, joined_columns)});
	if (!cleanup.ok) {
		batch->rollback();
		return cleanup;
	}
	if (!batch->commit()) {
		return Status::Error(
			"dropCompositeIndex: atomic cleanup commit failed for " +
			std::string(table));
	}
	
	// v1.3.4: Invalidate cache when index structure changes
	db_.secondaryIndexMetadataCache().invalidate(table);
	
	std::string colList = {};
	for (size_t i = 0; i < columns.size(); ++i) {
		if (i > 0) {
		  colList += ", ";
		}
		colList += columns[i];
	}
	THEMIS_INFO("Composite Index gelöscht: {}.{{{}}}", table, colList);
	return Status::OK();
}

bool SecondaryIndexManager::hasIndex(std::string_view table, std::string_view column) const {
	std::string metaKey = makeIndexMetaKey(table, column);
	return checkedSecondaryRead(db_, metaKey).has_value() &&
		   hasActiveSecondaryIndexState(db_, "regular", table, column);
}

bool SecondaryIndexManager::hasCompositeIndex(std::string_view table, const std::vector<std::string>& columns) const {
	std::string metaKey = makeCompositeIndexMetaKey(table, columns);
	std::string joined_columns;
	for (const auto& column : columns) {
		if (!joined_columns.empty()) joined_columns += '+';
		joined_columns += column;
	}
	return checkedSecondaryRead(db_, metaKey).has_value() &&
		   hasActiveSecondaryIndexState(db_, "regular", table, joined_columns);
}

/**
 * @brief Create Range Index.
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @return Return value.
 * @details Calls: empty(), Status::Error(), std::string(), find(), makeRangeIndexMetaKey(), put(), db_.secondaryIndexMetadataCache(), invalidate().
 */
SecondaryIndexManager::Status SecondaryIndexManager::createRangeIndex(std::string_view table, std::string_view column) {
	if (table.empty() || column.empty()) {
	  return Status::Error("createRangeIndex: table/column darf nicht leer sein");
	}
	if (std::string(table).find(':') != std::string::npos || std::string(column).find(':') != std::string::npos) {
		return Status::Error("createRangeIndex: ':' ist in table/column nicht erlaubt");
	}
	std::string metaKey = makeRangeIndexMetaKey(table, column);
	const std::string entityPrefix = KeySchema::makeRelationalKey(table, "");
	const std::string legacyPrefix = "ridx:" + std::string(table) + ":" + std::string(column) + ":";
	const std::string v1Prefix = "ridx:v1:" + std::string(table) + ":" + std::string(column) + ":";
	auto batch = db_.createWriteBatch();
	if (!batch) {
		return Status::Error("createRangeIndex: Write-Batch konnte nicht erzeugt werden");
	}
	if (!batch->acquireSecondaryIndexWriteLock()) {
		return Status::InProgress(
			"createRangeIndex: another secondary-index create, rebuild or writer is in progress");
	}
	const std::vector<uint8_t> marker = {'r', '1'};
	const auto definition = checkSecondaryIndexDefinition(
		db_, "createRangeIndex", table, "range", {std::string(column)}, marker);
	if (!definition.status.ok) {
		return definition.status;
	}
	if (definition.exact) {
		batch->releaseSecondaryIndexWriteLock();
		return Status::OK();
	}

	auto staleLegacyScan = db_.scanPrefix(
		legacyPrefix, [&batch](std::string_view key, [[maybe_unused]] std::string_view value) {
		batch->del(key);
		return true;
	});
	auto staleV1Scan = db_.scanPrefix(
		v1Prefix, [&batch](std::string_view key, [[maybe_unused]] std::string_view value) {
		batch->del(key);
		return true;
	});
	if (!staleLegacyScan || !staleV1Scan) {
		batch->rollback();
		const auto& error = staleLegacyScan ? staleV1Scan.error() : staleLegacyScan.error();
		return Status::Error("createRangeIndex: bestehender Index konnte nicht geprüft werden: " +
							 error.context());
	}

	bool malformed = false;
	auto entityScan = db_.scanPrefix(
		entityPrefix, [this, &table, &column, &batch, &malformed](
			std::string_view key, std::string_view value) {
		const std::size_t separator = key.rfind(':');
		if (separator == std::string_view::npos) {
			return true;
		}
		const std::string pk(key.substr(separator + 1));
		BaseEntity entity;
		try {
			entity = BaseEntity::deserialize(
				pk, BaseEntity::Blob(value.begin(), value.end()));
		} catch (...) {
			malformed = true;
			return false;
		}
		if (!entity.isParseSuccessful()) {
			malformed = true;
			return false;
		}
		const auto maybe = entity.extractField(column);
		if (!maybe) {
			return true;
		}
		const std::string rangeKey = makeRangeIndexKey(table, column, *maybe, pk);
		batch->put(rangeKey, toBytes(pk));
		return true;
	});
	if (!entityScan || malformed) {
		batch->rollback();
		return Status::Error(
			"createRangeIndex: Entity-Scan unvollständig" +
			(entityScan ? std::string() : std::string(": ") + entityScan.error().context()));
	}
	batch->put(metaKey, marker);
	const std::vector<uint8_t> state = {'a','c','t','i','v','e'};
	batch->put(makeRangeIndexStateKey(table, column), state);
	if (!batch->commitSecondaryIndexPublication()) {
	  return Status::Error("createRangeIndex: Schreiben des Metaschlüssels fehlgeschlagen: " + metaKey);
	}
	db_.secondaryIndexMetadataCache().invalidate(table);
	batch->releaseSecondaryIndexWriteLock();
	THEMIS_INFO("Range Index erstellt: {}.{}", table, column);
	return Status::OK();
}

/**
 * @brief Drop Range Index.
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @return Return value.
 * @details Calls: empty(), Status::Error(), makeRangeIndexMetaKey(), del(), db_.secondaryIndexMetadataCache(), invalidate(), THEMIS_INFO(), Status::OK().
 */
SecondaryIndexManager::Status SecondaryIndexManager::dropRangeIndex(std::string_view table, std::string_view column) {
	if (table.empty() || column.empty()) {
	  return Status::Error("dropRangeIndex: table/column darf nicht leer sein");
	}
	std::string metaKey = makeRangeIndexMetaKey(table, column);
	const std::string legacyPrefix = "ridx:" + std::string(table) + ":" + std::string(column) + ":";
	const std::string v1Prefix = "ridx:v1:" + std::string(table) + ":" + std::string(column) + ":";
	const std::string shadowLegacyPrefix = "__rb__:" + legacyPrefix;
	const std::string shadowV1Prefix = "__rb__:" + v1Prefix;
	auto batch = db_.createWriteBatch();
	if (!batch) {
		return Status::Error("dropRangeIndex: Write-Batch konnte nicht erzeugt werden");
	}
	auto cleanup = stageSecondaryIndexDropPrefixDeletes(
		"dropRangeIndex", db_, *batch,
		{legacyPrefix, v1Prefix, shadowLegacyPrefix, shadowV1Prefix});
	if (!cleanup.ok) {
		batch->rollback();
		return cleanup;
	}
	cleanup = stageSecondaryIndexDropKeyDeletes(
		"dropRangeIndex", *batch,
		{metaKey, makeRangeIndexStateKey(table, column)});
	if (!cleanup.ok) {
		batch->rollback();
		return cleanup;
	}
	if (!batch->commit()) {
		return Status::Error(
			"dropRangeIndex: atomic cleanup commit failed for " +
			std::string(table) + "." + std::string(column));
	}
	db_.secondaryIndexMetadataCache().invalidate(table);
	THEMIS_INFO("Range Index gelöscht: {}.{}", table, column);
	return Status::OK();
}

bool SecondaryIndexManager::hasRangeIndex(std::string_view table, std::string_view column) const {
	std::string metaKey = makeRangeIndexMetaKey(table, column);
	if (!checkedSecondaryRead(db_, metaKey).has_value()) return false;
	const auto state = checkedSecondaryRead(
		db_, makeRangeIndexStateKey(table, column));
	return state.has_value() &&
		   std::string(state->begin(), state->end()) == "active";
}

/**
 * @brief ──────────────────────────────────────────────────────────────────────────── Sparse-Index: überspringt NULL/leere Werte ────────────────────────────────────────────────────────────────────────────
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @param[in] unique Input parameter.
 * @return Return value.
 * @details Calls: empty(), Status::Error(), find(), makeSparseIndexMetaKey(), markerBytes(), begin(), end(), put().
 */

SecondaryIndexManager::Status SecondaryIndexManager::createSparseIndex(std::string_view table, std::string_view column, bool unique) {
	if (table.empty() || column.empty()) {
	  return Status::Error("createSparseIndex: table/column darf nicht leer sein");
	}
	if (table.find(':') != std::string::npos || column.find(':') != std::string::npos) {
		return Status::Error("createSparseIndex: ':' ist in table/column nicht erlaubt");
	}
	std::string metaKey = makeSparseIndexMetaKey(table, column);
	std::string marker = unique ? "unique" : "regular";
	std::vector<uint8_t> markerBytes(marker.begin(), marker.end());
	auto batch = db_.createWriteBatch();
	if (!batch) {
		return Status::Error("createSparseIndex: Write-Batch konnte nicht erzeugt werden");
	}
	if (!batch->acquireSecondaryIndexWriteLock()) {
		return Status::InProgress(
			"createSparseIndex: another secondary-index create, rebuild or writer is in progress");
	}
	const auto definition = checkSecondaryIndexDefinition(
		db_, "createSparseIndex", table, "sparse", {std::string(column)}, markerBytes);
	if (!definition.status.ok) {
		return definition.status;
	}
	if (definition.exact) {
		batch->releaseSecondaryIndexWriteLock();
		return Status::OK();
	}
	const std::string oldIndexPrefix =
		"sidx:" + std::string(table) + ":" + std::string(column) + ":";
	auto oldIndexScan = db_.scanPrefix(
		oldIndexPrefix, [&batch](std::string_view key, std::string_view) {
			batch->del(key);
			return true;
		});
	if (!oldIndexScan) {
		batch->rollback();
		return Status::Error("createSparseIndex: Bestehender Index-Scan fehlgeschlagen: " +
							 oldIndexScan.error().context());
	}
	std::unordered_set<std::string> indexed_values;
	bool duplicate = false;
	bool malformed = false;
	const std::string entityPrefix = KeySchema::makeRelationalKey(table, "");
	auto scan = db_.scanPrefix(entityPrefix, [&](std::string_view key, std::string_view value) {
		const auto separator = key.rfind(':');
		if (separator == std::string_view::npos) return true;
		const std::string pk(key.substr(separator + 1));
		BaseEntity entity;
		try {
			entity = BaseEntity::deserialize(
				pk, BaseEntity::Blob(value.begin(), value.end()));
		} catch (...) {
			malformed = true;
			return false;
		}
		if (!entity.isParseSuccessful()) {
			malformed = true;
			return false;
		}
		const auto field = entity.extractField(column);
		if (!field || isNullOrEmpty_(field)) return true;
		const std::string field_value = *field;
		if (unique && !indexed_values.insert(field_value).second) {
			duplicate = true;
			return false;
		}
		batch->put(makeSparseIndexKey(table, column, field_value, pk), toBytes(pk));
		return true;
	});
	if (!scan || malformed) {
		batch->rollback();
		return Status::Error("createSparseIndex: Entity-Scan unvollständig" +
							 (scan ? std::string() : std::string(": ") + scan.error().context()));
	}
	if (duplicate) {
		batch->rollback();
		return Status::Error("createSparseIndex: Unique-Index würde bestehende Duplikate enthalten");
	}
	batch->put(metaKey, markerBytes);
	batch->put(makeSecondaryIndexStateKey("sparse", table, column), toBytes("active"));
	if (!batch->commitSecondaryIndexPublication()) {
	  return Status::Error("createSparseIndex: Schreiben des Metaschlüssels fehlgeschlagen: " + metaKey);
	}
	db_.secondaryIndexMetadataCache().invalidate(table);
	batch->releaseSecondaryIndexWriteLock();
	THEMIS_INFO("Sparse Index erstellt: {}.{} (unique={})", table, column, unique);
	return Status::OK();
}

/**
 * @brief Drop Sparse Index.
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @return Return value.
 * @details Calls: empty(), Status::Error(), makeSparseIndexMetaKey(), del(), db_.secondaryIndexMetadataCache(), invalidate(), THEMIS_INFO(), Status::OK().
 */
SecondaryIndexManager::Status SecondaryIndexManager::dropSparseIndex(std::string_view table, std::string_view column) {
	if (table.empty() || column.empty()) {
	  return Status::Error("dropSparseIndex: table/column darf nicht leer sein");
	}
	std::string metaKey = makeSparseIndexMetaKey(table, column);
	auto batch = db_.createWriteBatch();
	if (!batch) {
		return Status::Error("dropSparseIndex: Write-Batch konnte nicht erzeugt werden");
	}
	const std::string entryPrefix =
		"sidx:" + std::string(table) + ":" + std::string(column) + ":";
	const std::string shadowPrefix = "__rb__:" + entryPrefix;
	auto cleanup = stageSecondaryIndexDropPrefixDeletes(
		"dropSparseIndex", db_, *batch, {entryPrefix, shadowPrefix});
	if (!cleanup.ok) {
		batch->rollback();
		return cleanup;
	}
	cleanup = stageSecondaryIndexDropKeyDeletes(
		"dropSparseIndex", *batch,
		{metaKey, makeSecondaryIndexStateKey("sparse", table, column)});
	if (!cleanup.ok) {
		batch->rollback();
		return cleanup;
	}
	if (!batch->commit()) {
		return Status::Error(
			"dropSparseIndex: atomic cleanup commit failed for " +
			std::string(table) + "." + std::string(column));
	}
	db_.secondaryIndexMetadataCache().invalidate(table);
	THEMIS_INFO("Sparse Index gelöscht: {}.{}", table, column);
	return Status::OK();
}

bool SecondaryIndexManager::hasSparseIndex(std::string_view table, std::string_view column) const {
	std::string metaKey = makeSparseIndexMetaKey(table, column);
	return checkedSecondaryRead(db_, metaKey).has_value() &&
		   hasActiveSecondaryIndexState(db_, "sparse", table, column);
}

/**
 * @brief ──────────────────────────────────────────────────────────────────────────── Geo-Index: GeoJSON-Punkt-Speicherung mit Geohash ────────────────────────────────────────────────────────────────────────────
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @return Return value.
 * @details Calls: empty(), Status::Error(), find(), makeGeoIndexMetaKey(), markerBytes(), begin(), end(), put().
 */

SecondaryIndexManager::Status SecondaryIndexManager::createGeoIndex(std::string_view table, std::string_view column) {
	if (table.empty() || column.empty()) {
	  return Status::Error("createGeoIndex: table/column darf nicht leer sein");
	}
	if (table.find(':') != std::string::npos || column.find(':') != std::string::npos) {
		return Status::Error("createGeoIndex: ':' ist in table/column nicht erlaubt");
	}
	std::string metaKey = makeGeoIndexMetaKey(table, column);
	std::string marker = "geo";
	std::vector<uint8_t> markerBytes(marker.begin(), marker.end());
	auto batch = db_.createWriteBatch();
	if (!batch) return Status::Error("createGeoIndex: Write-Batch konnte nicht erzeugt werden");
	if (!batch->acquireSecondaryIndexWriteLock()) {
		return Status::InProgress(
			"createGeoIndex: another secondary-index create, rebuild or writer is in progress");
	}
	const auto definition = checkSecondaryIndexDefinition(
		db_, "createGeoIndex", table, "geo", {std::string(column)}, markerBytes);
	if (!definition.status.ok) {
		return definition.status;
	}
	if (definition.exact) {
		batch->releaseSecondaryIndexWriteLock();
		return Status::OK();
	}
	bool hasEntities = false;
	auto probe = db_.scanPrefix(
		KeySchema::makeRelationalKey(table, ""),
		[&hasEntities](std::string_view, std::string_view) {
			hasEntities = true;
			return false;
		});
	if (!probe) return Status::Error("createGeoIndex: Entity-Scan fehlgeschlagen: " +
									  probe.error().context());
	if (hasEntities) return Status::Error(
		"createGeoIndex: Vorhandene Entities erfordern einen vollständigen Rebuild");
	auto oldIndexScan = db_.scanPrefix(
		"gidx:" + std::string(table) + ":" + std::string(column) + ":",
		[&batch](std::string_view key, std::string_view) {
			batch->del(key);
			return true;
		});
	if (!oldIndexScan) return Status::Error(
		"createGeoIndex: Bestehender Index-Scan fehlgeschlagen: " +
		oldIndexScan.error().context());
	batch->put(metaKey, markerBytes);
	batch->put(makeSecondaryIndexStateKey("geo", table, column), toBytes("active"));
	if (!batch->commitSecondaryIndexPublication()) {
	  return Status::Error("createGeoIndex: Schreiben des Metaschlüssels fehlgeschlagen: " + metaKey);
	}
	db_.secondaryIndexMetadataCache().invalidate(table);
	batch->releaseSecondaryIndexWriteLock();
	THEMIS_INFO("Geo Index erstellt: {}.{}", table, column);
	return Status::OK();
}

/**
 * @brief Drop Geo Index.
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @return Return value.
 * @details Calls: empty(), Status::Error(), makeGeoIndexMetaKey(), del(), db_.secondaryIndexMetadataCache(), invalidate(), THEMIS_INFO(), Status::OK().
 */
SecondaryIndexManager::Status SecondaryIndexManager::dropGeoIndex(std::string_view table, std::string_view column) {
	if (table.empty() || column.empty()) {
	  return Status::Error("dropGeoIndex: table/column darf nicht leer sein");
	}
	std::string metaKey = makeGeoIndexMetaKey(table, column);
	auto batch = db_.createWriteBatch();
	if (!batch) return Status::Error("dropGeoIndex: Write-Batch konnte nicht erzeugt werden");
	batch->del(metaKey);
	batch->del(makeSecondaryIndexStateKey("geo", table, column));
	if (!batch->commit()) {
	  return Status::Error("dropGeoIndex: Löschen des Metaschlüssels fehlgeschlagen: " + metaKey);
	}
	db_.secondaryIndexMetadataCache().invalidate(table);
	THEMIS_INFO("Geo Index gelöscht: {}.{}", table, column);
	return Status::OK();
}

bool SecondaryIndexManager::hasGeoIndex(std::string_view table, std::string_view column) const {
	std::string metaKey = makeGeoIndexMetaKey(table, column);
	return checkedSecondaryRead(db_, metaKey).has_value() &&
		   hasActiveSecondaryIndexState(db_, "geo", table, column);
}

// ────────────────────────────────────────────────────────────────────────────
// TTL-Index
// ────────────────────────────────────────────────────────────────────────────

/**
 * @brief Create TTLIndex.
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @param[in] ttl_seconds Input parameter.
 * @return Return value.
 * @details Calls: empty(), Status::Error(), find(), makeTTLIndexMetaKey(), std::to_string(), ttlBytes(), begin(), end().
 */
SecondaryIndexManager::Status SecondaryIndexManager::createTTLIndex(std::string_view table, std::string_view column, int64_t ttl_seconds) {
	if (table.empty() || column.empty()) {
	  return Status::Error("createTTLIndex: table/column darf nicht leer sein");
	}
	if (ttl_seconds <= 0) {
	  return Status::Error("createTTLIndex: ttl_seconds muss > 0 sein");
	}
	if (table.find(':') != std::string::npos || column.find(':') != std::string::npos) {
		return Status::Error("createTTLIndex: ':' ist in table/column nicht erlaubt");
	}
	std::string metaKey = makeTTLIndexMetaKey(table, column);
	std::string ttlValue = std::to_string(ttl_seconds);
	std::vector<uint8_t> ttlBytes(ttlValue.begin(), ttlValue.end());
	auto batch = db_.createWriteBatch();
	if (!batch) return Status::Error("createTTLIndex: Write-Batch konnte nicht erzeugt werden");
	if (!batch->acquireSecondaryIndexWriteLock()) {
		return Status::InProgress(
			"createTTLIndex: another secondary-index create, rebuild or writer is in progress");
	}
	const auto definition = checkSecondaryIndexDefinition(
		db_, "createTTLIndex", table, "ttl", {std::string(column)}, ttlBytes);
	if (!definition.status.ok) {
		return definition.status;
	}
	if (definition.exact) {
		batch->releaseSecondaryIndexWriteLock();
		return Status::OK();
	}
	bool hasEntities = false;
	auto probe = db_.scanPrefix(
		KeySchema::makeRelationalKey(table, ""),
		[&hasEntities](std::string_view, std::string_view) {
			hasEntities = true;
			return false;
		});
	if (!probe) return Status::Error("createTTLIndex: Entity-Scan fehlgeschlagen: " +
									  probe.error().context());
	if (hasEntities) return Status::Error(
		"createTTLIndex: Vorhandene Entities erfordern einen vollständigen Rebuild");
	auto oldIndexScan = db_.scanPrefix(
		makeTTLIndexPrefix(table, column),
		[&batch](std::string_view key, std::string_view) {
			batch->del(key);
			return true;
		});
	if (!oldIndexScan) return Status::Error(
		"createTTLIndex: Bestehender Index-Scan fehlgeschlagen: " +
		oldIndexScan.error().context());
	batch->put(metaKey, ttlBytes);
	batch->put(makeSecondaryIndexStateKey("ttl", table, column), toBytes("active"));
	if (!batch->commitSecondaryIndexPublication()) {
	  return Status::Error("createTTLIndex: Schreiben des Metaschlüssels fehlgeschlagen: " + metaKey);
	}
	db_.secondaryIndexMetadataCache().invalidate(table);
	batch->releaseSecondaryIndexWriteLock();
	THEMIS_INFO("TTL Index erstellt: {}.{} (TTL={}s)", table, column, ttl_seconds);
	return Status::OK();
}

/**
 * @brief Drop TTLIndex.
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @return Return value.
 * @details Calls: empty(), Status::Error(), makeTTLIndexMetaKey(), del(), db_.secondaryIndexMetadataCache(), invalidate(), THEMIS_INFO(), Status::OK().
 */
SecondaryIndexManager::Status SecondaryIndexManager::dropTTLIndex(std::string_view table, std::string_view column) {
	if (table.empty() || column.empty()) {
	  return Status::Error("dropTTLIndex: table/column darf nicht leer sein");
	}
	std::string metaKey = makeTTLIndexMetaKey(table, column);
	auto batch = db_.createWriteBatch();
	if (!batch) return Status::Error("dropTTLIndex: Write-Batch konnte nicht erzeugt werden");
	batch->del(metaKey);
	batch->del(makeSecondaryIndexStateKey("ttl", table, column));
	if (!batch->commit()) {
	  return Status::Error("dropTTLIndex: Löschen des Metaschlüssels fehlgeschlagen: " + metaKey);
	}
	db_.secondaryIndexMetadataCache().invalidate(table);
	THEMIS_INFO("TTL Index gelöscht: {}.{}", table, column);
	return Status::OK();
}

bool SecondaryIndexManager::hasTTLIndex(std::string_view table, std::string_view column) const {
	std::string metaKey = makeTTLIndexMetaKey(table, column);
	return checkedSecondaryRead(db_, metaKey).has_value() &&
		   hasActiveSecondaryIndexState(db_, "ttl", table, column);
}

// ────────────────────────────────────────────────────────────────────────────
// Fulltext-Index
// ────────────────────────────────────────────────────────────────────────────

/**
 * @brief Create Fulltext Index.
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @param[in] config Input parameter.
 * @return Return value.
 * @details Calls: empty(), Status::Error(), find(), dump(), configBytes(), begin(), end(), makeFulltextIndexMetaKey().
 */
SecondaryIndexManager::Status SecondaryIndexManager::createFulltextIndex(
	std::string_view table, 
	std::string_view column,
	const FulltextConfig& config
) {
	if (table.empty() || column.empty()) {
	  return Status::Error("createFulltextIndex: table/column darf nicht leer sein");
	}
	if (table.find(':') != std::string::npos || column.find(':') != std::string::npos) {
		return Status::Error("createFulltextIndex: ':' ist in table/column nicht erlaubt");
	}
	
	// Serialize config to JSON
	nlohmann::json configJson = {
		{"type", "fulltext"},
		{"stemming_enabled", config.stemming_enabled},
		{"language", config.language},
		{"stopwords_enabled", config.stopwords_enabled},
		{"stopwords", config.stopwords},
		{"normalize_umlauts", config.normalize_umlauts}
	};
	std::string configStr = configJson.dump();
	std::vector<uint8_t> configBytes(configStr.begin(), configStr.end());
	
	std::string metaKey = makeFulltextIndexMetaKey(table, column);
	auto batch = db_.createWriteBatch();
	if (!batch) {
		return Status::Error("createFulltextIndex: Write-Batch konnte nicht erzeugt werden");
	}
	if (!batch->acquireSecondaryIndexWriteLock()) {
		return Status::InProgress(
			"createFulltextIndex: another secondary-index create, rebuild or writer is in progress");
	}
	const auto definition = checkSecondaryIndexDefinition(
		db_, "createFulltextIndex", table, "fulltext",
		{std::string(column)}, configBytes);
	if (!definition.status.ok) {
		return definition.status;
	}
	if (definition.exact) {
		batch->releaseSecondaryIndexWriteLock();
		return Status::OK();
	}
	bool hasEntities = false;
	auto probe = db_.scanPrefix(
		KeySchema::makeRelationalKey(table, ""),
		[&hasEntities](std::string_view, std::string_view) {
			hasEntities = true;
			return false;
		});
	if (!probe) return Status::Error("createFulltextIndex: Entity-Scan fehlgeschlagen: " +
									  probe.error().context());
	if (hasEntities) return Status::Error(
		"createFulltextIndex: Vorhandene Entities erfordern einen vollständigen Rebuild");
	auto oldIndexScan = db_.scanPrefix(
		"ftidx:" + std::string(table) + ":" + std::string(column) + ":",
		[&batch](std::string_view key, std::string_view) {
			batch->del(key);
			return true;
		});
	if (!oldIndexScan) return Status::Error(
		"createFulltextIndex: Bestehender Index-Scan fehlgeschlagen: " +
		oldIndexScan.error().context());
	batch->put(metaKey, configBytes);
	batch->put(makeSecondaryIndexStateKey("fulltext", table, column), toBytes("active"));
	if (!batch->commitSecondaryIndexPublication()) {
		return Status::Error("createFulltextIndex: Schreiben des Metaschlüssels fehlgeschlagen: " + metaKey);
	}
	
	db_.secondaryIndexMetadataCache().invalidate(table);
	batch->releaseSecondaryIndexWriteLock();
	
		THEMIS_INFO("Fulltext Index erstellt: {}.{} (stemming={}, lang={}, stopwords_enabled={}, stopwords={}, normalize_umlauts={})", 
			table, column, config.stemming_enabled, config.language, config.stopwords_enabled,config.stopwords.size(), config.normalize_umlauts);
	return Status::OK();
}

/**
 * @brief Overload that uses default config
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @return Return value.
 * @details Implements createFulltextIndex without additional internal calls.
 */
SecondaryIndexManager::Status SecondaryIndexManager::createFulltextIndex(std::string_view table, std::string_view column) {
	return createFulltextIndex(table, column, FulltextConfig{});
}

/**
 * @brief Drop Fulltext Index.
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @return Return value.
 * @details Calls: empty(), Status::Error(), makeFulltextIndexMetaKey(), del(), db_.secondaryIndexMetadataCache(), invalidate(), THEMIS_INFO(), Status::OK().
 */
SecondaryIndexManager::Status SecondaryIndexManager::dropFulltextIndex(std::string_view table, std::string_view column) {
	if (table.empty() || column.empty()) {
	  return Status::Error("dropFulltextIndex: table/column darf nicht leer sein");
	}
	std::string metaKey = makeFulltextIndexMetaKey(table, column);
	auto batch = db_.createWriteBatch();
	if (!batch) {
		return Status::Error("dropFulltextIndex: Write-Batch konnte nicht erzeugt werden");
	}
	const std::string postingPrefix =
		"ftidx:" + std::string(table) + ":" + std::string(column) + ":";
	const std::string termFrequencyPrefix =
		"fttf:" + std::string(table) + ":" + std::string(column) + ":";
	const std::string documentLengthPrefix =
		makeFulltextDocLenPrefix(table, column);
	const std::string shadowPostingPrefix = "__rb__:" + postingPrefix;
	const std::string shadowTermFrequencyPrefix =
		"__rb__:" + termFrequencyPrefix;
	const std::string shadowDocumentLengthPrefix =
		"__rb__:" + documentLengthPrefix;
	auto cleanup = stageSecondaryIndexDropPrefixDeletes(
		"dropFulltextIndex", db_, *batch,
		{postingPrefix, termFrequencyPrefix, documentLengthPrefix,
		 shadowPostingPrefix, shadowTermFrequencyPrefix,
		 shadowDocumentLengthPrefix});
	if (!cleanup.ok) {
		batch->rollback();
		return cleanup;
	}
	cleanup = stageSecondaryIndexDropKeyDeletes(
		"dropFulltextIndex", *batch,
		{metaKey, makeSecondaryIndexStateKey("fulltext", table, column)});
	if (!cleanup.ok) {
		batch->rollback();
		return cleanup;
	}
	if (!batch->commit()) {
		return Status::Error(
			"dropFulltextIndex: atomic cleanup commit failed for " +
			std::string(table) + "." + std::string(column));
	}
	db_.secondaryIndexMetadataCache().invalidate(table);
	THEMIS_INFO("Fulltext Index gelöscht: {}.{}", table, column);
	return Status::OK();
}

bool SecondaryIndexManager::hasFulltextIndex(std::string_view table, std::string_view column) const {
	std::string metaKey = makeFulltextIndexMetaKey(table, column);
	return checkedSecondaryRead(db_, metaKey).has_value() &&
		   hasActiveSecondaryIndexState(db_, "fulltext", table, column);
}

std::optional<SecondaryIndexManager::FulltextConfig> 
SecondaryIndexManager::getFulltextConfig(std::string_view table, std::string_view column) const {
	std::string metaKey = makeFulltextIndexMetaKey(table, column);
	auto val = checkedSecondaryRead(db_, metaKey);
	if (!val) {
	  return std::nullopt;
	}
	
	try {
		std::string configStr(val->begin(), val->end());
		auto configJson = nlohmann::json::parse(configStr);
		
		if (!configJson.is_object() ||
			!configJson.contains("type") || !configJson["type"].is_string() ||
			configJson["type"] != "fulltext" ||
			!configJson.contains("stemming_enabled") ||
			!configJson["stemming_enabled"].is_boolean() ||
			!configJson.contains("language") || !configJson["language"].is_string() ||
			!configJson.contains("stopwords_enabled") ||
			!configJson["stopwords_enabled"].is_boolean() ||
			!configJson.contains("stopwords") || !configJson["stopwords"].is_array() ||
			!configJson.contains("normalize_umlauts") ||
			!configJson["normalize_umlauts"].is_boolean()) {
			return std::nullopt;
		}
		FulltextConfig config;
		config.stemming_enabled = configJson["stemming_enabled"].get<bool>();
		config.language = configJson["language"].get<std::string>();
		config.stopwords_enabled = configJson["stopwords_enabled"].get<bool>();
		config.stopwords.clear();
		for (const auto& s : configJson["stopwords"]) {
			if (!s.is_string()) return std::nullopt;
			config.stopwords.emplace_back(s.get<std::string>());
		}
		config.normalize_umlauts = configJson["normalize_umlauts"].get<bool>();
		return config;
	} catch (...) {
		return std::nullopt;
	}
}

// Lädt alle Spalten, die für eine Tabelle indiziert sind, aus den Metaschlüsseln
Result<std::unordered_set<std::string>>
SecondaryIndexManager::loadIndexedColumns_(std::string_view table) const {
	std::unordered_set<std::string> cols;
	std::string validation_error;
	const std::string prefix = std::string("idxmeta:") + std::string(table) + ":";
	const auto scan = db_.scanPrefix(prefix, [&](std::string_view key, std::string_view value) {
		// key = idxmeta:<table>:<column> oder idxmeta:<table>:col1+col2+...
		std::string_view rest = key.substr(prefix.size());
		if (rest.empty() || (value != "unique" && value != "regular" && !value.empty())) {
			validation_error = "malformed regular-index metadata for " + std::string(rest);
			return false;
		}
		const auto state = db_.get(makeSecondaryIndexStateKey(
			"regular", table, rest));
		if (!state) {
			validation_error = "failed to read regular-index state for " +
				std::string(rest) + ": " + state.error().message();
			return false;
		}
		if (!state.value() || std::string_view(
			reinterpret_cast<const char*>(state.value()->data()), state.value()->size()) != "active") {
			validation_error = "missing or inactive regular-index state for " +
				std::string(rest);
			return false;
		}
		cols.insert(std::string(rest));
		return true;
	});
	if (!scan) {
		return tl::unexpected(scan.error());
	}
	if (!validation_error.empty()) {
		return Err<std::unordered_set<std::string>>(
			errors::ErrorCode::ERR_STORAGE_CORRUPTION, validation_error);
	}
	return Ok(std::move(cols));
}

Result<std::unordered_set<std::string>>
SecondaryIndexManager::loadRangeIndexedColumns_(std::string_view table) const {
	std::unordered_set<std::string> cols;
	std::string validation_error;
	const std::string prefix = std::string("ridxmeta:") + std::string(table) + ":";
	const auto scan = db_.scanPrefix(prefix, [&](std::string_view key, std::string_view value) {
		std::string_view rest = key.substr(prefix.size());
		if (rest.empty() || value != "r1") {
			validation_error = "malformed range-index metadata for " + std::string(rest);
			return false;
		}
		const auto state = db_.get(makeRangeIndexStateKey(table, rest));
		if (!state) {
			validation_error = "failed to read range-index state for " +
				std::string(rest) + ": " + state.error().message();
			return false;
		}
		if (!state.value() || std::string_view(
			reinterpret_cast<const char*>(state.value()->data()), state.value()->size()) != "active") {
			validation_error = "missing or inactive range-index state for " +
				std::string(rest);
			return false;
		}
		cols.insert(std::string(rest));
		return true;
	});
	if (!scan) {
		return tl::unexpected(scan.error());
	}
	if (!validation_error.empty()) {
		return Err<std::unordered_set<std::string>>(
			errors::ErrorCode::ERR_STORAGE_CORRUPTION, validation_error);
	}
	return Ok(std::move(cols));
}

Result<std::unordered_set<std::string>>
SecondaryIndexManager::loadSparseIndexedColumns_(std::string_view table) const {
	std::unordered_set<std::string> cols;
	std::string validation_error;
	const std::string prefix = std::string("sidxmeta:") + std::string(table) + ":";
	const auto scan = db_.scanPrefix(prefix, [&](std::string_view key, std::string_view value) {
		std::string_view rest = key.substr(prefix.size());
		if (rest.empty() || (value != "unique" && value != "regular" && !value.empty())) {
			validation_error = "malformed sparse-index metadata for " + std::string(rest);
			return false;
		}
		const auto state = db_.get(makeSecondaryIndexStateKey(
			"sparse", table, rest));
		if (!state) {
			validation_error = "failed to read sparse-index state for " +
				std::string(rest) + ": " + state.error().message();
			return false;
		}
		if (!state.value() || std::string_view(
			reinterpret_cast<const char*>(state.value()->data()), state.value()->size()) != "active") {
			validation_error = "missing or inactive sparse-index state for " +
				std::string(rest);
			return false;
		}
		cols.insert(std::string(rest));
		return true;
	});
	if (!scan) {
		return tl::unexpected(scan.error());
	}
	if (!validation_error.empty()) {
		return Err<std::unordered_set<std::string>>(
			errors::ErrorCode::ERR_STORAGE_CORRUPTION, validation_error);
	}
	return Ok(std::move(cols));
}

Result<std::unordered_set<std::string>>
SecondaryIndexManager::loadGeoIndexedColumns_(std::string_view table) const {
	std::unordered_set<std::string> cols;
	std::string validation_error;
	const std::string prefix = std::string("gidxmeta:") + std::string(table) + ":";
	const auto scan = db_.scanPrefix(prefix, [&](std::string_view key, std::string_view value) {
		std::string_view rest = key.substr(prefix.size());
		if (rest.empty() || value != "geo") {
			validation_error = "malformed geo-index metadata for " + std::string(rest);
			return false;
		}
		const auto state = db_.get(makeSecondaryIndexStateKey(
			"geo", table, rest));
		if (!state) {
			validation_error = "failed to read geo-index state for " +
				std::string(rest) + ": " + state.error().message();
			return false;
		}
		if (!state.value() || std::string_view(
			reinterpret_cast<const char*>(state.value()->data()), state.value()->size()) != "active") {
			validation_error = "missing or inactive geo-index state for " +
				std::string(rest);
			return false;
		}
		cols.insert(std::string(rest));
		return true;
	});
	if (!scan) {
		return tl::unexpected(scan.error());
	}
	if (!validation_error.empty()) {
		return Err<std::unordered_set<std::string>>(
			errors::ErrorCode::ERR_STORAGE_CORRUPTION, validation_error);
	}
	return Ok(std::move(cols));
}

Result<std::unordered_set<std::string>>
SecondaryIndexManager::loadTTLIndexedColumns_(std::string_view table) const {
	std::unordered_set<std::string> cols;
	std::string validation_error;
	const std::string prefix = std::string("ttlidxmeta:") + std::string(table) + ":";
	const auto scan = db_.scanPrefix(prefix, [&](std::string_view key, std::string_view value) {
		std::string_view rest = key.substr(prefix.size());
		size_t consumed = 0;
		int64_t ttl = 0;
		try {
			ttl = std::stoll(std::string(value), &consumed);
		} catch (...) {
			validation_error = "malformed TTL-index metadata for " + std::string(rest);
			return false;
		}
		if (rest.empty() || consumed != value.size() || ttl <= 0) {
			validation_error = "malformed TTL-index metadata for " + std::string(rest);
			return false;
		}
		const auto state = db_.get(makeSecondaryIndexStateKey(
			"ttl", table, rest));
		if (!state) {
			validation_error = "failed to read TTL-index state for " +
				std::string(rest) + ": " + state.error().message();
			return false;
		}
		if (!state.value() || std::string_view(
			reinterpret_cast<const char*>(state.value()->data()), state.value()->size()) != "active") {
			validation_error = "missing or inactive TTL-index state for " +
				std::string(rest);
			return false;
		}
		cols.insert(std::string(rest));
		return true;
	});
	if (!scan) {
		return tl::unexpected(scan.error());
	}
	if (!validation_error.empty()) {
		return Err<std::unordered_set<std::string>>(
			errors::ErrorCode::ERR_STORAGE_CORRUPTION, validation_error);
	}
	return Ok(std::move(cols));
}

Result<std::unordered_set<std::string>>
SecondaryIndexManager::loadFulltextIndexedColumns_(std::string_view table) const {
	std::unordered_set<std::string> cols;
	std::string validation_error;
	const std::string prefix = std::string("ftidxmeta:") + std::string(table) + ":";
	const auto scan = db_.scanPrefix(prefix, [&](std::string_view key, std::string_view value) {
		std::string_view rest = key.substr(prefix.size());
		try {
			const auto json = nlohmann::json::parse(value);
			if (!json.is_object() ||
				!json.contains("type") || !json["type"].is_string() ||
				json["type"] != "fulltext" ||
				!json.contains("stemming_enabled") || !json["stemming_enabled"].is_boolean() ||
				!json.contains("language") || !json["language"].is_string() ||
				!json.contains("stopwords_enabled") || !json["stopwords_enabled"].is_boolean() ||
				!json.contains("stopwords") || !json["stopwords"].is_array() ||
				!json.contains("normalize_umlauts") || !json["normalize_umlauts"].is_boolean()) {
				throw std::runtime_error("invalid fulltext schema");
			}
			for (const auto& stopword : json["stopwords"]) {
				if (!stopword.is_string()) throw std::runtime_error("invalid stopword");
			}
		} catch (...) {
			validation_error = "malformed fulltext-index metadata for " + std::string(rest);
			return false;
		}
		const auto state = db_.get(makeSecondaryIndexStateKey(
			"fulltext", table, rest));
		if (!state) {
			validation_error = "failed to read fulltext-index state for " +
				std::string(rest) + ": " + state.error().message();
			return false;
		}
		if (!state.value() || std::string_view(
			reinterpret_cast<const char*>(state.value()->data()), state.value()->size()) != "active") {
			validation_error = "missing or inactive fulltext-index state for " +
				std::string(rest);
			return false;
		}
		cols.insert(std::string(rest));
		return true;
	});
	if (!scan) {
		return tl::unexpected(scan.error());
	}
	if (!validation_error.empty()) {
		return Err<std::unordered_set<std::string>>(
			errors::ErrorCode::ERR_STORAGE_CORRUPTION, validation_error);
	}
	return Ok(std::move(cols));
}

Result<std::unordered_map<std::string, std::string>>
SecondaryIndexManager::loadPartialIndexedColumns_(std::string_view table) const {
	std::unordered_map<std::string, std::string> result; // column -> predicate
	std::string validation_error;
	const std::string prefix = std::string("pidxmeta:") + std::string(table) + ":";
	const auto scan = db_.scanPrefix(prefix, [&](std::string_view key, std::string_view value) {
		std::string col(key.substr(prefix.size()));
		std::string metaVal(value.begin(), value.end());
		const auto pipePos = metaVal.find('|');
		const bool unique = pipePos != std::string::npos;
		std::string predicate = unique ? metaVal.substr(0, pipePos) : metaVal;
		if (col.empty() || predicate.empty() ||
			(unique && metaVal.substr(pipePos) != "|unique")) {
			validation_error = "malformed partial-index metadata for " + col;
			return false;
		}
		const auto state = db_.get(makeSecondaryIndexStateKey(
			"partial", table, col));
		if (!state) {
			validation_error = "failed to read partial-index state for " +
				col + ": " + state.error().message();
			return false;
		}
		if (!state.value() || std::string_view(
			reinterpret_cast<const char*>(state.value()->data()), state.value()->size()) != "active") {
			validation_error = "missing or inactive partial-index state for " + col;
			return false;
		}
		result[col] = predicate;
		return true;
	});
	if (!scan) {
		return tl::unexpected(scan.error());
	}
	if (!validation_error.empty()) {
		return Err<std::unordered_map<std::string, std::string>>(
			errors::ErrorCode::ERR_STORAGE_CORRUPTION, validation_error);
	}
	return Ok(std::move(result));
}

Result<SecondaryIndexMetadataCache::IndexMetadata>
SecondaryIndexManager::loadValidatedMetadata_(std::string_view table) const {
	SecondaryIndexMetadataCache::IndexMetadata metadata;

	auto regular = loadIndexedColumns_(table);
	if (!regular) return tl::unexpected(regular.error());
	metadata.regular_indexes_set = std::move(regular.value());
	metadata.regular_indexes.assign(metadata.regular_indexes_set.begin(),
								   metadata.regular_indexes_set.end());

	auto range = loadRangeIndexedColumns_(table);
	if (!range) return tl::unexpected(range.error());
	metadata.range_indexes_set = std::move(range.value());
	metadata.range_indexes.assign(metadata.range_indexes_set.begin(),
								 metadata.range_indexes_set.end());

	auto sparse = loadSparseIndexedColumns_(table);
	if (!sparse) return tl::unexpected(sparse.error());
	metadata.sparse_indexes.assign(sparse.value().begin(), sparse.value().end());

	auto geo = loadGeoIndexedColumns_(table);
	if (!geo) return tl::unexpected(geo.error());
	metadata.geo_indexes.assign(geo.value().begin(), geo.value().end());

	auto ttl = loadTTLIndexedColumns_(table);
	if (!ttl) return tl::unexpected(ttl.error());
	metadata.ttl_indexes.assign(ttl.value().begin(), ttl.value().end());

	auto fulltext = loadFulltextIndexedColumns_(table);
	if (!fulltext) return tl::unexpected(fulltext.error());
	metadata.fulltext_indexes.assign(fulltext.value().begin(),
									fulltext.value().end());

	auto partial = loadPartialIndexedColumns_(table);
	if (!partial) return tl::unexpected(partial.error());
	for (const auto& [column, predicate] : partial.value()) {
		metadata.partial_indexes.emplace_back(column);
		metadata.partial_predicates.emplace(column, predicate);
	}

	const auto validateStateSet = [&](std::string_view statePrefix,
									  const auto& columns)
		-> Result<std::monostate> {
		std::string error;
		const std::string prefix = std::string(statePrefix) + ":" +
			std::string(table) + ":";
		const auto scan = db_.scanPrefix(
			prefix, [&](std::string_view key, std::string_view value) {
				const std::string column(key.substr(prefix.size()));
				if (value != "active" || !columns.contains(column)) {
					error = "state without matching valid metadata at " +
						std::string(key);
					return false;
				}
				return true;
			});
		if (!scan) return tl::unexpected(scan.error());
		if (!error.empty()) {
			return Err<std::monostate>(
				errors::ErrorCode::ERR_STORAGE_CORRUPTION, error);
		}
		return Ok(std::monostate{});
	};
	for (const auto state_check : {
		validateStateSet("idxstate:regular", metadata.regular_indexes_set),
		validateStateSet("idxstate:sparse",
			[&metadata]() {
				return std::unordered_set<std::string>(
					metadata.sparse_indexes.begin(), metadata.sparse_indexes.end());
			}()),
		validateStateSet("idxstate:geo",
			std::unordered_set<std::string>(
				metadata.geo_indexes.begin(), metadata.geo_indexes.end())),
		validateStateSet("idxstate:ttl",
			std::unordered_set<std::string>(
				metadata.ttl_indexes.begin(), metadata.ttl_indexes.end())),
		validateStateSet("idxstate:fulltext",
			std::unordered_set<std::string>(
				metadata.fulltext_indexes.begin(), metadata.fulltext_indexes.end())),
		validateStateSet("idxstate:partial",
			std::unordered_set<std::string>(
				metadata.partial_indexes.begin(), metadata.partial_indexes.end()))}) {
		if (!state_check) {
			return tl::unexpected(state_check.error());
		}
	}
	const auto rangeState = validateStateSet(
		"ridxstate", metadata.range_indexes_set);
	if (!rangeState) return tl::unexpected(rangeState.error());

	try {
		for (const auto& column : metadata.regular_indexes) {
			const auto raw = checkedSecondaryRead(db_,
				makeIndexMetaKey(table, column));
			if (!raw || (*raw != std::vector<uint8_t>({'r','e','g','u','l','a','r'}) &&
						*raw != std::vector<uint8_t>({'u','n','i','q','u','e'}) &&
						!raw->empty())) {
				return Err<SecondaryIndexMetadataCache::IndexMetadata>(
					errors::ErrorCode::ERR_STORAGE_CORRUPTION,
					"missing or malformed regular-index metadata for " +
						std::string(column));
			}
			const bool unique =
				*raw == std::vector<uint8_t>({'u','n','i','q','u','e'});
			metadata.regular_unique[column] = unique;
			if (column.find('+') != std::string::npos) {
				metadata.composite_unique[column] = unique;
			}
		}
		for (const auto& column : metadata.sparse_indexes) {
			const auto raw = checkedSecondaryRead(db_,
				makeSparseIndexMetaKey(table, column));
			if (!raw || (*raw != std::vector<uint8_t>({'r','e','g','u','l','a','r'}) &&
						*raw != std::vector<uint8_t>({'u','n','i','q','u','e'}) &&
						!raw->empty())) {
				return Err<SecondaryIndexMetadataCache::IndexMetadata>(
					errors::ErrorCode::ERR_STORAGE_CORRUPTION,
					"missing or malformed sparse-index metadata for " +
						std::string(column));
			}
			metadata.sparse_unique[column] =
				*raw == std::vector<uint8_t>({'u','n','i','q','u','e'});
		}
		for (const auto& column : metadata.ttl_indexes) {
			metadata.ttl_seconds[column] = getTTLSeconds_(table, column);
			const auto now =
				std::chrono::duration_cast<std::chrono::seconds>(
					std::chrono::system_clock::now().time_since_epoch()).count();
			if (!checkedExpiry(now, metadata.ttl_seconds[column])) {
				return Err<SecondaryIndexMetadataCache::IndexMetadata>(
					errors::ErrorCode::ERR_STORAGE_CORRUPTION,
					"TTL expiry overflow for " + std::string(column));
			}
		}
		for (const auto& column : metadata.fulltext_indexes) {
			const auto config = getFulltextConfig(table, column);
			if (!config) {
				return Err<SecondaryIndexMetadataCache::IndexMetadata>(
					errors::ErrorCode::ERR_STORAGE_CORRUPTION,
					"missing or malformed fulltext-index metadata for " +
						std::string(column));
			}
			metadata.fulltext_configs[column] = {
				config->stemming_enabled, config->language,
				config->stopwords_enabled, config->stopwords,
				config->normalize_umlauts};
		}
		for (const auto& column : metadata.partial_indexes) {
			const auto raw = checkedSecondaryRead(
				db_, makePartialIndexMetaKey(table, column));
			const std::string marker(raw ? std::string(raw->begin(), raw->end()) : "");
			const auto delimiter = marker.find('|');
			const bool unique = delimiter != std::string::npos;
			if (!raw || marker.empty() ||
				(unique && marker.substr(delimiter) != "|unique")) {
				return Err<SecondaryIndexMetadataCache::IndexMetadata>(
					errors::ErrorCode::ERR_STORAGE_CORRUPTION,
					"missing or malformed partial-index metadata for " +
						std::string(column));
			}
			metadata.partial_unique[column] = unique;
		}
	} catch (const std::exception& error) {
		return Err<SecondaryIndexMetadataCache::IndexMetadata>(
			errors::ErrorCode::ERR_STORAGE_CORRUPTION,
			"failed to validate index metadata: " + std::string(error.what()));
	}

	metadata.strictly_validated = true;
	return metadata;
}

Result<SecondaryIndexMetadataCache::IndexMetadata>
SecondaryIndexManager::validatedMetadata_(std::string_view table) const {
	const auto metadata_table = secondaryMetadataTable(table);
	table = metadata_table;
	auto& cache = db_.secondaryIndexMetadataCache();
	auto [cached, generation] = cache.getWithGeneration(table);
	const auto exactKeys = [](const auto& vector, const auto& set) {
		return vector.size() == set.size() &&
			std::all_of(vector.begin(), vector.end(),
				[&set](const auto& value) { return set.contains(value); });
	};
	const auto exactMapKeys = [](const auto& vector, const auto& map) {
		return vector.size() == map.size() &&
			std::all_of(vector.begin(), vector.end(),
				[&map](const auto& value) { return map.contains(value); });
	};
	if (cached) {
		const auto compositeCount = std::count_if(
			cached->regular_indexes.begin(), cached->regular_indexes.end(),
			[](const auto& value) {
				return value.find('+') != std::string::npos;
			});
		if (!cached->strictly_validated ||
			!exactKeys(cached->regular_indexes, cached->regular_indexes_set) ||
			!exactKeys(cached->range_indexes, cached->range_indexes_set) ||
			!exactMapKeys(cached->regular_indexes, cached->regular_unique) ||
			!exactMapKeys(cached->sparse_indexes, cached->sparse_unique) ||
			!exactMapKeys(cached->ttl_indexes, cached->ttl_seconds) ||
			!exactMapKeys(cached->fulltext_indexes, cached->fulltext_configs) ||
			!exactMapKeys(cached->partial_indexes, cached->partial_predicates) ||
			!exactMapKeys(cached->partial_indexes, cached->partial_unique) ||
			cached->composite_unique.size() !=
				static_cast<size_t>(compositeCount) ||
			!std::all_of(cached->regular_indexes.begin(),
				cached->regular_indexes.end(), [&cached](const auto& value) {
					return value.find('+') == std::string::npos ||
						cached->composite_unique.contains(value);
				}) ||
			!std::all_of(cached->ttl_seconds.begin(), cached->ttl_seconds.end(),
					[](const auto& entry) {
						const auto now =
							std::chrono::duration_cast<std::chrono::seconds>(
								std::chrono::system_clock::now().time_since_epoch()).count();
						return checkedExpiry(now, entry.second).has_value();
					})) {
			return Err<SecondaryIndexMetadataCache::IndexMetadata>(
				errors::ErrorCode::ERR_STORAGE_CORRUPTION,
				"malformed cached secondary-index metadata");
		}
		return *cached;
	}

	auto loaded = loadValidatedMetadata_(table);
	if (!loaded) return loaded;
	(void)cache.setIfGeneration(table, loaded.value(), generation);
	return loaded;
}

int64_t SecondaryIndexManager::getTTLSeconds_(std::string_view table, std::string_view column) const {
	std::string metaKey = makeTTLIndexMetaKey(table, column);
	auto val = checkedSecondaryRead(db_, metaKey);
	if (!val) {
	  throw StorageReadException(Error(
		  errors::ErrorCode::ERR_STORAGE_CORRUPTION,
		  "missing TTL-index metadata for " + std::string(table) + "." + std::string(column)));
	}
	std::string ttlStr(val->begin(), val->end());
	size_t consumed = 0;
	try {
		const auto ttl = std::stoll(ttlStr, &consumed);
		if (consumed != ttlStr.size() || ttl <= 0) {
			throw std::invalid_argument("invalid TTL");
		}
		return ttl;
	} catch (...) {
		throw StorageReadException(Error(
			errors::ErrorCode::ERR_STORAGE_CORRUPTION,
			"malformed TTL-index metadata for " + std::string(table) + "." + std::string(column)));
	}
}

bool SecondaryIndexManager::isUniqueIndex_(std::string_view table, std::string_view column) const {
	std::string metaKey = makeIndexMetaKey(table, column);
	auto val = checkedSecondaryRead(db_, metaKey);
	if (!val) {
		throw StorageReadException(Error(
			errors::ErrorCode::ERR_STORAGE_CORRUPTION,
			"missing regular-index metadata"));
	}
	std::string metaValue(val->begin(), val->end());
	if (metaValue != "unique" && metaValue != "regular" && !metaValue.empty()) {
		throw StorageReadException(Error(
			errors::ErrorCode::ERR_STORAGE_CORRUPTION,
			"malformed regular-index metadata"));
	}
	return metaValue == "unique";
}

bool SecondaryIndexManager::isUniqueCompositeIndex_(std::string_view table, const std::vector<std::string>& columns) const {
	std::string metaKey = makeCompositeIndexMetaKey(table, columns);
	auto val = checkedSecondaryRead(db_, metaKey);
	if (!val) {
		throw StorageReadException(Error(
			errors::ErrorCode::ERR_STORAGE_CORRUPTION,
			"missing composite-index metadata"));
	}
	std::string metaValue(val->begin(), val->end());
	if (metaValue != "unique" && metaValue != "regular" && !metaValue.empty()) {
		throw StorageReadException(Error(
			errors::ErrorCode::ERR_STORAGE_CORRUPTION,
			"malformed composite-index metadata"));
	}
	return metaValue == "unique";
}

bool SecondaryIndexManager::isSparseIndexUnique_(std::string_view table, std::string_view column) const {
	std::string metaKey = makeSparseIndexMetaKey(table, column);
	auto val = checkedSecondaryRead(db_, metaKey);
	if (!val) {
		throw StorageReadException(Error(
			errors::ErrorCode::ERR_STORAGE_CORRUPTION,
			"missing sparse-index metadata"));
	}
	std::string metaValue(val->begin(), val->end());
	if (metaValue != "unique" && metaValue != "regular" && !metaValue.empty()) {
		throw StorageReadException(Error(
			errors::ErrorCode::ERR_STORAGE_CORRUPTION,
			"malformed sparse-index metadata"));
	}
	return metaValue == "unique";
}

bool SecondaryIndexManager::isPartialIndexUnique_(std::string_view table, std::string_view column) const {
	std::string metaKey = makePartialIndexMetaKey(table, column);
	auto val = checkedSecondaryRead(db_, metaKey);
	if (!val) {
		throw StorageReadException(Error(
			errors::ErrorCode::ERR_STORAGE_CORRUPTION,
			"missing partial-index metadata"));
	}
	std::string metaValue(val->begin(), val->end());
	const auto delimiter = metaValue.find('|');
	if (metaValue.empty() ||
		(delimiter != std::string::npos &&
		 metaValue.substr(delimiter) != "|unique")) {
		throw StorageReadException(Error(
			errors::ErrorCode::ERR_STORAGE_CORRUPTION,
			"malformed partial-index metadata"));
	}
	return delimiter != std::string::npos;
}

// ────────────────────────────────────────────────────────────────────────────
// Partial Index: Predicate Evaluator
// ────────────────────────────────────────────────────────────────────────────

/**
 * @brief static
 * @param[in] entity Input parameter.
 * @param[in] predicate Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: find_first_not_of(), find_last_not_of(), substr(), trim(), empty(), reserve(), size(), std::toupper().
 */
bool SecondaryIndexManager::evaluatePartialPredicate_(const BaseEntity& entity, const std::string& predicate) {
	// Trim whitespace helper
	auto trim = [](std::string s) -> std::string {
		size_t start = s.find_first_not_of(" \t\r\n");
		if (start == std::string::npos) {
		  return "";
		}
		size_t end = s.find_last_not_of(" \t\r\n");
		return s.substr(start, end - start + 1);
	};

	std::string expr = trim(predicate);
	if (expr.empty()) return true; // empty predicate = always match

	// Build uppercase copy for keyword matching
	std::string upper = {};
	upper.reserve(expr.size());
	for (unsigned char c : expr) {
	  upper += static_cast<char>(std::toupper(c));
	}

	// IS NOT NULL check
	{
		auto pos = upper.rfind(" IS NOT NULL");
		if (pos != std::string::npos) {
			std::string field = trim(expr.substr(0, pos));
			auto val = entity.extractField(field);
			return val.has_value() && !isNullOrEmpty_(val);
		}
	}

	// IS NULL check
	{
		auto pos = upper.rfind(" IS NULL");
		if (pos != std::string::npos) {
			std::string field = trim(expr.substr(0, pos));
			auto val = entity.extractField(field);
			return !val.has_value() || isNullOrEmpty_(val);
		}
	}

	// Comparison operators - try longest first to avoid partial match (>= before >)
	static const std::pair<std::string, int> ops[] = {
		{">=", 5}, {"<=", 3}, {"!=", 1}, {"=", 0}, {">", 4}, {"<", 2}
	};

	for (const auto& [op, kind] : ops) {
		auto pos = expr.find(op);
		if (pos == std::string::npos) {
		  continue;
		}

		// Ensure '=' match is not part of '>=' or '<=' or '!=' already handled above
		if (op == "=" && pos > 0) {
			char prev = expr[static_cast<int>(pos - 1)];
			if (prev == '>' || prev == '<' || prev == '!') {
			  continue;
			}
		}

		std::string field = trim(expr.substr(0, pos));
		std::string rhs   = trim(expr.substr(pos + op.size() ));

		if (field.empty()) {
		  continue;
		}

		// Strip surrounding quotes from string literals
		if (rhs.size() >= 2 &&
		    ((rhs.front() == '\'' && rhs.back() == '\'') ||
		     (rhs.front() == '"'  && rhs.back() == '"'))) {
			rhs = rhs.substr(1, rhs.size() - 2);
		}

		auto fieldVal = entity.extractField(field);
		if (!fieldVal) return false; // field missing → not in index
		const std::string fv = scalarIndexText(*fieldVal);

		// Try numeric comparison
		bool numericOk = false;
		double fvNum = 0.0, rhsNum = 0.0;
		try {
			fvNum   = std::stod(fv);
			rhsNum  = std::stod(rhs);
			numericOk = true;
		} catch (...) {}

		switch (kind) {
			case 0: return numericOk ? (fvNum == rhsNum) : (fv == rhs);
			case 1: return numericOk ? (fvNum != rhsNum) : (fv != rhs);
			case 2: return numericOk ? (fvNum <  rhsNum) : (fv <  rhs);
			case 3: return numericOk ? (fvNum <= rhsNum) : (fv <= rhs);
			case 4: return numericOk ? (fvNum >  rhsNum) : (fv >  rhs);
			case 5: return numericOk ? (fvNum >= rhsNum) : (fv >= rhs);
			default: return false;
		}
	}

	// Unparseable predicate - conservative: exclude from index
	THEMIS_WARN("evaluatePartialPredicate_: Prädikat nicht parsierbar: '{}'", predicate);
	return false;
}

/**
 * @brief ──────────────────────────────────────────────────────────────────────────── Partial Index: Lifecycle ────────────────────────────────────────────────────────────────────────────
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @param[in] predicate Input parameter.
 * @param[in] unique Input parameter.
 * @return Return value.
 * @details Calls: empty(), Status::Error(), std::string(), find(), metaValue(), makePartialIndexMetaKey(), marker(), begin().
 */

SecondaryIndexManager::Status SecondaryIndexManager::createPartialIndex(
		std::string_view table, std::string_view column,
		std::string_view predicate, bool unique) {
	if (table.empty() || column.empty())
		return Status::Error("createPartialIndex: table/column darf nicht leer sein");
	if (std::string(table).find(':') != std::string::npos ||
	    std::string(column).find(':') != std::string::npos)
		return Status::Error("createPartialIndex: ':' ist in table/column nicht erlaubt");
	if (predicate.empty())
		return Status::Error("createPartialIndex: predicate darf nicht leer sein");

	// Store as "predicate" or "predicate|unique"
	std::string metaValue(predicate);
	if (unique) {
	  metaValue += "|unique";
	}
	std::string metaKey = makePartialIndexMetaKey(table, column);
	std::vector<uint8_t> marker(metaValue.begin(), metaValue.end());
	auto batch = db_.createWriteBatch();
	if (!batch) {
		return Status::Error("createPartialIndex: Write-Batch konnte nicht erzeugt werden");
	}
	if (!batch->acquireSecondaryIndexWriteLock()) {
		return Status::InProgress(
			"createPartialIndex: another secondary-index create, rebuild or writer is in progress");
	}
	const auto definition = checkSecondaryIndexDefinition(
		db_, "createPartialIndex", table, "partial",
		{std::string(column)}, marker);
	if (!definition.status.ok) {
		return definition.status;
	}
	if (definition.exact) {
		batch->releaseSecondaryIndexWriteLock();
		return Status::OK();
	}
	bool hasEntities = false;
	auto probe = db_.scanPrefix(
		KeySchema::makeRelationalKey(table, ""),
		[&hasEntities](std::string_view, std::string_view) {
			hasEntities = true;
			return false;
		});
	if (!probe) return Status::Error("createPartialIndex: Entity-Scan fehlgeschlagen: " +
									  probe.error().context());
	if (hasEntities) return Status::Error(
		"createPartialIndex: Vorhandene Entities erfordern einen vollständigen Rebuild");
	auto oldIndexScan = db_.scanPrefix(
		"pidx:" + std::string(table) + ":" + std::string(column) + ":",
		[&batch](std::string_view key, std::string_view) {
			batch->del(key);
			return true;
		});
	if (!oldIndexScan) return Status::Error(
		"createPartialIndex: Bestehender Index-Scan fehlgeschlagen: " +
		oldIndexScan.error().context());
	batch->put(metaKey, marker);
	batch->put(makeSecondaryIndexStateKey("partial", table, column), toBytes("active"));
	if (!batch->commitSecondaryIndexPublication())
		return Status::Error("createPartialIndex: Schreiben des Metaschlüssels fehlgeschlagen: " + metaKey);

	db_.secondaryIndexMetadataCache().invalidate(table);
	batch->releaseSecondaryIndexWriteLock();
	THEMIS_INFO("Partial Index erstellt: {}.{} predicate='{}' (unique={})", table, column, predicate, unique);
	return Status::OK();
}

/**
 * @brief Drop Partial Index.
 * @param[in] table Input parameter.
 * @param[in] column Input parameter.
 * @return Return value.
 * @details Calls: empty(), Status::Error(), makePartialIndexMetaKey(), del(), db_.secondaryIndexMetadataCache(), invalidate(), THEMIS_INFO(), Status::OK().
 */
SecondaryIndexManager::Status SecondaryIndexManager::dropPartialIndex(
		std::string_view table, std::string_view column) {
	if (table.empty() || column.empty())
		return Status::Error("dropPartialIndex: table/column darf nicht leer sein");
	std::string metaKey = makePartialIndexMetaKey(table, column);
	auto batch = db_.createWriteBatch();
	if (!batch) {
		return Status::Error("dropPartialIndex: Write-Batch konnte nicht erzeugt werden");
	}
	const std::string entryPrefix =
		"pidx:" + std::string(table) + ":" + std::string(column) + ":";
	const std::string shadowPrefix = "__rb__:" + entryPrefix;
	auto cleanup = stageSecondaryIndexDropPrefixDeletes(
		"dropPartialIndex", db_, *batch, {entryPrefix, shadowPrefix});
	if (!cleanup.ok) {
		batch->rollback();
		return cleanup;
	}
	cleanup = stageSecondaryIndexDropKeyDeletes(
		"dropPartialIndex", *batch,
		{metaKey, makeSecondaryIndexStateKey("partial", table, column)});
	if (!cleanup.ok) {
		batch->rollback();
		return cleanup;
	}
	if (!batch->commit())
		return Status::Error(
			"dropPartialIndex: atomic cleanup commit failed for " +
			std::string(table) + "." + std::string(column));

	db_.secondaryIndexMetadataCache().invalidate(table);
	THEMIS_INFO("Partial Index gelöscht: {}.{}", table, column);
	return Status::OK();
}

bool SecondaryIndexManager::hasPartialIndex(std::string_view table, std::string_view column) const {
	return checkedSecondaryRead(
			   db_, makePartialIndexMetaKey(table, column)).has_value() &&
		   hasActiveSecondaryIndexState(db_, "partial", table, column);
}

std::optional<std::string> SecondaryIndexManager::getPartialIndexPredicate(
		std::string_view table, std::string_view column) const {
	auto val = checkedSecondaryRead(
		db_, makePartialIndexMetaKey(table, column));
	if (!val) {
	  return std::nullopt;
	}
	std::string metaVal(val->begin(), val->end());
	// Strip "|unique" suffix
	auto pipePos = metaVal.find('|');
	if (pipePos != std::string::npos) {
	  metaVal.resize(pipePos);
	}
	return metaVal;
}

std::pair<SecondaryIndexManager::Status, std::vector<std::string>>
SecondaryIndexManager::scanKeysEqualPartial(std::string_view table,
                                             std::string_view column,
                                             std::string_view value) const {
	try {
		if (!hasPartialIndex(table, column))
			return {Status::Error("scanKeysEqualPartial: kein partieller Index für " +
			                      std::string(table) + "." + std::string(column)), std::vector<std::string>()};
	} catch (const StorageReadException& error) {
		return {secondaryStorageReadFailure("scanKeysEqualPartial", error), {}};
	}

	const std::string prefix = makePartialIndexPrefix(
		table, column, canonicalScalarIndexLookupValue(value));
	std::vector<std::string> pks;
	bool malformed = false;
	auto scan = db_.scanPrefix(prefix, [&pks, &prefix, &malformed](std::string_view key,
											 [[maybe_unused]] std::string_view val) {
		const auto pk = decodeIndexPrimaryKeySuffix(prefix, key);
		if (!pk) {
			malformed = true;
			return false;
		}
		pks.emplace_back(*pk);
		return true;
	});
	if (!scan) {
		return {Status::StorageError(
			"scanKeysEqualPartial: index scan failed", scan.error()), {}};
	}
	if (malformed) {
		return {Status::StorageError(
			"scanKeysEqualPartial: matching index key is malformed",
			Error(
				errors::ErrorCode::ERR_STORAGE_CORRUPTION,
				"matching key is missing its primary-key suffix")), {}};
	}
	return {Status::OK(), std::move(pks)};
}

/**
 * @brief Put.
 * @param[in] table Input parameter.
 * @param[in] entity Input parameter.
 * @return Return value.
 * @details Calls: empty(), Status::Error(), getPrimaryKey(), isOpen(), createWriteBatch(), rollback(), commit(), Status::OK().
 */
SecondaryIndexManager::Status SecondaryIndexManager::put(std::string_view table, const BaseEntity& entity) {
	if (table.empty()) {
	  return Status::Error("put: table darf nicht leer sein");
	}
	const std::string& pk = entity.getPrimaryKey();
	if (pk.empty()) {
	  return Status::Error("put: Entity hat keinen Primary Key");
	}
	if (!db_.isOpen()) {
	  return Status::Error("put: Datenbank ist nicht geöffnet");
	}

	// Atomare Batch-Operation (old-entity read is done inside put(batch) for index cleanup)
	auto batch = db_.createWriteBatch();
	if (!batch) {
	  return Status::Error("put: Konnte WriteBatch nicht erstellen");
	}
	auto st = put(table, entity, *batch);
	if (!st.ok) { batch->rollback(); return st; }
	if (!batch->commit()) {
	  return Status::Error("put: Commit des Batches fehlgeschlagen (atomare Aktualisierung)");
	}
	return Status::OK();
}

/**
 * @brief Erase.
 * @param[in] table Input parameter.
 * @param[in] pk Input parameter.
 * @return Return value.
 * @details Calls: empty(), Status::Error(), isOpen(), createWriteBatch(), rollback(), commit(), Status::OK().
 */
SecondaryIndexManager::Status SecondaryIndexManager::erase(std::string_view table, std::string_view pk) {
	if (table.empty()) {
	  return Status::Error("erase: table darf nicht leer sein");
	}
	if (pk.empty()) {
	  return Status::Error("erase: pk darf nicht leer sein");
	}
	if (!db_.isOpen()) {
	  return Status::Error("erase: Datenbank ist nicht geöffnet");
	}

	// old-entity read is done inside erase(batch) for index cleanup
	auto batch = db_.createWriteBatch();
	if (!batch) {
	  return Status::Error("erase: Konnte WriteBatch nicht erstellen");
	}
	auto st = erase(table, pk, *batch);
	if (!st.ok) { batch->rollback(); return st; }
	if (!batch->commit()) {
	  return Status::Error("erase: Commit des Batches fehlgeschlagen (atomare Löschung)");
	}
	return Status::OK();
}

/**
 * @brief Put.
 * @param[in] table Input parameter.
 * @param[in] entity Input parameter.
 * @param[in,out] batch Input/output parameter.
 * @return Return value.
 * @details Calls: empty(), Status::Error(), getPrimaryKey(), isOpen(), KeySchema::makeRelationalKey(), get(), BaseEntity::deserialize(), THEMIS_WARN().
 */
SecondaryIndexManager::Status SecondaryIndexManager::put(std::string_view table, const BaseEntity& entity, RocksDBWrapper::WriteBatchWrapper& batch) {
	if (batch.db_ != &db_) {
	  batch.rejectSecondaryIndexWrite();
	  return Status::Error("put(batch): batch belongs to a different database");
	}
	if (table.empty()) {
	  batch.rejectSecondaryIndexWrite();
	  return Status::Error("put(tx): table darf nicht leer sein");
	}
	const std::string& pk = entity.getPrimaryKey();
	if (pk.empty()) {
	  batch.rejectSecondaryIndexWrite();
	  return Status::Error("put(tx): Entity hat keinen Primary Key");
	}
	if (!db_.isOpen()) {
	  batch.rejectSecondaryIndexWrite();
	  return Status::Error("put(tx): Datenbank ist nicht geöffnet");
	}
	if (!batch.acquireSecondaryIndexWriteLock()) {
	  batch.rejectSecondaryIndexWrite();
	  return Status::Error(
	      "put(tx): secondary-index writer gate is unavailable");
	}
	const auto metadata = validatedMetadata_(table);
	if (!metadata) {
		batch.rejectSecondaryIndexWrite();
		return Status::StorageError(
			"put(batch): invalid index metadata", metadata.error());
	}

	const std::string relKey =
		makeTransactionRelationalKey(table, pk);
	std::optional<std::vector<uint8_t>> oldBlob;
	try {
		const auto staged_rel = batch.staged_values_.find(relKey);
		if (staged_rel != batch.staged_values_.end()) {
			oldBlob = staged_rel->second;
		} else {
			oldBlob = checkedSecondaryRead(db_, relKey);
		}
	} catch (const StorageReadException& error) {
		batch.rejectSecondaryIndexWrite();
		return secondaryStorageReadFailure(
			"put(batch): existing entity read", error);
	} catch (const std::exception& error) {
		batch.rejectSecondaryIndexWrite();
		return Status::Error("put(batch): failed to read existing entity: " +
		                     std::string(error.what()));
	}
	std::unique_ptr<BaseEntity> oldEntity = {};

	if (oldBlob) {
		try { oldEntity = std::make_unique<BaseEntity>(BaseEntity::deserialize(pk, *oldBlob)); }
		catch (const std::exception& error) {
			batch.rejectSecondaryIndexWrite();
			return Status::Error("put(batch): existing entity is corrupt: " +
			                     std::string(error.what()));
		}
		if (!oldEntity->isParseSuccessful()) {
			batch.rejectSecondaryIndexWrite();
			return Status::Error("put(batch): existing entity is corrupt");
		}
	}

	// Serialize entity once and reuse for both entity write and geo hook
	std::vector<uint8_t> serialized_entity = entity.serialize();
	batch.put(relKey, serialized_entity);

	if (oldEntity) {
		auto st = updateIndexesForDelete_(table, pk, oldEntity.get(), batch);
		if (!st.ok) {
		  batch.rejectSecondaryIndexWrite();
		  return st;
		}
	}
	
	// Phase 2: Atomic geo index update if spatial index manager is available
	if (spatial_index_mgr_) {
		// In modular builds, geo hooks can live in the geo module.
		// Keep entity writes/index updates functional even when hooks are unavailable.
		THEMIS_DEBUG("Spatial manager set for {}:{}, geo hooks deferred in this module", table, pk);
	}
	
	auto status = updateIndexesForPut_(table, pk, entity, batch);
	if (!status.ok) {
		batch.rejectSecondaryIndexWrite();
	}
	return status;
}

/**
 * @brief Erase.
 * @param[in] table Input parameter.
 * @param[in] pk Input parameter.
 * @param[in,out] batch Input/output parameter.
 * @return Return value.
 * @details Calls: empty(), Status::Error(), isOpen(), KeySchema::makeRelationalKey(), get(), BaseEntity::deserialize(), std::string(), THEMIS_WARN().
 */
SecondaryIndexManager::Status SecondaryIndexManager::erase(std::string_view table, std::string_view pk, RocksDBWrapper::WriteBatchWrapper& batch) {
	if (batch.db_ != &db_) {
	  batch.rejectSecondaryIndexWrite();
	  return Status::Error("erase(batch): batch belongs to a different database");
	}
	if (table.empty()) {
	  batch.rejectSecondaryIndexWrite();
	  return Status::Error("erase(tx): table darf nicht leer sein");
	}
	if (pk.empty()) {
	  batch.rejectSecondaryIndexWrite();
	  return Status::Error("erase(tx): pk darf nicht leer sein");
	}
	if (!db_.isOpen()) {
	  batch.rejectSecondaryIndexWrite();
	  return Status::Error("erase(tx): Datenbank ist nicht geöffnet");
	}
	if (!batch.acquireSecondaryIndexWriteLock()) {
	  batch.rejectSecondaryIndexWrite();
	  return Status::Error(
	      "erase(tx): secondary-index writer gate is unavailable");
	}
	const auto metadata = validatedMetadata_(table);
	if (!metadata) {
		batch.rejectSecondaryIndexWrite();
		return Status::StorageError(
			"erase(batch): invalid index metadata", metadata.error());
	}

	const std::string relKey =
		makeTransactionRelationalKey(table, pk);
	std::optional<std::vector<uint8_t>> oldBlob;
	try {
		const auto staged_rel = batch.staged_values_.find(relKey);
		if (staged_rel != batch.staged_values_.end()) {
			oldBlob = staged_rel->second;
		} else {
			oldBlob = checkedSecondaryRead(db_, relKey);
		}
	} catch (const StorageReadException& error) {
		batch.rejectSecondaryIndexWrite();
		return secondaryStorageReadFailure(
			"erase(batch): existing entity read", error);
	} catch (const std::exception& error) {
		batch.rejectSecondaryIndexWrite();
		return Status::Error("erase(batch): failed to read existing entity: " +
		                     std::string(error.what()));
	}
	std::unique_ptr<BaseEntity> oldEntity = {};

	if (oldBlob) {
		try { oldEntity = std::make_unique<BaseEntity>(BaseEntity::deserialize(std::string(pk), *oldBlob)); }
		catch (const std::exception& error) {
			batch.rejectSecondaryIndexWrite();
			return Status::Error("erase(batch): existing entity is corrupt: " +
			                     std::string(error.what()));
		}
		if (!oldEntity->isParseSuccessful()) {
			batch.rejectSecondaryIndexWrite();
			return Status::Error("erase(batch): existing entity is corrupt");
		}
	}

	batch.del(relKey);
	auto status =
		updateIndexesForDelete_(table, pk, oldEntity.get(), batch);
	if (!status.ok) {
		batch.rejectSecondaryIndexWrite();
	}
	return status;
}

/**
 * @brief v1.
 * @param[in] table Input parameter.
 * @param[in] entities Input parameter.
 * @return Return value.
 * @details 3.4+: Batch Insert API - entities are committed in transaction chunks. Implements putBatch without additional internal calls.
 */
SecondaryIndexManager::Status SecondaryIndexManager::putBatch(std::string_view table, const std::vector<BaseEntity>& entities) {
	return putBatch(table, entities, transactional_put_batch_size_);
}

void SecondaryIndexManager::setTransactionalPutBatchSize([[maybe_unused]] size_t batch_size) {
	transactional_put_batch_size_ = std::max<size_t>(size_t{1}, batch_size);
}

/**
 * @brief Put Batch.
 * @param[in] table Input parameter.
 * @param[in] entities Input parameter.
 * @param[in] transaction_batch_size Input parameter.
 * @return Return value.
 * @details Calls: empty(), Status::Error(), Status::OK(), isOpen(), size(), std::min(), createWriteBatch(), getPrimaryKey().
 */
SecondaryIndexManager::Status SecondaryIndexManager::putBatch(std::string_view table, const std::vector<BaseEntity>& entities, size_t transaction_batch_size) {
	if (table.empty()) {
	  return Status::Error("putBatch: table darf nicht leer sein");
	}
	if (entities.empty()) return Status::OK(); // Nothing to do
	if (!db_.isOpen()) {
	  return Status::Error("putBatch: Datenbank ist nicht geöffnet");
	}
	if (transaction_batch_size == 0) {
	  return Status::Error("putBatch: transaction_batch_size darf nicht 0 sein");
	}

	for (size_t chunk_begin = 0; chunk_begin < entities.size(); chunk_begin += transaction_batch_size) {
		const size_t chunk_end = std::min(chunk_begin + transaction_batch_size, entities.size());
		auto batch = db_.createWriteBatch();
		if (!batch) {
		  return Status::Error("putBatch: Konnte WriteBatch nicht erstellen");
		}

		for (size_t i = chunk_begin; i < chunk_end; ++i) {
			const auto& entity = entities[i];
			auto st = put(table, entity, *batch);
			if (!st.ok) { batch->rollback(); return st; }
		}

		// Single commit for one transaction chunk
		if (!batch->commit()) {
			return Status::Error("putBatch: WriteBatch commit fehlgeschlagen");
		}
	}

	return Status::OK();
}

Result<bool> SecondaryIndexManager::hasVisibleUniqueConflict_(
	std::string_view prefix,
	std::string_view pk,
	RocksDBWrapper::WriteBatchWrapper& batch) const {
	bool conflict = false;
	bool malformed = false;
	const auto inspect = [&](std::string_view key) {
		const auto index_pk = decodeIndexPrimaryKeySuffix(prefix, key);
		if (!index_pk) {
			malformed = true;
			return false;
		}
		if (*index_pk != pk) {
			conflict = true;
			return false;
		}
		return true;
	};
	const auto scan = db_.scanPrefix(
		prefix, [&](std::string_view key, std::string_view) {
			const auto staged = batch.staged_values_.find(std::string(key));
			if (staged != batch.staged_values_.end()) {
				return !staged->second || inspect(key);
			}
			return inspect(key);
		});
	if (!scan) {
		return tl::unexpected(scan.error());
	}
	if (malformed) {
		return Err<bool>(errors::ErrorCode::ERR_STORAGE_CORRUPTION,
						 "unique-index key is missing its primary-key suffix");
	}
	for (const auto& [key, value] : batch.staged_values_) {
		if (!conflict && value && std::string_view(key).starts_with(prefix) &&
			!inspect(key)) {
			break;
		}
	}
	return conflict;
}

Result<bool> SecondaryIndexManager::hasVisibleUniqueConflict_(
	std::string_view prefix,
	std::string_view pk,
	RocksDBWrapper::TransactionWrapper& txn) const {
	bool conflict = false;
	bool malformed = false;
	const auto inspect = [&](std::string_view key) {
		const auto index_pk = decodeIndexPrimaryKeySuffix(prefix, key);
		if (!index_pk) {
			malformed = true;
			return false;
		}
		if (*index_pk != pk) {
			conflict = true;
			return false;
		}
		return true;
	};
	const auto scan = db_.scanPrefix(
		prefix, [&](std::string_view key, std::string_view) {
			const auto staged = txn.staged_values_.find(std::string(key));
			if (staged != txn.staged_values_.end()) {
				return !staged->second || inspect(key);
			}
			return inspect(key);
		});
	if (!scan) {
		return tl::unexpected(scan.error());
	}
	if (malformed) {
		return Err<bool>(errors::ErrorCode::ERR_STORAGE_CORRUPTION,
						 "unique-index key is missing its primary-key suffix");
	}
	for (const auto& [key, value] : txn.staged_values_) {
		if (!conflict && value && std::string_view(key).starts_with(prefix) &&
			!inspect(key)) {
			break;
		}
	}
	return conflict;
}

/**
 * @brief Update Indexes For Put.
 * @param[in] table Input parameter.
 * @param[in] pk Input parameter.
 * @param[in] newEntity Input parameter.
 * @param[in,out] batch Input/output parameter.
 * @return Return value.
 * @details Calls: db_.secondaryIndexMetadataCache(), get(), has_value(), loadIndexedColumns_(), loadRangeIndexedColumns_(), begin(), end(), isUniqueIndex_().
 */
SecondaryIndexManager::Status SecondaryIndexManager::updateIndexesForPut_(std::string_view table,
																		  std::string_view pk,
																		  const BaseEntity& newEntity,
																		  RocksDBWrapper::WriteBatchWrapper& batch) {
	// v1.3.4 OPTIMIZATION: Use metadata cache to avoid repeated DB scans
	auto& cache = db_.secondaryIndexMetadataCache();
	const auto metadataTable = secondaryMetadataTable(table);
	auto [cachedMetadata, cacheGeneration] =
		cache.getWithGeneration(metadataTable);
	if (!cachedMetadata || !cachedMetadata->strictly_validated) {
		auto validated = validatedMetadata_(table);
		if (!validated) {
			return Status::StorageError(
				"updateIndexesForPut_: invalid index metadata",
				validated.error());
		}
		cachedMetadata = std::move(validated.value());
	}
	const bool hasCachedMetadata = true;

	std::unordered_map<std::string, bool> regularUniqueCache;
	std::unordered_map<std::string, bool> sparseUniqueCache;
	std::unordered_map<std::string, bool> compositeUniqueCache;
	std::unordered_map<std::string, int64_t> ttlSecondsCache;
	std::unordered_map<std::string, SecondaryIndexMetadataCache::CachedFulltextConfig> fulltextConfigsCache;
	std::unordered_map<std::string, std::string> partialPredicatesCache;
	std::unordered_map<std::string, bool> partialUniqueCache;
	std::vector<std::string> sparseColsCache;
	std::vector<std::string> geoColsCache;
	std::vector<std::string> ttlColsCache;
	std::vector<std::string> fulltextColsCache;
	std::vector<std::string> partialColsOrderCache;
	
	// On cache hit use the precomputed sets directly; on miss load from DB and
	// populate the cache including the precomputed sets for future hits.
	const std::unordered_set<std::string>* indexedColsPtr = nullptr;
	const std::unordered_set<std::string>* rangeColsPtr   = nullptr;
	std::unordered_set<std::string> indexedColsMiss, rangeColsMiss;
	std::unordered_set<std::string> indexedColsCache, rangeColsCache;

	if (hasCachedMetadata) {
		const auto metadata = *cachedMetadata;
		indexedColsCache = metadata.regular_indexes_set;
		rangeColsCache = metadata.range_indexes_set;
		regularUniqueCache = metadata.regular_unique;
		sparseUniqueCache = metadata.sparse_unique;
		compositeUniqueCache = metadata.composite_unique;
		ttlSecondsCache = metadata.ttl_seconds;
		fulltextConfigsCache = metadata.fulltext_configs;
		partialPredicatesCache = metadata.partial_predicates;
		partialUniqueCache = metadata.partial_unique;
		sparseColsCache = metadata.sparse_indexes;
		geoColsCache = metadata.geo_indexes;
		ttlColsCache = metadata.ttl_indexes;
		fulltextColsCache = metadata.fulltext_indexes;
		partialColsOrderCache = metadata.partial_indexes;
		indexedColsPtr = &indexedColsCache;
		rangeColsPtr   = &rangeColsCache;
	} else {
		// Cache miss - load from DB and populate cache
		auto indexed_load = loadIndexedColumns_(table);
		if (!indexed_load) {
			return Status::Error("updateIndexesForPut_: failed to load index metadata: " +
			                     indexed_load.error().message());
		}
		indexedColsMiss = std::move(indexed_load.value());
		auto range_load = loadRangeIndexedColumns_(table);
		if (!range_load) {
			return Status::Error("updateIndexesForPut_: failed to load range-index metadata: " +
			                     range_load.error().message());
		}
		rangeColsMiss = std::move(range_load.value());
		
		// Populate cache for next time
		SecondaryIndexMetadataCache::IndexMetadata metadata;
		metadata.regular_indexes = std::vector<std::string>(indexedColsMiss.begin(), indexedColsMiss.end());
		metadata.range_indexes   = std::vector<std::string>(rangeColsMiss.begin(), rangeColsMiss.end());
		metadata.regular_indexes_set = indexedColsMiss;
		metadata.range_indexes_set   = rangeColsMiss;
		for (const auto& col : metadata.regular_indexes) {
			metadata.regular_unique[col] = isUniqueIndex_(table, col);
		}
		
		// Load other index types too
		auto sparse_cols = loadSparseIndexedColumns_(table);
		if (!sparse_cols) {
			return Status::Error("updateIndexesForPut_: failed to load sparse-index metadata: " +
			                     sparse_cols.error().message());
		}
		const auto& sparseCols = sparse_cols.value();
		metadata.sparse_indexes = std::vector<std::string>(sparseCols.begin(), sparseCols.end());
		sparseColsCache = metadata.sparse_indexes;
		for (const auto& col : metadata.sparse_indexes) {
			metadata.sparse_unique[col] = isSparseIndexUnique_(table, col);
		}
		auto geo_cols = loadGeoIndexedColumns_(table);
		if (!geo_cols) {
			return Status::Error("updateIndexesForPut_: failed to load geo-index metadata: " +
			                     geo_cols.error().message());
		}
		const auto& geoCols = geo_cols.value();
		metadata.geo_indexes = std::vector<std::string>(geoCols.begin(), geoCols.end());
		geoColsCache = metadata.geo_indexes;
		auto ttl_cols = loadTTLIndexedColumns_(table);
		if (!ttl_cols) {
			return Status::Error("updateIndexesForPut_: failed to load TTL-index metadata: " +
			                     ttl_cols.error().message());
		}
		const auto& ttlCols = ttl_cols.value();
		metadata.ttl_indexes = std::vector<std::string>(ttlCols.begin(), ttlCols.end());
		ttlColsCache = metadata.ttl_indexes;
		auto ft_cols = loadFulltextIndexedColumns_(table);
		if (!ft_cols) {
			return Status::Error("updateIndexesForPut_: failed to load fulltext-index metadata: " +
			                     ft_cols.error().message());
		}
		const auto& ftCols = ft_cols.value();
		metadata.fulltext_indexes = std::vector<std::string>(ftCols.begin(), ftCols.end());
		fulltextColsCache = metadata.fulltext_indexes;
		auto partial_cols = loadPartialIndexedColumns_(table);
		if (!partial_cols) {
			return Status::Error("updateIndexesForPut_: failed to load partial-index metadata: " +
			                     partial_cols.error().message());
		}
		for (const auto& [col, pred] : partial_cols.value()) {
			metadata.partial_indexes.emplace_back(col);
			metadata.partial_predicates[col] = pred;
			metadata.partial_unique[col] = isPartialIndexUnique_(table, col);
			partialPredicatesCache[col] = pred;
		}
		partialColsOrderCache = metadata.partial_indexes;

		// v1.3.5: cache per-column TTL seconds to avoid db.get on every insert
		for (const auto& tcol : metadata.ttl_indexes) {
			metadata.ttl_seconds[tcol] = getTTLSeconds_(table, tcol);
		}

		// v1.3.5: cache per-column fulltext config to avoid db.get + JSON parse on every insert
		for (const auto& fcol : metadata.fulltext_indexes) {
			const auto config = getFulltextConfig(table, fcol);
			if (!config) {
				return Status::Error(
					"updateIndexesForPut_: invalid fulltext-index metadata for " +
					std::string(fcol));
			}
			SecondaryIndexMetadataCache::CachedFulltextConfig cached;
			cached.stemming_enabled  = config->stemming_enabled;
			cached.language          = config->language;
			cached.stopwords_enabled = config->stopwords_enabled;
			cached.stopwords         = config->stopwords;
			cached.normalize_umlauts = config->normalize_umlauts;
			metadata.fulltext_configs[fcol] = std::move(cached);
		}

		// v1.3.5: cache composite unique flags to avoid db.get per composite insert
		for (const auto& col : metadata.regular_indexes) {
			if (col.find('+') != std::string::npos) {
				std::vector<std::string> columns;
				columns.reserve(std::count(col.begin(), col.end(), '+') + 1);
				size_t start = 0;
				while (start < col.size()) {
					size_t pos = col.find('+', start);
					if (pos == std::string::npos) { columns.emplace_back(col.substr(start)); break; }
					columns.emplace_back(col.substr(start, pos - start));
					start = pos + 1;
				}
				metadata.composite_unique[col] = isUniqueCompositeIndex_(table, columns);
			}
		}

		(void)cache.setIfGeneration(metadataTable, metadata, cacheGeneration);
		indexedColsPtr = &indexedColsMiss;
		rangeColsPtr   = &rangeColsMiss;
	}

	const auto& indexedCols = *indexedColsPtr;
	const auto& rangeCols   = *rangeColsPtr;

	// Micro-Optimization: compute PK bytes once and reuse
	std::vector<uint8_t> pkBytes = toBytes(pk);

	// Trennen: Single-Column vs. Composite (enthält '+')
	for (const auto& col : indexedCols) {
		if (col.find('+') == std::string::npos) {
			// Single-Column
			auto maybe = newEntity.extractField(col);
			if (!maybe) {
			  continue;
			}
			const std::string value = *maybe;
			const std::string encodedVal = encodeKeyComponent(value);
			
			// Unique-Constraint prüfen
			bool uniqueIndex = false;
			if (hasCachedMetadata) {
				auto it = regularUniqueCache.find(col);
				uniqueIndex = (it != regularUniqueCache.end()) ? it->second : isUniqueIndex_(table, col);
			} else {
				uniqueIndex = isUniqueIndex_(table, col);
			}
			if (uniqueIndex) {
				// Prüfe ob bereits ein anderer PK mit diesem Wert existiert
				std::string prefix = std::string("idx:") + std::string(table) + ":" + col + ":" + encodedVal + ":";
				const auto conflict_result =
					hasVisibleUniqueConflict_(prefix, pk, batch);
				if (!conflict_result) {
					return Status::StorageError(
						"Unique constraint scan failed for " +
							std::string(table) + "." + col,
						conflict_result.error());
				}
				if (*conflict_result) {
					return Status::Error("Unique constraint violation: " + std::string(table) + "." + col + " = " + *maybe);
				}
			}
			
			const std::string idxKey =
				makeIndexKey(table, col, encodedVal, pk);
			batch.put(idxKey, pkBytes);
			
			// Falls Range-Index für diese Spalte existiert, ebenfalls pflegen
			if (rangeCols.find(col) != rangeCols.end()) {
				const std::string rkey = makeRangeIndexKey(table, col, *maybe, pk);
				batch.put(rkey, pkBytes);
			}
		} else {
			// Composite: col = "col1+col2+..."
			// Parse columns
			std::vector<std::string> columns;
			columns.reserve(std::count(col.begin(), col.end(), '+') + 1);
			size_t start = 0;
			while (start < col.size()) {
				size_t pos = col.find('+', start);
				if (pos == std::string::npos) {
					columns.emplace_back(col.substr(start));
					break;
				}
				columns.emplace_back(col.substr(start, pos - start));
				start = pos + 1;
			}
			
			// Extract values
			std::vector<std::string> values = {};

			values.reserve(columns.size());
			bool allPresent = true;
			for (const auto& c : columns) {
				auto maybe = newEntity.extractField(c);
				if (!maybe) {
					allPresent = false;
					break;
				}
				values.emplace_back(*maybe);
			}
			
			if (!allPresent) continue; // Skip wenn nicht alle Felder vorhanden
			
			// Unique-Constraint prüfen für Composite Index
			// Use cache to avoid db.get per composite insert; fall back to DB on cache miss.
			bool compositeUnique = false;
			if (hasCachedMetadata) {
				auto it = compositeUniqueCache.find(col);
				compositeUnique = (it != compositeUniqueCache.end()) && it->second;
			} else {
				compositeUnique = isUniqueCompositeIndex_(table, columns);
			}
			if (compositeUnique) {
				// Prüfe ob bereits ein anderer PK mit dieser Wertekombination existiert
				std::string prefix = makeCompositeIndexPrefix(table, columns, values);
				const auto conflict_result =
					hasVisibleUniqueConflict_(prefix, pk, batch);
				if (!conflict_result) {
					return Status::StorageError(
						"Composite unique constraint scan failed for " +
							std::string(table),
						conflict_result.error());
				}
				if (*conflict_result) {
					std::string valueStr = {};
					for (size_t i = 0; i < values.size(); ++i) {
						if (i > 0) {
						  valueStr += ", ";
						}
						valueStr += columns[i] + "=" + values[i];
					}
					return Status::Error("Unique constraint violation: " + std::string(table) + ".{" + valueStr + "}");
				}
			}
			
			const std::string idxKey = makeCompositeIndexKey(table, columns, values, pk);
			batch.put(idxKey, pkBytes);
		}
	}

	// Zusätzlich: Range-Indizes pflegen, die keine Equality-Indizes haben
	for (const auto& rcol : rangeCols) {
		// Wenn diese Spalte bereits im obigen Loop gepflegt wurde (weil Equality-Index existiert), überspringen
		if (indexedCols.find(rcol) != indexedCols.end()) {
		  continue;
		}
		// Nur Single-Column Range-Indizes unterstützen (Composite-Range-Indizes sind nicht implementiert)
		auto maybe = newEntity.extractField(rcol);
		if (!maybe) {
		  continue;
		}
		const std::string rkey = makeRangeIndexKey(table, rcol, *maybe, pk);
		batch.put(rkey, pkBytes);
	}

	// Sparse-Indizes pflegen (v1.3.4: use cache)
	const auto& sparseCols = sparseColsCache;
	
	for (const auto& scol : sparseCols) {
		auto maybe = newEntity.extractField(scol);
		if (!maybe || isNullOrEmpty_(*maybe)) continue; // Skip NULL/empty values
		
		const std::string value = *maybe;
		
		// Unique-Constraint prüfen für Sparse Index
		bool sparseUnique = false;
		if (hasCachedMetadata) {
			auto it = sparseUniqueCache.find(scol);
			sparseUnique = (it != sparseUniqueCache.end()) ? it->second : isSparseIndexUnique_(table, scol);
		} else {
			sparseUnique = isSparseIndexUnique_(table, scol);
		}
		if (sparseUnique) {
			std::string prefix = makeSparseIndexKey(table, scol, value, "");
			const auto conflict_result =
				hasVisibleUniqueConflict_(prefix, pk, batch);
			if (!conflict_result) {
				return Status::StorageError(
					"Sparse unique constraint scan failed for " +
						std::string(table) + "." + scol,
					conflict_result.error());
			}
			if (*conflict_result) {
				return Status::Error("Sparse unique constraint violation: " + std::string(table) + "." + scol + " = " + *maybe);
			}
		}
		
		const std::string sidxKey = makeSparseIndexKey(table, scol, value, pk);
		batch.put(sidxKey, pkBytes);
	}

	// Geo-Indizes pflegen (v1.3.4: use cache)
	const auto& geoCols = geoColsCache;
	
	for (const auto& gcol : geoCols) {
		// Geo-Index erwartet zwei Felder: gcol_lat und gcol_lon (oder einfach lat/lon)
		// Konvention: Spaltenname ist z.B. "location", dann Felder "location_lat" und "location_lon"
		std::string latField = gcol + "_lat";
		std::string lonField = gcol + "_lon";
		
		auto maybeLat = newEntity.extractField(latField);
		auto maybeLon = newEntity.extractField(lonField);
		
		if (!maybeLat || !maybeLon) continue; // Skip wenn Koordinaten fehlen
		
		try {
			double lat = std::stod(scalarIndexText(*maybeLat));
			double lon = std::stod(scalarIndexText(*maybeLon));
			
			std::string geohash = encodeGeohash(lat, lon);
			const std::string gidxKey = makeGeoIndexKey(table, gcol, geohash, pk);
			batch.put(gidxKey, pkBytes);
		} catch (...) {
			THEMIS_WARN("updateIndexesForPut_: Ungültige Geo-Koordinaten für {}.{}: lat={}, lon={}", 
					   table, gcol, *maybeLat, *maybeLon);
			continue;
		}
	}

	// TTL-Indizes pflegen (use cache and reuse current timestamp)
	const auto& ttlCols = ttlColsCache;
	// Calculate current timestamp once
	auto now = std::chrono::system_clock::now();
	auto epoch = now.time_since_epoch();
	int64_t currentTimestamp = std::chrono::duration_cast<std::chrono::seconds>(epoch).count();

	for (const auto& tcol : ttlCols) {
		auto maybeValue = newEntity.extractField(tcol);
		if (!maybeValue) {
		  continue;
		}
		// Use cached TTL seconds to avoid db.get on every insert (v1.3.5)
		int64_t ttlSeconds = 0;
		if (hasCachedMetadata) {
			auto it = ttlSecondsCache.find(tcol);
			if (it != ttlSecondsCache.end()) {
			  ttlSeconds = it->second;
			}
		} else {
			ttlSeconds = getTTLSeconds_(table, tcol);
		}
		if (ttlSeconds <= 0) {
		  continue;
		}
		
		const auto expire = checkedExpiry(currentTimestamp, ttlSeconds);
		if (!expire) {
			return Status::Error("updateIndexesForPut_: TTL expiry overflow for " +
				std::string(table) + "." + tcol);
		}
		int64_t expireTimestamp = *expire;
		const std::string ttlKey = makeTTLIndexKey(table, tcol, expireTimestamp, pk);
		batch.put(ttlKey, pkBytes);
	}

	// Fulltext-Indizes pflegen (use cache)
	const auto& fulltextCols = fulltextColsCache;
	for (const auto& fcol : fulltextCols) {
		auto maybeText = newEntity.extractField(fcol);
		if (!maybeText || isNullOrEmpty_(maybeText)) {
		  continue;
		}
		
		// Use cached fulltext config to avoid db.get + JSON parse on every insert (v1.3.5)
		FulltextConfig config = {};
		if (hasCachedMetadata) {
			auto it = fulltextConfigsCache.find(fcol);
			if (it != fulltextConfigsCache.end()) {
				const auto& c = it->second;
				config.stemming_enabled  = c.stemming_enabled;
				config.language          = c.language;
				config.stopwords_enabled = c.stopwords_enabled;
				config.stopwords         = c.stopwords;
				config.normalize_umlauts = c.normalize_umlauts;
			}
		} else {
			const auto parsed = getFulltextConfig(table, fcol);
			if (!parsed) {
				return Status::Error(
					"updateIndexesForPut_: invalid fulltext-index metadata for " +
					std::string(fcol));
			}
			config = *parsed;
		}
		auto tokens = tokenize(*maybeText, config);
		
		std::unordered_map<std::string, uint32_t> tf = {};

		tf.reserve(tokens.size());
		for (const auto& t : tokens) { if (!t.empty()) tf[t]++; }
		const std::string dkey = makeFulltextDocLenKey(table, fcol, pk);
		{
			std::string s = std::to_string(tokens.size());
			std::vector<uint8_t> val(s.begin(), s.end());
			batch.put(dkey, val);
		}
		for (const auto& [token, count] : tf) {
			const std::string ftKey = makeFulltextIndexKey(table, fcol, token, pk);
			batch.put(ftKey, pkBytes);
			const std::string tfKey = makeFulltextTFKey(table, fcol, token, pk);
			std::string s = std::to_string(count);
			std::vector<uint8_t> tfVal(s.begin(), s.end());
			batch.put(tfKey, tfVal);
		}
	}

	// Partial (filtered) indexes pflegen
	{
		std::unordered_map<std::string, std::string> partialCols;
		for (const auto& col : partialColsOrderCache) {
			auto it = partialPredicatesCache.find(col);
			if (it != partialPredicatesCache.end()) {
				partialCols[col] = it->second;
			}
		}
		for (const auto& [pcol, ppred] : partialCols) {
			// Only index if entity satisfies the predicate
			if (!evaluatePartialPredicate_(newEntity, ppred)) {
			  continue;
			}
			auto maybe = newEntity.extractField(pcol);
			if (!maybe) {
			  continue;
			}
			const std::string value = *maybe;
			const std::string encodedVal = encodeKeyComponent(value);

			// Unique-Constraint prüfen
			bool partialUnique = false;
			if (hasCachedMetadata) {
				auto it = partialUniqueCache.find(pcol);
				partialUnique = (it != partialUniqueCache.end()) ? it->second : isPartialIndexUnique_(table, pcol);
			} else {
				partialUnique = isPartialIndexUnique_(table, pcol);
			}
			if (partialUnique) {
				const std::string checkPrefix = makePartialIndexPrefix(table, pcol, value);
				const auto conflict_result =
					hasVisibleUniqueConflict_(checkPrefix, pk, batch);
				if (!conflict_result) {
					return Status::StorageError(
						"Partial unique constraint scan failed for " +
							std::string(table) + "." + pcol,
						conflict_result.error());
				}
				if (*conflict_result)
					return Status::Error("Partial index unique constraint violation: " +
					                     std::string(table) + "." + pcol + " = " + *maybe);
			}

			const std::string pidxKey = makePartialIndexKey(table, pcol, value, pk);
			batch.put(pidxKey, pkBytes);
		}
	}

	return Status::OK();
}
/**
 * @brief Update Indexes For Delete.
 * @param[in] table Input parameter.
 * @param[in] pk Input parameter.
 * @param[in] oldEntityOpt Input parameter.
 * @param[in,out] batch Input/output parameter.
 * @return Return value.
 * @details Calls: db_.secondaryIndexMetadataCache(), get(), has_value(), begin(), end(), find(), loadIndexedColumns_(), loadRangeIndexedColumns_().
 */
SecondaryIndexManager::Status SecondaryIndexManager::updateIndexesForDelete_(std::string_view table,
																			 std::string_view pk,
																			 const BaseEntity* oldEntityOpt,
																			 RocksDBWrapper::WriteBatchWrapper& batch) {
	// Use metadata cache to avoid repeated DB meta-scans on every delete/upsert.
	auto& cache = db_.secondaryIndexMetadataCache();
	auto cachedMetadata = cache.get(table);
	if (!cachedMetadata || !cachedMetadata->strictly_validated) {
		auto validated = validatedMetadata_(table);
		if (!validated) {
			return Status::StorageError(
				"updateIndexesForDelete_: invalid index metadata",
				validated.error());
		}
		cachedMetadata = std::move(validated.value());
	}
	const bool hasCachedMetadata = true;

	std::unordered_set<std::string> indexedColsCache;
	std::unordered_set<std::string> rangeColsCache;
	std::unordered_set<std::string> sparseColsCache;
	std::unordered_set<std::string> geoColsCache;
	std::unordered_set<std::string> ttlColsCache;
	std::unordered_set<std::string> fulltextColsCache;
	std::unordered_map<std::string, std::string> partialColsCache;
	std::unordered_map<std::string, SecondaryIndexMetadataCache::CachedFulltextConfig> fulltextConfigsCache = {};

	if (hasCachedMetadata) {
		const auto metadata = *cachedMetadata;
		indexedColsCache = metadata.regular_indexes_set;
		rangeColsCache = metadata.range_indexes_set;
		sparseColsCache = {metadata.sparse_indexes.begin(), metadata.sparse_indexes.end()};
		geoColsCache = {metadata.geo_indexes.begin(), metadata.geo_indexes.end()};
		ttlColsCache = {metadata.ttl_indexes.begin(), metadata.ttl_indexes.end()};
		fulltextColsCache = {metadata.fulltext_indexes.begin(), metadata.fulltext_indexes.end()};
		for (const auto& col : metadata.partial_indexes) {
			auto it = metadata.partial_predicates.find(col);
			partialColsCache[col] = (it != metadata.partial_predicates.end()) ? it->second : "";
		}
		fulltextConfigsCache = metadata.fulltext_configs;
	} else {
		auto indexed_load = loadIndexedColumns_(table);
		if (!indexed_load) {
			return Status::Error("updateIndexesForDelete_: failed to load index metadata: " +
			                     indexed_load.error().message());
		}
		indexedColsCache = std::move(indexed_load.value());
		auto range_load = loadRangeIndexedColumns_(table);
		if (!range_load) {
			return Status::Error("updateIndexesForDelete_: failed to load range-index metadata: " +
			                     range_load.error().message());
		}
		rangeColsCache = std::move(range_load.value());
		auto sparse_load = loadSparseIndexedColumns_(table);
		if (!sparse_load) {
			return Status::Error("updateIndexesForDelete_: failed to load sparse-index metadata: " +
			                     sparse_load.error().message());
		}
		sparseColsCache = std::move(sparse_load.value());
		auto geo_load = loadGeoIndexedColumns_(table);
		if (!geo_load) {
			return Status::Error("updateIndexesForDelete_: failed to load geo-index metadata: " +
			                     geo_load.error().message());
		}
		geoColsCache = std::move(geo_load.value());
		auto ttl_load = loadTTLIndexedColumns_(table);
		if (!ttl_load) {
			return Status::Error("updateIndexesForDelete_: failed to load TTL-index metadata: " +
			                     ttl_load.error().message());
		}
		ttlColsCache = std::move(ttl_load.value());
		auto fulltext_load = loadFulltextIndexedColumns_(table);
		if (!fulltext_load) {
			return Status::Error("updateIndexesForDelete_: failed to load fulltext-index metadata: " +
			                     fulltext_load.error().message());
		}
		fulltextColsCache = std::move(fulltext_load.value());
		auto partial_load = loadPartialIndexedColumns_(table);
		if (!partial_load) {
			return Status::Error("updateIndexesForDelete_: failed to load partial-index metadata: " +
			                     partial_load.error().message());
		}
		partialColsCache = std::move(partial_load.value());
	}

	const auto& indexedCols = indexedColsCache;
	const auto& rangeCols = rangeColsCache;
	const auto& sparseCols = sparseColsCache;
	const auto& geoCols = geoColsCache;
	const auto& ttlCols = ttlColsCache;
	const auto& fulltextCols = fulltextColsCache;
	const auto& partialCols = partialColsCache;

	if (!oldEntityOpt) {
		// Falls keine alte Entity, können wir die spezifischen Index-Keys nicht sicher bestimmen.
		// Defensive strategy: alle Index-Prefixe für diesen PK löschen via Scan.
		for (const auto& col : indexedCols) {
			std::string prefix = {};
			if (col.find('+') == std::string::npos) {
				// Single
				prefix = std::string("idx:") + std::string(table) + ":" + col + ":";
			} else {
				// Composite
				prefix = std::string("idx:") + std::string(table) + ":" + col + ":";
			}
			// W5: Snapshot pk locally; eliminate [this] capture to avoid manager state closure
			const std::string_view pk_snapshot = pk;
			db_.scanPrefix(prefix, [&pk_snapshot, &batch](std::string_view key, [[maybe_unused]] std::string_view val){
				// Prüfen, ob PK am Ende passt (endet mit :PK)
				std::string_view keyView(key);
				size_t lastColon = keyView.rfind(':');
				if (lastColon != std::string_view::npos) {
					std::string_view extractedPK = keyView.substr(lastColon + 1);
					if (extractedPK == pk_snapshot) {
						batch.del(std::string(key));
					}
				}
				return true;
			});
		}
		// Auch alle Range-Index-Einträge mit diesem PK für diese Tabelle entfernen
		for (const auto& rcol : rangeCols) {
			std::string rprefix = std::string("ridx:") + std::string(table) + ":" + rcol + ":";
			db_.scanPrefix(rprefix, [&pk, &batch](std::string_view key, [[maybe_unused]] std::string_view val){
				size_t lastColon = key.rfind(':');
				if (lastColon != std::string_view::npos) {
					std::string_view existingPK = key.substr(lastColon + 1);
					if (existingPK == pk) {
						batch.del(std::string(key));
					}
				}
				return true;
			});
		}
		// Partial index entries löschen (via Scan, da Wert unbekannt)
		for (const auto& [pcol, ppred] : partialCols) {
			std::string pprefix = makePartialIndexPrefix(table, pcol);
			db_.scanPrefix(pprefix, [&pk, &batch](std::string_view key, std::string_view) {
				size_t lastColon = key.rfind(':');
				if (lastColon != std::string_view::npos && key.substr(lastColon + 1) == pk) {
					batch.del(std::string(key));
				}
				return true;
			});
		}
		return Status::OK();
	}

	// Zielgerichtet löschen basierend auf alten Feldwerten.
	// Metadata sets were materialized once above to avoid deferred state captures.

	for (const auto& col : indexedCols) {
		if (col.find('+') == std::string::npos) {
			// Single-Column
			auto maybe = oldEntityOpt->extractField(col);
			if (!maybe) {
			  continue;
			}
			const std::string value = *maybe;
			const std::string encodedVal = encodeKeyComponent(value);
			const std::string idxKey =
				makeIndexKey(table, col, encodedVal, pk);
			batch.del(idxKey);
			// Auch Range-Index-Eintrag löschen, falls vorhanden
			if (rangeCols.find(col) != rangeCols.end()) {
				const std::string rkey = makeRangeIndexKey(table, col, *maybe, pk);
				batch.del(rkey);
			}
		} else {
			// Composite
			std::vector<std::string> columns;
			size_t start = 0;
			while (start < col.size()) {
				size_t pos = col.find('+', start);
				if (pos == std::string::npos) {
					columns.emplace_back(col.substr(start));
					break;
				}
				columns.emplace_back(col.substr(start, pos - start));
				start = pos + 1;
			}
			
			std::vector<std::string> values = {};

			values.reserve(columns.size());
			bool allPresent = true;
			for (const auto& c : columns) {
				auto maybe = oldEntityOpt->extractField(c);
				if (!maybe) {
					allPresent = false;
					break;
				}
				values.emplace_back(*maybe);
			}
			
			if (!allPresent) {
			  continue;
			}
			
			const std::string idxKey = makeCompositeIndexKey(table, columns, values, pk);
			batch.del(idxKey);
		}
	}

	// Zusätzlich: Range-Indizes löschen, die keine passenden Equality-Indizes haben
	{
		for (const auto& rcol : rangeCols) {
			if (indexedCols.find(rcol) != indexedCols.end()) continue; // bereits oben behandelt
			auto maybe = oldEntityOpt->extractField(rcol);
			if (!maybe) {
			  continue;
			}
			const std::string rkey = makeRangeIndexKey(table, rcol, *maybe, pk);
			batch.del(rkey);
		}
	}

	// Sparse-Indizes löschen
	{
		for (const auto& scol : sparseCols) {
			auto maybe = oldEntityOpt->extractField(scol);
			if (!maybe || isNullOrEmpty_(*maybe)) continue; // War nicht im Index
			const std::string sidxKey = makeSparseIndexKey(table, scol, *maybe, pk);
			batch.del(sidxKey);
		}
	}

	// Geo-Indizes löschen
	{
		for (const auto& gcol : geoCols) {
			std::string latField = gcol + "_lat";
			std::string lonField = gcol + "_lon";
			
			auto maybeLat = oldEntityOpt->extractField(latField);
			auto maybeLon = oldEntityOpt->extractField(lonField);
			
			if (!maybeLat || !maybeLon) {
			  continue;
			}
			
			try {
				double lat = std::stod(scalarIndexText(*maybeLat));
				double lon = std::stod(scalarIndexText(*maybeLon));
				
				std::string geohash = encodeGeohash(lat, lon);
				const std::string gidxKey = makeGeoIndexKey(table, gcol, geohash, pk);
				batch.del(gidxKey);
			} catch (...) {
				// Koordinaten waren ungültig, wahrscheinlich war kein Index-Eintrag vorhanden
				continue;
			}
		}
	}

	// TTL-Indizes löschen
	{
		for (const auto& tcol : ttlCols) {
			auto maybeValue = oldEntityOpt->extractField(tcol);
			if (!maybeValue) {
			  continue;
			}
			
			// We need to find the TTL index entry, but we don't know the exact timestamp
			// Scan the TTL index prefix and delete matching PKs
			std::string prefix = makeTTLIndexPrefix(table, tcol);
			bool malformed = false;
			const auto scan = db_.scanPrefix(
				prefix, [&pk, &batch, &malformed, &prefix](
					std::string_view key, std::string_view) {
				const auto staged = batch.staged_values_.find(std::string(key));
				if (staged != batch.staged_values_.end() && !staged->second) {
					return true;
				}
				const auto extracted_pk =
					decodeTTLPrimaryKeySuffix(prefix, key);
				if (!extracted_pk) {
					malformed = true;
					return false;
				}
				if (*extracted_pk == pk) {
					batch.del(std::string(key));
				}
				return true;
			});
			if (!scan) {
				return Status::StorageError(
					"updateIndexesForDelete_: TTL index scan failed",
					scan.error());
			}
			if (malformed) {
				return Status::StorageError(
					"updateIndexesForDelete_: TTL index key is malformed",
					Error(
						errors::ErrorCode::ERR_STORAGE_CORRUPTION,
						"TTL key is missing its primary-key suffix"));
			}
			std::vector<std::string> matching_staged_keys;
			for (const auto& [staged_key, staged_value] :
				 batch.staged_values_) {
				if (!staged_value ||
					!std::string_view(staged_key).starts_with(prefix)) {
					continue;
				}
				const auto extracted_pk =
					decodeTTLPrimaryKeySuffix(prefix, staged_key);
				if (!extracted_pk) {
					return Status::StorageError(
						"updateIndexesForDelete_: staged TTL index key is malformed",
						Error(
							errors::ErrorCode::ERR_STORAGE_CORRUPTION,
							"TTL key is missing its primary-key suffix"));
				}
				if (*extracted_pk == pk) {
					matching_staged_keys.emplace_back(staged_key);
				}
			}
			for (const auto& staged_key : matching_staged_keys) {
				batch.del(staged_key);
			}
		}
	}

	// Fulltext-Indizes löschen
	{
		for (const auto& fcol : fulltextCols) {
			auto maybeText = oldEntityOpt->extractField(fcol);
			if (!maybeText || isNullOrEmpty_(maybeText)) {
			  continue;
			}
			
			// Use cached fulltext config to avoid db.get + JSON parse on every upsert/delete (v1.3.5)
			FulltextConfig config = {};
			if (hasCachedMetadata) {
				auto it = fulltextConfigsCache.find(fcol);
				if (it != fulltextConfigsCache.end()) {
					const auto& c = it->second;
					config.stemming_enabled  = c.stemming_enabled;
					config.language          = c.language;
					config.stopwords_enabled = c.stopwords_enabled;
					config.stopwords         = c.stopwords;
					config.normalize_umlauts = c.normalize_umlauts;
				}
			} else {
				const auto parsed = getFulltextConfig(table, fcol);
				if (!parsed) {
					return Status::Error(
						"updateIndexesForDelete_: invalid fulltext-index metadata for " +
						std::string(fcol));
				}
				config = *parsed;
			}
			auto tokens = tokenize(*maybeText, config);
			
			std::unordered_set<std::string> uniqueTokens(tokens.begin(), tokens.end());
			for (const auto& token : uniqueTokens) {
				if (token.empty()) {
				  continue;
				}
				const std::string ftKey = makeFulltextIndexKey(table, fcol, token, pk);
				batch.del(ftKey);
				const std::string tfKey = makeFulltextTFKey(table, fcol, token, pk);
				batch.del(tfKey);
			}
			// DocLength löschen
			const std::string dkey = makeFulltextDocLenKey(table, fcol, pk);
			batch.del(dkey);
		}
	}

	// Partial (filtered) indexes löschen
	{
		for (const auto& [pcol, ppred] : partialCols) {
			auto maybe = oldEntityOpt->extractField(pcol);
			if (!maybe) {
			  continue;
			}
			// Only the entry was added if the predicate matched at insert time.
			// We attempt to delete it regardless (idempotent).
			const std::string pidxKey = makePartialIndexKey(table, pcol, *maybe, pk);
			batch.del(pidxKey);
		}
	}

	return Status::OK();
}

std::pair<SecondaryIndexManager::Status, std::vector<std::string>>
SecondaryIndexManager::scanKeysEqual(std::string_view table,
									 std::string_view column,
									 std::string_view value) const {
	return scanKeysEqual(table, column, value, ::themis::query::RequestContext{});
}

std::pair<SecondaryIndexManager::Status, std::vector<std::string>>
SecondaryIndexManager::scanKeysEqualVisible_(
	std::string_view table,
	std::string_view column,
	std::string_view value,
	RocksDBWrapper::TransactionWrapper& transaction,
	const std::unordered_map<
		std::string,
		std::optional<std::vector<uint8_t>>>& staged_values) const {
	const auto has_index_at_snapshot =
		[&](std::string_view meta_key, std::string_view state_key)
			-> Result<bool> {
			const auto meta = transaction.get(meta_key);
			if (!meta) return tl::unexpected(meta.error());
			if (!meta.value()) return Ok(false);
			const auto state = transaction.get(state_key);
			if (!state) return tl::unexpected(state.error());
			if (!state.value() || std::string_view(
					reinterpret_cast<const char*>(state.value()->data()),
					state.value()->size()) != "active") {
				return Err<bool>(
					errors::ErrorCode::ERR_STORAGE_CORRUPTION,
					"active index metadata is missing an active state");
			}
			return Ok(true);
		};
	const auto regular_index = has_index_at_snapshot(
		makeIndexMetaKey(table, column),
		makeSecondaryIndexStateKey("regular", table, column));
	if (!regular_index) {
		return {
			Status::StorageError(
				"scanKeysEqual(transaction): regular metadata read",
				regular_index.error()),
			{}};
	}
	const auto sparse_index = has_index_at_snapshot(
		makeSparseIndexMetaKey(table, column),
		makeSecondaryIndexStateKey("sparse", table, column));
	if (!sparse_index) {
		return {
			Status::StorageError(
				"scanKeysEqual(transaction): sparse metadata read",
				sparse_index.error()),
			{}};
	}
	const bool has_regular_index = *regular_index;
	const bool has_sparse_index = *sparse_index;
	if (!has_regular_index && !has_sparse_index) {
		return {
			Status::Error(
				"scanKeysEqual: kein Index für " + std::string(table) +
				"." + std::string(column)),
			{}};
	}

	const std::string canonical_value =
		canonicalScalarIndexLookupValue(value);
	const bool sparse = !has_regular_index && has_sparse_index;
	const std::string prefix = sparse
		? makeSparseIndexKey(table, column, canonical_value, "")
		: KeySchema::makeSecondaryIndexKey(
			  table, column, encodeKeyComponent(canonical_value), "");

	std::unordered_set<std::string> visible_keys;
	bool malformed = false;
	const auto add_key = [&](std::string_view key) {
		const auto index_pk = decodeIndexPrimaryKeySuffix(prefix, key);
		if (!index_pk) {
			malformed = true;
			return false;
		}
		visible_keys.emplace(std::move(*index_pk));
		return true;
	};
	const auto scan = transaction.scanPrefix(prefix, [&](std::string_view key,
														  std::string_view) {
		const auto staged = staged_values.find(std::string(key));
		if (staged != staged_values.end() && !staged->second) {
			return true;
		}
		add_key(key);
		return !malformed;
	});
	if (!scan) {
		return {
			Status::StorageError(
				"scanKeysEqual: index scan failed", scan.error()),
			{}};
	}
	if (malformed) {
		return {
			Status::StorageError(
				"scanKeysEqual: committed index key is malformed",
				Error(
					errors::ErrorCode::ERR_STORAGE_CORRUPTION,
					"matching key is missing its primary-key suffix")),
			{}};
	}
	for (const auto& [key, staged] : staged_values) {
		if (staged && std::string_view(key).starts_with(prefix) &&
			!add_key(key)) {
			return {
				Status::StorageError(
					"scanKeysEqual: staged index key is malformed",
					Error(
						errors::ErrorCode::ERR_STORAGE_CORRUPTION,
						"matching staged key is missing its primary-key suffix")),
				{}};
		}
	}

	std::vector<std::string> pks(
		visible_keys.begin(), visible_keys.end());
	std::sort(pks.begin(), pks.end());
	return {Status::OK(), std::move(pks)};
}

std::pair<SecondaryIndexManager::Status, std::vector<std::string>>
SecondaryIndexManager::scanKeysEqual(
	std::string_view table,
	std::string_view column,
	std::string_view value,
	RocksDBWrapper::TransactionWrapper& txn) const {
	if (txn.db_ != &db_) {
		return {
			Status::Error(
				"scanKeysEqual(transaction): transaction belongs to a different database"),
			{}};
	}
	if (!txn.isActive()) {
		return {
			Status::Error(
				"scanKeysEqual(transaction): transaction is not active"),
			{}};
	}
	return scanKeysEqualVisible_(
		table, column, value, txn, txn.staged_values_);
}

std::pair<SecondaryIndexManager::Status, std::vector<std::string>>
SecondaryIndexManager::scanKeysEqual(
	std::string_view table,
	std::string_view column,
	std::string_view value,
	const ::themis::query::RequestContext& request,
	::themis::query::StopReason* stop_reason
) const {
	using ::themis::query::StopReason;
	if (stop_reason) {
		*stop_reason = StopReason::None;
	}
	StopReason observed_stop_reason = StopReason::None;
	const auto shouldStop = [&]() {
		observed_stop_reason = request.stopReason();
		if (observed_stop_reason == StopReason::None) {
			return false;
		}
		if (stop_reason) {
			*stop_reason = observed_stop_reason;
		}
		return true;
	};
	const auto stopped = [&]() {
		const auto reason = observed_stop_reason != StopReason::None
			? observed_stop_reason
			: request.stopReason();
		if (stop_reason) {
			*stop_reason = reason;
		}
		const auto message = reason == StopReason::Cancelled
			? "Equality index scan cancelled"
			: "Equality index scan deadline exceeded";
		return std::pair<Status, std::vector<std::string>>{
			Status::Error(message), {}};
	};
	if (shouldStop()) {
		return stopped();
	}

	// Check for regular index or sparse index
	bool hasRegularIndex = false;
	bool hasSparse = false;
	try {
		hasRegularIndex = hasIndex(table, column);
		hasSparse = hasSparseIndex(table, column);
	} catch (const StorageReadException& error) {
		return {secondaryStorageReadFailure("scanKeysEqual", error), {}};
	}
	
	if (!hasRegularIndex && !hasSparse) {
		return {Status::Error("scanKeysEqual: kein Index für " + std::string(table) + "." + std::string(column)), std::vector<std::string>()};
	}

	const auto canonical_value = canonicalScalarIndexLookupValue(value);
	const std::string encodedVal = encodeKeyComponent(canonical_value);
	std::vector<std::string> pks;
	size_t scanned = 0;
	bool cancelled_during_scan = false;
	bool malformed = false;
	const auto onEntry = [&](std::string_view key,
							 std::string_view expected_prefix) {
		if ((scanned++ & 63U) == 0U && shouldStop()) {
			cancelled_during_scan = true;
			return false;
		}
		const auto pk = decodeIndexPrimaryKeySuffix(expected_prefix, key);
		if (!pk) {
			malformed = true;
			return false;
		}
		pks.emplace_back(*pk);
		return true;
	};
	
	// Scan regular index if exists
	if (hasRegularIndex) {
		const std::string prefix = KeySchema::makeSecondaryIndexKey(table, column, encodedVal, "");
		auto scan = db_.scanPrefix(prefix, [&onEntry, &prefix](std::string_view key,
														[[maybe_unused]] std::string_view val) {
			return onEntry(key, prefix);
		});
		if (!scan) {
			return {Status::StorageError(
				"scanKeysEqual: index scan failed", scan.error()), {}};
		}
	}
	
	// Scan sparse index if exists (and no regular index, or as fallback)
	if (hasSparse && !hasRegularIndex) {
		const std::string prefix =
			makeSparseIndexKey(table, column, canonical_value, "");
		auto scan = db_.scanPrefix(prefix, [&onEntry, &prefix](std::string_view key,
														[[maybe_unused]] std::string_view val) {
			return onEntry(key, prefix);
		});
		if (!scan) {
			return {Status::StorageError(
				"scanKeysEqual: sparse-index scan failed", scan.error()), {}};
		}
	}

	if (cancelled_during_scan || shouldStop()) {
		pks.clear();
		return stopped();
	}
	if (malformed) {
		return {
			Status::StorageError(
				"scanKeysEqual: matching index key is malformed",
				Error(
					errors::ErrorCode::ERR_STORAGE_CORRUPTION,
					"matching key is missing its primary-key suffix")),
			{}};
	}
	
	return {Status::OK(), std::move(pks)};
}

std::pair<SecondaryIndexManager::Status, std::vector<BaseEntity>>
SecondaryIndexManager::scanEntitiesEqual(std::string_view table,
										 std::string_view column,
										 std::string_view value) const {
	auto [st, keys] = scanKeysEqual(table, column, value);
	if (!st.ok) return {st, std::vector<BaseEntity>()};

	std::vector<BaseEntity> out = {};

	out.reserve(keys.size());
	for (const auto& pk : keys) {
		const std::string relKey =
			makeTransactionRelationalKey(table, pk);
		std::optional<std::vector<uint8_t>> blob;
		try {
			blob = checkedSecondaryRead(db_, relKey);
		} catch (const StorageReadException& error) {
			return {secondaryStorageReadFailure(
				"scanEntitiesEqual: entity read", error), {}};
		}
		if (!blob) {
			return {Status::Error("scanEntitiesEqual: Entity fehlt für PK=" + pk), {}};
		}
		try {
			out.emplace_back(BaseEntity::deserialize(pk, *blob));
		} catch (...) {
			return {Status::Error("scanEntitiesEqual: Deserialisierung fehlgeschlagen für PK=" + pk), {}};
		}
	}
	return {Status::OK(), std::move(out)};
}

std::pair<SecondaryIndexManager::Status, std::vector<BaseEntity>>
SecondaryIndexManager::scanEntitiesEqual(
	std::string_view table,
	std::string_view column,
	std::string_view value,
	RocksDBWrapper::TransactionWrapper& txn) const {
	auto [status, keys] = scanKeysEqual(table, column, value, txn);
	if (!status.ok) {
		return {std::move(status), {}};
	}

	std::vector<BaseEntity> entities;
	entities.reserve(keys.size());
	for (const auto& pk : keys) {
		const auto blob = txn.get(
			KeySchema::makeRelationalKey(table, pk));
		if (!blob) {
			return {
				Status::StorageError(
					"scanEntitiesEqual(transaction): entity read",
					blob.error()),
				{}};
		}
		if (!blob.value()) {
			return {
				Status::Error(
					"scanEntitiesEqual(transaction): Entity fehlt für PK=" +
					pk),
				{}};
		}
		try {
			entities.emplace_back(
				BaseEntity::deserialize(pk, *blob.value()));
		} catch (...) {
			return {
				Status::Error(
					"scanEntitiesEqual(transaction): "
					"Deserialisierung fehlgeschlagen für PK=" + pk),
				{}};
		}
	}
	return {Status::OK(), std::move(entities)};
}

size_t SecondaryIndexManager::estimateCountEqual(std::string_view table,
												 std::string_view column,
												 std::string_view value,
												 size_t maxProbe,
												 bool* capped) const {
	if (capped) {
	  *capped = false;
	}
	if (!hasIndex(table, column)) {
	  return 0;
	}
	const std::string encodedVal =
		encodeKeyComponent(canonicalScalarIndexLookupValue(value));
	const std::string prefix = KeySchema::makeSecondaryIndexKey(table, column, encodedVal, "");
	size_t count = 0;
	db_.scanPrefix(prefix, [&]([[maybe_unused]] std::string_view key, [[maybe_unused]] std::string_view val){
		++count;
		if (count >= maxProbe) {
			if (capped) {
			  *capped = true;
			}
			return false; // stop early
		}
		return true;
	});
	return count;
}

std::pair<SecondaryIndexManager::Status, std::vector<std::string>>
SecondaryIndexManager::scanKeysEqualComposite(std::string_view table,
											  const std::vector<std::string>& columns,
											  const std::vector<std::string>& values) const {
	if (columns.size() != values.size()) {
		return {Status::Error("scanKeysEqualComposite: Anzahl Spalten und Werte stimmt nicht überein"), std::vector<std::string>()};
	}
	try {
		if (!hasCompositeIndex(table, columns)) {
			std::string colList = {};
			for (size_t i = 0; i < columns.size(); ++i) {
				if (i > 0) {
				  colList += ", ";
				}
				colList += columns[i];
			}
			return {Status::Error("scanKeysEqualComposite: kein Composite Index für " + std::string(table) + ".{" + colList + "}"), std::vector<std::string>()};
		}
	} catch (const StorageReadException& error) {
		return {secondaryStorageReadFailure("scanKeysEqualComposite", error), {}};
	}
	
	std::vector<std::string> canonical_values;
	canonical_values.reserve(values.size());
	for (const auto& value : values) {
		canonical_values.emplace_back(canonicalScalarIndexLookupValue(value));
	}
	const std::string prefix =
		makeCompositeIndexPrefix(table, columns, canonical_values);
	std::vector<std::string> pks;
	bool malformed = false;
	auto scan = db_.scanPrefix(prefix, [&pks, &prefix, &malformed](std::string_view key,
											[[maybe_unused]] std::string_view val) {
		// key format: idx:table:col1+col2:val1:val2:PK
		// Der PK folgt nach dem letzten ':'
		const auto pk = decodeIndexPrimaryKeySuffix(prefix, key);
		if (!pk) {
			malformed = true;
			return false;
		}
		pks.emplace_back(*pk);
		return true;
	});
	if (!scan) {
		return {Status::StorageError(
			"scanKeysEqualComposite: index scan failed", scan.error()), {}};
	}
	if (malformed) {
		return {Status::StorageError(
			"scanKeysEqualComposite: matching index key is malformed",
			Error(
				errors::ErrorCode::ERR_STORAGE_CORRUPTION,
				"matching key is missing its primary-key suffix")), {}};
	}
	return {Status::OK(), std::move(pks)};
}

std::pair<SecondaryIndexManager::Status, std::vector<BaseEntity>>
SecondaryIndexManager::scanEntitiesEqualComposite(std::string_view table,
												  const std::vector<std::string>& columns,
												  const std::vector<std::string>& values) const {
	auto [st, keys] = scanKeysEqualComposite(table, columns, values);
	if (!st.ok) return {st, std::vector<BaseEntity>()};
	
	std::vector<BaseEntity> out = {};

	out.reserve(keys.size());
	for (const auto& pk : keys) {
		const std::string relKey = KeySchema::makeRelationalKey(table, pk);
		std::optional<std::vector<uint8_t>> blob;
		try {
			blob = checkedSecondaryRead(db_, relKey);
		} catch (const StorageReadException& error) {
			return {secondaryStorageReadFailure(
				"scanEntitiesEqualComposite: entity read", error), {}};
		}
		if (!blob) {
			return {Status::Error("scanEntitiesEqualComposite: Entity fehlt für PK=" + pk), {}};
		}
		try {
			out.emplace_back(BaseEntity::deserialize(pk, *blob));
		} catch (...) {
			return {Status::Error(
				"scanEntitiesEqualComposite: Deserialisierung fehlgeschlagen für PK=" + pk), {}};
		}
	}
	return {Status::OK(), std::move(out)};
}


size_t SecondaryIndexManager::estimateCountEqualComposite(std::string_view table,
											  const std::vector<std::string>& columns,
											  const std::vector<std::string>& values,
											  size_t maxProbe,
											  bool* capped) const {
	if (capped) {
	  *capped = false;
	}
	if (columns.size() != values.size()) {
	  return 0;
	}
	if (!hasCompositeIndex(table, columns)) {
	  return 0;
	}
	
	std::vector<std::string> canonical_values;
	canonical_values.reserve(values.size());
	for (const auto& value : values) {
		canonical_values.emplace_back(canonicalScalarIndexLookupValue(value));
	}
	const std::string prefix =
		makeCompositeIndexPrefix(table, columns, canonical_values);
	size_t count = 0;
	db_.scanPrefix(prefix, [&]([[maybe_unused]] std::string_view key, [[maybe_unused]] std::string_view val){
		++count;
		if (count >= maxProbe) {
			if (capped) {
			  *capped = true;
			}
			return false;
		}
		return true;
	});
	return count;
}

std::pair<SecondaryIndexManager::Status, std::vector<std::string>> SecondaryIndexManager::scanKeysRange(
    std::string_view table,
    std::string_view column,
    const std::optional<std::string>& lower,
    const std::optional<std::string>& upper,
    bool includeLower,
    bool includeUpper,
    size_t limit,
    bool reversed
) const {
    return scanKeysRange(
        table, column, lower, upper, includeLower, includeUpper, limit, reversed,
        ::themis::query::RequestContext{});
}

std::pair<SecondaryIndexManager::Status, std::vector<std::string>>
SecondaryIndexManager::scanKeysRange(
    std::string_view table,
    std::string_view column,
    const std::optional<std::string>& lower,
    const std::optional<std::string>& upper,
    bool includeLower,
    bool includeUpper,
    size_t limit,
    bool reversed,
    const ::themis::query::RequestContext& request,
    ::themis::query::StopReason* stop_reason
) const {
    using ::themis::query::StopReason;
    if (stop_reason) {
        *stop_reason = StopReason::None;
    }
    StopReason observed_stop_reason = StopReason::None;
    const auto shouldStop = [&]() {
        observed_stop_reason = request.stopReason();
        if (observed_stop_reason == StopReason::None) {
            return false;
        }
        if (stop_reason) {
            *stop_reason = observed_stop_reason;
        }
        return true;
    };
    const auto stopped = [&]() {
        const auto reason = observed_stop_reason != StopReason::None
            ? observed_stop_reason
            : request.stopReason();
        if (stop_reason) {
            *stop_reason = reason;
        }
        const auto message = reason == StopReason::Cancelled
            ? "Range index scan cancelled"
            : "Range index scan deadline exceeded";
        return std::pair<Status, std::vector<std::string>>{
            Status::Error(message), {}};
    };
    if (shouldStop()) {
        return stopped();
    }

    if (table.empty() || column.empty()) return {Status::Error("scanKeysRange: table/column darf nicht leer sein"), std::vector<std::string>()};
    try {
        if (!hasRangeIndex(table, column)) {
            return {Status::Error("scanKeysRange: kein Range-Index vorhanden für " +
                                  std::string(table) + "." + std::string(column)),
                    std::vector<std::string>()};
        }
    } catch (const StorageReadException& error) {
        return {secondaryStorageReadFailure("scanKeysRange", error), {}};
    }

    std::vector<std::string> result;
    std::vector<std::string> reversed_result;
    std::string startKey, endKey;
    std::optional<std::vector<uint8_t>> metadata;
    std::optional<std::vector<uint8_t>> state;
    try {
        metadata = checkedSecondaryRead(
            db_, makeRangeIndexMetaKey(table, column));
        state = checkedSecondaryRead(
            db_, makeRangeIndexStateKey(table, column));
    } catch (const StorageReadException& error) {
        return {secondaryStorageReadFailure("scanKeysRange", error), {}};
    }
    const bool is_v1 = metadata.has_value() && metadata->size() == 2 &&
                       (*metadata)[0] == 'r' && (*metadata)[1] == '1';
    if (state.has_value()) {
        const std::string stateValue(state->begin(), state->end());
        if (stateValue == "rebuilding" || stateValue == "invalid") {
            return {Status::Error("scanKeysRange: Range-Index wird neu aufgebaut oder ist ungültig"), {}};
        }
    }
    const std::string basePrefix = is_v1
        ? "ridx:v1:" + std::string(table) + ":" + std::string(column) + ":"
        : "ridx:" + std::string(table) + ":" + std::string(column) + ":";

    if (is_v1) {
        std::vector<std::pair<std::string, std::string>> exact_result;
        uint64_t exact_steps = 0;
        const std::string entityPrefix = KeySchema::makeRelationalKey(table, "");
        bool malformed = false;
        auto entity_scan = db_.scanPrefix(entityPrefix, [&](std::string_view key, std::string_view value) {
            if ((exact_steps & 63U) == 0U && shouldStop()) {
                return false;
            }
            ++exact_steps;
            const std::size_t separator = key.rfind(':');
            if (separator == std::string_view::npos) return true;
            const std::string pk(key.substr(separator + 1));
            BaseEntity entity;
            try {
                entity = BaseEntity::deserialize(
                    pk, BaseEntity::Blob(value.begin(), value.end()));
            } catch (...) {
                malformed = true;
                return false;
            }
            const auto field = entity.extractField(column);
            if (!field) return true;
            if (lower.has_value()) {
                const int lower_cmp = compareRangeValue_(*field, *lower);
                if (lower_cmp < 0 || (!includeLower && lower_cmp == 0)) return true;
            }
            if (upper.has_value()) {
                const int upper_cmp = compareRangeValue_(*field, *upper);
                if (upper_cmp > 0 || (!includeUpper && upper_cmp == 0)) return true;
            }
            exact_result.emplace_back(std::string(*field), pk);
            return true;
        });
        query_metrics_.range_scan_steps_total.fetch_add(exact_steps, std::memory_order_relaxed);
        if (shouldStop()) {
            return stopped();
        }
        if (!entity_scan) {
            return {Status::StorageError(
                "scanKeysRange: entity scan failed", entity_scan.error()), {}};
        }
        if (malformed) {
            return {Status::Error(
                "scanKeysRange: entity scan encountered malformed data"), {}};
        }
        std::sort(exact_result.begin(), exact_result.end(),
                  [reversed](const auto& lhs, const auto& rhs) {
                      const int cmp = compareRangeValue_(lhs.first, rhs.first);
                      if (cmp != 0) return reversed ? cmp > 0 : cmp < 0;
                      return reversed ? lhs.second > rhs.second : lhs.second < rhs.second;
                  });
        if (exact_result.size() > limit) exact_result.resize(limit);
        std::vector<std::string> exact_keys;
        exact_keys.reserve(exact_result.size());
        for (auto& entry : exact_result) exact_keys.emplace_back(std::move(entry.second));
        return {Status::OK(), std::move(exact_keys)};
    }

    // RocksDB scanRange is [start, end) - exclusive on end
    if (lower.has_value()) {
        if (is_v1) {
            startKey = makeRangeIndexPrefix(table, column, *lower);
        } else {
            startKey = basePrefix + encodeKeyComponent(*lower);
            if (!includeLower) {
                startKey += ":";
            }
        }
        // If lower is exclusive, seek past all keys with this value
        if (is_v1 && !includeLower) {
            startKey += '\xFF'; // Skip to next value
        }
    } else {
        startKey = basePrefix;
    }

    if (upper.has_value()) {
        if (is_v1) {
            endKey = makeRangeIndexPrefix(table, column, *upper);
        } else {
            endKey = basePrefix + encodeKeyComponent(*upper);
        }
        // If upper is inclusive, extend range to include all keys with this value
        if (includeUpper) {
            endKey += '\xFF';
        }
        // else: scanRange is already exclusive on end, so we're good
    } else {
        endKey = basePrefix + "\xFF";
    }

	uint64_t steps = 0;
	bool cancelled_during_scan = false;
	bool malformed_index_key = false;
	const auto onEntry = [&](std::string_view key, std::vector<std::string>& output) {
        if ((steps & 63U) == 0U && shouldStop()) {
            cancelled_during_scan = true;
            return false;
        }
        const auto pk = decodeIndexPrimaryKeySuffix(basePrefix, key);
        if (!pk) {
            malformed_index_key = true;
            return false;
        }
        output.emplace_back(*pk);
        ++steps;
        return true;
    };
	if (!reversed) {
        auto scan = db_.scanPrefix(
            basePrefix, [&result, limit, &onEntry, &startKey, &endKey](
                std::string_view key, [[maybe_unused]] std::string_view value) {
                const std::string_view key_text(key);
                const std::string_view start(startKey);
                const std::string_view end(endKey);
                if (key_text < start || key_text >= end) {
                    return key_text < end;
                }
                if (result.size() >= limit) return false;
                return onEntry(key, result);
            });
        if (!scan) {
            return {Status::StorageError(
                "scanKeysRange: index scan failed", scan.error()), {}};
        }
    } else {
        auto scan = db_.scanPrefix(
            basePrefix, [&reversed_result, &onEntry, &startKey, &endKey](
                std::string_view key, [[maybe_unused]] std::string_view value) {
                const std::string_view key_text(key);
                const std::string_view start(startKey);
                const std::string_view end(endKey);
                if (key_text < start || key_text >= end) {
                    return key_text < end;
                }
                return onEntry(key, reversed_result);
            });
        if (!scan) {
            return {Status::StorageError(
                "scanKeysRange: index scan failed", scan.error()), {}};
        }
        for (size_t left = 0, right = reversed_result.size();
             left < right / 2; ++left) {
            if ((left & 63U) == 0U && shouldStop()) {
                cancelled_during_scan = true;
                break;
            }
            std::swap(reversed_result[left], reversed_result[right - left - 1]);
        }
        if (reversed_result.size() > limit) {
          reversed_result.resize(limit);
        }
        result = std::move(reversed_result);
    }

	// Update range scan steps metric
	query_metrics_.range_scan_steps_total.fetch_add(steps, std::memory_order_relaxed);

    if (cancelled_during_scan || shouldStop()) {
        result.clear();
        return stopped();
    }
    if (malformed_index_key) {
        return {
            Status::StorageError(
                "scanKeysRange: matching index key is malformed",
                Error(
                    errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                    "matching key is missing its primary-key suffix")),
            {}};
    }

    return {Status::OK(), result};
}

	std::pair<SecondaryIndexManager::Status, std::vector<std::string>>
	SecondaryIndexManager::scanKeysRangeAnchored(
		std::string_view table,
		std::string_view column,
		const std::optional<std::string>& lowerValue,
		const std::optional<std::string>& upperValue,
		bool includeLowerValue,
		bool includeUpperValue,
		size_t limit,
		bool reversed,
		const std::optional<std::pair<std::string, std::string>>& anchor
	) const {
		// Fallback auf normalen Range-Scan, wenn kein Anchor übergeben
		if (!anchor.has_value()) {
			return scanKeysRange(table, column, lowerValue, upperValue, includeLowerValue, includeUpperValue, limit, reversed);
		}

		if (table.empty() || column.empty()) return {Status::Error("scanKeysRangeAnchored: table/column darf nicht leer sein"), std::vector<std::string>()};
		try {
			if (!hasRangeIndex(table, column)) {
				return {Status::Error(
					"scanKeysRangeAnchored: kein Range-Index vorhanden für " +
					std::string(table) + "." + std::string(column)),
					std::vector<std::string>()};
			}
		} catch (const StorageReadException& error) {
			return {secondaryStorageReadFailure(
				"scanKeysRangeAnchored", error), {}};
		}

		const std::string& anchorValue = anchor->first;
		const std::string& anchorPk = anchor->second;

		// Count anchor usage
		query_metrics_.cursor_anchor_hits_total.fetch_add(1, std::memory_order_relaxed);

		std::vector<std::string> out;

		// 1) Innerhalb des gleichen Wertes selektieren
		//    Für asc: PKs > anchorPk, für desc: PKs < anchorPk
		{
			std::optional<std::vector<uint8_t>> metadata;
			try {
				metadata = checkedSecondaryRead(
					db_, makeRangeIndexMetaKey(table, column));
			} catch (const StorageReadException& error) {
				return {secondaryStorageReadFailure(
					"scanKeysRangeAnchored", error), {}};
			}
			const bool is_v1 = metadata.has_value() && metadata->size() == 2 &&
			                   (*metadata)[0] == 'r' && (*metadata)[1] == '1';
			std::string prefix;
			if (is_v1) {
				prefix = makeRangeIndexPrefix(table, column, anchorValue);
			} else {
				prefix = "ridx:" + std::string(table) + ":" + std::string(column) + ":" +
				         encodeKeyComponent(anchorValue) + ":";
			}
			std::vector<std::string> sameValuePks;
			bool malformed = false;
			auto scan = db_.scanPrefix(
				prefix, [&sameValuePks, &prefix, &malformed](std::string_view key,
										[[maybe_unused]] std::string_view val) {
				const auto pk = decodeIndexPrimaryKeySuffix(prefix, key);
				if (!pk) {
					malformed = true;
					return false;
				}
				sameValuePks.emplace_back(*pk);
				return true;
			});
			if (!scan) {
				return {Status::StorageError(
					"scanKeysRangeAnchored: index scan failed",
					scan.error()), {}};
			}
			if (malformed) {
				return {
					Status::StorageError(
						"scanKeysRangeAnchored: matching index key is malformed",
						Error(
							errors::ErrorCode::ERR_STORAGE_CORRUPTION,
							"matching key is missing its primary-key suffix")),
					{}};
			}

			// Add steps equal to scanned keys on the anchor value
			query_metrics_.range_scan_steps_total.fetch_add(static_cast<uint64_t>(sameValuePks.size()), std::memory_order_relaxed);

			if (!reversed) {
				// ascending: > anchorPk
				for (const auto& pk : sameValuePks) {
					if (pk > anchorPk) {
						out.emplace_back(pk);
						if (out.size() >= limit) return {Status::OK(), std::move(out)};
					}
				}
			} else {
				// descending: < anchorPk, in umgekehrter Ordnung
				// sameValuePks ist aktuell aufsteigend; wir iterieren rückwärts
				for (auto it = sameValuePks.rbegin(); it != sameValuePks.rend(); ++it) {
					if (*it < anchorPk) {
						out.emplace_back(*it);
						if (out.size() >= limit) return {Status::OK(), std::move(out)};
					}
				}
			}
		}

		// 2) Über die benachbarten Werte hinaus
		//    Für asc: Werte > anchorValue
		//    Für desc: Werte < anchorValue
		{
			std::optional<std::string> lb = lowerValue;
			std::optional<std::string> ub = upperValue;
			bool il = includeLowerValue;
			bool iu = includeUpperValue;

			// An Bounds anpassen, sodass wir nicht außerhalb des gewünschten Bereichs scannen
			if (!reversed) {
				// Start nach anchorValue
				// Falls upperBound < anchorValue, gibt es nichts mehr
				if (ub.has_value() && *ub <= anchorValue && !iu) {
					return {Status::OK(), std::move(out)};
				}
				// setze lb auf anchorValue und überspringe gleiche Werte
				lb = anchorValue;
				il = false; // exklusiv: Werte NACH anchorValue
			} else {
				// descending: Ende vor anchorValue
				if (lb.has_value() && *lb >= anchorValue && !il) {
					return {Status::OK(), std::move(out)};
				}
				// setze ub auf anchorValue und überspringe gleiche Werte
				ub = anchorValue;
				iu = false; // exklusiv: Werte VOR anchorValue
			}

			// Rest auffüllen
			auto [st2, more] = scanKeysRange(table, column, lb, ub, il, iu, limit - out.size() , reversed);
			if (!st2.ok) return {st2, std::vector<std::string>()};

			// Anhängen
			for (const auto& pk : more) {
				out.emplace_back(pk);
				if (out.size() >= limit) {
				  break;
				}
			}
		}

		return {Status::OK(), std::move(out)};
	}

// ────────────────────────────────────────────────────────────────────────────
// Geo-Index: Geohash-Encoding und Geo-Queries
// ────────────────────────────────────────────────────────────────────────────

std::string SecondaryIndexManager::encodeGeohash(double lat, double lon, [[maybe_unused]] int precision) {
	// Normalize to [0, 1]
	double lat_norm = (lat + 90.0) / 180.0;
	double lon_norm = (lon + 180.0) / 360.0;
	
	// Clamp
	lat_norm = std::max(0.0, std::min(1.0, lat_norm));
	lon_norm = std::max(0.0, std::min(1.0, lon_norm));
	
	// Convert to integer coordinates (use full 32 bits for better precision)
	uint64_t lat_bits = static_cast<uint64_t>(lat_norm * 0xFFFFFFFFULL);
	uint64_t lon_bits = static_cast<uint64_t>(lon_norm * 0xFFFFFFFFULL);
	
	// Interleave bits (Z-Order / Morton Code)
	uint64_t morton = 0;
	for (int i = 0; i < 32; ++i) {
		morton |= ((lat_bits & (1ULL << i)) << i) | ((lon_bits & (1ULL << i)) << (i + 1));
	}
	
	// Convert to hex string
	char buf[32];
	snprintf(buf, sizeof(buf), "%016llx", (unsigned long long)morton);
	return std::string(buf);
}

std::pair<double, double> SecondaryIndexManager::decodeGeohash(std::string_view geohash) {
	uint64_t morton = std::strtoull(std::string(geohash).c_str(), nullptr, 16);
	
	uint64_t lat_bits = 0, lon_bits = 0;
	for (int i = 0; i < 32; ++i) {
		if (morton & (1ULL << (i * 2))) {
		  lat_bits |= (1ULL << i);
		}
		if (morton & (1ULL << (i * 2 + 1))) {
		  lon_bits |= (1ULL << i);
		}
	}
	
	double lat_norm = static_cast<double>(lat_bits) / 0xFFFFFFFFULL;
	double lon_norm = static_cast<double>(lon_bits) / 0xFFFFFFFFULL;
	
	double lat = lat_norm * 180.0 - 90.0;
	double lon = lon_norm * 360.0 - 180.0;
	
	return {lat, lon};
}

/**
 * @brief Haversine Distance.
 * @param[in] lat1 Input parameter.
 * @param[in] lon1 Input parameter.
 * @param[in] lat2 Input parameter.
 * @param[in] lon2 Input parameter.
 * @return Return value.
 * @details Calls: themis::geo::haversine_km().
 */
double SecondaryIndexManager::haversineDistance(double lat1, double lon1, double lat2, double lon2) {
	return themis::geo::haversine_km(lat1, lon1, lat2, lon2);
}

std::pair<SecondaryIndexManager::Status, std::vector<std::string>>
SecondaryIndexManager::scanGeoBox(
	std::string_view table,
	std::string_view column,
	double minLat, double maxLat,
	double minLon, double maxLon,
	size_t limit) const {
	
	try {
		if (!hasGeoIndex(table, column)) {
			return {Status::Error("scanGeoBox: Kein Geo-Index für " +
								  std::string(table) + "." + std::string(column)),
					std::vector<std::string>()};
		}
	} catch (const StorageReadException& error) {
		return {secondaryStorageReadFailure("scanGeoBox", error), {}};
	}
	
	// Generate geohash range for bounding box
	std::string minHash = encodeGeohash(minLat, minLon);
	std::string maxHash = encodeGeohash(maxLat, maxLon);
	
	std::vector<std::string> results;
	const std::string prefix = std::string("gidx:") + std::string(table) + ":" + std::string(column) + ":";
	
	size_t count = 0;
	bool malformed = false;
	auto scan = db_.scanPrefix(prefix, [&](std::string_view key,
											 [[maybe_unused]] std::string_view value) {
		if (count >= limit) {
		  return false;
		}
		
		// Extract PK from key: gidx:table:column:geohash:PK
		size_t lastColon = key.rfind(':');
		if (lastColon == std::string_view::npos) {
		  malformed = true;
		  return false;
		}
		
		size_t secondLastColon = key.rfind(':', lastColon - 1);
		if (secondLastColon == std::string_view::npos) {
		  malformed = true;
		  return false;
		}
		
		std::string_view geohash = key.substr(secondLastColon + 1, lastColon - secondLastColon - 1);
		auto [lat, lon] = decodeGeohash(geohash);
		
		// Check if in bounding box
		if (lat >= minLat && lat <= maxLat && lon >= minLon && lon <= maxLon) {
			results.emplace_back(key.substr(lastColon + 1));
			count++;
		}
		return true;
	});
	if (!scan) {
		return {Status::StorageError(
			"scanGeoBox: index scan failed", scan.error()), {}};
	}
	if (malformed) {
		return {
			Status::StorageError(
				"scanGeoBox: matching index key is malformed",
				Error(
					errors::ErrorCode::ERR_STORAGE_CORRUPTION,
					"geo key is missing its primary-key suffix")),
			{}};
	}
	
	return {Status::OK(), std::move(results)};
}

std::pair<SecondaryIndexManager::Status, std::vector<std::string>>
SecondaryIndexManager::scanGeoRadius(
	std::string_view table,
	std::string_view column,
	double centerLat, double centerLon,
	double radiusKm,
	size_t limit) const {
	
	try {
		if (!hasGeoIndex(table, column)) {
			return {Status::Error("scanGeoRadius: Kein Geo-Index für " +
								  std::string(table) + "." + std::string(column)),
					std::vector<std::string>()};
		}
	} catch (const StorageReadException& error) {
		return {secondaryStorageReadFailure("scanGeoRadius", error), {}};
	}
	
	// Approximate bounding box (1 degree ≈ 111 km at equator)
	double latDelta = radiusKm / 111.0;
	double lonDelta = radiusKm / (111.0 * std::cos(centerLat * 3.14159265358979323846 / 180.0));
	
	double minLat = centerLat - latDelta;
	double maxLat = centerLat + latDelta;
	double minLon = centerLon - lonDelta;
	double maxLon = centerLon + lonDelta;
	
	std::vector<std::string> results;
	const std::string prefix = std::string("gidx:") + std::string(table) + ":" + std::string(column) + ":";
	
	size_t count = 0;
	bool malformed = false;
	auto scan = db_.scanPrefix(prefix, [&](std::string_view key,
											 [[maybe_unused]] std::string_view value) {
		if (count >= limit) {
		  return false;
		}
		
		// Extract geohash and PK
		size_t lastColon = key.rfind(':');
		if (lastColon == std::string_view::npos) {
		  malformed = true;
		  return false;
		}
		
		size_t secondLastColon = key.rfind(':', lastColon - 1);
		if (secondLastColon == std::string_view::npos) {
		  malformed = true;
		  return false;
		}
		
		std::string_view geohash = key.substr(secondLastColon + 1, lastColon - secondLastColon - 1);
		auto [lat, lon] = decodeGeohash(geohash);
		
		// Check if in bounding box first (fast filter)
		if (lat < minLat || lat > maxLat || lon < minLon || lon > maxLon) {
		  return true;
		}
		
		// Precise distance check
		double dist = haversineDistance(centerLat, centerLon, lat, lon);
		if (dist <= radiusKm) {
			results.emplace_back(key.substr(lastColon + 1));
			count++;
		}
		return true;
	});
	if (!scan) {
		return {Status::StorageError(
			"scanGeoRadius: index scan failed", scan.error()), {}};
	}
	if (malformed) {
		return {
			Status::StorageError(
				"scanGeoRadius: matching index key is malformed",
				Error(
					errors::ErrorCode::ERR_STORAGE_CORRUPTION,
					"geo key is missing its primary-key suffix")),
			{}};
	}
	
	return {Status::OK(), std::move(results)};
}

// ────────────────────────────────────────────────────────────────────────────
// TTL Cleanup
// ────────────────────────────────────────────────────────────────────────────

std::pair<SecondaryIndexManager::Status, size_t> 
SecondaryIndexManager::cleanupExpiredEntities(std::string_view table, std::string_view column) {
	if (!hasTTLIndex(table, column)) {
		return {Status::Error("cleanupExpiredEntities: Kein TTL-Index für " + std::string(table) + "." + std::string(column)), 0};
	}
	
	// Current timestamp
	auto now = std::chrono::system_clock::now();
	auto epoch = now.time_since_epoch();
	int64_t currentTimestamp = std::chrono::duration_cast<std::chrono::seconds>(epoch).count();
	
	// Scan TTL index for expired entries: ttlidx:table:column:0 bis ttlidx:table:column:{currentTimestamp}
	std::string prefix = makeTTLIndexPrefix(table, column);
	char maxBuf[32];
	snprintf(maxBuf, sizeof(maxBuf), "%020lld", (long long)currentTimestamp);
	const std::string_view upperTimestamp(maxBuf);
	
	std::vector<std::string> expiredPKs;
	bool malformed = false;
	auto batch = db_.createWriteBatch();
	if (!batch || !batch->acquireSecondaryIndexWriteLock()) {
		return {
			Status::InProgress(
				"cleanupExpiredEntities: another secondary-index writer is active"),
			0};
	}
	
	auto scan = db_.scanPrefix(prefix, [&](std::string_view key,
											 [[maybe_unused]] std::string_view val) {
		const auto pk = decodeTTLPrimaryKeySuffix(prefix, key);
		if (!pk) {
			malformed = true;
			return false;
		}
		// The helper validated the fixed-width numeric timestamp.
		// Continue scanning future valid entries so any corruption anywhere
		// in the TTL namespace is found before deletion begins.
		const auto timestamp =
			key.substr(prefix.size(), 20);
		if (timestamp <= upperTimestamp) {
			expiredPKs.emplace_back(*pk);
		}
		return true;
	});
	if (!scan) {
		return {
			Status::StorageError(
				"cleanupExpiredEntities: index scan failed",
				scan.error()),
			0};
	}
	if (malformed) {
		return {
			Status::StorageError(
				"cleanupExpiredEntities: TTL index key is malformed",
				Error(
					errors::ErrorCode::ERR_STORAGE_CORRUPTION,
					"TTL key has invalid timestamp or primary-key suffix")),
			0};
	}

	// Hold the same gate used by entity refreshes from scan through commit.
	// This prevents a refresh from racing between observation and deletion.
	size_t deletedCount = 0;
	for (size_t i = 0; i < expiredPKs.size(); ++i) {
		auto st = erase(table, expiredPKs[i], *batch);
		if (st.ok) {
			deletedCount++;
		} else {
			THEMIS_WARN("cleanupExpiredEntities: Fehler beim Löschen von PK={}: {}", expiredPKs[i], st.message);
			batch->rollback();
			return {std::move(st), 0};
		}
	}
	if (!batch->commit()) {
		return {
			Status::Error(
				"cleanupExpiredEntities: atomic cleanup commit failed"),
			0};
	}
	
	if (deletedCount > 0) {
		THEMIS_INFO("TTL Cleanup: {} abgelaufene Entities gelöscht aus {}.{}", deletedCount, table, column);
	}
	
	return {Status::OK(), deletedCount};
}

// ────────────────────────────────────────────────────────────────────────────
// Fulltext Scan
// ────────────────────────────────────────────────────────────────────────────

// Internal helper: computes BM25 scores for fulltext queries
std::pair<SecondaryIndexManager::Status, std::vector<SecondaryIndexManager::FulltextResult>>
SecondaryIndexManager::computeBM25Scores_(
	std::string_view table,
	std::string_view column,
	std::string_view query,
	size_t limit,
	const ::themis::query::RequestContext& request,
	::themis::query::StopReason* stop_reason
) const {
	if (stop_reason) {
		*stop_reason = ::themis::query::StopReason::None;
	}
	size_t work_since_poll = 0;
	auto pollStop = [&]() {
		const auto reason = request.stopReason();
		if (reason == ::themis::query::StopReason::None) {
			return false;
		}
		if (stop_reason) {
			*stop_reason = reason;
		}
		return true;
	};
	auto pollPeriodically = [&]() {
		return (++work_since_poll & 63U) == 0U && pollStop();
	};
	auto stopped = [&]() {
		const auto reason = stop_reason
			? *stop_reason
			: request.stopReason();
		const char* message = reason == ::themis::query::StopReason::Cancelled
			? "Fulltext search cancelled"
			: "Fulltext search deadline exceeded";
		return std::pair<Status, std::vector<FulltextResult>>{
			Status::Error(message), std::vector<FulltextResult>()};
	};
	if (pollStop()) {
		return stopped();
	}
	std::optional<FulltextConfig> configOpt;
	try {
		if (!hasFulltextIndex(table, column)) {
			return {Status::Error(
				"computeBM25Scores_: Kein Fulltext-Index für " +
				std::string(table) + "." + std::string(column)),
				std::vector<FulltextResult>()};
		}
		configOpt = getFulltextConfig(table, column);
	} catch (const StorageReadException& error) {
		return {secondaryStorageReadFailure(
			"computeBM25Scores_", error), {}};
	}

	// Parse phrases and tokenize the query without quoted phrases.
	if (!configOpt) {
		return {Status::Error("computeBM25Scores_: invalid fulltext metadata"),
			std::vector<FulltextResult>()};
	}
	auto config = *configOpt;
	auto parsePhrases = [](std::string_view q) {
		std::vector<std::string> phrases = {};

		phrases.reserve(std::max<size_t>(1,q.size() / 16));
		std::string cleaned = {};
		cleaned.reserve(q.size());
		bool in_quotes = false;
		std::string current = {};
		current.reserve(std::min<size_t>(q.size(), 64));
		for (size_t i = 0; i < q.size(); ++i) {
			char c = q[i];
			if (c == '"') {
				if (in_quotes) {
					if (!current.empty()) { phrases.emplace_back(current); current.clear(); }
					in_quotes = false;
				} else {
					in_quotes = true;
				}
				continue;
			}
			if (in_quotes) {
			  current.push_back(c);
			} else {
			  cleaned.push_back(c);
			}
		}
		return std::pair{phrases, cleaned};
	};
	auto [phrases, cleanedQuery] = parsePhrases(query);
	auto tokens = tokenize(cleanedQuery, config);
	std::vector<std::unordered_set<std::string>> tokenResults;
	tokenResults.reserve(tokens.size());
	if (tokens.empty() && !phrases.empty()) {
		// Fallback: use tokens from phrases to generate candidates
		std::string concat = {};
		concat.reserve(cleanedQuery.size() + query.size() );
		for (size_t i = 0; i < phrases.size(); ++i) {
			if (i) {
			  concat.push_back(' ');
			}
			concat += phrases[i];
		}
		tokens = tokenize(concat, config);
		tokenResults.reserve(tokens.size());
	}
	
	if (tokens.empty()) {
		if (pollStop()) {
			return stopped();
		}
		return {Status::OK(), std::vector<FulltextResult>()};
	}
	
	// For each token, get PKs from inverted index (doc frequency sets)
	for (const auto& token : tokens) {
		if (pollStop()) {
			return stopped();
		}
		std::string prefix = makeFulltextIndexPrefix(table, column, token);
		std::unordered_set<std::string> pks;
		bool scan_stopped = false;
		bool malformed = false;
		auto scan = db_.scanPrefix(prefix, [&](std::string_view key,
												[[maybe_unused]] std::string_view val) {
			if (pollPeriodically()) {
				scan_stopped = true;
				return false;
			}
			// Extract PK from ftidx:table:column:token:PK
			const auto pk = decodeIndexPrimaryKeySuffix(prefix, key);
			if (!pk) {
				malformed = true;
				return false;
			}
			pks.insert(*pk);
			return true;
		});
		if (scan_stopped || pollStop()) {
			return stopped();
		}
		if (!scan) {
			return {Status::StorageError(
				"computeBM25Scores_: index scan failed", scan.error()), {}};
		}
		if (malformed) {
			return {
				Status::StorageError(
					"computeBM25Scores_: matching posting key is malformed",
					Error(
						errors::ErrorCode::ERR_STORAGE_CORRUPTION,
						"posting key is missing its primary-key suffix")),
				{}};
		}
		
		tokenResults.emplace_back(std::move(pks));
	}
	
	// Intersect all sets (AND logic)
	if (tokenResults.empty()) {
		if (pollStop()) {
			return stopped();
		}
		return {Status::OK(), std::vector<FulltextResult>()};
	}

	if (pollStop()) {
		return stopped();
	}

	std::unordered_set<std::string> intersectionSet = tokenResults.front();
	for (size_t i = 1; i < tokenResults.size(); ++i) {
		if (pollStop()) {
			return stopped();
		}
		std::unordered_set<std::string> intersection = {};

		intersection.reserve(std::min(intersectionSet.size(), tokenResults[i].size()));
		for (const auto& pk : intersectionSet) {
			if (pollPeriodically()) {
				return stopped();
			}
			if (tokenResults[i].count(pk)) {
				intersection.insert(pk);
			}
		}
		intersectionSet = std::move(intersection);
		if (intersectionSet.empty()) {
			break;
		}
	}

	// Optional phrase verification on original field text (no positions stored)
	if (!phrases.empty()) {
		// Pre-normalize phrases once outside the per-candidate loop to avoid
		// redundant normalization on every outer iteration (O(n²) reduction).
		std::vector<std::string> normalizedPhrases = {};

		normalizedPhrases.reserve(phrases.size());
		for (auto ph : phrases) {
			if (pollPeriodically()) {
				return stopped();
			}
			if (config.normalize_umlauts) {
			  ph = utils::Normalizer::normalizeUmlauts(ph);
			}
			std::transform(ph.begin(), ph.end(), ph.begin(), [](unsigned char c){ return std::tolower(c); });
			normalizedPhrases.push_back(std::move(ph));
		}

		std::vector<std::string> toErase = {};

		toErase.reserve(intersectionSet.size());
		for (const auto& pk : intersectionSet) {
			if (pollPeriodically()) {
				return stopped();
			}
			auto pkey = KeySchema::makeRelationalKey(table, pk);
			std::optional<std::vector<uint8_t>> blob;
			try {
				blob = checkedSecondaryRead(db_, pkey);
			} catch (const StorageReadException& error) {
				return {secondaryStorageReadFailure(
					"computeBM25Scores_: entity read", error), {}};
			}
			if (!blob || blob->empty()) {
				return {Status::Error("computeBM25Scores_: Entity fehlt für PK=" + pk), {}};
			}
			bool keep = false;
			try {
				// Use BaseEntity deserialization to reliably access field values
				BaseEntity::Blob beBlob(blob->begin(), blob->end());
				BaseEntity entity = BaseEntity::deserialize(pk, beBlob);
				auto maybeVal = entity.extractField(column);
				if (maybeVal.has_value()) {
					std::string field = scalarIndexText(*maybeVal);
					if (config.normalize_umlauts) {
					  field = utils::Normalizer::normalizeUmlauts(field);
					}
					std::transform(field.begin(), field.end(), field.begin(), [](unsigned char c){ return std::tolower(c); });
					bool allFound = true;
					for (const auto& ph : normalizedPhrases) {
						if (pollPeriodically()) {
							return stopped();
						}
						if (field.find(ph) == std::string::npos) { allFound = false; break; }
					}
					keep = allFound;
				}
			} catch (...) {
				return {Status::Error(
					"computeBM25Scores_: Deserialisierung fehlgeschlagen für PK=" + pk), {}};
			}
			if (!keep) {
			  toErase.emplace_back(pk);
			}
		}
		for (const auto& pk : toErase) {
		  if (pollPeriodically()) {
			return stopped();
		  }
		  intersectionSet.erase(pk);
		}
		if (intersectionSet.empty()) {
			if (pollStop()) {
				return stopped();
			}
			return {Status::OK(), std::vector<FulltextResult>()};
		}
	}

	// BM25 Ranking über die Schnittmenge berechnen
	// Annahmen (v1 minimal):
	// - N ~ Anzahl Dokumente im Kandidaten-Universum (Vereinigung aller Token-Sets)
	// - avgdl ~ durchschnittliche DocLength über die Kandidaten (Vereinigung)
	std::unordered_set<std::string> universe;
	size_t universe_hint = 0;
	for (const auto& s : tokenResults) {
		if (pollStop()) {
			return stopped();
		}
		universe_hint += s.size();
	}
	universe.reserve(universe_hint);
	for (const auto& s : tokenResults) {
		for (const auto& pk : s) {
			if (pollPeriodically()) {
				return stopped();
			}
		  universe.insert(pk);
		}
	}
	const double N = static_cast<double>(std::max<size_t>(1,universe.size()));

	// DocLength laden für Kandidaten (für avgdl)
	std::unordered_map<std::string, double> docLen = {};

	docLen.reserve(universe.size());
	double totalLen = 0.0;
	for (const auto& pk : universe) {
		if (pollPeriodically()) {
			return stopped();
		}
		const std::string dkey = makeFulltextDocLenKey(table, column, pk);
		std::optional<std::vector<uint8_t>> v;
		try {
			v = checkedSecondaryRead(db_, dkey);
		} catch (const StorageReadException& error) {
			return {secondaryStorageReadFailure(
				"computeBM25Scores_: document-length read", error), {}};
		}
		if (!v || v->empty()) {
			return {Status::Error(
				"computeBM25Scores_: missing document length for PK=" + pk),
				{}};
		}
		double dl = 0.0;
		{
			std::string s(reinterpret_cast<const char*>(v->data()), v->size());
			std::size_t parsed = 0;
			try {
				dl = static_cast<double>(std::stoull(s, &parsed));
			} catch (...) {
				parsed = 0;
			}
			if (parsed != s.size()) {
				return {Status::Error(
					"computeBM25Scores_: malformed document length for PK=" + pk),
					{}};
			}
		}
		docLen.emplace(pk, dl);
		totalLen += dl;
	}
	const double avgdl = (universe.empty() ? 1.0 : std::max(1.0, totalLen / static_cast<double>(universe.size())));

	// Vorbereiten: df je Token
	std::vector<double> dfs = {};

	dfs.reserve(tokens.size());
	for (const auto& s : tokenResults) {
	  if (pollPeriodically()) {
		return stopped();
	  }
	  dfs.emplace_back(static_cast<double>(s.size()));
	}

	// BM25 Parameter
	const double k1 = 1.2;
	const double b = 0.75;

	// Score für jede PK in der Schnittmenge berechnen
	std::vector<FulltextResult> scored = {};

	scored.reserve(intersectionSet.size());
	for (const auto& pk : intersectionSet) {
		if (pollPeriodically()) {
			return stopped();
		}
		const auto itLen = docLen.find(pk);
		double dl = (itLen != docLen.end()) ? itLen->second : 0.0;
		double s = 0.0;
		for (size_t i = 0; i < tokens.size(); ++i) {
			if (pollPeriodically()) {
				return stopped();
			}
			const auto& token = tokens[i];
			const double df = std::max(1.0, dfs[i]);
			// IDF wie BM25 mit +1 Stabilisierung
			double idf = std::log((N - df + 0.5) / (df + 0.5) + 1.0);
			// tf laden
			const std::string tfKey = makeFulltextTFKey(table, column, token, pk);
			std::optional<std::vector<uint8_t>> tfv;
			try {
				tfv = checkedSecondaryRead(db_, tfKey);
			} catch (const StorageReadException& error) {
				return {secondaryStorageReadFailure(
					"computeBM25Scores_: term-frequency read", error), {}};
			}
			if (!tfv || tfv->empty()) {
				return {Status::Error(
					"computeBM25Scores_: missing term frequency for PK=" + pk),
					{}};
			}
			double tf = 0.0;
			{
				std::string sTF(reinterpret_cast<const char*>(tfv->data()),
								tfv->size());
				std::size_t parsed = 0;
				try {
					tf = static_cast<double>(std::stoul(sTF, &parsed));
				} catch (...) {
					parsed = 0;
				}
				if (parsed != sTF.size()) {
					return {Status::Error(
						"computeBM25Scores_: malformed term frequency for PK=" +
						pk), {}};
				}
			}
			double denom = tf + k1 * (1.0 - b + b * (dl / avgdl));
			if (denom <= 0.0) denom = tf + k1; // Guard
			double term = idf * ((tf * (k1 + 1.0)) / denom);
			s += term;
		}
		scored.emplace_back(FulltextResult{pk, s});
	}

	if (pollStop()) {
		return stopped();
	}
	// Sortieren nach Score absteigend
	std::sort(scored.begin(), scored.end(), [](const FulltextResult& a, const FulltextResult& b){
		return a.score > b.score;
	});
	if (pollStop()) {
		return stopped();
	}

	// Top-k Ergebnisse extrahieren
	std::vector<FulltextResult> finalResults = {};

	const size_t topk = std::min(scored.size(), limit);
	finalResults.reserve(topk);
	finalResults.insert(
		finalResults.end(),
		std::make_move_iterator(scored.begin()),
		std::make_move_iterator(scored.begin() + static_cast<std::ptrdiff_t>(topk))
	);

	return {Status::OK(), std::move(finalResults)};
}

// Public API: returns PKs only (deprecated, use scanFulltextWithScores for scores)
std::pair<SecondaryIndexManager::Status, std::vector<std::string>>
SecondaryIndexManager::scanFulltext(
	std::string_view table,
	std::string_view column,
	std::string_view query,
	size_t limit
) const {
	auto [status, results] = computeBM25Scores_(table, column, query, limit);
	if (!status.ok) {
		return {status, std::vector<std::string>()};
	}
	
	std::vector<std::string> pks = {};

	pks.reserve(results.size());
	for (const auto& result : results) {
		pks.emplace_back(result.pk);
	}
	
	return {Status::OK(), std::move(pks)};
}

// Public API: returns PKs with BM25 scores
std::pair<SecondaryIndexManager::Status, std::vector<SecondaryIndexManager::FulltextResult>>
SecondaryIndexManager::scanFulltextWithScores(
	std::string_view table,
	std::string_view column,
	std::string_view query,
	size_t limit
) const {
	return computeBM25Scores_(table, column, query, limit);
}

std::pair<SecondaryIndexManager::Status, std::vector<SecondaryIndexManager::FulltextResult>>
SecondaryIndexManager::scanFulltextWithScores(
	std::string_view table,
	std::string_view column,
	std::string_view query,
	size_t limit,
	const ::themis::query::RequestContext& request,
	::themis::query::StopReason* stop_reason
) const {
	return computeBM25Scores_(table, column, query, limit, request, stop_reason);
}

// Phrase search: exact phrase matching with position awareness
std::pair<SecondaryIndexManager::Status, std::vector<SecondaryIndexManager::FulltextResult>>
SecondaryIndexManager::scanFulltextPhrase(
	std::string_view table,
	std::string_view column,
	std::string_view phrase,
	size_t limit
) const {
	std::optional<FulltextConfig> configOpt;
	try {
		if (!hasFulltextIndex(table, column)) {
			return {Status::Error(
				"scanFulltextPhrase: No fulltext index for " +
				std::string(table) + "." + std::string(column)),
				std::vector<FulltextResult>()};
		}
		configOpt = getFulltextConfig(table, column);
	} catch (const StorageReadException& error) {
		return {secondaryStorageReadFailure("scanFulltextPhrase", error), {}};
	}
	
	if (phrase.empty()) {
		return {Status::OK(), std::vector<FulltextResult>()};
	}
	
	if (!configOpt) {
		return {Status::Error("scanFulltextPhrase: invalid fulltext metadata"),
			std::vector<FulltextResult>()};
	}
	const auto& config = *configOpt;
	auto tokens = tokenize(phrase, config);
	
	if (tokens.empty()) {
		return {Status::OK(), std::vector<FulltextResult>()};
	}
	
	// Get candidate documents that contain all tokens
	std::vector<std::unordered_set<std::string>> tokenResults;
	tokenResults.reserve(tokens.size());
	for (const auto& token : tokens) {
		std::string prefix = makeFulltextIndexPrefix(table, column, token);
		std::unordered_set<std::string> pks;
		bool malformed = false;
		
		auto scan = db_.scanPrefix(prefix, [&pks, &prefix, &malformed](std::string_view key,
												[[maybe_unused]] std::string_view val) {
			const auto pk = decodeIndexPrimaryKeySuffix(prefix, key);
			if (!pk) {
				malformed = true;
				return false;
			}
			pks.insert(*pk);
			return true;
		});
		if (!scan) {
			return {Status::StorageError(
				"scanFulltextPhrase: index scan failed", scan.error()), {}};
		}
		if (malformed) {
			return {Status::StorageError(
				"scanFulltextPhrase: matching posting key is malformed",
				Error(
					errors::ErrorCode::ERR_STORAGE_CORRUPTION,
					"posting key is missing its primary-key suffix")), {}};
		}
		
		tokenResults.emplace_back(std::move(pks));
	}
	
	// Intersect all sets (AND logic)
	if (tokenResults.empty()) {
		return {Status::OK(), std::vector<FulltextResult>()};
	}
	
	std::unordered_set<std::string> candidates = tokenResults[0];
	for (size_t i = 1; i < tokenResults.size(); ++i) {
		std::unordered_set<std::string> intersection = {};

		for (const auto& pk : candidates) {
			if (tokenResults[i].count(pk)) {
				intersection.insert(pk);
			}
		}
		candidates = std::move(intersection);
	}
	
	if (candidates.empty()) {
		return {Status::OK(), std::vector<FulltextResult>()};
	}
	
	// Verify exact phrase match by checking original document
	std::vector<FulltextResult> results;
	std::string phraseNorm = std::string(phrase);
	if (config.normalize_umlauts) {
		phraseNorm = utils::Normalizer::normalizeUmlauts(phraseNorm);
	}
	std::transform(phraseNorm.begin(), phraseNorm.end(), phraseNorm.begin(), 
		[](unsigned char c){ return std::tolower(c); });
	
	for (const auto& pk : candidates) {
		auto pkey = KeySchema::makeRelationalKey(table, pk);
		std::optional<std::vector<uint8_t>> blob;
		try {
			blob = checkedSecondaryRead(db_, pkey);
		} catch (const StorageReadException& error) {
			return {secondaryStorageReadFailure(
				"scanFulltextPhrase: entity read", error), {}};
		}
		if (!blob || blob->empty()) {
			return {Status::Error("scanFulltextPhrase: Entity fehlt für PK=" + pk), {}};
		}
		try {
			BaseEntity::Blob beBlob(blob->begin(), blob->end());
			BaseEntity entity = BaseEntity::deserialize(pk, beBlob);
			auto maybeVal = entity.extractField(column);

			if (maybeVal.has_value()) {
				std::string field = scalarIndexText(*maybeVal);
				if (config.normalize_umlauts) {
					field = utils::Normalizer::normalizeUmlauts(field);
				}
				std::transform(field.begin(), field.end(), field.begin(),
					[](unsigned char c){ return std::tolower(c); });
				
				// Check if exact phrase exists in the field
				if (field.find(phraseNorm) != std::string::npos) {
					// Simple scoring: 1.0 for exact match, could be enhanced with position/proximity
					results.emplace_back(FulltextResult{pk, 1.0});
				}
			}
		} catch (...) {
			return {Status::Error(
				"scanFulltextPhrase: Deserialisierung fehlgeschlagen für PK=" + pk), {}};
		}
		
		if (results.size() >= limit) {
			break;
		}
	}
	
	return {Status::OK(), std::move(results)};
}

// Helper function to calculate Levenshtein distance
namespace {
	/**
	 * @brief Levenshtein Distance.
	 * @param[in] s1 Input parameter.
	 * @param[in] s2 Input parameter.
	 * @return Return value.
	 * @details Calls: size(), dp(), std::min().
	 */
	int levenshteinDistance(const std::string& s1, const std::string& s2) {
		const size_t m = s1.size();
		const size_t n = s2.size();
		
		if (m == 0) {
		  return static_cast<int>(n);
		}
		if (n == 0) {
		  return static_cast<int>(m);
		}
		
		std::vector<std::vector<int>> dp(m + 1, std::vector<int>(n + 1));
		
		for (size_t i = 0; i <= m; ++i) {
		  dp[i][0] = static_cast<int>(i);
		}
		for (size_t j = 0; j <= n; ++j) {
		  dp[0][j] = static_cast<int>(j);
		}
		
		for (size_t i = 1; i <= m; ++i) {
			for (size_t j = 1; j <= n; ++j) {
				int cost = (s1[static_cast<int>(i - 1)] == s2[static_cast<int>(j - 1)]) ? 0 : 1;
				dp[i][j] = std::min({
					dp[static_cast<int>(i - 1)][j] + 1,      // deletion
					dp[i][static_cast<int>(j - 1)] + 1,      // insertion
					dp[static_cast<int>(i - 1)][static_cast<int>(j - 1)] + cost  // substitution
				});
			}
		}
		
		return dp[m][n];
	}
}

// Fuzzy search: Levenshtein distance-based similarity matching
std::pair<SecondaryIndexManager::Status, std::vector<SecondaryIndexManager::FulltextResult>>
SecondaryIndexManager::scanFulltextFuzzy(
	std::string_view table,
	std::string_view column,
	std::string_view query,
	int maxDistance,
	size_t limit
) const {
	std::optional<FulltextConfig> configOpt;
	try {
		if (!hasFulltextIndex(table, column)) {
			return {Status::Error(
				"scanFulltextFuzzy: No fulltext index for " +
				std::string(table) + "." + std::string(column)),
				std::vector<FulltextResult>()};
		}
		configOpt = getFulltextConfig(table, column);
	} catch (const StorageReadException& error) {
		return {secondaryStorageReadFailure("scanFulltextFuzzy", error), {}};
	}
	
	if (query.empty() || maxDistance < 0) {
		return {Status::OK(), std::vector<FulltextResult>()};
	}
	
	if (!configOpt) {
		return {Status::Error("scanFulltextFuzzy: invalid fulltext metadata"),
			std::vector<FulltextResult>()};
	}
	const auto& config = *configOpt;
	auto queryTokens = tokenize(query, config);
	
	if (queryTokens.empty()) {
		return {Status::OK(), std::vector<FulltextResult>()};
	}
	
	// For fuzzy search, we need to scan tokens in the index and find similar ones
	// Optimization: Scan index once and check all query tokens
	std::unordered_map<std::string, std::unordered_set<std::string>> tokenToDocs;
	std::unordered_map<std::string, double> pkScores;
	
	// Scan all fulltext index entries for this table/column once
	std::string prefix = "ftidx:" + std::string(table) + ":" + std::string(column) + ":";
	
	// Single scan: collect similar tokens and their documents
	bool malformed = false;
	auto scan = db_.scanPrefix(prefix, [&](std::string_view key,
											 [[maybe_unused]] std::string_view val) {
		/**
		 * @brief Extract token from ftidx:table:column:token:pk
		 * @param[in] key Input parameter.
		 * @return Return value.
		 */
		const std::string_view suffix = key.substr(prefix.size());
		const auto pk_separator = suffix.find(':');
		if (pk_separator == std::string_view::npos ||
			pk_separator + 1 >= suffix.size()) {
			malformed = true;
			return false;
		}
		const std::string token(suffix.substr(0, pk_separator));
		const std::string pk(suffix.substr(pk_separator + 1));

		// Check token against all query tokens
		for (const auto& queryToken : queryTokens) {
			int distance = levenshteinDistance(queryToken, token);
			if (distance <= maxDistance) {
				tokenToDocs[token].insert(pk);

				// Update score: better distance = higher score
				double score = 1.0 / (1.0 + distance);
				auto it = pkScores.find(pk);
				if (it == pkScores.end()) {
					pkScores[pk] = score;
				} else {
					it->second = std::max(it->second, score);
				}
			}
		}
		return true;
	});
	if (!scan) {
		return {Status::StorageError(
			"scanFulltextFuzzy: index scan failed", scan.error()), {}};
	}
	if (malformed) {
		return {Status::StorageError(
			"scanFulltextFuzzy: matching posting key is malformed",
			Error(
				errors::ErrorCode::ERR_STORAGE_CORRUPTION,
				"posting key is missing its primary-key suffix")), {}};
	}
	
	// Convert to results with scores
	std::vector<FulltextResult> results = {};

	results.reserve(pkScores.size());
	
	for (const auto& [pk, score] : pkScores) {
		results.emplace_back(FulltextResult{pk, score});
	}
	
	// Sort by score descending
	std::sort(results.begin(), results.end(), [](const FulltextResult& a, const FulltextResult& b) {
		return a.score > b.score;
	});
	
	// Return top-k results
	if (results.size() > limit) {
		results.resize(limit);
	}
	
	return {Status::OK(), std::move(results)};
}

/**
 * @brief Is Null Or Empty.
 * @param[in] value Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: has_value(), empty().
 */
bool SecondaryIndexManager::isNullOrEmpty_(const std::optional<std::string>& value) {
	if (!value.has_value()) {
		return true;
	}
	const std::string text = scalarIndexText(*value);
	return text.empty() ||
	       (text == "null" &&
	        !((*value).size() >= 2 && (*value)[1] == ':'));
}

/**
 * @brief Tokenizer: Whitespace-based, converts to lowercase
 * @param[in] text Input parameter.
 * @return Return value.
 * @details Calls: reserve(), size(), std::isspace(), std::ispunct(), empty(), std::transform(), begin(), end().
 */
std::vector<std::string> SecondaryIndexManager::tokenize(std::string_view text) {
	const std::string decoded = scalarIndexText(text);
	text = decoded;
	std::vector<std::string> tokens = {};

	tokens.reserve(std::max<size_t>(1,text.size() / 5));
	std::string current = {};
	current.reserve(std::min<size_t>(text.size(), 32));
	
	for (char c : text) {
		if (std::isspace(static_cast<unsigned char>(c)) || std::ispunct(static_cast<unsigned char>(c))) {
			if (!current.empty()) {
				// Convert to lowercase
				std::transform(current.begin(), current.end(), current.begin(),
					[](unsigned char c) { return std::tolower(c); });
				tokens.emplace_back(std::move(current));
			}
		} else {
			current += c;
		}
	}
	
	// Don't forget last token
	if (!current.empty()) {
		std::transform(current.begin(), current.end(), current.begin(),
			[](unsigned char c) { return std::tolower(c); });
		tokens.emplace_back(std::move(current));
	}
	
	return tokens;
}

/**
 * @brief Tokenizer with Stemming support
 * @param[in] text Input parameter.
 * @param[in] config Input parameter.
 * @return Return value.
 * @details Calls: utils::Normalizer::normalizeUmlauts(), empty(), std::string_view(), utils::Stopwords::defaults(), utils::Stopwords::merge(), erase(), std::remove_if(), begin().
 */
std::vector<std::string> SecondaryIndexManager::tokenize(std::string_view text, const FulltextConfig& config) {
	// Optional: normalize umlauts/ß for German-like content before tokenization
	std::string normalized = {};
	if (config.normalize_umlauts) {
		normalized = utils::Normalizer::normalizeUmlauts(text);
	}
	// First tokenize normally (lowercase + whitespace split)
	std::vector<std::string> tokens = tokenize(normalized.empty() ? text : std::string_view(normalized));
	
	// Remove stopwords if enabled
	if (config.stopwords_enabled) {
		auto base = utils::Stopwords::defaults(config.language);
		auto sw = utils::Stopwords::merge(base, config.stopwords);
		tokens.erase(std::remove_if(tokens.begin(), tokens.end(), [&]([[maybe_unused]] const std::string& t){
			return sw.find(t) != sw.end();
		}), tokens.end());
	}

	// Apply stemming if enabled
	if (config.stemming_enabled) {
		auto lang = utils::Stemmer::parseLanguage(config.language);
		for (auto& token : tokens) {
			token = utils::Stemmer::stem(token, lang);
		}
	}
	
	return tokens;
}

// =============================================================================
// Index Statistics & Maintenance
// =============================================================================

/**
 * @brief Get All Index Stats.
 * @param[in] table Input parameter.
 * @return Return value.
 * @details Calls: scanPrefix(), keyStr(), find(), substr(), resize(), insert(), scanMetaPrefix(), reserve().
 */
std::vector<SecondaryIndexManager::IndexStats> SecondaryIndexManager::getAllIndexStats(const std::string& table) {
	std::vector<SecondaryIndexManager::IndexStats> allStats;
	std::unordered_set<std::string> processedColumns;
	
	// Scan all meta-key prefixes and collect unique table:column combinations
	auto scanMetaPrefix = [&]([[maybe_unused]] const std::string& metaPrefix) {
		std::string prefix = metaPrefix + table + ":";
		db_.scanPrefix(prefix, [&](std::string_view key, [[maybe_unused]] std::string_view val) {
			// Extract column from key (format: "prefix:table:column")
			std::string keyStr(key);
			size_t firstColon = keyStr.find(':');
			if (firstColon != std::string::npos) {
				size_t secondColon = keyStr.find(':', firstColon + 1);
				if (secondColon != std::string::npos) {
					std::string column = keyStr.substr(secondColon + 1);
					
					// Remove any trailing parts (e.g., composite column suffixes)
					size_t thirdColon = column.find(':');
					if (thirdColon != std::string::npos) {
						column.resize(thirdColon);
					}
					
					processedColumns.insert(column);
				}
			}
			return true;
		});
	};
	
	// Scan all index meta-key types
	scanMetaPrefix("idxmeta:");
	scanMetaPrefix("ridxmeta:");
	scanMetaPrefix("sidxmeta:");
	scanMetaPrefix("gidxmeta:");
	scanMetaPrefix("ttlidxmeta:");
	scanMetaPrefix("ftidxmeta:");
	scanMetaPrefix("cidxmeta:");
	scanMetaPrefix("pidxmeta:");
	
	// Get stats for each unique column
	allStats.reserve(processedColumns.size());
	for (const auto& column : processedColumns) {
		allStats.emplace_back(getIndexStats(table, column));
	}
	
	return allStats;
}

/**
 * @brief Rebuild an index atomically while retaining the currently published generation.
 * @return Status describing completion or failure.
 */
SecondaryIndexManager::Status
SecondaryIndexManager::rebuildIndex(const std::string& table, const std::string& column) {
    return rebuildIndex(table, column, nullptr);
}

SecondaryIndexManager::Status
SecondaryIndexManager::rebuildIndex(const std::string& table, const std::string& column,
                                     std::function<bool(size_t, size_t)> progress) {
    auto status = rebuildIndexOnline(table, column, 0, std::move(progress));
    if (status.ok) {
        rebuild_metrics_.online_rebuild_count.fetch_sub(
            1, std::memory_order_relaxed);
        rebuild_metrics_.rebuild_count.fetch_add(
            1, std::memory_order_relaxed);
    } else if (status.message.starts_with("rebuildIndexOnline:")) {
        status.message.replace(0, std::string_view("rebuildIndexOnline").size(),
                               "rebuildIndex");
    }
    return status;
}
// Online rebuild: keeps the live index available for reads throughout the scan phase.
// New entries are written under a shadow prefix ("__rb__:<livePrefix>"). After the scan
// completes, a single atomic WriteBatch deletes the stale live entries and promotes the
// shadow entries to the live prefix, minimising the window where reads are affected.
SecondaryIndexManager::Status
SecondaryIndexManager::rebuildIndexOnline(
	const std::string& table, const std::string& column,
	uint32_t throttle_us,
	std::function<bool(size_t,size_t)> progress) {
	const auto metadata = validatedMetadata_(table);
	if (!metadata) {
		return Status::StorageError(
			"rebuildIndexOnline: invalid index metadata", metadata.error());
	}
	const auto& indexMetadata = metadata.value();
	auto start_time = std::chrono::steady_clock::now();
	auto publicationBatch = db_.createWriteBatch();
	if (!publicationBatch) {
		return Status::Error(
			"rebuildIndexOnline: failed to create atomic publication batch");
	}
	// Keep entity/index writers out for the whole build.  They use the same
	// RocksDB secondary-index writer gate for direct, batch, and MVCC writes.
	// Failure after this point is safe: the live index is untouched and the
	// batch destructor releases the gate.
	if (!publicationBatch->acquireSecondaryIndexWriteLock()) {
		return Status::InProgress(
			"rebuildIndexOnline: another secondary-index rebuild or writer is in progress");
	}

	try {

	// Step 1: Determine index type and live prefix (mirrors rebuildIndex logic)
	std::string indexType = {};
	std::string livePrefix = {};

	if (checkedSecondaryRead(db_, makeTTLIndexMetaKey(table, column)).has_value()) {
		indexType = "ttl";
		livePrefix = std::string("ttlidx:") + table + ":" + column + ":";
	} else if (checkedSecondaryRead(db_, makeFulltextIndexMetaKey(table, column)).has_value()) {
		indexType = "fulltext";
		livePrefix = std::string("ftidx:") + table + ":" + column + ":";
	} else if (checkedSecondaryRead(db_, makeGeoIndexMetaKey(table, column)).has_value()) {
		indexType = "geo";
		livePrefix = std::string("gidx:") + table + ":" + column + ":";
	} else if (checkedSecondaryRead(db_, makeSparseIndexMetaKey(table, column)).has_value()) {
		indexType = "sparse";
		livePrefix = std::string("sidx:") + table + ":" + column + ":";
	} else if (checkedSecondaryRead(db_, makeRangeIndexMetaKey(table, column)).has_value()) {
		indexType = "range";
		livePrefix = std::string("ridx:v1:") + table + ":" + column + ":";
	} else if (column.find('+') != std::string::npos) {
		std::vector<std::string> cols;
		size_t pos = 0;
		while (pos < column.size()) {
			size_t p = column.find('+', pos);
			if (p == std::string::npos) {
			  p = column.size();
			}
			cols.emplace_back(column.substr(pos, p - pos));
			pos = p + 1;
		}
		if (checkedSecondaryRead(db_, makeCompositeIndexMetaKey(table, cols)).has_value()) {
			indexType = "composite";
			livePrefix = std::string("idx:") + table + ":" + column + ":";
		} else {
			return Status::Unsupported("rebuildIndexOnline: no index found for " +
									   table + "." + column);
		}
	} else if (checkedSecondaryRead(db_, makeIndexMetaKey(table, column)).has_value()) {
		indexType = "regular";
		livePrefix = std::string("idx:") + table + ":" + column + ":";
	} else if (checkedSecondaryRead(db_, makePartialIndexMetaKey(table, column)).has_value()) {
		indexType = "partial";
		livePrefix = std::string("pidx:") + table + ":" + column + ":";
	} else {
		return Status::Unsupported("rebuildIndexOnline: no index found for " +
								   table + "." + column);
	}

	const bool uniqueIndex =
		(indexType == "regular" &&
		 indexMetadata.regular_unique.contains(column) &&
		 indexMetadata.regular_unique.at(column)) ||
		(indexType == "sparse" &&
		 indexMetadata.sparse_unique.contains(column) &&
		 indexMetadata.sparse_unique.at(column)) ||
		(indexType == "partial" &&
		 indexMetadata.partial_unique.contains(column) &&
		 indexMetadata.partial_unique.at(column)) ||
		(indexType == "composite" &&
		 indexMetadata.composite_unique.contains(column) &&
		 indexMetadata.composite_unique.at(column));

	// Step 2: Shadow prefix – all new entries are written here during the scan.
	// Fulltext also publishes its BM25 term-frequency and document-length
	// families as one generation.
	const std::string shadowPrefix = "__rb__:" + livePrefix;
	std::vector<std::string> livePrefixes{livePrefix};
	std::vector<std::string> shadowPrefixes{shadowPrefix};
	if (indexType == "fulltext") {
		livePrefixes.emplace_back(
			"fttf:" + table + ":" + column + ":");
		livePrefixes.emplace_back(
			"ftdlen:" + table + ":" + column + ":");
		shadowPrefixes.emplace_back("__rb__:" + livePrefixes[1]);
		shadowPrefixes.emplace_back("__rb__:" + livePrefixes[2]);
	} else if (indexType == "range") {
		livePrefixes.emplace_back(
			"ridx:" + table + ":" + column + ":");
	}

	// Step 3: Remove any stale shadow entries from a previously interrupted online rebuild
	{
		for (const auto& prefix : shadowPrefixes) {
			std::vector<std::string> stale;
			const auto staleScan = db_.scanPrefix(
				prefix,
				[&stale](std::string_view k, std::string_view) {
					stale.emplace_back(k);
					return true;
				});
			if (!staleScan) {
				return Status::Error(
					"rebuildIndexOnline: stale shadow scan failed: " +
					staleScan.error().message());
			}
			for (const auto& k : stale) {
				if (!db_.del(k)) {
					return Status::Error(
						"rebuildIndexOnline: failed to remove stale shadow key '" +
						k + "'");
				}
			}
		}
	}

	// Step 4: Count entities for progress reporting
	const std::string entityPrefix = KeySchema::makeRelationalKey(table, "");
	auto snapshotResult = db_.createSnapshot();
	if (!snapshotResult) {
		return Status::Error("rebuildIndexOnline: entity snapshot failed: " +
							 snapshotResult.error().message());
	}
	auto scanSnapshotPrefix =
		[this, &snapshotResult](std::string_view prefix,
								const RocksDBWrapper::ScanCallback& callback) -> Status {
		auto iteratorResult = db_.newSafeIterator(snapshotResult.value());
		if (!iteratorResult) {
			return Status::Error("failed to create snapshot iterator: " +
								 iteratorResult.error().message());
		}
		auto iterator = std::move(iteratorResult.value());
		iterator.Seek(std::string(prefix));
		while (iterator.Valid() && iterator.key().starts_with(prefix)) {
			if (!callback(iterator.key(), iterator.value())) {
				return Status::OK();
			}
			iterator.Next();
		}
		const auto terminal = iterator.status();
		if (!terminal) {
			return Status::Error("snapshot iterator failed: " +
								 terminal.error().message());
		}
		return Status::OK();
	};

	size_t total = 0;
	std::string entityValidationError;
	const auto countScan = scanSnapshotPrefix(
		entityPrefix,
		[&](std::string_view key, std::string_view value) {
			if (key.size() <= entityPrefix.size()) {
				entityValidationError = "entity key has an empty primary key";
				return false;
			}
			const std::string pk(key.substr(entityPrefix.size()));
			try {
				auto entity = BaseEntity::deserialize(
					pk, BaseEntity::Blob(value.begin(), value.end()));
				if (!entity.isParseSuccessful()) {
					entityValidationError =
						"entity '" + pk + "' is corrupt";
					return false;
				}
			} catch (const std::exception& error) {
				entityValidationError =
					"entity '" + pk + "' is corrupt: " + error.what();
				return false;
			}
			++total;
			return true;
		});
	if (!entityValidationError.empty()) {
		return Status::Error("rebuildIndexOnline: entity validation failed: " +
							 entityValidationError);
	}
	if (!countScan.ok) {
		return Status::Error("rebuildIndexOnline: entity count scan failed: " +
							 countScan.message);
	}

	size_t done = 0;
	auto advance = [&]() -> bool {
		++done;
		if (throttle_us > 0 && done % 100 == 0)
			std::this_thread::sleep_for(std::chrono::microseconds(throttle_us));
		if (progress) {
		  return progress(done, total);
		}
		return true;
	};

	// Writes a new entry to the shadow prefix
	bool writeFailed = false;
	size_t shadowWrites = 0;
	auto writeShadow = [&](const std::string& liveKey, const std::string& pk) {
		std::string shadowKey = "__rb__:" + liveKey;
		if (!db_.put(shadowKey, toBytes(pk))) {
			writeFailed = true;
		} else {
			++shadowWrites;
		}
	};
	auto writeShadowValue = [&](const std::string& liveKey,
								const std::vector<uint8_t>& value) {
		std::string shadowKey = "__rb__:" + liveKey;
		if (!db_.put(shadowKey, value)) {
			writeFailed = true;
		} else {
			++shadowWrites;
		}
	};
	std::unordered_set<std::string> uniqueValues;
	std::string uniqueViolation;
	auto observeUnique = [&](std::string value) {
		if (!uniqueIndex) return true;
		if (!uniqueValues.emplace(std::move(value)).second) {
			uniqueViolation =
				"unique constraint violation while rebuilding " + table +
				"." + column;
			return false;
		}
		return true;
	};

	// Step 5: Scan all entities and write new entries to the shadow prefix.
	//         The live index is NOT touched – reads continue to work normally.
	if (indexType == "ttl") {
		int64_t ttl_sec = getTTLSeconds_(table, column);
		auto now_ts = std::chrono::duration_cast<std::chrono::seconds>(
		    std::chrono::system_clock::now().time_since_epoch()).count();
		const auto expiry = checkedExpiry(now_ts, ttl_sec);
		if (!expiry) {
			return Status::Error("rebuildIndexOnline: TTL expiry overflow");
		}
		bool aborted = false;
		const auto entityScan = scanSnapshotPrefix(entityPrefix, [&](std::string_view key, std::string_view val) {
			std::string pk(key.substr(entityPrefix.size()));
			BaseEntity entity = BaseEntity::deserialize(pk, BaseEntity::Blob(val.begin(), val.end()));
			auto maybeVal = entity.extractField(column);
			if (!maybeVal || isNullOrEmpty_(maybeVal)) { if (!advance()) { aborted = true; return false; } return true; }
			int64_t expire_ts = *expiry;
			writeShadow(makeTTLIndexKey(table, column, expire_ts, pk), pk);
			if (writeFailed) { aborted = true; return false; }
			if (!advance()) { aborted = true; return false; }
			return true;
		});
		if (!entityScan.ok) {
			return Status::Error("rebuildIndexOnline: TTL entity scan failed: " +
								 entityScan.message);
		}
		if (aborted) {
			return Status::Error(writeFailed
				? "rebuildIndexOnline: failed to write shadow TTL index"
				: "rebuildIndexOnline: aborted by progress callback");
		}
	} else if (indexType == "fulltext") {
		const auto configOpt = getFulltextConfig(table, column);
		if (!configOpt) {
			return Status::Error(
				"rebuildIndexOnline: invalid fulltext-index metadata");
		}
		const auto& config = *configOpt;
		bool aborted = false;
		const auto entityScan = scanSnapshotPrefix(entityPrefix, [&](std::string_view key, std::string_view val) {
			std::string pk(key.substr(entityPrefix.size()));
			BaseEntity entity = BaseEntity::deserialize(pk, BaseEntity::Blob(val.begin(), val.end()));
			auto maybeVal = entity.extractField(column);
			if (!maybeVal) { if (!advance()) { aborted = true; return false; } return true; }
			if (isNullOrEmpty_(maybeVal)) {
				if (!advance()) { aborted = true; return false; }
				return true;
			}
			const auto tokens = tokenize(*maybeVal, config);
			std::unordered_map<std::string, uint32_t> frequencies;
			for (const auto& token : tokens) {
				++frequencies[token];
			}
			for (const auto& [token, frequency] : frequencies) {
				writeShadow(makeFulltextIndexKey(table, column, token, pk), pk);
				if (writeFailed) { aborted = true; return false; }
				const auto frequencyText = std::to_string(frequency);
				writeShadowValue(
					makeFulltextTFKey(table, column, token, pk),
					std::vector<uint8_t>(
						frequencyText.begin(), frequencyText.end()));
				if (writeFailed) { aborted = true; return false; }
			}
			const auto lengthText = std::to_string(tokens.size());
			writeShadowValue(
				makeFulltextDocLenKey(table, column, pk),
				std::vector<uint8_t>(lengthText.begin(), lengthText.end()));
			if (writeFailed) { aborted = true; return false; }
			if (!advance()) { aborted = true; return false; }
			return true;
		});
		if (!entityScan.ok) {
			return Status::Error("rebuildIndexOnline: fulltext entity scan failed: " +
								 entityScan.message);
		}
		if (aborted) {
			return Status::Error(writeFailed
				? "rebuildIndexOnline: failed to write shadow fulltext index"
				: "rebuildIndexOnline: aborted by progress callback");
		}
	} else if (indexType == "geo") {
		bool aborted = false;
		const auto entityScan = scanSnapshotPrefix(entityPrefix, [&](std::string_view key, std::string_view val) {
			std::string pk(key.substr(entityPrefix.size()));
			BaseEntity entity = BaseEntity::deserialize(pk, BaseEntity::Blob(val.begin(), val.end()));
			auto maybeLat = entity.extractField(column + "_lat");
			auto maybeLon = entity.extractField(column + "_lon");
			if (!maybeLat || !maybeLon) { if (!advance()) { aborted = true; return false; } return true; }
			try {
				std::string geohash = encodeGeohash(
					std::stod(scalarIndexText(*maybeLat)),
					std::stod(scalarIndexText(*maybeLon)), 12);
				writeShadow(makeGeoIndexKey(table, column, geohash, pk), pk);
			} catch (const std::exception&) {
				aborted = true;
				return false;
			}
			if (writeFailed) { aborted = true; return false; }
			if (!advance()) { aborted = true; return false; }
			return true;
		});
		if (!entityScan.ok) {
			return Status::Error("rebuildIndexOnline: geo entity scan failed: " +
								 entityScan.message);
		}
		if (aborted) {
			return Status::Error(writeFailed
				? "rebuildIndexOnline: failed to write shadow geo index"
				: "rebuildIndexOnline: invalid geo entity or aborted by progress callback");
		}
	} else if (indexType == "sparse") {
		bool aborted = false;
		const auto entityScan = scanSnapshotPrefix(entityPrefix, [&](std::string_view key, std::string_view val) {
			std::string pk(key.substr(entityPrefix.size()));
			BaseEntity entity = BaseEntity::deserialize(pk, BaseEntity::Blob(val.begin(), val.end()));
			auto maybeVal = entity.extractField(column);
			if (!maybeVal || isNullOrEmpty_(maybeVal)) { if (!advance()) { aborted = true; return false; } return true; }
			if (!observeUnique(*maybeVal)) { aborted = true; return false; }
			writeShadow(makeSparseIndexKey(table, column, *maybeVal, pk), pk);
			if (writeFailed) { aborted = true; return false; }
			if (!advance()) { aborted = true; return false; }
			return true;
		});
		if (!entityScan.ok) {
			return Status::Error("rebuildIndexOnline: sparse entity scan failed: " +
								 entityScan.message);
		}
		if (aborted) {
			if (!uniqueViolation.empty()) {
				return Status::Error(
					"rebuildIndexOnline: " + uniqueViolation);
			}
			return Status::Error(writeFailed
				? "rebuildIndexOnline: failed to write shadow sparse index"
				: "rebuildIndexOnline: aborted by progress callback");
		}
	} else if (indexType == "range") {
		bool aborted = false;
		const auto entityScan = scanSnapshotPrefix(entityPrefix, [&](std::string_view key, std::string_view val) {
			std::string pk(key.substr(entityPrefix.size()));
			BaseEntity entity = BaseEntity::deserialize(pk, BaseEntity::Blob(val.begin(), val.end()));
			auto maybeVal = entity.extractField(column);
			if (!maybeVal) { if (!advance()) { aborted = true; return false; } return true; }
			writeShadow(makeRangeIndexKey(table, column, *maybeVal, pk), pk);
			if (writeFailed) { aborted = true; return false; }
			if (!advance()) { aborted = true; return false; }
			return true;
		});
		if (!entityScan.ok) {
			return Status::Error("rebuildIndexOnline: range entity scan failed: " +
								 entityScan.message);
		}
		if (aborted) {
			return Status::Error(writeFailed
				? "rebuildIndexOnline: failed to write shadow range index"
				: "rebuildIndexOnline: aborted by progress callback");
		}
	} else if (indexType == "composite") {
		std::vector<std::string> cols;
		size_t pos = 0;
		while (pos < column.size()) {
			size_t p = column.find('+', pos);
			if (p == std::string::npos) {
			  p = column.size();
			}
			cols.emplace_back(column.substr(pos, p - pos));
			pos = p + 1;
		}
		bool aborted = false;
		const auto entityScan = scanSnapshotPrefix(entityPrefix, [&](std::string_view key, std::string_view val) {
			std::string pk(key.substr(entityPrefix.size()));
			BaseEntity entity = BaseEntity::deserialize(pk, BaseEntity::Blob(val.begin(), val.end()));
			std::vector<std::string> values = {};

			values.reserve(cols.size());
			for (const auto& col : cols) {
				auto mv = entity.extractField(col);
				if (!mv) { if (!advance()) { aborted = true; return false; } return true; }
				values.emplace_back(*mv);
			}
			if (!observeUnique(nlohmann::json(values).dump())) {
				aborted = true;
				return false;
			}
			writeShadow(makeCompositeIndexKey(table, cols, values, pk), pk);
			if (writeFailed) { aborted = true; return false; }
			if (!advance()) { aborted = true; return false; }
			return true;
		});
		if (!entityScan.ok) {
			return Status::Error("rebuildIndexOnline: composite entity scan failed: " +
								 entityScan.message);
		}
		if (aborted) {
			if (!uniqueViolation.empty()) {
				return Status::Error(
					"rebuildIndexOnline: " + uniqueViolation);
			}
			return Status::Error(writeFailed
				? "rebuildIndexOnline: failed to write shadow composite index"
				: "rebuildIndexOnline: aborted by progress callback");
		}
	} else if (indexType == "partial") {
		auto predicate = getPartialIndexPredicate(table, column);
		if (!predicate) {
			return Status::Error(
				"rebuildIndexOnline: partial index predicate is unavailable");
		}
		bool aborted = false;
		const auto entityScan = scanSnapshotPrefix(entityPrefix, [&](std::string_view key, std::string_view val) {
			std::string pk(key.substr(entityPrefix.size()));
			BaseEntity entity = BaseEntity::deserialize(pk, BaseEntity::Blob(val.begin(), val.end()));
			if (!evaluatePartialPredicate_(entity, *predicate)) {
				if (!advance()) { aborted = true; return false; }
				return true;
			}
			auto maybeVal = entity.extractField(column);
			if (!maybeVal) { if (!advance()) { aborted = true; return false; } return true; }
			if (!observeUnique(*maybeVal)) { aborted = true; return false; }
			writeShadow(makePartialIndexKey(table, column, *maybeVal, pk), pk);
			if (writeFailed) { aborted = true; return false; }
			if (!advance()) { aborted = true; return false; }
			return true;
		});
		if (!entityScan.ok) {
			return Status::Error("rebuildIndexOnline: partial entity scan failed: " +
								 entityScan.message);
		}
		if (aborted) {
			if (!uniqueViolation.empty()) {
				return Status::Error(
					"rebuildIndexOnline: " + uniqueViolation);
			}
			return Status::Error(writeFailed
				? "rebuildIndexOnline: failed to write shadow partial index"
				: "rebuildIndexOnline: aborted by progress callback");
		}
	} else { // regular
		bool aborted = false;
		const auto entityScan = scanSnapshotPrefix(entityPrefix, [&](std::string_view key, std::string_view val) {
			std::string pk(key.substr(entityPrefix.size()));
			BaseEntity entity = BaseEntity::deserialize(pk, BaseEntity::Blob(val.begin(), val.end()));
			auto maybeVal = entity.extractField(column);
			if (!maybeVal) { if (!advance()) { aborted = true; return false; } return true; }
			if (!observeUnique(*maybeVal)) { aborted = true; return false; }
			writeShadow(KeySchema::makeSecondaryIndexKey(table, column, encodeKeyComponent(*maybeVal), pk), pk);
			if (writeFailed) { aborted = true; return false; }
			if (!advance()) { aborted = true; return false; }
			return true;
		});
		if (!entityScan.ok) {
			return Status::Error("rebuildIndexOnline: regular entity scan failed: " +
								 entityScan.message);
		}
		if (aborted) {
			if (!uniqueViolation.empty()) {
				return Status::Error(
					"rebuildIndexOnline: " + uniqueViolation);
			}
			return Status::Error(writeFailed
				? "rebuildIndexOnline: failed to write shadow regular index"
				: "rebuildIndexOnline: aborted by progress callback");
		}
	}

	if (done != total) {
		return Status::Error(
			"rebuildIndexOnline: incomplete entity traversal (" +
			std::to_string(done) + "/" + std::to_string(total) + ")");
	}

	// Step 6: Atomic swap – in one WriteBatch:
	//   a) delete all stale live entries
	//   b) promote each shadow entry to the live prefix
	//   c) delete each shadow entry
	// During this brief batch write the live index briefly transitions; concurrent
	// readers may observe either old or new entries, but never an empty index.
	for (const auto& prefix : livePrefixes) {
		const auto liveScan = db_.scanPrefix(
			prefix,
			[&publicationBatch](std::string_view k, std::string_view) {
				publicationBatch->del(k);
				return true;
			});
		if (!liveScan) {
			return Status::Error(
				"rebuildIndexOnline: live index scan failed: " +
				liveScan.error().message());
		}
	}

	size_t shadowEntries = 0;
	for (const auto& prefix : shadowPrefixes) {
		const auto shadowScan = db_.scanPrefix(
			prefix,
			[&](std::string_view k, std::string_view v) {
				// live key = shadow key with the leading "__rb__:" stripped
				std::string liveKey(k.substr(7));
				publicationBatch->put(
					liveKey, std::vector<uint8_t>(v.begin(), v.end()));
				publicationBatch->del(k);
				++shadowEntries;
				return true;
			});
		if (!shadowScan) {
			return Status::Error(
				"rebuildIndexOnline: shadow index scan failed: " +
				shadowScan.error().message());
		}
	}
	if (shadowEntries != shadowWrites) {
		return Status::Error(
			"rebuildIndexOnline: incomplete shadow verification (" +
			std::to_string(shadowEntries) + "/" +
			std::to_string(shadowWrites) + ")");
	}
	if (indexType == "range") {
		publicationBatch->put(
			makeRangeIndexStateKey(table, column),
			toBytes("active"));
	} else if (indexType == "fulltext") {
		publicationBatch->put(
			makeSecondaryIndexStateKey("fulltext", table, column),
			toBytes("active"));
	}
	if (!publicationBatch->commit()) {
		return Status::Error("rebuildIndexOnline: atomic index swap commit failed");
	}

	// Step 7: Update metrics
	auto end_time = std::chrono::steady_clock::now();
	auto duration_ms = std::chrono::duration_cast<std::chrono::milliseconds>(end_time - start_time).count();
	rebuild_metrics_.rebuild_duration_ms.fetch_add(duration_ms, std::memory_order_relaxed);
	rebuild_metrics_.rebuild_entities_processed.fetch_add(done, std::memory_order_relaxed);
	rebuild_metrics_.online_rebuild_count.fetch_add(1, std::memory_order_relaxed);
	return Status::OK();
	} catch (const StorageReadException& error) {
		return secondaryStorageReadFailure("rebuildIndexOnline", error);
	} catch (const std::exception& error) {
		return Status::Error("rebuildIndexOnline: unexpected build failure: " +
							 std::string(error.what()));
	}
}

SecondaryIndexManager::IndexStats
SecondaryIndexManager::getIndexStats(std::string_view table, std::string_view column) const {
	IndexStats stats;
	/**
	 * @brief Table Str.
	 * @param[in] table Input parameter.
	 * @return Return value.
	 */
	const std::string tableStr(table);
	/**
	 * @brief Column Str.
	 * @param[in] column Input parameter.
	 * @return Return value.
	 */
	const std::string columnStr(column);
	stats.table = tableStr;
	stats.column = columnStr;
	stats.entry_count = 0;
	stats.estimated_size_bytes = 0;
	stats.unique = false;

	// Helper to read meta value using RocksDBWrapper::get()
	auto readMeta = [&]([[maybe_unused]] const std::string& key)->std::optional<std::string> {
		auto opt = checkedSecondaryRead(db_, key);
		if (!opt) {
		  return std::nullopt;
		}
		return std::string(opt->begin(), opt->end());
	};

	bool found = false;

	// Composite index detection: column contains '+'
	if (columnStr.find('+') != std::string::npos && !found) {
		std::vector<std::string> cols;
		size_t pos = 0;
		while (pos < columnStr.size()) {
			size_t p = columnStr.find('+', pos);
			if (p == std::string::npos) {
			  p = columnStr.size();
			}
			cols.emplace_back(columnStr.substr(pos, p - pos));
			pos = p + 1;
		}
		std::string metaKey = makeCompositeIndexMetaKey(table, cols);
		if (auto mv = readMeta(metaKey)) {
		stats.type = "composite";
		stats.unique = (mv->find("unique") != std::string::npos);
		// additional_info ist die Spaltenliste
		std::string colList = {};
		if (!cols.empty()) {
			size_t totalLen = 0;
			for (const auto& c : cols) {
			  totalLen += c.size();
			}
			totalLen += (cols.size() - 1) * 2; // ", " separators
			colList.reserve(totalLen);
			for (size_t i = 0; i < cols.size(); ++i) {
				if (i > 0) {
				  colList += ", ";
				}
				colList += cols[i];
			}
		}
		stats.additional_info = colList;			std::string prefix = std::string("idx:") + tableStr + ":" + columnStr + ":";
			db_.scanPrefix(prefix, [&stats]([[maybe_unused]] std::string_view k, [[maybe_unused]] std::string_view v) {
				stats.entry_count++;
				return true;
			});
			found = true;
		}
	}

	// TTL
	if (!found) {
		std::string metaKey = makeTTLIndexMetaKey(table, column);
		if (auto mv = readMeta(metaKey)) {
			stats.type = "ttl";
			stats.unique = false;
			stats.additional_info = std::string("ttl_seconds=") + *mv;

			std::string prefix = std::string("ttlidx:") + tableStr + ":" + columnStr + ":";
			db_.scanPrefix(prefix, [&stats]([[maybe_unused]] std::string_view k, [[maybe_unused]] std::string_view v) {
				stats.entry_count++;
				return true;
			});
			found = true;
		}
	}

	// Fulltext
	if (!found) {
		std::string metaKey = makeFulltextIndexMetaKey(table, column);
		if (auto mv = readMeta(metaKey)) {
			stats.type = "fulltext";
			stats.unique = false;
			stats.additional_info = "inverted_index";

			std::string prefix = std::string("ftidx:") + tableStr + ":" + columnStr + ":";
			db_.scanPrefix(prefix, [&stats]([[maybe_unused]] std::string_view k, [[maybe_unused]] std::string_view v) {
				stats.entry_count++;
				return true;
			});
			found = true;
		}
	}

	// Geo
	if (!found) {
		std::string metaKey = makeGeoIndexMetaKey(table, column);
		if (auto mv = readMeta(metaKey)) {
			stats.type = "geo";
			stats.unique = false;
			stats.additional_info = "geohash";

			std::string prefix = std::string("gidx:") + tableStr + ":" + columnStr + ":";
			db_.scanPrefix(prefix, [&stats]([[maybe_unused]] std::string_view k, [[maybe_unused]] std::string_view v) {
				stats.entry_count++;
				return true;
			});
			found = true;
		}
	}

	// Sparse
	if (!found) {
		std::string metaKey = makeSparseIndexMetaKey(table, column);
		if (auto mv = readMeta(metaKey)) {
			stats.type = "sparse";
			stats.unique = (*mv == "unique");
			stats.additional_info = *mv;

			std::string prefix = std::string("sidx:") + tableStr + ":" + columnStr + ":";
			db_.scanPrefix(prefix, [&stats]([[maybe_unused]] std::string_view k, [[maybe_unused]] std::string_view v) {
				stats.entry_count++;
				return true;
			});
			found = true;
		}
	}

	// Range
	if (!found) {
		std::string metaKey = makeRangeIndexMetaKey(table, column);
		if (auto mv = readMeta(metaKey)) {
			stats.type = "range";
			stats.unique = false;
			stats.additional_info = "sorted";

			if (mv && mv->size() == 2 && (*mv)[0] == 'r' && (*mv)[1] == '1') {
				const std::string v1Prefix = "ridx:v1:" + tableStr + ":" + columnStr + ":";
				db_.scanPrefix(v1Prefix, [&stats]([[maybe_unused]] std::string_view k, [[maybe_unused]] std::string_view v) {
					stats.entry_count++;
					return true;
				});
			} else {
				std::string prefix = std::string("ridx:") + tableStr + ":" + columnStr + ":";
				db_.scanPrefix(prefix, [&stats]([[maybe_unused]] std::string_view k, [[maybe_unused]] std::string_view v) {
					stats.entry_count++;
					return true;
				});
			}
			found = true;
		}
	}

	// Regular
	if (!found) {
		std::string metaKey = makeIndexMetaKey(table, column);
		if (auto mv = readMeta(metaKey)) {
			stats.type = "regular";
			stats.unique = (*mv == "unique");
			stats.additional_info = *mv;

			std::string prefix = std::string("idx:") + tableStr + ":" + columnStr + ":";
			db_.scanPrefix(prefix, [&stats]([[maybe_unused]] std::string_view k, [[maybe_unused]] std::string_view v) {
				stats.entry_count++;
				return true;
			});
			found = true;
		}
	}

	// Partial (filtered)
	if (!found) {
		std::string metaKey = makePartialIndexMetaKey(table, column);
		if (auto mv = readMeta(metaKey)) {
			stats.type = "partial";
			stats.unique = (mv->find("|unique") != std::string::npos);
			// Extract predicate from meta value
			auto pipePos = mv->find('|');
			std::string predicate = (pipePos != std::string::npos) ? mv->substr(0, pipePos) : *mv;
			stats.additional_info = "predicate=" + predicate;

			std::string prefix = std::string("pidx:") + tableStr + ":" + columnStr + ":";
			db_.scanPrefix(prefix, [&stats]([[maybe_unused]] std::string_view k, [[maybe_unused]] std::string_view v) {
				stats.entry_count++;
				return true;
			});
			found = true;
		}
	}

	stats.estimated_size_bytes = stats.entry_count * 100;
	return stats;
}

/**
 * @brief Reindex Table.
 * @param[in] table Input parameter.
 * @details Calls: scanPrefix(), keyStr(), find(), substr(), resize(), insert(), scanMetaPrefix(), rebuildIndex().
 */
void SecondaryIndexManager::reindexTable(const std::string& table) {
	std::unordered_set<std::string> columns;
	
	auto scanMetaPrefix = [&]([[maybe_unused]] const std::string& metaPrefix) {
		std::string prefix = metaPrefix + table + ":";
		db_.scanPrefix(prefix, [&](std::string_view key, [[maybe_unused]] std::string_view val) {
			std::string keyStr(key);
			size_t firstColon = keyStr.find(':');
			if (firstColon != std::string::npos) {
				size_t secondColon = keyStr.find(':', firstColon + 1);
				if (secondColon != std::string::npos) {
					std::string column = keyStr.substr(secondColon + 1);
					size_t thirdColon = column.find(':');
					if (thirdColon != std::string::npos) {
						column.resize(thirdColon);
					}
					columns.insert(column);
				}
			}
			return true;
		});
	};
	
	scanMetaPrefix("idxmeta:");
	scanMetaPrefix("ridxmeta:");
	scanMetaPrefix("sidxmeta:");
	scanMetaPrefix("gidxmeta:");
	scanMetaPrefix("ttlidxmeta:");
	scanMetaPrefix("ftidxmeta:");
	scanMetaPrefix("cidxmeta:");
	scanMetaPrefix("pidxmeta:");
	
	for (const auto& column : columns) {
		rebuildIndex(table, column);
	}
}

// ============================================================================
// MVCC Transaction Variants
// ============================================================================

/**
 * @brief Put.
 * @param[in] table Input parameter.
 * @param[in] entity Input parameter.
 * @param[in,out] txn Input/output parameter.
 * @return Return value.
 * @details Calls: empty(), Status::Error(), getPrimaryKey(), isOpen(), isActive(), KeySchema::makeRelationalKey(), checked get(), BaseEntity::deserialize().
 */
SecondaryIndexManager::Status SecondaryIndexManager::put(
	std::string_view table, 
	const BaseEntity& entity, 
	RocksDBWrapper::TransactionWrapper& txn) {
	return put(table, entity, entity.serialize(), txn);
}

SecondaryIndexManager::Status SecondaryIndexManager::put(
	std::string_view table,
	const BaseEntity& entity,
	const std::vector<uint8_t>& serialized,
	RocksDBWrapper::TransactionWrapper& txn) {
	if (txn.db_ != &db_) {
	  txn.rejectSecondaryIndexWrite();
	  return Status::Error("put(mvcc): transaction belongs to a different database");
	}
	if (table.empty()) {
	  txn.rejectSecondaryIndexWrite();
	  return Status::Error("put(mvcc): table darf nicht leer sein");
	}
	if (entity.getPrimaryKey().empty()) {
	  txn.rejectSecondaryIndexWrite();
	  return Status::Error("put(mvcc): pk darf nicht leer sein");
	}
	if (!db_.isOpen()) {
	  txn.rejectSecondaryIndexWrite();
	  return Status::Error("put(mvcc): Datenbank ist nicht geöffnet");
	}
	if (!txn.isActive()) {
	  txn.rejectSecondaryIndexWrite();
	  return Status::Error("put(mvcc): Transaction ist nicht aktiv");
	}
	if (!txn.acquireSecondaryIndexWriteLock()) {
	  txn.rejectSecondaryIndexWrite();
	  return Status::Error(
	      "put(mvcc): secondary-index writer gate is unavailable");
	}
	const auto metadata = validatedMetadata_(table);
	if (!metadata) {
		txn.rejectSecondaryIndexWrite();
		return Status::StorageError(
			"put(mvcc): invalid index metadata", metadata.error());
	}

	const std::string& pk = entity.getPrimaryKey();
	const std::string relKey = makeTransactionRelationalKey(table, pk);

	// Alte Entity lesen (mit MVCC Snapshot)
	auto old_blob_result = txn.get(relKey);
	if (!old_blob_result) {
		txn.rejectSecondaryIndexWrite();
		return Status::Error("put(mvcc): failed to read existing entity: " +
		                     old_blob_result.error().message());
	}
	return put(table, entity, serialized, old_blob_result.value(), txn);
}

SecondaryIndexManager::Status SecondaryIndexManager::put(
	std::string_view table,
	const BaseEntity& entity,
	const std::vector<uint8_t>& serialized,
	const std::optional<std::vector<uint8_t>>& preimage,
	RocksDBWrapper::TransactionWrapper& txn) {
	if (txn.db_ != &db_) {
	  return Status::Error("put(mvcc): transaction belongs to a different database");
	}
	if (table.empty()) {
	  return Status::Error("put(mvcc): table darf nicht leer sein");
	}
	const std::string& pk = entity.getPrimaryKey();
	if (pk.empty()) {
	  return Status::Error("put(mvcc): pk darf nicht leer sein");
	}
	if (!db_.isOpen()) {
	  return Status::Error("put(mvcc): Datenbank ist nicht geöffnet");
	}
	if (!txn.isActive()) {
	  return Status::Error("put(mvcc): Transaction ist nicht aktiv");
	}

	const std::string relKey = makeTransactionRelationalKey(table, pk);
	std::unique_ptr<BaseEntity> oldEntity = {};

	if (preimage) {
		try { 
			oldEntity = std::make_unique<BaseEntity>(
				BaseEntity::deserialize(pk, *preimage));
		}
		catch (const std::exception& error) {
			txn.rejectSecondaryIndexWrite();
			return Status::Error("put(mvcc): existing entity is corrupt: " +
			                     std::string(error.what()));
		}
		if (!oldEntity->isParseSuccessful()) {
			txn.rejectSecondaryIndexWrite();
			return Status::Error("put(mvcc): existing entity is corrupt");
		}
	}

	if (!txn.acquireSecondaryIndexWriteLock()) {
		txn.rejectSecondaryIndexWrite();
		return Status::Error(
		    "put(mvcc): secondary-index writer gate is unavailable");
	}
	const auto metadata = validatedMetadata_(table);
	if (!metadata) {
		txn.rejectSecondaryIndexWrite();
		return Status::StorageError(
			"put(mvcc): invalid index metadata", metadata.error());
	}

	// Neue Entity schreiben
	if (!txn.put(relKey, serialized)) {
		txn.rejectSecondaryIndexWrite();
		return Status::Error("put(mvcc): failed to stage entity write");
	}

	// Indexes aktualisieren
	if (oldEntity) {
		auto delStatus = updateIndexesForDelete_(table, pk, oldEntity.get(), txn);
		if (!delStatus.ok) {
		  txn.rejectSecondaryIndexWrite();
		  return delStatus;
		}
	}
	auto status = updateIndexesForPut_(table, pk, entity, txn);
	if (!status.ok) {
		txn.rejectSecondaryIndexWrite();
	}
	return status;
}

/**
 * @brief Erase.
 * @param[in] table Input parameter.
 * @param[in] pk Input parameter.
 * @param[in,out] txn Input/output parameter.
 * @return Return value.
 * @details Calls: empty(), Status::Error(), isOpen(), isActive(), KeySchema::makeRelationalKey(), checked get(), BaseEntity::deserialize(), std::string().
 */
SecondaryIndexManager::Status SecondaryIndexManager::erase(
	std::string_view table, 
	std::string_view pk, 
	RocksDBWrapper::TransactionWrapper& txn) {
	if (txn.db_ != &db_) {
	  txn.rejectSecondaryIndexWrite();
	  return Status::Error("erase(mvcc): transaction belongs to a different database");
	}
	if (table.empty()) {
	  txn.rejectSecondaryIndexWrite();
	  return Status::Error("erase(mvcc): table darf nicht leer sein");
	}
	if (pk.empty()) {
	  txn.rejectSecondaryIndexWrite();
	  return Status::Error("erase(mvcc): pk darf nicht leer sein");
	}
	if (!db_.isOpen()) {
	  txn.rejectSecondaryIndexWrite();
	  return Status::Error("erase(mvcc): Datenbank ist nicht geöffnet");
	}
	if (!txn.isActive()) {
	  txn.rejectSecondaryIndexWrite();
	  return Status::Error("erase(mvcc): Transaction ist nicht aktiv");
	}
	if (!txn.acquireSecondaryIndexWriteLock()) {
	  txn.rejectSecondaryIndexWrite();
	  return Status::Error(
	      "erase(mvcc): secondary-index writer gate is unavailable");
	}
	const auto metadata = validatedMetadata_(table);
	if (!metadata) {
		txn.rejectSecondaryIndexWrite();
		return Status::StorageError(
			"erase(mvcc): invalid index metadata", metadata.error());
	}

	const std::string relKey = makeTransactionRelationalKey(table, pk);
	
	// Alte Entity lesen (mit MVCC Snapshot)
	auto old_blob_result = txn.get(relKey);
	if (!old_blob_result) {
		txn.rejectSecondaryIndexWrite();
		return Status::Error("erase(mvcc): failed to read existing entity: " +
		                     old_blob_result.error().message());
	}
	const auto& oldBlob = old_blob_result.value();
	std::unique_ptr<BaseEntity> oldEntity = {};

	if (oldBlob) {
		try { 
			oldEntity = std::make_unique<BaseEntity>(BaseEntity::deserialize(std::string(pk), *oldBlob)); 
		}
		catch (const std::exception& error) {
			txn.rejectSecondaryIndexWrite();
			return Status::Error("erase(mvcc): existing entity is corrupt: " +
			                     std::string(error.what()));
		}
		if (!oldEntity->isParseSuccessful()) {
			txn.rejectSecondaryIndexWrite();
			return Status::Error("erase(mvcc): existing entity is corrupt");
		}
	}

	if (!txn.del(relKey)) {
		txn.rejectSecondaryIndexWrite();
		return Status::Error("erase(mvcc): failed to stage entity deletion");
	}
	auto status = updateIndexesForDelete_(table, pk, oldEntity.get(), txn);
	if (!status.ok) {
		txn.rejectSecondaryIndexWrite();
	}
	return status;
}

// ============================================================================
// MVCC Helper Methods
// ============================================================================

/**
 * @brief Update Indexes For Put.
 * @param[in] table Input parameter.
 * @param[in] pk Input parameter.
 * @param[in] newEntity Input parameter.
 * @param[in,out] txn Input/output parameter.
 * @return Return value.
 * @details Calls: db_.secondaryIndexMetadataCache(), get(), has_value(), begin(), end(), loadIndexedColumns_(), loadRangeIndexedColumns_(), isUniqueIndex_().
 */
SecondaryIndexManager::Status SecondaryIndexManager::updateIndexesForPut_(
	std::string_view table,
	std::string_view pk,
	const BaseEntity& newEntity,
	RocksDBWrapper::TransactionWrapper& txn) {

	auto stageIndexPut = [&txn](std::string_view key,
	                           const std::vector<uint8_t>& value) {
		return txn.put(key, value);
	};
    
	// v1.3.4 OPTIMIZATION: Use metadata cache to avoid repeated DB scans
	auto& cache = db_.secondaryIndexMetadataCache();
	const auto metadataTable = secondaryMetadataTable(table);
	auto [cachedMetadata, cacheGeneration] =
		cache.getWithGeneration(metadataTable);
	if (!cachedMetadata || !cachedMetadata->strictly_validated) {
		auto validated = validatedMetadata_(table);
		if (!validated) {
			return Status::StorageError(
				"updateIndexesForPut_(mvcc): invalid index metadata",
				validated.error());
		}
		cachedMetadata = std::move(validated.value());
	}
	const bool hasCachedMetadata = true;

	if (cachedMetadata &&
	    cachedMetadata->regular_indexes_set.empty() &&
	    cachedMetadata->range_indexes_set.empty() &&
	    cachedMetadata->sparse_indexes.empty() &&
	    cachedMetadata->geo_indexes.empty() &&
	    cachedMetadata->ttl_indexes.empty() &&
	    cachedMetadata->fulltext_indexes.empty() &&
	    cachedMetadata->partial_indexes.empty()) {
		return Status::OK();
	}

	std::unordered_map<std::string, bool> regularUniqueCache;
	std::unordered_map<std::string, bool> sparseUniqueCache;
	std::unordered_map<std::string, bool> compositeUniqueCache;
	std::unordered_map<std::string, int64_t> ttlSecondsCache;
	std::unordered_map<std::string, SecondaryIndexMetadataCache::CachedFulltextConfig> fulltextConfigsCache;
	std::unordered_map<std::string, std::string> partialPredicatesCache;
	std::unordered_map<std::string, bool> partialUniqueCache;
	std::unordered_set<std::string> sparseColsCache;
	std::unordered_set<std::string> geoColsCache;
	std::unordered_set<std::string> ttlColsCache;
	std::unordered_set<std::string> fulltextColsCache;
	std::vector<std::string> partialColsOrderCache;

	// On cache hit use the precomputed sets directly; on miss load from DB and
	// populate the cache including the precomputed sets for future hits.
	const std::unordered_set<std::string>* indexedColsPtr = nullptr;
	const std::unordered_set<std::string>* rangeColsPtr   = nullptr;
	std::unordered_set<std::string> indexedColsMiss, rangeColsMiss;
	std::unordered_set<std::string> indexedColsCache, rangeColsCache;

	if (hasCachedMetadata) {
		const auto metadata = *cachedMetadata;
		indexedColsCache = metadata.regular_indexes_set;
		rangeColsCache = metadata.range_indexes_set;
		regularUniqueCache = metadata.regular_unique;
		sparseUniqueCache = metadata.sparse_unique;
		compositeUniqueCache = metadata.composite_unique;
		ttlSecondsCache = metadata.ttl_seconds;
		fulltextConfigsCache = metadata.fulltext_configs;
		partialPredicatesCache = metadata.partial_predicates;
		partialUniqueCache = metadata.partial_unique;
		sparseColsCache = {metadata.sparse_indexes.begin(), metadata.sparse_indexes.end()};
		geoColsCache = {metadata.geo_indexes.begin(), metadata.geo_indexes.end()};
		ttlColsCache = {metadata.ttl_indexes.begin(), metadata.ttl_indexes.end()};
		fulltextColsCache = {metadata.fulltext_indexes.begin(), metadata.fulltext_indexes.end()};
		partialColsOrderCache = metadata.partial_indexes;
		indexedColsPtr = &indexedColsCache;
		rangeColsPtr   = &rangeColsCache;
	} else {
		// Cache miss - load from DB and populate cache
		auto indexed_load = loadIndexedColumns_(table);
		if (!indexed_load) {
			return Status::Error("updateIndexesForPut_(mvcc): failed to load index metadata: " +
			                     indexed_load.error().message());
		}
		indexedColsMiss = std::move(indexed_load.value());
		auto range_load = loadRangeIndexedColumns_(table);
		if (!range_load) {
			return Status::Error("updateIndexesForPut_(mvcc): failed to load range-index metadata: " +
			                     range_load.error().message());
		}
		rangeColsMiss = std::move(range_load.value());

		SecondaryIndexMetadataCache::IndexMetadata metadata;
		metadata.regular_indexes = std::vector<std::string>(indexedColsMiss.begin(), indexedColsMiss.end());
		metadata.range_indexes   = std::vector<std::string>(rangeColsMiss.begin(), rangeColsMiss.end());
		metadata.regular_indexes_set = indexedColsMiss;
		metadata.range_indexes_set   = rangeColsMiss;
		for (const auto& col : metadata.regular_indexes) {
			metadata.regular_unique[col] = isUniqueIndex_(table, col);
		}

		// Load other index types too for future calls
		auto sparse_load = loadSparseIndexedColumns_(table);
		if (!sparse_load) {
			return Status::Error("updateIndexesForPut_(mvcc): failed to load sparse-index metadata: " +
			                     sparse_load.error().message());
		}
		const auto& sparseColsLoad = sparse_load.value();
		metadata.sparse_indexes = std::vector<std::string>(sparseColsLoad.begin(), sparseColsLoad.end());
		sparseColsCache = sparseColsLoad;
		for (const auto& col : metadata.sparse_indexes) {
			metadata.sparse_unique[col] = isSparseIndexUnique_(table, col);
		}
		auto geo_load = loadGeoIndexedColumns_(table);
		if (!geo_load) {
			return Status::Error("updateIndexesForPut_(mvcc): failed to load geo-index metadata: " +
			                     geo_load.error().message());
		}
		const auto& geoColsLoad = geo_load.value();
		metadata.geo_indexes = std::vector<std::string>(geoColsLoad.begin(), geoColsLoad.end());
		geoColsCache = geoColsLoad;
		auto ttl_load = loadTTLIndexedColumns_(table);
		if (!ttl_load) {
			return Status::Error("updateIndexesForPut_(mvcc): failed to load TTL-index metadata: " +
			                     ttl_load.error().message());
		}
		const auto& ttlColsLoad = ttl_load.value();
		metadata.ttl_indexes = std::vector<std::string>(ttlColsLoad.begin(), ttlColsLoad.end());
		ttlColsCache = ttlColsLoad;
		auto ft_load = loadFulltextIndexedColumns_(table);
		if (!ft_load) {
			return Status::Error("updateIndexesForPut_(mvcc): failed to load fulltext-index metadata: " +
			                     ft_load.error().message());
		}
		const auto& ftColsLoad = ft_load.value();
		metadata.fulltext_indexes = std::vector<std::string>(ftColsLoad.begin(), ftColsLoad.end());
		fulltextColsCache = ftColsLoad;
		auto partial_load = loadPartialIndexedColumns_(table);
		if (!partial_load) {
			return Status::Error("updateIndexesForPut_(mvcc): failed to load partial-index metadata: " +
			                     partial_load.error().message());
		}
		for (const auto& [col, pred] : partial_load.value()) {
			metadata.partial_indexes.emplace_back(col);
			metadata.partial_predicates[col] = pred;
			metadata.partial_unique[col] = isPartialIndexUnique_(table, col);
			partialPredicatesCache[col] = pred;
		}
		partialColsOrderCache = metadata.partial_indexes;


		// v1.3.5: cache per-column TTL seconds to avoid db.get on every insert
		for (const auto& tcol : metadata.ttl_indexes) {
			metadata.ttl_seconds[tcol] = getTTLSeconds_(table, tcol);
		}

		// v1.3.5: cache per-column fulltext config to avoid db.get + JSON parse on every insert
		for (const auto& fcol : metadata.fulltext_indexes) {
			const auto config = getFulltextConfig(table, fcol);
			if (!config) {
				return Status::Error(
					"updateIndexesForPut_(mvcc): invalid fulltext-index metadata for " +
					std::string(fcol));
			}
			SecondaryIndexMetadataCache::CachedFulltextConfig cached;
			cached.stemming_enabled  = config->stemming_enabled;
			cached.language          = config->language;
			cached.stopwords_enabled = config->stopwords_enabled;
			cached.stopwords         = config->stopwords;
			cached.normalize_umlauts = config->normalize_umlauts;
			metadata.fulltext_configs[fcol] = std::move(cached);
		}

		// v1.3.5: cache composite unique flags to avoid db.get per composite insert
		for (const auto& col : metadata.regular_indexes) {
			if (col.find('+') != std::string::npos) {
				std::vector<std::string> columns;
				columns.reserve(std::count(col.begin(), col.end(), '+') + 1);
				size_t start = 0;
				while (start < col.size()) {
					size_t pos = col.find('+', start);
					if (pos == std::string::npos) { columns.emplace_back(col.substr(start)); break; }
					columns.emplace_back(col.substr(start, pos - start));
					start = pos + 1;
				}
				metadata.composite_unique[col] = isUniqueCompositeIndex_(table, columns);
			}
		}
		(void)cache.setIfGeneration(metadataTable, metadata, cacheGeneration);
		indexedColsPtr = &indexedColsMiss;
		rangeColsPtr   = &rangeColsMiss;
	}

	const auto& indexedCols = *indexedColsPtr;
	const auto& rangeCols   = *rangeColsPtr;

	// Micro-Optimization: compute PK bytes once and reuse
	std::vector<uint8_t> pkBytes = toBytes(pk);

	// Trennen: Single-Column vs. Composite (enthält '+')
	for (const auto& col : indexedCols) {
		if (col.find('+') == std::string::npos) {
			// Single-Column
			auto maybe = newEntity.extractField(col);
			if (!maybe) {
			  continue;
			}
			const std::string value = *maybe;
			const std::string encodedVal = encodeKeyComponent(value);
			
			// Unique-Constraint prüfen
			bool uniqueIndex = false;
			if (hasCachedMetadata) {
				auto it = regularUniqueCache.find(col);
				uniqueIndex = (it != regularUniqueCache.end()) ? it->second : isUniqueIndex_(table, col);
			} else {
				uniqueIndex = isUniqueIndex_(table, col);
			}
			if (uniqueIndex) {
				// Fix Concurrent-Unique-Lücke (ACID): acquire an exclusive lock on a
				// sentinel key that identifies this (table, col, value) triple.  The
				// lock is held until the transaction commits or rolls back, serializing
				// all concurrent transactions that try to insert the same unique value.
				// Without this, two transactions could both pass the db_.scanPrefix
				// check, both commit, and yield a duplicate unique-index entry.
				const auto lock = txn.getForUpdateChecked(
					makeUniqueSentinelKey_(table, col, encodedVal));
				if (!lock) {
					return Status::StorageError(
						"Unique constraint lock/read failed for " +
							std::string(table) + "." + col,
						lock.error());
				}
				// Prüfe ob bereits ein anderer PK mit diesem Wert existiert
				std::string prefix = std::string("idx:") + std::string(table) + ":" + col + ":" + encodedVal + ":";
				const auto conflict_result =
					hasVisibleUniqueConflict_(prefix, pk, txn);
				if (!conflict_result) {
					return Status::StorageError(
						"Unique constraint scan failed for " +
							std::string(table) + "." + col,
						conflict_result.error());
				}
				if (*conflict_result) {
					return Status::Error("Unique constraint violation: " + std::string(table) + "." + col + " = " + *maybe);
				}
			}
			
			const std::string idxKey =
				makeIndexKey(table, col, encodedVal, pk);
			if (!stageIndexPut(idxKey, pkBytes)) {
				return Status::Error("updateIndexesForPut_(mvcc): failed to stage equality index entry");
			}
			
			// Falls Range-Index für diese Spalte existiert, ebenfalls pflegen
			if (rangeCols.find(col) != rangeCols.end()) {
				const std::string rkey = makeRangeIndexKey(table, col, *maybe, pk);
				if (!stageIndexPut(rkey, pkBytes)) {
					return Status::Error("updateIndexesForPut_(mvcc): failed to stage range index entry");
				}
			}
		} else {
			// Composite: col = "col1+col2+..."
			// Parse columns
			std::vector<std::string> columns;
			size_t start = 0;
			while (start < col.size()) {
				size_t pos = col.find('+', start);
				if (pos == std::string::npos) {
					columns.emplace_back(col.substr(start));
					break;
				}
				columns.emplace_back(col.substr(start, pos - start));
				start = pos + 1;
			}
			
			// Extract values
			std::vector<std::string> values = {};

			values.reserve(columns.size());
			bool allPresent = true;
			for (const auto& c : columns) {
				auto maybe = newEntity.extractField(c);
				if (!maybe) {
					allPresent = false;
					break;
				}
				values.emplace_back(*maybe);
			}
			
			if (!allPresent) continue; // Skip wenn nicht alle Felder vorhanden
			
			// Unique-Constraint prüfen für Composite Index
			// Use cache to avoid db.get per composite insert; fall back to DB on cache miss.
			bool compositeUnique = false;
			if (hasCachedMetadata) {
				auto it = compositeUniqueCache.find(col);
				compositeUnique = (it != compositeUniqueCache.end()) && it->second;
			} else {
				compositeUnique = isUniqueCompositeIndex_(table, columns);
			}
			if (compositeUnique) {
				// Fix Concurrent-Unique-Lücke (ACID): lock a composite sentinel key
				// derived from (table, columns, values) to serialize concurrent writes
				// of the same unique composite value across transactions.
				const auto lock = txn.getForUpdateChecked(
					makeCompositeUniqueSentinelKey_(
						table, columns, values));
				if (!lock) {
					std::string valueStr = {};
					for (size_t i = 0; i < values.size(); ++i) {
						if (i > 0) {
						  valueStr += ", ";
						}
						valueStr += columns[i] + "=" + values[i];
					}
					return Status::StorageError(
						"Composite unique constraint lock/read failed for " +
							std::string(table) + ".{" + valueStr + "}",
						lock.error());
				}
				// Prüfe ob bereits ein anderer PK mit dieser Wertekombination existiert
				std::string prefix = makeCompositeIndexPrefix(table, columns, values);
				const auto conflict_result =
					hasVisibleUniqueConflict_(prefix, pk, txn);
				if (!conflict_result) {
					return Status::StorageError(
						"Composite unique constraint scan failed for " +
							std::string(table),
						conflict_result.error());
				}
				if (*conflict_result) {
					std::string valueStr = {};
					for (size_t i = 0; i < values.size(); ++i) {
						if (i > 0) {
						  valueStr += ", ";
						}
						valueStr += columns[i] + "=" + values[i];
					}
					return Status::Error("Unique constraint violation: " + std::string(table) + ".{" + valueStr + "}");
				}
			}
			
			const std::string idxKey = makeCompositeIndexKey(table, columns, values, pk);
			if (!stageIndexPut(idxKey, pkBytes)) {
				return Status::Error("updateIndexesForPut_(mvcc): failed to stage composite index entry");
			}
		}
	}

	// Zusätzlich: Range-Indizes pflegen, die keine Equality-Indizes haben
	for (const auto& rcol : rangeCols) {
		// Wenn diese Spalte bereits im obigen Loop gepflegt wurde (weil Equality-Index existiert), überspringen
		if (indexedCols.find(rcol) != indexedCols.end()) {
		  continue;
		}
		// Nur Single-Column Range-Indizes unterstützen (Composite-Range-Indizes sind nicht implementiert)
		auto maybe = newEntity.extractField(rcol);
		if (!maybe) {
		  continue;
		}
		const std::string rkey = makeRangeIndexKey(table, rcol, *maybe, pk);
		if (!stageIndexPut(rkey, pkBytes)) {
			return Status::Error("updateIndexesForPut_(mvcc): failed to stage range index entry");
		}
	}

	// Sparse-Indizes pflegen (v1.3.4: use cache)
	const auto& sparseCols = sparseColsCache;
	for (const auto& scol : sparseCols) {
		auto maybe = newEntity.extractField(scol);
		if (!maybe || isNullOrEmpty_(*maybe)) continue; // Skip NULL/empty values
		
		// Unique-Constraint prüfen für Sparse Index
		bool sparseUnique = false;
		if (hasCachedMetadata) {
			auto it = sparseUniqueCache.find(scol);
			sparseUnique = (it != sparseUniqueCache.end()) ? it->second : isSparseIndexUnique_(table, scol);
		} else {
			sparseUnique = isSparseIndexUnique_(table, scol);
		}
		if (sparseUnique) {
			std::string prefix = makeSparseIndexKey(table, scol, *maybe, "");
			const auto conflict_result =
				hasVisibleUniqueConflict_(prefix, pk, txn);
			if (!conflict_result) {
				return Status::StorageError(
					"Sparse unique constraint scan failed for " +
						std::string(table) + "." + scol,
					conflict_result.error());
			}
			if (*conflict_result) {
				return Status::Error("Sparse unique constraint violation: " + std::string(table) + "." + scol + " = " + *maybe);
			}
		}
		
		const std::string sidxKey = makeSparseIndexKey(table, scol, *maybe, pk);
		if (!stageIndexPut(sidxKey, pkBytes)) {
			return Status::Error("updateIndexesForPut_(mvcc): failed to stage sparse index entry");
		}
	}

	// Geo-Indizes pflegen (v1.3.4: use cache)
	const auto& geoCols = geoColsCache;
	for (const auto& gcol : geoCols) {
		// Geo-Index erwartet zwei Felder: gcol_lat und gcol_lon (oder einfach lat/lon)
		// Konvention: Spaltenname ist z.B. "location", dann Felder "location_lat" und "location_lon"
		std::string latField = gcol + "_lat";
		std::string lonField = gcol + "_lon";
		
		auto maybeLat = newEntity.extractField(latField);
		auto maybeLon = newEntity.extractField(lonField);
		
		if (!maybeLat || !maybeLon) continue; // Skip wenn Koordinaten fehlen
		
		try {
			double lat = std::stod(scalarIndexText(*maybeLat));
			double lon = std::stod(scalarIndexText(*maybeLon));
			
			std::string geohash = encodeGeohash(lat, lon);
			const std::string gidxKey = makeGeoIndexKey(table, gcol, geohash, pk);
			if (!stageIndexPut(gidxKey, pkBytes)) {
				return Status::Error("updateIndexesForPut_(mvcc): failed to stage geo index entry");
			}
		} catch (...) {
			THEMIS_WARN("updateIndexesForPut_(mvcc): Ungültige Geo-Koordinaten für {}.{}: lat={}, lon={}", 
					   table, gcol, *maybeLat, *maybeLon);
			continue;
		}
	}

	// TTL-Indizes pflegen (v1.3.4: use cache)
	const auto& ttlCols = ttlColsCache;
	for (const auto& tcol : ttlCols) {
		auto maybeValue = newEntity.extractField(tcol);
		if (!maybeValue) {
		  continue;
		}
		
		// Calculate expire timestamp: now + TTL seconds (use cached TTL to avoid db.get, v1.3.5)
		auto now = std::chrono::system_clock::now();
		auto epoch = now.time_since_epoch();
		int64_t currentTimestamp = std::chrono::duration_cast<std::chrono::seconds>(epoch).count();
		int64_t ttlSeconds = 0;
		if (hasCachedMetadata) {
			auto it = ttlSecondsCache.find(tcol);
			if (it != ttlSecondsCache.end()) {
			  ttlSeconds = it->second;
			}
		} else {
			ttlSeconds = getTTLSeconds_(table, tcol);
		}
		if (ttlSeconds <= 0) {
		  continue;
		}
		
		const auto expire = checkedExpiry(currentTimestamp, ttlSeconds);
		if (!expire) {
			return Status::Error("updateIndexesForPut_(mvcc): TTL expiry overflow for " +
				std::string(table) + "." + tcol);
		}
		int64_t expireTimestamp = *expire;
		const std::string ttlKey = makeTTLIndexKey(table, tcol, expireTimestamp, pk);
		if (!stageIndexPut(ttlKey, pkBytes)) {
			return Status::Error("updateIndexesForPut_(mvcc): failed to stage TTL index entry");
		}
	}

	// Fulltext-Indizes pflegen (v1.3.4: use cache)
	const auto& fulltextCols = fulltextColsCache;
	for (const auto& fcol : fulltextCols) {
		auto maybeText = newEntity.extractField(fcol);
		if (!maybeText || isNullOrEmpty_(maybeText)) {
		  continue;
		}
		
		// Use cached fulltext config to avoid db.get + JSON parse on every insert (v1.3.5)
		FulltextConfig config = {};
		if (hasCachedMetadata) {
			auto it = fulltextConfigsCache.find(fcol);
			if (it != fulltextConfigsCache.end()) {
				const auto& c = it->second;
				config.stemming_enabled  = c.stemming_enabled;
				config.language          = c.language;
				config.stopwords_enabled = c.stopwords_enabled;
				config.stopwords         = c.stopwords;
				config.normalize_umlauts = c.normalize_umlauts;
			}
		} else {
			const auto parsed = getFulltextConfig(table, fcol);
			if (!parsed) {
				return Status::Error(
					"updateIndexesForPut_(mvcc): invalid fulltext-index metadata for " +
					std::string(fcol));
			}
			config = *parsed;
		}
		auto tokens = tokenize(*maybeText, config);
		
		std::unordered_map<std::string, uint32_t> tf = {};

		for (const auto& t : tokens) { if (!t.empty()) tf[t]++; }
		const std::string dkey = makeFulltextDocLenKey(table, fcol, pk);
		{
			std::string s = std::to_string(tokens.size());
			std::vector<uint8_t> val(s.begin(), s.end());
			if (!stageIndexPut(dkey, val)) {
				return Status::Error("updateIndexesForPut_(mvcc): failed to stage fulltext document metadata");
			}
		}
		for (const auto& [token, count] : tf) {
			const std::string ftKey = makeFulltextIndexKey(table, fcol, token, pk);
			if (!stageIndexPut(ftKey, pkBytes)) {
				return Status::Error("updateIndexesForPut_(mvcc): failed to stage fulltext index entry");
			}
			const std::string tfKey = makeFulltextTFKey(table, fcol, token, pk);
			std::string s = std::to_string(count);
			std::vector<uint8_t> tfVal(s.begin(), s.end());
			if (!stageIndexPut(tfKey, tfVal)) {
				return Status::Error("updateIndexesForPut_(mvcc): failed to stage fulltext term-frequency entry");
			}
		}
	}

	// Partial (filtered) indexes pflegen
	{
		std::unordered_map<std::string, std::string> partialCols;
		for (const auto& col : partialColsOrderCache) {
			auto it = partialPredicatesCache.find(col);
			if (it != partialPredicatesCache.end()) {
				partialCols[col] = it->second;
			}
		}
		for (const auto& [pcol, ppred] : partialCols) {
			// Only index if entity satisfies the predicate
			if (!evaluatePartialPredicate_(newEntity, ppred)) {
			  continue;
			}
			auto maybe = newEntity.extractField(pcol);
			if (!maybe) {
			  continue;
			}
			const std::string value = *maybe;

			// Unique-Constraint prüfen
			bool partialUnique = false;
			if (hasCachedMetadata) {
				auto it = partialUniqueCache.find(pcol);
				partialUnique = (it != partialUniqueCache.end()) ? it->second : isPartialIndexUnique_(table, pcol);
			} else {
				partialUnique = isPartialIndexUnique_(table, pcol);
			}
			if (partialUnique) {
				const std::string checkPrefix = makePartialIndexPrefix(table, pcol, value);
				const auto conflict_result =
					hasVisibleUniqueConflict_(checkPrefix, pk, txn);
				if (!conflict_result) {
					return Status::StorageError(
						"Partial unique constraint scan failed for " +
							std::string(table) + "." + pcol,
						conflict_result.error());
				}
				if (*conflict_result)
					return Status::Error("Partial index unique constraint violation: " +
					                     std::string(table) + "." + pcol + " = " + *maybe);
			}

			const std::string pidxKey = makePartialIndexKey(table, pcol, value, pk);
			if (!stageIndexPut(pidxKey, pkBytes)) {
				return Status::Error("updateIndexesForPut_(mvcc): failed to stage partial index entry");
			}
		}
	}

	return Status::OK();
}

/**
 * @brief Update Indexes For Delete.
 * @param[in] table Input parameter.
 * @param[in] pk Input parameter.
 * @param[in] oldEntityOpt Input parameter.
 * @param[in,out] txn Input/output parameter.
 * @return Return value.
 * @details Calls: db_.secondaryIndexMetadataCache(), get(), has_value(), begin(), end(), find(), loadIndexedColumns_(), loadRangeIndexedColumns_().
 */
SecondaryIndexManager::Status SecondaryIndexManager::updateIndexesForDelete_(
	std::string_view table,
	std::string_view pk,
	const BaseEntity* oldEntityOpt,
	RocksDBWrapper::TransactionWrapper& txn) {

	std::string write_error;
	auto stageIndexDelete = [&txn, &write_error](std::string_view key) {
		if (!txn.del(key)) {
			write_error = "updateIndexesForDelete_(mvcc): failed to stage index deletion";
			return false;
		}
		return true;
	};

	// Use metadata cache to avoid repeated DB meta-scans on every delete/upsert.
	auto& cache = db_.secondaryIndexMetadataCache();
	auto cachedMetadata = cache.get(table);
	if (!cachedMetadata || !cachedMetadata->strictly_validated) {
		auto validated = validatedMetadata_(table);
		if (!validated) {
			return Status::StorageError(
				"updateIndexesForDelete_(mvcc): invalid index metadata",
				validated.error());
		}
		cachedMetadata = std::move(validated.value());
	}
	const bool hasCachedMetadata = true;

	std::unordered_set<std::string> indexedColsCache;
	std::unordered_set<std::string> rangeColsCache;
	std::unordered_set<std::string> sparseColsCache;
	std::unordered_set<std::string> geoColsCache;
	std::unordered_set<std::string> ttlColsCache;
	std::unordered_set<std::string> fulltextColsCache;
	std::unordered_map<std::string, std::string> partialColsCache;
	std::unordered_map<std::string, SecondaryIndexMetadataCache::CachedFulltextConfig> fulltextConfigsCache = {};

	if (hasCachedMetadata) {
		const auto metadata = *cachedMetadata;
		indexedColsCache = metadata.regular_indexes_set;
		rangeColsCache = metadata.range_indexes_set;
		sparseColsCache = {metadata.sparse_indexes.begin(), metadata.sparse_indexes.end()};
		geoColsCache = {metadata.geo_indexes.begin(), metadata.geo_indexes.end()};
		ttlColsCache = {metadata.ttl_indexes.begin(), metadata.ttl_indexes.end()};
		fulltextColsCache = {metadata.fulltext_indexes.begin(), metadata.fulltext_indexes.end()};
		for (const auto& col : metadata.partial_indexes) {
			auto it = metadata.partial_predicates.find(col);
			partialColsCache[col] = (it != metadata.partial_predicates.end()) ? it->second : "";
		}
		fulltextConfigsCache = metadata.fulltext_configs;
	} else {
		auto indexed_load = loadIndexedColumns_(table);
		if (!indexed_load) {
			return Status::Error("updateIndexesForDelete_(mvcc): failed to load index metadata: " +
			                     indexed_load.error().message());
		}
		indexedColsCache = std::move(indexed_load.value());
		auto range_load = loadRangeIndexedColumns_(table);
		if (!range_load) {
			return Status::Error("updateIndexesForDelete_(mvcc): failed to load range-index metadata: " +
			                     range_load.error().message());
		}
		rangeColsCache = std::move(range_load.value());
		auto sparse_load = loadSparseIndexedColumns_(table);
		if (!sparse_load) {
			return Status::Error("updateIndexesForDelete_(mvcc): failed to load sparse-index metadata: " +
			                     sparse_load.error().message());
		}
		sparseColsCache = std::move(sparse_load.value());
		auto geo_load = loadGeoIndexedColumns_(table);
		if (!geo_load) {
			return Status::Error("updateIndexesForDelete_(mvcc): failed to load geo-index metadata: " +
			                     geo_load.error().message());
		}
		geoColsCache = std::move(geo_load.value());
		auto ttl_load = loadTTLIndexedColumns_(table);
		if (!ttl_load) {
			return Status::Error("updateIndexesForDelete_(mvcc): failed to load TTL-index metadata: " +
			                     ttl_load.error().message());
		}
		ttlColsCache = std::move(ttl_load.value());
		auto fulltext_load = loadFulltextIndexedColumns_(table);
		if (!fulltext_load) {
			return Status::Error("updateIndexesForDelete_(mvcc): failed to load fulltext-index metadata: " +
			                     fulltext_load.error().message());
		}
		fulltextColsCache = std::move(fulltext_load.value());
		auto partial_load = loadPartialIndexedColumns_(table);
		if (!partial_load) {
			return Status::Error("updateIndexesForDelete_(mvcc): failed to load partial-index metadata: " +
			                     partial_load.error().message());
		}
		partialColsCache = std::move(partial_load.value());
	}

	const auto& indexedCols = indexedColsCache;
	const auto& rangeCols = rangeColsCache;
	const auto& sparseCols = sparseColsCache;
	const auto& geoCols = geoColsCache;
	const auto& ttlCols = ttlColsCache;
	const auto& fulltextCols = fulltextColsCache;
	const auto& partialCols = partialColsCache;

	if (!oldEntityOpt) {
		// Falls keine alte Entity, können wir die spezifischen Index-Keys nicht sicher bestimmen.
		// Defensive strategy: alle Index-Prefixe für diesen PK löschen via Scan.
		for (const auto& col : indexedCols) {
			std::string prefix = {};
			if (col.find('+') == std::string::npos) {
				// Single
				prefix = std::string("idx:") + std::string(table) + ":" + col + ":";
			} else {
				// Composite
				prefix = std::string("idx:") + std::string(table) + ":" + col + ":";
			}
			// W5: Snapshot pk locally; eliminate [this] capture to avoid manager state closure
			const auto scan = txn.scanPrefix(
				prefix, [&pk, &stageIndexDelete](std::string_view key,
												 std::string_view) {
				if (indexKeyEndsWithPrimaryKey(key, pk) &&
					!stageIndexDelete(key)) {
					return false;
				}
				return true;
			});
			if (!scan) {
				return Status::StorageError(
					"updateIndexesForDelete_(mvcc): index scan failed",
					scan.error());
			}
			if (!write_error.empty()) {
				return Status::Error(std::move(write_error));
			}
		}
		// Auch alle Range-Index-Einträge mit diesem PK für diese Tabelle entfernen
		for (const auto& rcol : rangeCols) {
			std::string rprefix = std::string("ridx:") + std::string(table) + ":" + rcol + ":";
			const auto scan = txn.scanPrefix(
				rprefix, [&pk, &stageIndexDelete](std::string_view key,
												 std::string_view) {
				if (indexKeyEndsWithPrimaryKey(key, pk) &&
					!stageIndexDelete(key)) {
					return false;
				}
				return true;
			});
			if (!scan) {
				return Status::StorageError(
					"updateIndexesForDelete_(mvcc): range index scan failed",
					scan.error());
			}
			if (!write_error.empty()) {
				return Status::Error(std::move(write_error));
			}
		}
		// Partial index entries löschen (via Scan, da Wert unbekannt)
		for (const auto& [pcol, ppred] : partialCols) {
			std::string pprefix = makePartialIndexPrefix(table, pcol);
			const auto scan = txn.scanPrefix(
				pprefix, [&pk, &stageIndexDelete](std::string_view key,
												  std::string_view) {
				if (indexKeyEndsWithPrimaryKey(key, pk) &&
					!stageIndexDelete(key)) {
					return false;
				}
				return true;
			});
			if (!scan) {
				return Status::StorageError(
					"updateIndexesForDelete_(mvcc): partial index scan failed",
					scan.error());
			}
			if (!write_error.empty()) {
				return Status::Error(std::move(write_error));
			}
		}
		return Status::OK();
	}

	// Zielgerichtet löschen basierend auf alten Feldwerten.
	// Metadata sets were materialized once above to avoid deferred state captures.

	for (const auto& col : indexedCols) {
		if (col.find('+') == std::string::npos) {
			// Single-Column
			auto maybe = oldEntityOpt->extractField(col);
			if (!maybe) {
			  continue;
			}
			const std::string encodedVal = encodeKeyComponent(*maybe);
			const std::string idxKey = KeySchema::makeSecondaryIndexKey(table, col, encodedVal, pk);
			if (!stageIndexDelete(idxKey)) {
				return Status::Error(std::move(write_error));
			}
			// Auch Range-Index-Eintrag löschen, falls vorhanden
			if (rangeCols.find(col) != rangeCols.end()) {
				const std::string rkey = makeRangeIndexKey(table, col, *maybe, pk);
				if (!stageIndexDelete(rkey)) {
					return Status::Error(std::move(write_error));
				}
			}
		} else {
			// Composite
			std::vector<std::string> columns;
			size_t start = 0;
			while (start < col.size()) {
				size_t pos = col.find('+', start);
				if (pos == std::string::npos) {
					columns.emplace_back(col.substr(start));
					break;
				}
				columns.emplace_back(col.substr(start, pos - start));
				start = pos + 1;
			}
			
			std::vector<std::string> values = {};

			values.reserve(columns.size());
			bool allPresent = true;
			for (const auto& c : columns) {
				auto maybe = oldEntityOpt->extractField(c);
				if (!maybe) {
					allPresent = false;
					break;
				}
				values.emplace_back(*maybe);
			}
			
			if (!allPresent) {
			  continue;
			}
			
			const std::string idxKey = makeCompositeIndexKey(table, columns, values, pk);
			if (!stageIndexDelete(idxKey)) {
				return Status::Error(std::move(write_error));
			}
		}
	}

	// Zusätzlich: Range-Indizes löschen, die keine passenden Equality-Indizes haben
	{
		for (const auto& rcol : rangeCols) {
			if (indexedCols.find(rcol) != indexedCols.end()) continue; // bereits oben behandelt
			auto maybe = oldEntityOpt->extractField(rcol);
			if (!maybe) {
			  continue;
			}
			const std::string rkey = makeRangeIndexKey(table, rcol, *maybe, pk);
			if (!stageIndexDelete(rkey)) {
				return Status::Error(std::move(write_error));
			}
		}
	}

	// Sparse-Indizes löschen
	{
		for (const auto& scol : sparseCols) {
			auto maybe = oldEntityOpt->extractField(scol);
			if (!maybe || isNullOrEmpty_(*maybe)) continue; // War nicht im Index
			const std::string sidxKey =
				makeSparseIndexKey(table, scol, *maybe, pk);
			if (!stageIndexDelete(sidxKey)) {
				return Status::Error(std::move(write_error));
			}
		}
	}

	// Geo-Indizes löschen
	{
		for (const auto& gcol : geoCols) {
			std::string latField = gcol + "_lat";
			std::string lonField = gcol + "_lon";
			
			auto maybeLat = oldEntityOpt->extractField(latField);
			auto maybeLon = oldEntityOpt->extractField(lonField);
			
			if (!maybeLat || !maybeLon) {
			  continue;
			}
			
			try {
				double lat = std::stod(scalarIndexText(*maybeLat));
				double lon = std::stod(scalarIndexText(*maybeLon));
				
				std::string geohash = encodeGeohash(lat, lon);
				const std::string gidxKey = makeGeoIndexKey(table, gcol, geohash, pk);
				if (!stageIndexDelete(gidxKey)) {
					return Status::Error(std::move(write_error));
				}
			} catch (...) {
				// Koordinaten waren ungültig, wahrscheinlich war kein Index-Eintrag vorhanden
				continue;
			}
		}
	}

	// TTL-Indizes löschen
	{
		for (const auto& tcol : ttlCols) {
			auto maybeValue = oldEntityOpt->extractField(tcol);
			if (!maybeValue) {
			  continue;
			}
			
			// We need to find the TTL index entry, but we don't know the exact timestamp
			// Scan the TTL index prefix and delete matching PKs
			std::string prefix = makeTTLIndexPrefix(table, tcol);
			bool malformed = false;
			const auto scan = txn.scanPrefix(
				prefix, [&pk, &stageIndexDelete, &prefix, &malformed](
					std::string_view key, std::string_view) {
				const auto extracted_pk =
					decodeTTLPrimaryKeySuffix(prefix, key);
				if (!extracted_pk) {
					malformed = true;
					return false;
				}
				if (*extracted_pk == pk &&
					!stageIndexDelete(key)) {
					return false;
				}
				return true;
			});
			if (!scan) {
				txn.rejectSecondaryIndexWrite();
				return Status::StorageError(
					"updateIndexesForDelete_(mvcc): TTL index scan failed",
					scan.error());
			}
			if (malformed) {
				txn.rejectSecondaryIndexWrite();
				return Status::StorageError(
					"updateIndexesForDelete_(mvcc): TTL index key is malformed",
					Error(
						errors::ErrorCode::ERR_STORAGE_CORRUPTION,
						"TTL key is missing its primary-key suffix"));
			}
			if (!write_error.empty()) {
				return Status::Error(write_error);
			}
		}
	}

	// Fulltext-Indizes löschen
	{
		for (const auto& fcol : fulltextCols) {
			auto maybeText = oldEntityOpt->extractField(fcol);
			if (!maybeText || isNullOrEmpty_(maybeText)) {
			  continue;
			}
			
			// Use cached fulltext config to avoid db.get + JSON parse on every upsert/delete (v1.3.5)
			FulltextConfig config = {};
			if (hasCachedMetadata) {
				auto it = fulltextConfigsCache.find(fcol);
				if (it != fulltextConfigsCache.end()) {
					const auto& c = it->second;
					config.stemming_enabled  = c.stemming_enabled;
					config.language          = c.language;
					config.stopwords_enabled = c.stopwords_enabled;
					config.stopwords         = c.stopwords;
					config.normalize_umlauts = c.normalize_umlauts;
				}
			} else {
				const auto parsed = getFulltextConfig(table, fcol);
				if (!parsed) {
					return Status::Error(
						"updateIndexesForDelete_(mvcc): invalid fulltext-index metadata for " +
						std::string(fcol));
				}
				config = *parsed;
			}
			auto tokens = tokenize(*maybeText, config);
			
			std::unordered_set<std::string> uniqueTokens(tokens.begin(), tokens.end());
			for (const auto& token : uniqueTokens) {
				if (token.empty()) {
				  continue;
				}
				const std::string ftKey = makeFulltextIndexKey(table, fcol, token, pk);
				if (!stageIndexDelete(ftKey)) {
					return Status::Error(std::move(write_error));
				}
				const std::string tfKey = makeFulltextTFKey(table, fcol, token, pk);
				if (!stageIndexDelete(tfKey)) {
					return Status::Error(std::move(write_error));
				}
			}
			// DocLength löschen
			const std::string dkey = makeFulltextDocLenKey(table, fcol, pk);
			if (!stageIndexDelete(dkey)) {
				return Status::Error(std::move(write_error));
			}
		}
	}

	// Partial (filtered) indexes löschen
	{
		for (const auto& [pcol, ppred] : partialCols) {
			auto maybe = oldEntityOpt->extractField(pcol);
			if (!maybe) {
			  continue;
			}
			const std::string pidxKey =
				makePartialIndexKey(table, pcol, *maybe, pk);
			if (!stageIndexDelete(pidxKey)) {
				return Status::Error(std::move(write_error));
			}
		}
	}

	return Status::OK();
}

} // namespace themis
