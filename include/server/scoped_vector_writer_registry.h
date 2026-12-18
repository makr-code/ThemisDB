/**
 * @file scoped_vector_writer_registry.h
 * @brief Host-owned resolver for authorized scoped vector writers.
 */
#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace themis {

class VectorIndexManager;

namespace server {

struct ScopedVectorWriterBinding {
    std::string tenant_id;
    std::string collection;
    std::string logical_index_name;
    std::shared_ptr<VectorIndexManager> manager;
};

/**
 * @brief Resolves an exact server-owned scoped vector writer.
 * @param tenant_id Authenticated tenant identity supplied by middleware.
 * @param collection Optional collection requested by the transport; empty for
 *        logical-index-only resolution.
 * @param logical_index_name Optional host logical index name.
 * @return Exact binding or empty when no configured namespace matches.
 * @note Caller-supplied tenant or collection values are never authority.
 *       Implementations must compare both against server configuration.
 */
using ScopedVectorWriterResolver =
    std::function<std::optional<ScopedVectorWriterBinding>(
        std::string_view tenant_id,
        std::string_view collection,
        std::string_view logical_index_name)>;

} // namespace server
} // namespace themis
