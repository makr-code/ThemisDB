/**
 * @file scoped_vector_writer_registry.h
 * @brief Host-owned exact resolver and registry for scoped vector writers.
 */
#pragma once

#include "server/scoped_vector_reader_resolver.h"

#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

namespace themis {

class VectorIndexManager;

namespace server {

struct ScopedVectorWriterBinding final {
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

/**
 * @brief Thread-safe exact map from authorized scope to a scoped writer.
 *
 * The creating host owns this registry and all manager lifetimes. Registration
 * retains a shared reference to each configured manager, and successful lookup
 * returns another shared reference so a concurrent unregister cannot invalidate
 * an in-flight synchronous mutation.
 *
 * Lookup never falls back to a global index, derives a scope from a key, or
 * resolves by collection alone. Missing, incomplete, mismatched and duplicate
 * scopes fail closed.
 *
 * All public methods are thread-safe. The host must stop request admission
 * before unregistering all bindings and closing the backing database.
 */
class ScopedVectorWriterRegistry : public ScopedVectorReaderResolver {
public:
    ScopedVectorWriterRegistry() = default;
    virtual ~ScopedVectorWriterRegistry() = default;

    ScopedVectorWriterRegistry(const ScopedVectorWriterRegistry&) = delete;
    ScopedVectorWriterRegistry& operator=(const ScopedVectorWriterRegistry&) = delete;

    /**
     * @brief Register one exact configured writer.
     * @return `true` only when all identity fields and the manager are present
     *         and the exact tenant/collection pair was previously absent.
     */
    [[nodiscard]] bool registerWriter(ScopedVectorWriterBinding binding);

    /**
     * @brief Resolve an exact scope authorized by the caller.
     * @param tenant_id Non-empty provider-verified tenant identity.
     * @param collection Non-empty, already authorized logical collection.
     * @param logical_index_name Optional exact configured index name.
     * @return A copied binding, or `std::nullopt` for every unknown or
     *         mismatched scope. No global or inferred fallback is attempted.
     * @note Virtual to permit focused transport tests to observe provider
     *       access ordering without changing production registry behavior.
     */
    [[nodiscard]] virtual std::optional<ScopedVectorWriterBinding> lookup(
        std::string_view tenant_id,
        std::string_view collection,
        std::string_view logical_index_name = {}) const;

    /**
     * @brief Resolve the provider for an exact authorized tenant/collection.
     * @param tenant_id Provider-verified, server-configured tenant identity.
     * @param collection Exact logical collection covered by the caller grant.
     * @return A provider retaining the exact configured manager, or null.
     * @note No index name is accepted here and no global fallback exists.
     */
    [[nodiscard]] std::shared_ptr<IVectorIndex> resolve(
        std::string_view tenant_id,
        std::string_view collection) const override;

    /**
     * @brief Remove one exact tenant/collection binding.
     * @return `true` when that binding existed.
     * @note Existing lookup copies retain the manager until their operation
     *       completes; do not close storage while such operations remain.
     */
    [[nodiscard]] bool unregister(
        std::string_view tenant_id,
        std::string_view collection);

    /// @brief Remove all bindings; does not destroy managers retained elsewhere.
    void clear() noexcept;

    /// @brief Return the number of exact registered bindings.
    [[nodiscard]] std::size_t size() const noexcept;

private:
    using CollectionMap = std::map<std::string, ScopedVectorWriterBinding,
                                   std::less<>>;
    mutable std::mutex mutex_;
    std::map<std::string, CollectionMap, std::less<>> writers_;
};

} // namespace server
} // namespace themis
