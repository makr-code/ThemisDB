/**
 * @file scoped_vector_writer_registry.h
 * @brief Host-owned exact resolver and registry for scoped vector writers.
 */
#pragma once

#include "server/scoped_vector_reader_resolver.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace themis {

class VectorIndexManager;

namespace server {

/// @brief One exact configured tenant/collection/logical-index manager binding.
struct ScopedVectorWriterBinding final {
    std::string tenant_id; ///< Exact configured tenant identity.
    std::string collection; ///< Exact configured logical collection.
    std::string logical_index_name; ///< Exact configured manager index name.
    std::shared_ptr<VectorIndexManager> manager; ///< Retained configured manager.
};

/// @brief Publication completeness for one generation-bound registry snapshot.
enum class ScopedVectorWriterInventoryCompleteness {
    complete,
    partial,
    failed
};

/**
 * @brief Immutable, value-owned global inventory source snapshot.
 *
 * The snapshot never exposes registry storage. It retains copied bindings and
 * the source generation under which those bindings were captured. `partial`
 * means that one or more configured map entries could not be represented as a
 * valid binding; `failed` means that a trustworthy snapshot could not be
 * constructed.
 */
class ScopedVectorWriterInventorySnapshot final {
public:
    /**
     * @brief Construct an immutable inventory snapshot.
     * @param generation Registry mutation generation captured by the provider.
     * @param expected_binding_count Map binding count captured at the source.
     * @param bindings Value-owned binding copies in deterministic order.
     * @param completeness Complete, partial or failed snapshot state.
     * @param issue_count Number of source-level representation issues.
     */
    ScopedVectorWriterInventorySnapshot(
        std::uint64_t generation,
        std::size_t expected_binding_count,
        std::vector<ScopedVectorWriterBinding> bindings,
        ScopedVectorWriterInventoryCompleteness completeness,
        std::size_t issue_count = 0);

    /// @brief Return the captured source generation.
    [[nodiscard]] std::uint64_t generation() const noexcept;
    /// @brief Return the source binding count before value publication.
    [[nodiscard]] std::size_t expectedBindingCount() const noexcept;
    /// @brief Return immutable access to copied registry bindings.
    [[nodiscard]] const std::vector<ScopedVectorWriterBinding>&
    bindings() const noexcept;
    /// @brief Return the source completeness captured with this generation.
    [[nodiscard]] ScopedVectorWriterInventoryCompleteness
    completeness() const noexcept;
    /// @brief Return the number of source-level consistency issues.
    [[nodiscard]] std::size_t issueCount() const noexcept;

private:
    std::uint64_t generation_;
    std::size_t expected_binding_count_;
    std::vector<ScopedVectorWriterBinding> bindings_;
    ScopedVectorWriterInventoryCompleteness completeness_;
    std::size_t issue_count_;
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
     * @brief Snapshot every configured binding for one exact tenant only.
     * @param tenant_id Non-empty provider-verified tenant identity.
     * @return Value-owned binding copies for that tenant, ordered by collection.
     *         Empty or unknown tenants return an empty snapshot.
     * @note This is not a global inventory API. No cross-tenant collection,
     *       manager or logical index name is returned. Copied bindings retain
     *       each manager through the synchronous caller's operation.
     */
    [[nodiscard]] virtual std::vector<ScopedVectorWriterBinding>
    listForTenant(std::string_view tenant_id) const;

    /**
     * @brief Capture one immutable, generation-bound global registry snapshot.
     * @return Value-owned bindings in tenant/collection order and the exact
     *         completeness of the captured source state.
     * @note This administrative provider API is distinct from
     *       `listForTenant()` and is enabled only for the explicitly authorized
     *       global inventory operation.
     */
    [[nodiscard]] virtual ScopedVectorWriterInventorySnapshot
    inventorySnapshot() const;

    /**
     * @brief Read the current source generation for mutation detection.
     * @return Monotonic registry mutation generation. Successful register,
     *         unregister and every clear advance it.
     */
    [[nodiscard]] virtual std::uint64_t inventoryGeneration() const noexcept;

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
    std::uint64_t inventory_generation_ = 0;
};

} // namespace server
} // namespace themis
