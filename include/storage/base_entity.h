/**
 * @file base_entity.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include <memory>
#include <string>
#include <string_view>
#include <optional>
#include <vector>
#include <map>
#include <variant>
#include "utils/geo/ewkb.h"  // For GeoSidecar definition

namespace themis {

/// Value type that can represent different data types
using Value = std::variant<
    std::monostate,           // null
    bool,                      // boolean
    int64_t,                   // integer
    double,                    // floating point
    std::string,               // string
    std::vector<float>,        // float vector (for embeddings)
    std::vector<uint8_t>       // binary blob
>;

/// Base Entity: The canonical storage unit for all data models
/// 
/// Each logical entity (row, document, node, edge, vector object) is stored as one blob
/// 
/// Architecture:
/// - Storage format: Custom binary serialization (similar to VelocyPack/MessagePack)
/// - Fast field extraction: simdjson on-demand parsing for index updates
/// - Multi-model support: Flexible schema-less document model
/// 
/// Sources:
/// - Concept: Unified Multi-Model Storage with Canonical Entity Pattern
/// - Origin: ThemisDB Original Design
/// - Design Philosophy: "One canonical storage, multiple projection layers"
/// - Inspiration:
///   - ArangoDB: Multi-model architecture with unified storage
///   - CozoDB: Hybrid relational-graph-vector design
///   - Azure Cosmos DB: Multi-model APIs over single storage engine
/// - Innovation: ThemisDB extends the multi-model concept with:
///   - True unified storage (not multiple engines)
///   - ACID transactions across all models simultaneously
///   - Atomic multi-index updates (secondary, graph, vector, fulltext)
///   - Zero-overhead model projection (no data duplication)
/// - Implementation: ThemisDB Core Team
/// - First Introduced: ThemisDB v1.0.0
/// - Key Differentiators:
///   - Transactional vector indexes (unique to ThemisDB)
///   - Integrated LLM engine with zero-copy data access
///   - Field-level encryption within base entity
///   - Temporal versioning via MVCC snapshots
///
/// Cache-backed operations treat an empty blob as an empty entity. A malformed
/// non-empty JSON or binary blob throws std::runtime_error instead of being
/// represented as an empty field map; after a parse failure, cache-backed
/// operations continue to throw until the blob is replaced or the entity is
/// cleared.
class BaseEntity {
public:
    using Blob = std::vector<uint8_t>;
    using Attributes = std::map<std::string, std::string>;
    using FieldMap = std::map<std::string, Value>;
    
    /// Storage format type
    enum class Format {
        BINARY,   // Custom binary format (fast, compact)
        JSON      // JSON text (human-readable, for compatibility)
    };
    
    BaseEntity() = default;
    /**
        * @brief Construct an entity with the given primary key.
        *
        * @param pk Primary key used to identify the entity in storage.
     */
    explicit BaseEntity(std::string_view pk);
    BaseEntity(std::string_view pk, const FieldMap& fields);

    /**
     * @brief Construct an entity backed by a serialized blob.
     * @param pk Primary key used to identify the entity in storage.
     * @param blob Serialized JSON or binary entity bytes; an empty blob is a
     *        valid empty entity.
     * @param format Encoding used to decode non-empty bytes.
     * @throws std::runtime_error on a cache-backed read if the non-empty blob
     *         is malformed.
     * @note Decoding is lazy; construction does not validate the blob.
     */
    BaseEntity(std::string_view pk, Blob blob, Format format = Format::BINARY);
    
    /// Get primary key
    const std::string& getPrimaryKey() const { return primary_key_; }
    
    /// Set primary key
    void setPrimaryKey(std::string_view pk) { primary_key_ = pk; }
    
    /// Get binary blob
    const Blob& getBlob() const { return blob_; }
    
    /// Set binary blob (invalidates cache)
    void setBlob(Blob blob, Format format = Format::BINARY);
    
    /// Get storage format
    Format getFormat() const { return format_; }
    
    // ===== Field Access (lazy parsing) =====

    /**
     * @brief Ensure lazy parsing and report whether structural decoding succeeded.
     * @return True for an empty blob or a blob parsed without a JSON/binary
     *         parser error; false when parsing failed.
     * @note This may trigger parsing and its normal error logging. Syntactically
     *       valid but unsupported field values may still be omitted by the
     *       existing field-conversion rules.
     */
    [[nodiscard]] bool isParseSuccessful() const;
    
    /// @brief Check whether the named field exists.
    /// @param field_name Field name to search for.
    /// @return True when the field is present; false when absent.
    /// @throws std::runtime_error if a malformed non-empty blob cannot be decoded.
    bool hasField(std::string_view field_name) const;
    
    /// @brief Returns a copy of the named field.
    /// @param field_name Field to retrieve.
    /// @return Field copy, or nullopt when absent.
    /// @throws std::bad_alloc if allocating the returned value fails.
    /// @throws std::runtime_error if a malformed non-empty blob cannot be decoded.
    std::optional<Value> getField(std::string_view field_name) const;

    /// Convenience helpers returning defaults
    std::string getFieldString(std::string_view field_name) const;
    /**
        * @brief Return the named field as a signed 64-bit integer.
        *
        * @param field_name Field name to convert.
        * @return Field value converted to int64_t, or 0 when the field is absent
        *         or cannot be converted.
     */
    int64_t getFieldInt(std::string_view field_name) const;
    
    /// Get field as string (with type conversion)
    std::optional<std::string> getFieldAsString(std::string_view field_name) const;
    
    /// Get field as int64
    std::optional<int64_t> getFieldAsInt(std::string_view field_name) const;
    
    /// Get field as double
    std::optional<double> getFieldAsDouble(std::string_view field_name) const;
    
    /// Get field as bool
    std::optional<bool> getFieldAsBool(std::string_view field_name) const;
    
    /// @brief Returns a copy of a float vector field (for embeddings).
    /// @param field_name Field to retrieve.
    /// @return Vector copy, or nullopt for a missing or non-vector field.
    /// @throws std::bad_alloc if allocating the returned vector fails.
    /// @throws std::runtime_error if a malformed non-empty blob cannot be decoded.
    std::optional<std::vector<float>> getFieldAsVector(std::string_view field_name) const;

    /**
     * @brief Get field as a string array.
     * @param[in] field_name Input parameter.
        * @return Decoded string array, or std::nullopt when the field is absent
        *         or cannot be interpreted as a string list.
     * @throws std::runtime_error if the entity blob is malformed.
     * @details Accepts a native JSON array, a string containing a JSON array,
     * or a comma-separated string. Non-string array elements are rendered as
     * JSON text. An empty array or string returns an empty vector.
     */
    std::optional<std::vector<std::string>> getFieldAsStringArray(std::string_view field_name) const;

    /**
     * @brief Set a supported field while preserving unrelated JSON structure.
     * @param field_name Non-empty field name; an empty name is logged and ignored.
     * @param value Replacement value. JSON-backed entities require finite
     *        floating-point values; binary values cannot coexist with structured
     *        JSON fields in the current representation.
     * @throws std::runtime_error if the existing non-empty blob is malformed.
     * @throws std::invalid_argument if a value cannot be represented without
     *         losing JSON structure. The entity remains unchanged in that case.
     * @note A binary value on flat JSON converts the entity to binary format.
     */
    void setField(std::string_view field_name, const Value& value);
    
    /// @brief Return a copy of every decoded field.
    /// @return Field map, empty for a valid empty entity.
    /// @throws std::bad_alloc if allocating the returned map fails.
    /// @throws std::runtime_error if a malformed non-empty blob cannot be decoded.
    FieldMap getAllFields() const;
    
    // ===== Serialization =====
    
    /// @brief Return current serialized bytes without changing their format.
    /// @return A copy of the current JSON or binary blob, possibly empty.
    /// @note Serialization does not validate lazily supplied bytes.
    Blob serialize() const;
    
    /// @brief Render an entity as a JSON object, retaining nested JSON values.
    /// @return JSON object text. Binary fields are represented as byte arrays.
    /// @throws std::runtime_error if the non-empty entity cannot be decoded.
    /// @throws std::invalid_argument if a binary-backed floating-point field is
    ///         non-finite and therefore cannot be represented by JSON.
    std::string toJson() const;
    
    /**
     * @brief Create an entity that lazily decodes a JSON object.
     * @param pk Primary key used to identify the entity in storage.
     * @param json_str JSON object text; nested values outside the supported
     *        field types are not materialized as fields.
     * @return Entity retaining the JSON bytes for lazy field access.
     * @throws std::runtime_error on a cache-backed read if the JSON is malformed
     *         or its root is not an object.
     */
    static BaseEntity fromJson(std::string_view pk, std::string_view json_str);
    
    /// Create from field map
    static BaseEntity fromFields(std::string_view pk, const FieldMap& fields);
    
    /**
     * @brief Create an entity from a serialized JSON or binary object.
     * @param pk Primary key used to identify the entity in storage.
     * @param blob Serialized entity bytes; an empty blob is a valid empty entity.
     * @return Entity retaining the bytes for lazy field access.
     * @throws std::runtime_error on a cache-backed read if non-empty bytes are
     *         malformed.
     * @note A leading `{` or `[` after JSON whitespace selects JSON parsing;
     *       other non-empty blobs use the binary object format.
     */
    static BaseEntity deserialize(std::string_view pk, const Blob& blob);

    /**
     * @brief Create an entity by taking ownership of serialized bytes.
     * @param pk Primary key used to identify the entity in storage.
     * @param blob Serialized entity bytes transferred to the returned entity;
     *        an empty blob is a valid empty entity.
     * @return Entity retaining the moved bytes for lazy field access.
     * @throws std::runtime_error on a cache-backed read if non-empty bytes are
     *         malformed.
     * @note Format detection is identical to the copy-taking overload. The
     *       caller must not observe @p blob after this call.
     */
    static BaseEntity deserialize(std::string_view pk, Blob&& blob);
    
    // ===== Index Support (fast field extraction) =====
    
    /**
        * @brief Extract a single field without fully deserializing the entity.
        *
        * @param field_name Field name to extract.
        * @return String value for the field, or std::nullopt when the field is
        *         absent or not representable as a string.
     */
    std::optional<std::string> extractField(std::string_view field_name) const;

    /**
     * @brief Encode a scalar value for secondary-index equality and maintenance.
     * @param value Supported scalar value: string, signed integer, finite
     *        double, or boolean.
     * @return Canonically type-tagged index text (`s:`, `i:`, `d:`, `b:`), or
     *         std::nullopt for null, vector, binary, unsigned/unrepresentable,
     *         or non-finite values.
     * @note Numeric doubles use nlohmann JSON number spelling so callers can
     *       serialize HTTP JSON scalars without a format-dependent mismatch.
     *       Type tags are part of the persisted equality-index key format;
     *       existing indexes must be rebuilt before use after upgrading.
     */
    [[nodiscard]] static std::optional<std::string>
    encodeScalarIndexValue(const Value& value);
    
    /// Extract vector embedding field (for ANN index)
    std::optional<std::vector<float>> extractVector(std::string_view field_name = "embedding") const;
    
    // ===== Geo Support (Cross-Cutting Capability) =====
    
    /// Check if entity has geometry
    bool hasGeometry() const { return geometry_.has_value(); }
    
    /// Get geometry blob (EWKB format)
    const std::optional<Blob>& getGeometry() const { return geometry_; }
    
    /// Set geometry blob (EWKB format)
    void setGeometry(const Blob& ewkb);
    
    /// Get geo sidecar (MBR, centroid, z-range)
    const std::optional<geo::GeoSidecar>& getGeoSidecar() const { return geo_sidecar_; }
    
    /// Set geo sidecar (computed from geometry)
    void setGeoSidecar(const geo::GeoSidecar& sidecar);
    
    /// Clear geometry (remove geo capability)
    void clearGeometry();
    
    // ===== Index Support (fast field extraction) =====
    
    /**
        * @brief Return all indexable fields as name/value string pairs.
        *
        * Used by secondary index maintenance paths that need a string-only view
        * of the entity state.
     */
    Attributes extractAllFields() const;
    
    /// Extract fields matching a prefix (e.g., "metadata.*")
    Attributes extractFieldsWithPrefix(std::string_view prefix) const;
    
    // ===== Rotary Embeddings Support =====
    
    /**
        * @brief Check whether the named field has rotation metadata.
        *
        * @param field_name Field name to inspect.
        * @return true when a rotated embedding is present.
     */
    bool hasRotatedEmbedding(std::string_view field_name) const;
    
    /**
        * @brief Return the rotation position for a rotated embedding.
        *
        * @param field_name Field name to inspect.
        * @return Rotation position, or std::nullopt when the field is not rotated.
     */
    std::optional<size_t> getRotationPosition(std::string_view field_name) const;
    
    /**
        * @brief Return the rotation type for a relationally rotated embedding.
        *
        * @param field_name Field name to inspect.
        * @return Rotation type string, or std::nullopt when the field is not
        *         relationally rotated.
     */
    std::optional<std::string> getRotationType(std::string_view field_name) const;
    
    // ===== Metadata =====
    
    /// Get blob size in bytes
    size_t getBlobSize() const { return blob_.size(); }
    
    /// Check if entity is empty
    bool isEmpty() const { return blob_.empty(); }
    
    /// Clear all data
    void clear();
    
private:
    std::string primary_key_;
    Blob blob_;
    Format format_ = Format::BINARY;
    
    // Lazy-parsed field cache (shared_ptr für Copy-Semantik)
    mutable std::shared_ptr<FieldMap> field_cache_;
    mutable bool cache_valid_ = false;
    mutable bool parse_failed_ = false;  // Track parse failure to avoid retry spam
    
    // Geo support (optional, cross-cutting capability)
    std::optional<Blob> geometry_;                      // EWKB blob
    std::optional<geo::GeoSidecar> geo_sidecar_;       // MBR, centroid, z-range
    
    /**
     * @brief Parse blob into field cache
     */
    void ensureCache() const;
    
    /**
     * @brief Invalidate cache (after blob modification)
     */
    void invalidateCache();
    
    /**
        * @brief Parse the blob as JSON and populate the field cache.
     */
    FieldMap parseJson() const;
    
    /**
        * @brief Parse the blob as the native binary entity format.
     */
    FieldMap parseBinary() const;
    
    /**
        * @brief Rebuild the serialized blob from the cached field map.
     */
    void rebuildBlob();
};

} // namespace themis
