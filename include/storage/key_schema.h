/**
 * @file key_schema.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace themis {

/// Key schema definitions for multi-model storage
/// All data models (relational, document, graph, vector) map to key-value pairs
/// 
/// Key Format (v1.5.0+):
/// - RELATIONAL:      rel:table_name:pk_value
/// - DOCUMENT:        doc:collection_name:pk_value  
/// - GRAPH_NODE:      node:pk_value
/// - GRAPH_EDGE:      edge:pk_value
/// - VECTOR:          vec:object_name:pk_value
/// - SECONDARY_INDEX: idx:table:column:value:pk
/// - GRAPH_OUTDEX:    graph:out:pk_start:pk_edge
/// - GRAPH_INDEX:     graph:in:pk_target:pk_edge
///
/// The graph subsystem's length-prefixed `graph:v2:` keys are a separate binary
/// domain owned by `src/index/detail/graph_key_codec.h`. They may contain
/// arbitrary separator-bearing identifiers and are intentionally not parsed or
/// decoded through this delimiter grammar. PropertyGraph's graph-scoped legacy
/// `node:<graph>:<pk>`, `edge:<graph>:<pk>`, and adjacency/label/type keys are
/// also owned and validated by PropertyGraphManager, not reinterpreted here.
///
/// IMPORTANT: All key components (table_name, collection_name, object_name, column,
/// value, pk_value, pk_start, pk_edge, pk_target) MUST NOT contain the separator
/// character ':' (see SEPARATOR below). Keys containing ':' in any component are
/// not supported and will result in incorrect parsing. Applications must validate
/// or sanitize input to ensure no ':' characters appear in key components.
///
/// Unprefixed keys are not part of the grammar and are rejected by parseKey().
class KeySchema {
public:
    /// @brief Validates one tenant, collection, or primary-key namespace component.
    /// @param value Component to validate; it must be non-empty and at most 1024 bytes.
    /// @return true when the component contains no control bytes or reserved namespace ':' separator.
    /// @note This invariant prevents alias and relational namespaces such as `tenant:`
    ///       and `rel:tenant:` from colliding with user-visible components.
    [[nodiscard]] static bool isValidNamespaceComponent(std::string_view value);

    /// Canonical key types for different data models.
    enum class KeyType : uint8_t {
        RELATIONAL,
        DOCUMENT,
        GRAPH_NODE,   // node:pk_value
        GRAPH_EDGE,   // edge:pk_value
        VECTOR,       // object_name:pk_value
        
        // Index keys
        SECONDARY_INDEX,  // idx:table:column:value:pk
        GRAPH_OUTDEX,     // graph:out:pk_start:pk_edge
        GRAPH_INDEX,      // graph:in:pk_target:pk_edge
    };

    /// A non-owning view of one successfully parsed canonical key.
    /// @note The views remain valid only while the input to parseKey() remains valid.
    struct ParsedKey {
        KeyType type;
        std::string_view namespace_component;
        std::string_view primary_key;
    };

    /// @brief Constructs a relational row key.
    /// @param table Non-empty table name without ':'.
    /// @param pk Primary key without ':'; empty is reserved for constructing scan prefixes.
    /// @return The canonical `rel:<table>:<pk>` key.
    /// @throws std::invalid_argument if a component contains the reserved ':' separator.
    static std::string makeRelationalKey(std::string_view table, std::string_view pk);
    
    /// @brief Constructs a document key.
    /// @param collection Non-empty collection name without ':'.
    /// @param pk Primary key without ':'; empty is reserved for constructing scan prefixes.
    /// @return The canonical `doc:<collection>:<pk>` key.
    /// @throws std::invalid_argument if a component contains the reserved ':' separator.
    static std::string makeDocumentKey(std::string_view collection, std::string_view pk);
    
    /// @brief Constructs a graph-node key.
    /// @param pk Non-empty primary key without ':'.
    /// @return The canonical `node:<pk>` key.
    /// @throws std::invalid_argument if pk contains the reserved ':' separator.
    static std::string makeGraphNodeKey(std::string_view pk);
    
    /// @brief Constructs a graph-edge key.
    /// @param pk Non-empty primary key without ':'.
    /// @return The canonical `edge:<pk>` key.
    /// @throws std::invalid_argument if pk contains the reserved ':' separator.
    static std::string makeGraphEdgeKey(std::string_view pk);
    
    /// @brief Constructs a vector key.
    /// @param object_name Non-empty vector object name without ':'.
    /// @param pk Primary key without ':'; empty is reserved for constructing scan prefixes.
    /// @return The canonical `vec:<object_name>:<pk>` key.
    /// @throws std::invalid_argument if a component contains the reserved ':' separator.
    static std::string makeVectorKey(std::string_view object_name, std::string_view pk);
    
    /// @brief Constructs a secondary-index key.
    /// @throws std::invalid_argument if table, column, value, or pk contains ':'.
    static std::string makeSecondaryIndexKey(
        std::string_view table,
        std::string_view column,
        std::string_view value,
        std::string_view pk
    );
    
    /// @brief Constructs a graph outgoing-edge index key.
    static std::string makeGraphOutdexKey(
        std::string_view pk_start,
        std::string_view pk_edge
    );
    
    /// @brief Constructs a graph incoming-edge index key.
    static std::string makeGraphIndexKey(
        std::string_view pk_target,
        std::string_view pk_edge
    );
    
    /// @brief Strictly parses one complete canonical storage key.
    /// @param key Key to validate and classify.
    /// @return Parsed views into key, or std::nullopt for unknown, malformed,
    ///         incomplete, unprefixed, empty-identity, reserved-separator, and
    ///         keys from the separately owned graph-v2 domain.
    /// @thread_safety Safe for concurrent calls.
    [[nodiscard]] static std::optional<ParsedKey> parseKey(std::string_view key);
    
private:
    static constexpr char SEPARATOR = ':';
};

} // namespace themis
