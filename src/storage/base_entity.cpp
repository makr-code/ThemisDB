/**
 * @file base_entity.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "storage/base_entity.h"
#include "utils/serialization.h"
#include "utils/logger.h"
#include "utils/geo/ewkb.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <sstream>
#include <limits>
#include <new>

#if __has_include(<simdjson.h>)
#include <simdjson.h>
#define THEMIS_HAS_SIMDJSON 1
#else
#define THEMIS_HAS_SIMDJSON 0
#endif

namespace themis {

namespace {
nlohmann::json parseFullJsonObject(const BaseEntity::Blob& blob) {
    if (blob.empty()) {
        return nlohmann::json::object();
    }
    auto document = nlohmann::json::parse(blob.begin(), blob.end(), nullptr, false);
    if (!document.is_object()) {
        throw std::runtime_error("JSON parse failed: root is not a valid object");
    }
    return document;
}

bool fitsFloat(double number) {
    constexpr double limit = std::numeric_limits<float>::max();
    return std::isfinite(number) && number >= -limit && number <= limit;
}

template <typename Consumer>
void visitBinaryFields(
    const BaseEntity::Blob& blob,
    Consumer&& consume) {
    try {
        utils::Serialization::Decoder decoder(blob);
        const size_t num_fields = decoder.beginObject();
        if (num_fields > blob.size() / 2) {
            throw std::runtime_error(
                "Binary parse failed: invalid field count in serialized entity");
        }

        for (size_t i = 0; i < num_fields; ++i) {
            if (!decoder.hasMore()) {
                throw std::runtime_error(
                    "Binary parse failed: truncated serialized entity");
            }

            std::string field_name = decoder.decodeString();
            const auto type = decoder.peekType();
            switch (type) {
                case utils::Serialization::TypeTag::NULL_VALUE:
                    decoder.readTag();
                    consume(std::move(field_name), Value{std::monostate{}});
                    break;
                case utils::Serialization::TypeTag::BOOL_FALSE:
                    [[fallthrough]];
                case utils::Serialization::TypeTag::BOOL_TRUE:
                    consume(std::move(field_name),
                            Value{decoder.decodeBool()});
                    break;
                case utils::Serialization::TypeTag::INT32:
                    [[fallthrough]];
                case utils::Serialization::TypeTag::INT64:
                    consume(std::move(field_name),
                            Value{decoder.decodeInt64()});
                    break;
                case utils::Serialization::TypeTag::UINT32:
                    consume(std::move(field_name),
                            Value{static_cast<int64_t>(
                                decoder.decodeUInt32())});
                    break;
                case utils::Serialization::TypeTag::UINT64: {
                    const auto decoded = decoder.decodeUInt64();
                    if (decoded > static_cast<uint64_t>(
                            std::numeric_limits<int64_t>::max())) {
                        THEMIS_ERROR(
                            "UINT64 value {} exceeds INT64_MAX for field '{}'. "
                            "Value will be clamped. Consider using binary blob "
                            "for full uint64 range.",
                            decoded, field_name);
                        consume(std::move(field_name),
                                Value{std::numeric_limits<int64_t>::max()});
                    } else {
                        consume(std::move(field_name),
                                Value{static_cast<int64_t>(decoded)});
                    }
                    break;
                }
                case utils::Serialization::TypeTag::FLOAT:
                    consume(std::move(field_name),
                            Value{static_cast<double>(
                                decoder.decodeFloat())});
                    break;
                case utils::Serialization::TypeTag::DOUBLE:
                    consume(std::move(field_name),
                            Value{decoder.decodeDouble()});
                    break;
                case utils::Serialization::TypeTag::STRING:
                    consume(std::move(field_name),
                            Value{decoder.decodeString()});
                    break;
                case utils::Serialization::TypeTag::VECTOR_FLOAT:
                    consume(std::move(field_name),
                            Value{decoder.decodeFloatVector()});
                    break;
                case utils::Serialization::TypeTag::BINARY:
                    consume(std::move(field_name),
                            Value{decoder.decodeBinary()});
                    break;
                default:
                    THEMIS_ERROR(
                        "Unknown or unsupported type tag {} for field '{}'. "
                        "Cannot safely continue parsing.",
                        static_cast<int>(type), field_name);
                    throw std::runtime_error(
                        "Unknown type tag encountered while parsing "
                        "BaseEntity binary blob");
            }
        }

        decoder.endObject();
        if (decoder.hasError()) {
            throw std::runtime_error(
                "Binary parse failed: truncated or malformed serialized entity");
        }
        if (decoder.hasMore()) {
            throw std::runtime_error(
                "Binary parse failed: trailing bytes after serialized entity");
        }
    } catch (const std::bad_alloc&) {
        throw;
    } catch (const std::invalid_argument&) {
        throw;
    } catch (const std::exception& e) {
        THEMIS_ERROR("Binary parse error: {}", e.what());
        throw std::runtime_error("Binary parse failed");
    }
}
} // namespace

// Global simdjson parser (thread-local for thread safety)
#if THEMIS_HAS_SIMDJSON
thread_local simdjson::ondemand::parser g_parser;
#endif

// ===== Constructors =====

BaseEntity::BaseEntity(std::string_view pk) : primary_key_(pk) {}

BaseEntity::BaseEntity(std::string_view pk, const FieldMap& fields) 
    : primary_key_(pk) {
    field_cache_ = std::make_shared<FieldMap>(fields);
    cache_valid_ = true;
    rebuildBlob();
}

BaseEntity::BaseEntity(std::string_view pk, Blob blob, Format format) 
    : primary_key_(pk), blob_(std::move(blob)), format_(format) {}

/**
 * @brief ===== Blob Management =====
 * @param[in] blob Input parameter.
 * @param[in] format Input parameter.
 * @details Calls: std::move(), invalidateCache().
 */

