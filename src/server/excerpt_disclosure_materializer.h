// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors
#pragma once

#include "excerpt/disclosure_lease.h"
#include "server/excerpt_entity_repository.h"
#include "server/excerpt_binding_store.h"
#include "server/excerpt_draft_store.h"
#include "server/excerpt_rights_store.h"

namespace themis::server {

/**
 * @brief Host materializer for exact entity, draft and synthesis reads.
 * @note Repository authorization and every source binding are re-evaluated
 *       during materialization. Every retained evidence request is returned so
 *       the handler can post-revalidate it before releasing response bytes.
 */
class ExcerptDisclosureMaterializer final
    : public excerpt::IDisclosureMaterializer {
public:
    explicit ExcerptDisclosureMaterializer(
        TrustedExcerptEntityRepository& repository,
        ExcerptBindingStore* bindings = nullptr,
        ExcerptDraftStore* drafts = nullptr,
        SynthesisDraftStore* syntheses = nullptr,
        ExcerptRightsStore* rights = nullptr,
        std::uint64_t rights_max_age_ms = 0) noexcept;

    [[nodiscard]] excerpt::DisclosureMaterializationResult materialize(
        const excerpt::DisclosureRevalidationRequest& request,
        std::string_view operation) const override;

private:
    TrustedExcerptEntityRepository& repository_;
    ExcerptBindingStore* bindings_;
    ExcerptDraftStore* drafts_;
    SynthesisDraftStore* syntheses_;
    ExcerptRightsStore* rights_;
    std::uint64_t rights_max_age_ms_;
};

} // namespace themis::server
