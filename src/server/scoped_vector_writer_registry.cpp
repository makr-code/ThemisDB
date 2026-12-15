/**
 * @file scoped_vector_writer_registry.cpp
 * @brief Exact scoped vector writer registry implementation.
 */

#include "server/scoped_vector_writer_registry.h"

#include "index/vector_index_adapter.h"

#include <utility>

namespace themis::server {

bool ScopedVectorWriterRegistry::registerWriter(
    ScopedVectorWriterBinding binding) {
    if (binding.tenant_id.empty() || binding.collection.empty() ||
        binding.logical_index_name.empty() || !binding.manager) {
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    auto& collections = writers_[binding.tenant_id];
    return collections
        .emplace(binding.collection, std::move(binding))
        .second;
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
    return removed;
}

void ScopedVectorWriterRegistry::clear() noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    writers_.clear();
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
