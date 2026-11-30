#pragma once

#include "index/vector_index.h"
#include "storage/base_entity.h"

#include <bit>
#include <cstdint>
#include <limits>
#include <string_view>

namespace themis::detail {

inline bool isFiniteVectorValue(float value) {
    static_assert(sizeof(float) == sizeof(std::uint32_t) && std::numeric_limits<float>::is_iec559);
    // Classification by bits remains valid with fast-math.
    return (std::bit_cast<std::uint32_t>(value) & 0x7f800000u) != 0x7f800000u;
}

inline VectorIndexManager::Status validateVectorWrite(
    const BaseEntity& entity, std::string_view field, int dimension) {
    if (field != "embedding") {
        return VectorIndexManager::Status::Error(
            "vector write: only the embedding field is supported");
    }
    const auto vector = entity.extractVector(field);
    if (!vector) return VectorIndexManager::Status::Error("vector write: missing or invalid vector field");
    if (dimension <= 0 || vector->size() != static_cast<size_t>(dimension)) {
        return VectorIndexManager::Status::Error("vector write: dimension mismatch or uninitialized manager");
    }
    for (const float value : *vector) {
        if (!isFiniteVectorValue(value)) {
            return VectorIndexManager::Status::Error("vector write: non-finite value");
        }
    }
    return VectorIndexManager::Status::OK();
}

} // namespace themis::detail