void BaseEntity::setBlob(Blob blob, Format format) {
    blob_ = std::move(blob);
    format_ = format;
    invalidateCache();
}

/**
 * @brief Clear.
 * @details Calls: invalidateCache().
 */
void BaseEntity::clear() {
    primary_key_.clear();
    blob_.clear();
    invalidateCache();
}

// ===== Field Access =====

void BaseEntity::ensureCache() const {
    if (cache_valid_ && field_cache_) {
        return;
    }
    
    // Keep malformed data distinct from a valid empty entity on every read.
    if (parse_failed_) {
        throw std::runtime_error("Entity blob parsing previously failed");
    }
    
    if (blob_.empty()) {
        field_cache_ = std::make_shared<FieldMap>();
        cache_valid_ = true;
        return;
    }
    
    try {
        FieldMap parsed_fields;
        if (format_ == Format::JSON) {
            parsed_fields = parseJson();
        } else {
            parsed_fields = parseBinary();
        }
        field_cache_ = std::make_shared<FieldMap>(std::move(parsed_fields));
        cache_valid_ = true;
    } catch (const std::runtime_error& e) {
        THEMIS_ERROR("Failed to parse entity blob (format={}): {}", 
                     format_ == Format::JSON ? "JSON" : "BINARY", e.what());
        parse_failed_ = true;
        field_cache_.reset();
        cache_valid_ = false;
        throw;
    }
}

bool BaseEntity::isParseSuccessful() const {
    try {
        ensureCache();
        return true;
    } catch (const std::runtime_error&) {
        if (!parse_failed_) {
            throw;
        }
        return false;
    }
}

/**
 * @brief Invalidate Cache.
 * @details Calls: reset().
 */
void BaseEntity::invalidateCache() {
    cache_valid_ = false;
    parse_failed_ = false;  // Reset parse failure flag on explicit invalidation
    field_cache_.reset();
}

bool BaseEntity::hasField(std::string_view field_name) const {
    // data_race scanner alert: ensureCache() initializes field_cache_ once;
    // after that only const reads occur.  The scanner cannot prove
    // single-threaded access, but BaseEntity instances are not shared across
    // threads — false positive.
    ensureCache();
    return field_cache_->find(std::string(field_name)) != field_cache_->end();
}

