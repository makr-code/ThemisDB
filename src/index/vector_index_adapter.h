#pragma once

#include "themis/base/interfaces/index_interface.h"

#include <memory>
#include <string>

namespace themis {

class VectorIndexManager;

namespace detail {

/**
 * @brief Adapts a configured vector manager to the transport-facing index interface.
 * @param manager Shared manager to retain; it must be initialized before searches.
 * @param name Name reported by the resulting adapter.
 * @return Uniquely owned adapter that retains the manager.
 * @throws std::invalid_argument if manager is null.
 */
[[nodiscard]] std::unique_ptr<IVectorIndex> createVectorIndexAdapter(
    std::shared_ptr<VectorIndexManager> manager,
    std::string name);

} // namespace detail
} // namespace themis
