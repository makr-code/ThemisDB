/**
 * @file scoped_vector_reader_resolver.h
 * @brief Host-owned exact-scope resolver for gRPC vector readers.
 */
#pragma once

#include <memory>
#include <string_view>

namespace themis {

class IVectorIndex;

namespace server {

/**
 * @brief Resolves a vector provider for one already-authorized exact scope.
 *
 * The resolver accepts no client-selected physical or logical index name.
 * Implementations must bind the provider to the exact configured tenant and
 * collection and must not fall back to an unscoped/global index. The caller
 * must authorize the scope before invoking this method.
 */
class ScopedVectorReaderResolver {
public:
    virtual ~ScopedVectorReaderResolver() = default;

    /**
     * @brief Resolve one exact, already-authorized provider scope.
     * @param tenant_id Provider-verified, server-configured tenant identity.
     * @param collection Exact logical collection covered by the caller grant.
     * @return Retaining provider handle for that binding, or null when absent.
     * @note Implementations propagate provider lifetime to the returned handle
     *       and must never infer a binding from keys or collection spelling.
     */
    [[nodiscard]] virtual std::shared_ptr<IVectorIndex> resolve(
        std::string_view tenant_id,
        std::string_view collection) const = 0;
};

} // namespace server
} // namespace themis