std::optional<Value> BaseEntity::getField(std::string_view field_name) const {
    ensureCache();
    // data_race scanner alert: field_cache_ is fully populated by ensureCache()
    // before this read — no concurrent writer; false positive.
    auto it = field_cache_->find(std::string(field_name));
    if (it != field_cache_->end()) {
        if (it->second.valueless_by_exception()) return it->second;
        return std::visit([](const auto& value) -> std::optional<Value> {
            using T = std::decay_t<decltype(value)>;
            return std::optional<Value>(std::in_place, std::in_place_type<T>, value);
        }, it->second);
    }
    return std::nullopt;
}

std::string BaseEntity::getFieldString(std::string_view field_name) const {
    auto val = getFieldAsString(field_name);
    return val.value_or(std::string());
}

int64_t BaseEntity::getFieldInt(std::string_view field_name) const {
    auto val = getFieldAsInt(field_name);
    return val.value_or(0);
}

std::optional<std::string> BaseEntity::getFieldAsString(std::string_view field_name) const {
    auto value = getField(field_name);
    if (!value) {
      return std::nullopt;
    }
    return std::visit([](auto&& arg) -> std::optional<std::string> {
        using T = std::decay_t<decltype(arg)>;
        if constexpr (std::is_same_v<T, std::string>) {
            return arg;
        } else if constexpr (std::is_same_v<T, int64_t>) {
            return std::to_string(arg);
        } else if constexpr (std::is_same_v<T, double>) {
            if (!std::isfinite(arg)) {
                return std::nullopt;
            }
            return nlohmann::json(arg).dump();
        } else if constexpr (std::is_same_v<T, bool>) {
            return arg ? "true" : "false";
        }
        return std::nullopt;
    }, *value);
}

std::optional<int64_t> BaseEntity::getFieldAsInt(std::string_view field_name) const {
    auto value = getField(field_name);
    if (!value) {
      return std::nullopt;
    }
    
    return std::visit([](auto&& arg) -> std::optional<int64_t> {
        using T = std::decay_t<decltype(arg)>;
        if constexpr (std::is_same_v<T, int64_t>) {
            return arg;
        } else if constexpr (std::is_same_v<T, double>) {
            return static_cast<int64_t>(arg);
        } else if constexpr (std::is_same_v<T, bool>) {
            return arg ? 1 : 0;
        } else if constexpr (std::is_same_v<T, std::string>) {
            try {
                size_t pos = 0;
                int64_t parsed = std::stoll(arg, &pos, 10);
                if (pos == arg.size()) {
                    return parsed;
                }
                return std::nullopt;
            } catch (...) {
                THEMIS_DEBUG("base_entity::getFieldAsInt: string-to-int64 parse error, returning nullopt");
                return std::nullopt;
            }
        }
        return std::nullopt;
    }, *value);
}

std::optional<double> BaseEntity::getFieldAsDouble(std::string_view field_name) const {
    auto value = getField(field_name);
    if (!value) {
      return std::nullopt;
    }
    
    return std::visit([](auto&& arg) -> std::optional<double> {
        using T = std::decay_t<decltype(arg)>;
        if constexpr (std::is_same_v<T, double>) {
            return arg;
        } else if constexpr (std::is_same_v<T, int64_t>) {
            return static_cast<double>(arg);
        }
        return std::nullopt;
    }, *value);
}

std::optional<bool> BaseEntity::getFieldAsBool(std::string_view field_name) const {
    auto value = getField(field_name);
    if (!value) {
      return std::nullopt;
    }
    
    return std::visit([](auto&& arg) -> std::optional<bool> {
        using T = std::decay_t<decltype(arg)>;
        if constexpr (std::is_same_v<T, bool>) {
            return arg;
        } else if constexpr (std::is_same_v<T, int64_t>) {
            return arg != 0;
        }
        return std::nullopt;
    }, *value);
}

std::optional<std::vector<float>> BaseEntity::getFieldAsVector(std::string_view field_name) const {
    ensureCache();
    const auto it = field_cache_->find(std::string(field_name));
    if (it == field_cache_->end()) return std::nullopt;

    return std::visit([](const auto& arg) -> std::optional<std::vector<float>> {
        using T = std::decay_t<decltype(arg)>;
        if constexpr (std::is_same_v<T, std::vector<float>>) {
            return arg;
        }
        return std::nullopt;
    }, it->second);
}

