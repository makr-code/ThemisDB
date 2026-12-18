// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 ThemisDB Contributors

#include "importers/wikipedia_excerpt_adapter.h"

#include <openssl/evp.h>

#include <array>
#include <memory>
#include <string>
#include <utility>

namespace themis::importers {

namespace {

bool sha256Text(std::string_view text, std::string& digest) {
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context(
        EVP_MD_CTX_new(), &EVP_MD_CTX_free);
    if (!context ||
        EVP_DigestInit_ex(context.get(), EVP_sha256(), nullptr) != 1 ||
        EVP_DigestUpdate(context.get(), text.data(), text.size()) != 1) {
        return false;
    }

    std::array<unsigned char, EVP_MAX_MD_SIZE> bytes{};
    unsigned int length = 0;
    if (EVP_DigestFinal_ex(context.get(), bytes.data(), &length) != 1) {
        return false;
    }

    constexpr char hex[] = "0123456789abcdef";
    digest.clear();
    digest.reserve(static_cast<std::size_t>(length) * 2);
    for (unsigned int i = 0; i < length; ++i) {
        digest.push_back(hex[bytes[i] >> 4]);
        digest.push_back(hex[bytes[i] & 0x0f]);
    }
    return true;
}

} // namespace

WikipediaSourceRevisionProvider::WikipediaSourceRevisionProvider(
    std::string source_id,
    std::uint64_t captured_at_ms,
    const WikipediaDatasetSnapshot& snapshot)
    : source_id_(std::move(source_id)),
      captured_at_ms_(captured_at_ms),
      snapshot_(snapshot) {}

themis::excerpt::SourceRevisionResolution
WikipediaSourceRevisionProvider::resolve(
    std::string_view source_id,
    std::string_view source_revision_id) const {
    themis::excerpt::SourceRevisionResolution resolution;
    if (source_id != source_id_ || captured_at_ms_ == 0) {
        return resolution;
    }

    std::uint64_t revision_id = 0;
    try {
        size_t parsed = 0;
        revision_id = std::stoull(
            std::string(source_revision_id), &parsed, 10);
        if (parsed != source_revision_id.size()) {
            return resolution;
        }
    } catch (const std::exception&) {
        return resolution;
    }

    const auto revision_it = snapshot_.revisions.find(revision_id);
    if (revision_it == snapshot_.revisions.end()) {
        return resolution;
    }
    const auto& revision = revision_it->second;
    const auto page_it = snapshot_.pages.find(revision.page_id);
    if (page_it == snapshot_.pages.end()) {
        return resolution;
    }

    std::string digest;
    if (!sha256Text(revision.text, digest)) {
        return resolution;
    }

    const std::string opaque_revision_id =
        std::to_string(revision.revision_id);
    const std::string rights_ref =
        "wikipedia-rights-unknown:" + source_id_ + ":" + opaque_revision_id;

    themis::excerpt::SourceRevision source_revision;
    source_revision.schema_version = 1;
    source_revision.source_id = source_id_;
    source_revision.source_revision_id = opaque_revision_id;
    source_revision.content_digest = digest;
    source_revision.origin_ref =
        "wikipedia:" + page_it->second.language +
        ":page:" + std::to_string(revision.page_id) +
        ":revision:" + opaque_revision_id;
    source_revision.captured_at_ms = captured_at_ms_;
    source_revision.rights_record_ref = rights_ref;

    themis::excerpt::SourceRightsRecord rights;
    rights.schema_version = 1;
    rights.rights_record_ref = rights_ref;
    rights.status = themis::excerpt::SourceRightsStatus::Unknown;
    rights.checked_at_ms = captured_at_ms_;

    resolution.revision = std::move(source_revision);
    resolution.rights = std::move(rights);
    return resolution;
}

} // namespace themis::importers
