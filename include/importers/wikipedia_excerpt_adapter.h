// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors
#pragma once

#include "excerpt/source_provider.h"
#include "importers/wikipedia_types.hpp"

#include <cstdint>
#include <string>

namespace themis::importers {

/**
 * @brief Excerpt source adapter for an imported Wikipedia snapshot.
 * @note This adapter resolves immutable revision identity and a byte digest
 *       from the canonical Wikipedia snapshot. It does not verify origin
 *       authenticity, licensing or current rights and always returns Unknown
 *       rights, so Excerpt source admission remains fail-closed.
 */
class WikipediaSourceRevisionProvider
    : public themis::excerpt::SourceRevisionProvider {
public:
    /**
     * @brief Create a provider for one captured pipeline snapshot.
     * @param source_id Stable source-family/snapshot identifier chosen by the host.
     * @param captured_at_ms Positive host-capture timestamp in Unix milliseconds.
     * @param snapshot Canonical Wikipedia pages/revisions snapshot.
     */
    WikipediaSourceRevisionProvider(
        std::string source_id,
        std::uint64_t captured_at_ms,
        const WikipediaDatasetSnapshot& snapshot);

    [[nodiscard]] themis::excerpt::SourceRevisionResolution resolve(
        std::string_view source_id,
        std::string_view source_revision_id) const override;

private:
    std::string source_id_;
    std::uint64_t captured_at_ms_;
    const WikipediaDatasetSnapshot& snapshot_;
};

} // namespace themis::importers