std::optional<std::vector<std::string>> BaseEntity::getFieldAsStringArray(std::string_view field_name) const {
    if (format_ == Format::JSON) {
        ensureCache();
        const auto document = parseFullJsonObject(blob_);
        const auto it = document.find(std::string(field_name));
        if (it != document.end() && it->is_array()) {
            std::vector<std::string> result;
            result.reserve(it->size());
            for (const auto& element : *it) {
                result.push_back(element.is_string()
                    ? element.get<std::string>() : element.dump());
            }
            return result;
        }
    }
    auto strOpt = getFieldAsString(field_name);
    if (!strOpt.has_value()) {
        return std::nullopt;
    }
    const std::string& raw = *strOpt;
    if (raw.empty()) {
        return std::vector<std::string>{};
    }

    // Try JSON array first (e.g. ["label1","label2"]).
    if (raw.front() == '[') {
        try {
            auto arr = nlohmann::json::parse(raw);
            if (arr.is_array()) {
                std::vector<std::string> result = {};

                result.reserve(arr.size());
                for (const auto& el : arr) {
                    if (el.is_string()) {
                        result.push_back(el.get<std::string>());
                    } else {
                        result.push_back(el.dump());
                    }
                }
                return result;
            }
        } catch (const nlohmann::json::exception&) {
            // Not valid JSON — fall through to comma-split below.
        }
    }

    // Legacy comma-separated fallback.
    std::vector<std::string> result;
    /**
     * @brief Ss.
     * @param[in] raw Input parameter.
     * @return Return value.
     */
    std::stringstream ss(raw);
    std::string token = {};
    while (std::getline(ss, token, ',')) {
        token.erase(0, token.find_first_not_of(" \t"));
        // iterator_invalidation scanner alert: find_last_not_of returns a
        // size_type position, not an iterator — erase(pos+1) does not
        // invalidate any iterator; false positive.
        auto last = token.find_last_not_of(" \t");
        if (last != std::string::npos) {
            token.erase(last + 1);
        } else {
            token.clear();
        }
        if (!token.empty()) {
            result.push_back(std::move(token));
        }
    }
    return result;
}

/**
 * @brief Set Field.
 * @param[in] field_name Name of the field.
 * @param[in] value Input parameter.
 * @details Calls: empty(), spdlog::error(), ensureCache(), use_count(), std::string(), rebuildBlob().
 */
void BaseEntity::setField(std::string_view field_name, const Value& value) {
    if (field_name.empty()) {
        spdlog::error("BaseEntity::setField: field_name is empty");
        return;  // Fail-closed: prevent empty-key map corruption
    }
    
    ensureCache();
    if (format_ == Format::JSON) {
        auto document = parseFullJsonObject(blob_);
        if (std::holds_alternative<std::vector<uint8_t>>(value)) {
            const bool hasStructuredFields = std::any_of(
                document.begin(), document.end(),
                [](const auto& field) { return field.is_structured(); });
            if (hasStructuredFields) {
                throw std::invalid_argument(
                    "Cannot add a binary field without losing structured JSON fields");
            }
        } else {
            auto& field = document[std::string(field_name)];
            std::visit([&field](const auto& item) {
                using T = std::decay_t<decltype(item)>;
                if constexpr (std::is_same_v<T, std::monostate>) {
                    field = nullptr;
                } else if constexpr (std::is_same_v<T, double>) {
                    if (!std::isfinite(item)) {
                        throw std::invalid_argument("JSON numbers must be finite");
                    }
                    field = item;
                } else if constexpr (std::is_same_v<T, std::vector<float>>) {
                    if (!std::all_of(item.begin(), item.end(),
                                     [](float number) { return std::isfinite(number); })) {
                        throw std::invalid_argument("JSON numbers must be finite");
                    }
                    field = item;
                } else if constexpr (!std::is_same_v<T, std::vector<uint8_t>>) {
                    field = item;
                }
            }, value);
            const auto encoded = document.dump();
            Blob updated(encoded.begin(), encoded.end());
            blob_ = std::move(updated);
            invalidateCache();
            return;
        }
    }
    if (field_cache_ && field_cache_.use_count() > 1) {
        field_cache_ = std::make_shared<FieldMap>(*field_cache_);
    }
    (*field_cache_)[std::string(field_name)] = value;
    rebuildBlob();
}

