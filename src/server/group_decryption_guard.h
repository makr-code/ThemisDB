#pragma once

#include <algorithm>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

#include <nlohmann/json.hpp>

namespace themis::server::detail {

enum class GroupDecryptionPreflightFailure {
    None,
    Forbidden,
    NotFound,
};

struct GroupDecryptionPreflight {
    GroupDecryptionPreflightFailure failure{
        GroupDecryptionPreflightFailure::None};
    std::string group;
};

/**
 * Validate group-protected result decryption without reading key material.
 * @param encryption Collection encryption schema object.
 * @param field Configured encrypted field name.
 * @param entity Persisted entity/result object.
 * @param principal_groups Verified groups from the authenticated principal.
 * @return The authorized persisted group or a fail-closed outcome.
 */
[[nodiscard]] inline GroupDecryptionPreflight preflightGroupDecryption(
    const nlohmann::json& encryption,
    std::string_view field,
    const nlohmann::json& entity,
    const std::vector<std::string>& principal_groups) {
    const auto allowed_it = encryption.find("allowed_groups");
    if (allowed_it == encryption.end() || !allowed_it->is_array() ||
        allowed_it->empty()) {
        return {GroupDecryptionPreflightFailure::Forbidden, {}};
    }

    std::unordered_set<std::string> allowed_groups;
    allowed_groups.reserve(allowed_it->size());
    for (const auto& value : *allowed_it) {
        if (!value.is_string()) {
            return {GroupDecryptionPreflightFailure::Forbidden, {}};
        }
        const auto group = value.get<std::string>();
        if (group.empty()) {
            return {GroupDecryptionPreflightFailure::Forbidden, {}};
        }
        allowed_groups.insert(group);
    }

    const auto group_field = std::string(field) + "_group";
    const auto persisted_it = entity.find(group_field);
    if (persisted_it == entity.end() || !persisted_it->is_string()) {
        return {GroupDecryptionPreflightFailure::NotFound, {}};
    }
    const auto persisted_group = persisted_it->get<std::string>();
    if (persisted_group.empty()) {
        return {GroupDecryptionPreflightFailure::NotFound, {}};
    }

    if (!allowed_groups.contains(persisted_group) ||
        std::find(principal_groups.begin(), principal_groups.end(),
                  persisted_group) == principal_groups.end()) {
        return {GroupDecryptionPreflightFailure::Forbidden, {}};
    }

    return {GroupDecryptionPreflightFailure::None, persisted_group};
}

}  // namespace themis::server::detail
