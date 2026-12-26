/**
 * @file scoped_vector_writer_registry.cpp
 * @brief Exact scoped vector writer registry implementation.
 */

#include "server/scoped_vector_writer_registry.h"

#include "index/vector_index_adapter.h"

#include <utility>

namespace themis::server {

ScopedVectorWriterInventorySnapshot::ScopedVectorWriterInventorySnapshot(
    std::uint64_t generation,
    std::size_t expected_binding_count,
    std::vector<ScopedVectorWriterBinding> bindings,
    ScopedVectorWriterInventoryCompleteness completeness,
    std::size_t issue_count)
    : generation_(generation),
      expected_binding_count_(expected_binding_count),
      bindings_(std::move(bindings)),
      completeness_(completeness),
      issue_count_(issue_count) {}

std::uint64_t
ScopedVectorWriterInventorySnapshot::generation() const noexcept {
    return generation_;
}

std::size_t ScopedVectorWriterInventorySnapshot::expectedBindingCount()
    const noexcept {
    return expected_binding_count_;
}

const std::vector<ScopedVectorWriterBinding>&
ScopedVectorWriterInventorySnapshot::bindings() const noexcept {
    return bindings_;
}

ScopedVectorWriterInventoryCompleteness
ScopedVectorWriterInventorySnapshot::completeness() const noexcept {
    return completeness_;
}

std::size_t ScopedVectorWriterInventorySnapshot::issueCount()
    const noexcept {
    return issue_count_;
}

bool ScopedVectorWriterRegistry::registerWriter(
    ScopedVectorWriterBinding binding) {
    if (binding.tenant_id.empty() || binding.collection.empty() ||
        binding.logical_index_name.empty() || !binding.manager) {
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    auto& collections = writers_[binding.tenant_id];
    if (collections.find(binding.collection) != collections.end()) {
        return false;
    }
    const bool inserted =
        collections.emplace(binding.collection, std::move(binding)).second;
    if (inserted) {
        ++inventory_generation_;
    }
    return inserted;
}

std::optional<ScopedVectorWriterBinding>
ScopedVectorWriterRegistry::lookup(
    std::string_view tenant_id,
    std::string_view collection,
    std::string_view logical_index_name) const {
    if (tenant_id.empty() || collection.empty()) {
        return std::nullopt;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    const auto tenant = writers_.find(tenant_id);
    if (tenant == writers_.end()) {
        return std::nullopt;
    }
    const auto binding = tenant->second.find(collection);
    if (binding == tenant->second.end() ||
        binding->second.tenant_id != tenant_id ||
        binding->second.collection != collection ||
        binding->second.logical_index_name.empty() ||
        !binding->second.manager ||
        (!logical_index_name.empty() &&
         binding->second.logical_index_name != logical_index_name)) {
        return std::nullopt;
    }
    return binding->second;
}

std::shared_ptr<IVectorIndex> ScopedVectorWriterRegistry::resolve(
    std::string_view tenant_id,
    std::string_view collection) const {
    const auto binding = lookup(tenant_id, collection);
    if (!binding) {
        return {};
    }
    return detail::createVectorIndexAdapter(
        binding->manager, binding->logical_index_name);
}

std::vector<ScopedVectorWriterBinding>
ScopedVectorWriterRegistry::listForTenant(
    std::string_view tenant_id) const {
    if (tenant_id.empty()) {
        return {};
    }

    std::lock_guard<std::mutex> lock(mutex_);
    const auto tenant = writers_.find(tenant_id);
    if (tenant == writers_.end()) {
        return {};
    }
    std::vector<ScopedVectorWriterBinding> bindings;
    bindings.reserve(tenant->second.size());
    for (const auto& [collection, binding] : tenant->second) {
        if (binding.tenant_id == tenant_id &&
            binding.collection == collection &&
            !binding.logical_index_name.empty() &&
            binding.manager) {
            bindings.push_back(binding);
        }
    }
    return bindings;
}

ScopedVectorWriterInventorySnapshot
ScopedVectorWriterRegistry::inventorySnapshot() const {
    try {
        std::lock_guard<std::mutex> lock(mutex_);
        std::size_t expected_binding_count = 0;
        for (const auto& [tenant, collections] : writers_) {
            (void)tenant;
            expected_binding_count += collections.size();
        }

        std::vector<ScopedVectorWriterBinding> bindings;
        bindings.reserve(expected_binding_count);
        std::size_t issue_count = 0;
        for (const auto& [tenant, collections] : writers_) {
            for (const auto& [collection, binding] : collections) {
                bindings.push_back(binding);
                if (tenant.empty() || collection.empty() ||
                    binding.tenant_id != tenant ||
                    binding.collection != collection ||
                    binding.logical_index_name.empty() ||
                    !binding.manager) {
                    ++issue_count;
                }
            }
        }
        if (bindings.size() != expected_binding_count) {
            ++issue_count;
        }
        return ScopedVectorWriterInventorySnapshot(
            inventory_generation_,
            expected_binding_count,
            std::move(bindings),
            issue_count == 0
                ? ScopedVectorWriterInventoryCompleteness::complete
                : ScopedVectorWriterInventoryCompleteness::partial,
            issue_count);
    } catch (...) {
        return ScopedVectorWriterInventorySnapshot(
            0, 0, {},
            ScopedVectorWriterInventoryCompleteness::failed, 1);
    }
}

std::uint64_t
ScopedVectorWriterRegistry::inventoryGeneration() const noexcept {
    try {
        std::lock_guard<std::mutex> lock(mutex_);
        return inventory_generation_;
    } catch (...) {
        return 0;
    }
}

bool ScopedVectorWriterRegistry::unregister(
    std::string_view tenant_id,
    std::string_view collection) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto tenant = writers_.find(tenant_id);
    if (tenant == writers_.end()) {
        return false;
    }
    const bool removed = tenant->second.erase(std::string(collection)) != 0;
    if (tenant->second.empty()) {
        writers_.erase(tenant);
    }
    if (removed) {
        ++inventory_generation_;
    }
    return removed;
}

void ScopedVectorWriterRegistry::clear() noexcept {
    try {
        std::lock_guard<std::mutex> lock(mutex_);
        writers_.clear();
        ++inventory_generation_;
    } catch (...) {
    }
}

std::size_t ScopedVectorWriterRegistry::size() const noexcept {
    try {
        std::lock_guard<std::mutex> lock(mutex_);
        std::size_t count = 0;
        for (const auto& [tenant, collections] : writers_) {
            (void)tenant;
            count += collections.size();
        }
        return count;
    } catch (...) {
        return 0;
    }
}

} // namespace themis::server