BaseEntity::FieldMap BaseEntity::getAllFields() const {
    ensureCache();
    return *field_cache_;
}

// ===== JSON Parsing (simdjson) =====

BaseEntity::FieldMap BaseEntity::parseJson() const {
    FieldMap fields;
    
    try {
#if THEMIS_HAS_SIMDJSON
        // Use simdjson on-demand API for maximum speed
        simdjson::padded_string padded(reinterpret_cast<const char*>(blob_.data()),blob_.size());

        // Obtain a document and object from the parser (store intermediate values as named variables
        // to satisfy the ondemand API requirements that some getters expect lvalue receivers).
        auto doc = g_parser.iterate(padded);
        auto obj = doc.get_object();
        if (obj.error()) {
            throw std::runtime_error(
                std::string("JSON root must be an object: ") +
                simdjson::error_message(obj.error()));
        }

        for (auto field : obj.value_unsafe()) {
            auto key_res = field.unescaped_key();
            if (key_res.error()) {
                throw std::runtime_error(
                    std::string("JSON field key is malformed: ") +
                    simdjson::error_message(key_res.error()));
            }
            std::string key_str(key_res.value_unsafe());

            auto val_res = field.value();
            if (val_res.error()) {
                throw std::runtime_error(
                    std::string("JSON field value is malformed: ") +
                    simdjson::error_message(val_res.error()));
            }
            
            // Determine type and convert
            auto type_res = val_res.type();
            if (type_res.error()) {
                throw std::runtime_error(
                    std::string("JSON field type is malformed: ") +
                    simdjson::error_message(type_res.error()));
            }
            auto type = type_res.value_unsafe();

            switch (type) {
                case simdjson::ondemand::json_type::null:
                    fields[key_str] = std::monostate{};
                    break;

                case simdjson::ondemand::json_type::boolean: {
                    auto bres = val_res.get_bool();
                    if (bres.error()) {
                        throw std::runtime_error(
                            std::string("JSON boolean is malformed: ") +
                            simdjson::error_message(bres.error()));
                    }
                    fields[key_str] = bres.value_unsafe();
                    break;
                }

                case simdjson::ondemand::json_type::number: {
                    // Try int first, then double
                    auto ires = val_res.get_int64();
                    if (!ires.error()) {
                        fields[key_str] = ires.value_unsafe();
                    } else {
                        auto dres = val_res.get_double();
                        if (dres.error()) {
                            throw std::runtime_error(
                                std::string("JSON number is malformed: ") +
                                simdjson::error_message(dres.error()));
                        }
                        fields[key_str] = dres.value_unsafe();
                    }
                    break;
                }

                case simdjson::ondemand::json_type::string: {
                    auto sv_res = val_res.get_string();
                    if (sv_res.error()) {
                        throw std::runtime_error(
                            std::string("JSON string is malformed: ") +
                            simdjson::error_message(sv_res.error()));
                    }
                    fields[key_str] = std::string(sv_res.value_unsafe());
                    break;
                }

                case simdjson::ondemand::json_type::array: {
                    // Check if it's a float vector (for embeddings)
                    auto arr_res = val_res.get_array();
                    if (arr_res.error()) {
                        throw std::runtime_error(
                            std::string("JSON array is malformed: ") +
                            simdjson::error_message(arr_res.error()));
                    }
                    std::vector<float> vec;
                    bool is_float_vec = true;

                    for (auto elem_res : arr_res.value_unsafe()) {
                        auto elem_type = elem_res.type();
                        if (elem_type.error()) {
                            throw std::runtime_error(
                                std::string("JSON array element is malformed: ") +
                                simdjson::error_message(elem_type.error()));
                        }
                        if (elem_type.value_unsafe() != simdjson::ondemand::json_type::number) {
                            is_float_vec = false;
                            break;
                        }
                        auto dres = elem_res.get_double();
                        if (dres.error()) {
                            throw std::runtime_error(
                                std::string("JSON array number is malformed: ") +
                                simdjson::error_message(dres.error()));
                        }
                        const double number = dres.value_unsafe();
                        if (!fitsFloat(number)) {
                            is_float_vec = false;
                            break;
                        }
                        vec.push_back(static_cast<float>(number));
                    }

                    if (is_float_vec) {
                        fields[key_str] = vec;
                    }
                    // Note: nested objects/arrays not fully supported yet
                    break;
                }

                default:
                    // Skip objects and other complex types for now
                    break;
            }
        }
    } catch (const simdjson::simdjson_error& e) {
        THEMIS_ERROR("simdjson parse error: {}", e.what());
        throw std::runtime_error("JSON parse failed");
    }
#else
        auto json_obj = nlohmann::json::parse(blob_.begin(), blob_.end());
        if (!json_obj.is_object()) {
            throw std::runtime_error("JSON parse failed: root is not an object");
        }

        for (auto it = json_obj.begin(); it != json_obj.end(); ++it) {
            const std::string key = it.key();
            const auto& value = it.value();

            if (value.is_null()) {
                fields[key] = std::monostate{};
            } else if (value.is_boolean()) {
                fields[key] = value.get<bool>();
            } else if (value.is_number_integer() || value.is_number_unsigned()) {
                fields[key] = value.get<int64_t>();
            } else if (value.is_number_float()) {
                fields[key] = value.get<double>();
            } else if (value.is_string()) {
                fields[key] = value.get<std::string>();
            } else if (value.is_array()) {
                std::vector<float> vec;
                bool is_float_vec = true;
                for (const auto& elem : value) {
                    if (elem.is_number()) {
                        const double number = elem.get<double>();
                        if (!fitsFloat(number)) {
                            is_float_vec = false;
                            break;
                        }
                        vec.push_back(static_cast<float>(number));
                    } else {
                        is_float_vec = false;
                        break;
                    }
                }
                if (is_float_vec) {
                    fields[key] = vec;
                }
            }
        }
    } catch (const nlohmann::json::exception& e) {
        THEMIS_ERROR("nlohmann::json parse error: {}", e.what());
        throw std::runtime_error("JSON parse failed");
    }
