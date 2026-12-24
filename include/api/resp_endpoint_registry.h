/**
 * @file resp_endpoint_registry.h
 * @brief Explicit, bounded registry for the RESP3 pilot command set.
 */
#pragma once

#include "api/resp_endpoint.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace themis::api {

/**
 * @brief Owns command contributions until an immutable startup snapshot is
 * made.
 *
 * Registration is composition-root work and is not thread-safe. `freeze()`
 * rejects the second case-insensitive registration of a command and validates
 * the complete RESP3 pilot set. After freezing, mutation is rejected and the
 * returned snapshot is immutable and safe for concurrent dispatch.
 *
 * @note The registry contains no global instance and performs no discovery or
 *       provider construction.
 */
class RespEndpointRegistry {
public:
  class Snapshot {
  public:
    Snapshot() = delete;
    Snapshot(const Snapshot &) = delete;
    Snapshot &operator=(const Snapshot &) = delete;

  private:
    struct ConstructionToken {};

  public:
    /**
     * @brief Construct an immutable snapshot through the registry factory.
     * @param token Private construction token; inaccessible to external code.
     * @param commands Complete validated endpoint inventory moved into the
     *        snapshot.
     * @note Callers must use RespEndpointRegistry::freeze(). The private token
     *       prevents bypassing registry validation.
     */
    Snapshot(ConstructionToken token, std::vector<RespEndpoint> commands);

    /**
     * @brief Return an endpoint by case-insensitive RESP command name.
     * @param command Nonempty client command token.
     * @return Borrowed immutable endpoint, or null when unsupported.
     * @throws std::bad_alloc if normalization cannot be allocated.
     * @note The result remains valid until the snapshot is destroyed and
     *       is safe for concurrent reads.
     */
    [[nodiscard]] const RespEndpoint *find(std::string_view command) const;

    /**
     * @brief Return the immutable command inventory in deterministic order.
     * @return Borrowed snapshot vector valid for the snapshot lifetime.
     * @note Concurrent read-only access is safe.
     */
    [[nodiscard]] const std::vector<RespEndpoint> &commands() const noexcept;

  private:
    friend class RespEndpointRegistry;
    static std::shared_ptr<const Snapshot>
    create(std::vector<RespEndpoint> commands);

    std::vector<RespEndpoint> commands_;
    std::unordered_map<std::string, const RespEndpoint *> by_command_;
  };

  /**
   * @brief Register one typed endpoint before listener start.
   * @param endpoint Validated command definition with an owner and handler.
   * @return Empty on success, otherwise a deterministic registration error.
   * @note Duplicate command names are rejected case-insensitively. No
   *       fallback or replacement registration is permitted.
   */
  [[nodiscard]] std::optional<std::string> add(RespEndpoint endpoint);

  /**
   * @brief Freeze and validate the complete command inventory.
   * @return Shared immutable snapshot, or null with a deterministic error.
   * @note Repeated calls return the same snapshot. The registry and its
   *       handlers must outlive no session because each snapshot owns them.
   *       Provider objects captured by handlers remain provider-owned and
   *       must outlive the snapshot/listener.
   */
  [[nodiscard]] std::shared_ptr<const Snapshot> freeze(std::string &error);

private:
  bool frozen_ = false;
  std::vector<RespEndpoint> pending_;
  std::shared_ptr<const Snapshot> snapshot_;
};

} // namespace themis::api
