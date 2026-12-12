// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors
#pragma once

#include "excerpt/source_binding.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace themis::excerpt {

/// @brief Current rights disposition resolved by an authoritative source adapter.
enum class SourceRightsStatus {
    Unknown,
    Granted,
    Revoked
};

/// @brief Immutable snapshot of one source rights record.
struct SourceRightsRecord {
    std::uint32_t schema_version = 1;
    std::string rights_record_ref;
    SourceRightsStatus status = SourceRightsStatus::Unknown;
    std::uint64_t checked_at_ms = 0;
};

/// @brief Result of resolving exact source revision and rights snapshots.
struct SourceRevisionResolution {
    std::optional<SourceRevision> revision;
    std::optional<SourceRightsRecord> rights;

    /// @brief Source use is admitted only with an exact revision and Granted rights.
    [[nodiscard]] bool isUseAllowed() const noexcept {
        return revision.has_value() && rights.has_value() &&
            rights->schema_version == 1 &&
            rights->status == SourceRightsStatus::Granted;
    }
};

/**
 * @brief Resolves source revisions and current rights without granting authority.
 * @note Implementations must fail closed on missing, ambiguous or stale snapshots.
 *       The interface is provider-owned: it does not infer rights from a binding,
 *       policy reference or entity profile.
 */
class SourceRevisionProvider {
public:
    virtual ~SourceRevisionProvider() = default;

    /**
     * @brief Resolve an exact source/revision pair and its rights record.
     * @param source_id Opaque source identity selected by a trusted host.
     * @param source_revision_id Exact immutable source revision identity.
     * @return Exact resolution or Unknown states; no result grants use.
     * @throws std::bad_alloc if internal result allocation fails.
     */
    [[nodiscard]] virtual SourceRevisionResolution resolve(
        std::string_view source_id,
        std::string_view source_revision_id) const = 0;
};

/**
 * @brief Bounded in-memory provider over caller-supplied trusted snapshots.
 * @note This adapter establishes no external source authority. It is suitable
 *       for host-held snapshots and tests only; missing or duplicate revisions
 *       and missing/duplicate rights records fail closed.
 */
class SnapshotSourceRevisionProvider final : public SourceRevisionProvider {
public:
    SnapshotSourceRevisionProvider(
        std::vector<SourceRevision> revisions,
        std::vector<SourceRightsRecord> rights);

    [[nodiscard]] SourceRevisionResolution resolve(
        std::string_view source_id,
        std::string_view source_revision_id) const override;

private:
    std::vector<SourceRevision> revisions_;
    std::vector<SourceRightsRecord> rights_;
};

/**
 * @brief Routes exact source IDs to unique, borrowed provider implementations.
 * @note Unknown providers, duplicate provider registrations and missing
 *       provider results fail closed. Borrowed providers must outlive this
 *       router and are never owned or deleted by it.
 */
class CompositeSourceRevisionProvider final : public SourceRevisionProvider {
public:
    struct Registration {
        std::string source_id;
        const SourceRevisionProvider* provider = nullptr;
    };

    explicit CompositeSourceRevisionProvider(
        std::vector<Registration> registrations);

    [[nodiscard]] SourceRevisionResolution resolve(
        std::string_view source_id,
        std::string_view source_revision_id) const override;

private:
    std::vector<Registration> registrations_;
};

/**
 * @brief Admit source use from a trusted host snapshot bundle.
 * @param binding Host-resolved immutable binding revision.
 * @param resolution Provider-owned exact revision/right resolution.
 * @return The exact resolution or InvalidArgument if binding state, source
 *         identity, revision identity or rights disposition is incompatible.
 * @throws std::bad_alloc if the result allocation fails.
 * @note This function does not authenticate providers, persist admission,
 *       establish source ownership or resolve revocation by itself. Missing
 *       rights, revoked bindings and revision mismatches fail closed.
 */
[[nodiscard]] KnowledgeEntityResult<SourceRevisionResolution> admitSourceUse(
    const EntitySourceBinding& binding,
    const SourceRevisionResolution& resolution);

} // namespace themis::excerpt