#endif
    
    return fields;
}

// ===== Binary Parsing =====

BaseEntity::FieldMap BaseEntity::parseBinary() const {
    FieldMap fields;
    visitBinaryFields(blob_, [&fields](std::string name, Value value) {
        fields.insert_or_assign(std::move(name), std::move(value));
    });
    return fields;
}

/**
 * @brief ===== Serialization =====
 * @details Calls: empty(), clear(), beginObject(), size(), encodeString(), std::visit(), constexpr(), encodeNull().
 */

void BaseEntity::rebuildBlob() {
    if (!field_cache_ || field_cache_->empty()) {
        blob_.clear();
        return;
    }
    
    // Always use binary format for storage (more efficient)
    utils::Serialization::Encoder encoder;
    
    encoder.beginObject(field_cache_->size());
    
    for (const auto& [name, value] : *field_cache_) {
        encoder.encodeString(name);
        
        std::visit([&encoder](auto&& arg) {
            using T = std::decay_t<decltype(arg)>;
            if constexpr (std::is_same_v<T, std::monostate>) {
                encoder.encodeNull();
            } else if constexpr (std::is_same_v<T, bool>) {
                encoder.encodeBool(arg);
            } else if constexpr (std::is_same_v<T, int64_t>) {
                encoder.encodeInt64(arg);
            } else if constexpr (std::is_same_v<T, double>) {
                encoder.encodeDouble(arg);
            } else if constexpr (std::is_same_v<T, std::string>) {
                encoder.encodeString(arg);
            } else if constexpr (std::is_same_v<T, std::vector<float>>) {
                encoder.encodeFloatVector(arg);
            } else if constexpr (std::is_same_v<T, std::vector<uint8_t>>) {
                encoder.encodeBinary(arg);
            }
        }, value);
    }
    
    encoder.endObject();
    blob_ = encoder.finish();
    format_ = Format::BINARY;
}

