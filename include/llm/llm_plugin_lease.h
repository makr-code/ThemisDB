/**
 * @file llm_plugin_lease.h
 * @brief Lightweight lifetime-pinned access to the process default LLM plugin.
 */
#pragma once

#include <memory>

namespace themis::llm {

class ILLMPlugin;

/**
 * @brief Acquire the current default plugin without exposing manager internals.
 * @return Lifetime-pinned plugin owner or null when no default is registered.
 * @note The owner prevents plugin destruction after unregister, but the
 *       concrete plugin still owns model-load/unload synchronization.
 */
[[nodiscard]] std::shared_ptr<ILLMPlugin> acquireDefaultLLMPlugin();

} // namespace themis::llm