BaseEntity::Blob BaseEntity::serialize() const {
    return blob_;
}

std::string BaseEntity::toJson() const {
    if (format_ == Format::JSON) {
        return parseFullJsonObject(blob_).dump();
    }

    if (blob_.empty()) {
        return "{}";
    }

    nlohmann::json document = nlohmann::json::object();
    visitBinaryFields(
        blob_,
        [&document](std::string name, Value value) {
        auto& field = document[std::move(name)];
        std::visit([&field](auto&& arg) {
            using T = std::decay_t<decltype(arg)>;
            if constexpr (std::is_same_v<T, std::monostate>) {
                field = nullptr;
            } else if constexpr (std::is_same_v<T, bool>) {
                field = arg;
            } else if constexpr (std::is_same_v<T, int64_t>) {
                field = arg;
            } else if constexpr (std::is_same_v<T, double>) {
                if (!std::isfinite(arg)) {
                    throw std::invalid_argument(
                        "Non-finite binary fields cannot be represented as JSON");
                }
                field = arg;
            } else if constexpr (std::is_same_v<T, std::string>) {
                field = arg;
            } else if constexpr (std::is_same_v<T, std::vector<float>>) {
                if (!std::all_of(arg.begin(), arg.end(),
                                 [](float number) { return std::isfinite(number); })) {
                    throw std::invalid_argument(
                        "Non-finite binary fields cannot be represented as JSON");
                }
                field = arg;
            } else if constexpr (std::is_same_v<T, std::vector<uint8_t>>) {
                field = nlohmann::json::array();
                for (const uint8_t byte : arg) {
                    field.push_back(byte);
                }
            }
        }, value);
    });

    return document.dump();
}

/**
 * @brief ===== Factory Methods =====
 * @param[in] pk Input parameter.
 * @param[in] json_str Input parameter.
 * @return Return value.
 * @details Calls: entity(), Blob(), begin(), end().
 */

BaseEntity BaseEntity::fromJson(std::string_view pk, std::string_view json_str) {
    BaseEntity entity(pk);
    entity.blob_ = Blob(json_str.begin(), json_str.end());
    entity.format_ = Format::JSON;
    return entity;
}

/**
 * @brief From Fields.
 * @param[in] pk Input parameter.
 * @param[in] fields Input parameter.
 * @return Return value.
 * @details Calls: BaseEntity().
 */
BaseEntity BaseEntity::fromFields(std::string_view pk, const FieldMap& fields) {
    return BaseEntity(pk, fields);
}

/**
 * @brief Deserialize.
 * @param[in] pk Input parameter.
 * @param[in] blob Input parameter.
 * @return Return value.
 * @details Calls: empty(), BaseEntity().
 */
BaseEntity BaseEntity::deserialize(std::string_view pk, const Blob& blob) {
    // model_integrity_gap scanner alert: BaseEntity stores application-layer
    // document blobs (JSON/binary); integrity verification is the caller's
    // responsibility (e.g., WAL CRC, RocksDB checksums).  This function is a
    // thin wrapper — false positive.
    Format fmt = Format::BINARY;
    const auto first = std::find_if_not(blob.begin(), blob.end(), [](uint8_t c) {
        return c == ' ' || c == '\t' || c == '\n' || c == '\r';
    });
    if (first != blob.end() && (*first == '{' || *first == '[')) {
        fmt = Format::JSON;
    }
    return BaseEntity(pk, blob, fmt);
}

BaseEntity BaseEntity::deserialize(std::string_view pk, Blob&& blob) {
    Format fmt = Format::BINARY;
    const auto first = std::find_if_not(blob.begin(), blob.end(), [](uint8_t c) {
        return c == ' ' || c == '\t' || c == '\n' || c == '\r';
    });
    if (first != blob.end() && (*first == '{' || *first == '[')) {
        fmt = Format::JSON;
    }
    return BaseEntity(pk, std::move(blob), fmt);
}

// ===== Index Support (Fast Extraction) =====

std::optional<std::string> BaseEntity::extractField(std::string_view field_name) const {
    const auto value = getField(field_name);
    if (!value) {
        return std::nullopt;
    }
    return encodeScalarIndexValue(*value);
}

std::optional<std::string> BaseEntity::encodeScalarIndexValue(const Value& value) {
    return std::visit([](auto&& arg) -> std::optional<std::string> {
        using T = std::decay_t<decltype(arg)>;
        if constexpr (std::is_same_v<T, std::string>) {
            return "s:" + arg;
        } else if constexpr (std::is_same_v<T, int64_t>) {
            return "i:" + std::to_string(arg);
        } else if constexpr (std::is_same_v<T, double>) {
            if (!std::isfinite(arg)) {
                return std::nullopt;
            }
            return "d:" + nlohmann::json(arg).dump();
        } else if constexpr (std::is_same_v<T, bool>) {
            return arg ? "b:true" : "b:false";
        }
        return std::nullopt;
    }, value);
}

std::optional<std::vector<float>> BaseEntity::extractVector(std::string_view field_name) const {
    return getFieldAsVector(field_name);
}

BaseEntity::Attributes BaseEntity::extractAllFields() const {
    ensureCache();
    
    Attributes attrs;
    for (const auto& [name, value] : *field_cache_) {
        if (const auto encoded = encodeScalarIndexValue(value)) {
            attrs[name] = *encoded;
        }
    }
    
    return attrs;
}

BaseEntity::Attributes BaseEntity::extractFieldsWithPrefix(std::string_view prefix) const {
    ensureCache();
    
    Attributes attrs;
    for (const auto& [name, value] : *field_cache_) {
        if (name.starts_with(prefix)) {
            if (const auto encoded = encodeScalarIndexValue(value)) {
                attrs[name] = *encoded;
            }
        }
    }
    
    return attrs;
}

/**
 * @brief ===== Geo Support (Cross-Cutting Capability) =====
 * @param[in] ewkb Input parameter.
 * @details Calls: geo::EWKBParser::parse(), geo::EWKBParser::computeSidecar(), reset().
 */

void BaseEntity::setGeometry(const Blob& ewkb) {
    geometry_ = ewkb;
    
    // Compute sidecar automatically
    try {
        auto geom_info = geo::EWKBParser::parse(ewkb);
        geo_sidecar_ = geo::EWKBParser::computeSidecar(geom_info);
    } catch (const std::exception&) {
        // Log warning but don't fail
        geo_sidecar_.reset();
    }
}

/**
 * @brief Set Geo Sidecar.
 * @param[in] sidecar Input parameter.
 * @details Implements setGeoSidecar without additional internal calls.
 */
void BaseEntity::setGeoSidecar(const geo::GeoSidecar& sidecar) {
    geo_sidecar_ = sidecar;
}

/**
 * @brief Clear Geometry.
 * @details Calls: reset().
 */
void BaseEntity::clearGeometry() {
    geometry_.reset();
    geo_sidecar_.reset();
}

// ===== Rotary Embeddings Support =====

bool BaseEntity::hasRotatedEmbedding(std::string_view field_name) const {
    std::string rotation_pos_field = std::string(field_name) + "_rotation_pos";
    return hasField(rotation_pos_field);
}

std::optional<size_t> BaseEntity::getRotationPosition(std::string_view field_name) const {
    std::string rotation_pos_field = std::string(field_name) + "_rotation_pos";
    auto pos_value = getFieldAsInt(rotation_pos_field);
    if (pos_value && *pos_value >= 0) {
        // Safe conversion: already verified non-negative
        return static_cast<size_t>(*pos_value);
    }
    return std::nullopt;
}

std::optional<std::string> BaseEntity::getRotationType(std::string_view field_name) const {
    std::string rotation_type_field = std::string(field_name) + "_rotation_type";
    return getFieldAsString(rotation_type_field);
}

} // namespace themis
