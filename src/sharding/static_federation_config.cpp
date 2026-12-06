/**
 * @file static_federation_config.cpp
 * @brief Strict parsing and deterministic validation for static federation configuration.
 */

#include "sharding/static_federation_config.h"

#include <openssl/evp.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <initializer_list>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace themis::sharding {
namespace {

using Json = nlohmann::json;
using OrderedJson = nlohmann::ordered_json;

constexpr std::size_t kMaxIdentifierBytes = 128;
constexpr std::size_t kMaxCatalogEntries = 4;

[[nodiscard]] bool isIdentifier(std::string_view value) noexcept {
    if (value.empty() || value.size() > kMaxIdentifierBytes) {
        return false;
    }
    const auto isAlphaNumeric = [](const unsigned char ch) noexcept {
        return (ch >= 'A' && ch <= 'Z') ||
               (ch >= 'a' && ch <= 'z') ||
               (ch >= '0' && ch <= '9');
    };
    if (!isAlphaNumeric(static_cast<unsigned char>(value.front()))) {
        return false;
    }
    return std::all_of(value.begin() + 1, value.end(), [&](const char ch) {
        const auto byte = static_cast<unsigned char>(ch);
        return isAlphaNumeric(byte) || byte == '_' || byte == '-' ||
               byte == '.' || byte == ':';
    });
}

[[nodiscard]] bool isLowerSha256(std::string_view value) noexcept {
    return value.size() == 64 &&
           std::all_of(value.begin(), value.end(), [](const char ch) {
               return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
           });
}

void requireIdentifier(const std::string& value, const std::string& field) {
    if (!isIdentifier(value)) {
        throw std::invalid_argument(field + " must be a 1-128 byte ASCII identifier");
    }
}

void requireDigest(const std::string& value, const std::string& field) {
    if (!isLowerSha256(value)) {
        throw std::invalid_argument(field + " must be a lowercase SHA-256 hex digest");
    }
}

[[nodiscard]] std::string requireString(
    const Json& object,
    const char* field,
    const std::string& path) {
    const auto it = object.find(field);
    if (it == object.end() || !it->is_string()) {
        throw std::invalid_argument(path + "." + field + " is required and must be a string");
    }
    return it->get<std::string>();
}

void requireExactFields(
    const Json& object,
    std::initializer_list<std::string_view> expected,
    const std::string& path) {
    if (!object.is_object()) {
        throw std::invalid_argument(path + " must be an object");
    }
    const std::set<std::string_view> allowed(expected);
    for (auto it = object.begin(); it != object.end(); ++it) {
        if (allowed.find(it.key()) == allowed.end()) {
            throw std::invalid_argument(path + " contains unknown field '" + it.key() + "'");
        }
    }
    for (const auto field : expected) {
        if (!object.contains(std::string(field))) {
            throw std::invalid_argument(path + " is missing required field '" +
                                        std::string(field) + "'");
        }
    }
}

[[nodiscard]] std::string sha256Hex(std::string_view bytes) {
    std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
    unsigned int digest_size = 0;
    if (EVP_Digest(bytes.data(), bytes.size(), digest.data(), &digest_size,
                   EVP_sha256(), nullptr) != 1 || digest_size != 32) {
        throw std::runtime_error("SHA-256 digest computation failed");
    }

    constexpr char kHex[] = "0123456789abcdef";
    std::string result;
    result.reserve(64);
    for (unsigned int i = 0; i < digest_size; ++i) {
        result.push_back(kHex[digest[i] >> 4]);
        result.push_back(kHex[digest[i] & 0x0f]);
    }
    return result;
}

[[nodiscard]] std::string catalogCanonicalSerialization(
    const std::vector<BaseModelCatalogEntry>& entries) {
    std::string canonical = "themisdb.base-model-catalog.v1\n";
    for (const auto& entry : entries) {
        canonical += std::to_string(entry.model_id.size());
        canonical.push_back(':');
        canonical += entry.model_id;
        canonical.push_back('\n');
        canonical += std::to_string(entry.sha256.size());
        canonical.push_back(':');
        canonical += entry.sha256;
        canonical.push_back('\n');
    }
    return canonical;
}

[[nodiscard]] Json parseStrictJson(std::string_view text) {
    std::vector<std::set<std::string>> object_keys;
    bool duplicate_key = false;
    const auto callback = [&object_keys, &duplicate_key](
                              const int,
                              const Json::parse_event_t event,
                              Json& parsed) {
        switch (event) {
            case Json::parse_event_t::object_start:
                object_keys.emplace_back();
                break;
            case Json::parse_event_t::key: {
                const auto key = parsed.get<std::string>();
                if (object_keys.empty() ||
                    !object_keys.back().insert(key).second) {
                    duplicate_key = true;
                }
                break;
            }
            case Json::parse_event_t::object_end:
                if (!object_keys.empty()) {
                    object_keys.pop_back();
                }
                break;
            default:
                break;
        }
        return true;
    };

    Json parsed;
    try {
        parsed = Json::parse(text.begin(), text.end(), callback, true, false);
    } catch (const Json::exception& error) {
        throw std::invalid_argument(std::string("invalid federation JSON: ") + error.what());
    }
    if (duplicate_key) {
        throw std::invalid_argument("federation JSON contains a duplicate object key");
    }
    if (!parsed.is_object()) {
        throw std::invalid_argument("federation configuration root must be an object");
    }
    return parsed;
}

[[nodiscard]] OrderedJson toCanonicalJson(
    const std::string& cluster_id,
    const std::string& authority_shard_id,
    const std::vector<StaticShardVoters>& shards,
    const std::vector<BaseModelCatalogEntry>& models,
    const std::string& catalog_digest,
    const std::vector<StaticDomainOwnership>& domains) {
    OrderedJson root = OrderedJson::object();
    root["schema_version"] = 2;
    root["cluster_id"] = cluster_id;
    root["authority_shard_id"] = authority_shard_id;

    OrderedJson shard_array = OrderedJson::array();
    for (const auto& shard : shards) {
        OrderedJson entry = OrderedJson::object();
        entry["shard_id"] = shard.shard_id;
        entry["voters"] = shard.voters;
        shard_array.push_back(std::move(entry));
    }
    root["shards"] = std::move(shard_array);

    OrderedJson catalog = OrderedJson::object();
    catalog["digest"] = catalog_digest;
    OrderedJson model_array = OrderedJson::array();
    for (const auto& model : models) {
        OrderedJson entry = OrderedJson::object();
        entry["model_id"] = model.model_id;
        entry["sha256"] = model.sha256;
        model_array.push_back(std::move(entry));
    }
    catalog["models"] = std::move(model_array);
    root["base_model_catalog"] = std::move(catalog);

    OrderedJson domain_array = OrderedJson::array();
    for (const auto& domain : domains) {
        OrderedJson entry = OrderedJson::object();
        entry["tenant_id"] = domain.tenant_id;
        entry["domain"] = domain.domain;
        entry["base_model_digest"] = domain.base_model_digest;
        entry["catalog_digest"] = domain.catalog_digest;
        entry["owner_shard"] = domain.owner_shard;
        entry["consumer_shards"] = domain.consumer_shards;
        domain_array.push_back(std::move(entry));
    }
    root["domains"] = std::move(domain_array);
    return root;
}

}  // namespace

StaticFederationConfig::StaticFederationConfig(
    std::string cluster_id,
    std::string authority_shard_id,
    std::vector<std::string> authority_voters,
    std::vector<StaticShardVoters> shards,
    std::vector<BaseModelCatalogEntry> base_models,
    std::string catalog_digest,
    std::vector<StaticDomainOwnership> domains,
    std::string canonical_serialization,
    std::string digest)
    : cluster_id_(std::move(cluster_id)),
      authority_shard_id_(std::move(authority_shard_id)),
      authority_voters_(std::move(authority_voters)),
      shards_(std::move(shards)),
      base_models_(std::move(base_models)),
      catalog_digest_(std::move(catalog_digest)),
      domains_(std::move(domains)),
      canonical_serialization_(std::move(canonical_serialization)),
      digest_(std::move(digest)) {}

std::string StaticFederationConfig::computeCatalogDigest(
    std::vector<BaseModelCatalogEntry> entries) {
    if (entries.empty() || entries.size() > kMaxCatalogEntries) {
        throw std::invalid_argument("base-model catalog must contain one to four entries");
    }
    for (const auto& entry : entries) {
        requireIdentifier(entry.model_id, "model_id");
        requireDigest(entry.sha256, "model sha256");
    }
    std::sort(entries.begin(), entries.end(), [](const auto& lhs, const auto& rhs) {
        return lhs.model_id < rhs.model_id;
    });
    for (std::size_t i = 1; i < entries.size(); ++i) {
        if (entries[i - 1].model_id == entries[i].model_id) {
            throw std::invalid_argument("base-model catalog contains duplicate model IDs");
        }
    }
    return sha256Hex(catalogCanonicalSerialization(entries));
}

StaticFederationConfig StaticFederationConfig::fromJson(std::string_view json_text) {
    const Json root = parseStrictJson(json_text);
    requireExactFields(root,
                       {"schema_version", "cluster_id", "authority_shard_id",
                        "shards", "base_model_catalog", "domains"},
                       "configuration");
    if (!root["schema_version"].is_number_integer() ||
        root["schema_version"] != Json(2)) {
        throw std::invalid_argument("schema_version must be integer 2");
    }
    const auto cluster_id = requireString(root, "cluster_id", "configuration");
    const auto authority_shard_id =
        requireString(root, "authority_shard_id", "configuration");
    requireIdentifier(cluster_id, "cluster_id");
    requireIdentifier(authority_shard_id, "authority_shard_id");

    if (!root["shards"].is_array() || root["shards"].empty()) {
        throw std::invalid_argument("shards must be a non-empty array");
    }
    std::vector<StaticShardVoters> shards;
    std::set<std::string> shard_ids;
    for (std::size_t i = 0; i < root["shards"].size(); ++i) {
        const auto& item = root["shards"][i];
        const auto path = "shards[" + std::to_string(i) + "]";
        requireExactFields(item, {"shard_id", "voters"}, path);
        StaticShardVoters shard;
        shard.shard_id = requireString(item, "shard_id", path);
        requireIdentifier(shard.shard_id, path + ".shard_id");
        if (!shard_ids.insert(shard.shard_id).second) {
            throw std::invalid_argument(path + ".shard_id is duplicated");
        }
        if (!item["voters"].is_array() || item["voters"].empty()) {
            throw std::invalid_argument(path + ".voters must be a non-empty array");
        }
        std::set<std::string> voters;
        for (const auto& voter_value : item["voters"]) {
            if (!voter_value.is_string()) {
                throw std::invalid_argument(path + ".voters entries must be strings");
            }
            auto voter = voter_value.get<std::string>();
            requireIdentifier(voter, path + ".voter");
            if (!voters.insert(voter).second) {
                throw std::invalid_argument(path + ".voters contains duplicate voter '" +
                                            voter + "'");
            }
        }
        shard.voters.assign(voters.begin(), voters.end());
        shards.push_back(std::move(shard));
    }
    std::sort(shards.begin(), shards.end(), [](const auto& lhs, const auto& rhs) {
        return lhs.shard_id < rhs.shard_id;
    });
    const auto authority_shard = std::lower_bound(
        shards.begin(), shards.end(), authority_shard_id,
        [](const auto& shard, const auto& id) { return shard.shard_id < id; });
    if (authority_shard == shards.end() ||
        authority_shard->shard_id != authority_shard_id) {
        throw std::invalid_argument(
            "authority_shard_id references an unknown configured shard");
    }
    const auto authority_voters = authority_shard->voters;

    const auto& catalog_json = root["base_model_catalog"];
    requireExactFields(catalog_json, {"digest", "models"}, "base_model_catalog");
    const auto expected_catalog_digest =
        requireString(catalog_json, "digest", "base_model_catalog");
    requireDigest(expected_catalog_digest, "base_model_catalog.digest");
    if (!catalog_json["models"].is_array() || catalog_json["models"].empty() ||
        catalog_json["models"].size() > kMaxCatalogEntries) {
        throw std::invalid_argument("base_model_catalog.models must contain one to four entries");
    }
    std::vector<BaseModelCatalogEntry> models;
    for (std::size_t i = 0; i < catalog_json["models"].size(); ++i) {
        const auto& item = catalog_json["models"][i];
        const auto path = "base_model_catalog.models[" + std::to_string(i) + "]";
        requireExactFields(item, {"model_id", "sha256"}, path);
        BaseModelCatalogEntry model;
        model.model_id = requireString(item, "model_id", path);
        model.sha256 = requireString(item, "sha256", path);
        requireIdentifier(model.model_id, path + ".model_id");
        requireDigest(model.sha256, path + ".sha256");
        models.push_back(std::move(model));
    }
    std::sort(models.begin(), models.end(), [](const auto& lhs, const auto& rhs) {
        return lhs.model_id < rhs.model_id;
    });
    for (std::size_t i = 1; i < models.size(); ++i) {
        if (models[i - 1].model_id == models[i].model_id) {
            throw std::invalid_argument("base_model_catalog contains duplicate model IDs");
        }
    }
    const auto actual_catalog_digest = computeCatalogDigest(models);
    if (actual_catalog_digest != expected_catalog_digest) {
        throw std::invalid_argument("base_model_catalog.digest does not match its model entries");
    }

    if (!root["domains"].is_array() || root["domains"].empty()) {
        throw std::invalid_argument("domains must be a non-empty array");
    }
    std::vector<StaticDomainOwnership> domains;
    std::set<std::tuple<std::string, std::string, std::string>> domain_keys;
    for (std::size_t i = 0; i < root["domains"].size(); ++i) {
        const auto& item = root["domains"][i];
        const auto path = "domains[" + std::to_string(i) + "]";
        requireExactFields(item,
            {"tenant_id", "domain", "base_model_digest", "catalog_digest",
             "owner_shard", "consumer_shards"},
            path);
        StaticDomainOwnership domain;
        domain.tenant_id = requireString(item, "tenant_id", path);
        domain.domain = requireString(item, "domain", path);
        domain.base_model_digest = requireString(item, "base_model_digest", path);
        domain.catalog_digest = requireString(item, "catalog_digest", path);
        domain.owner_shard = requireString(item, "owner_shard", path);
        requireIdentifier(domain.tenant_id, path + ".tenant_id");
        requireIdentifier(domain.domain, path + ".domain");
        requireDigest(domain.base_model_digest, path + ".base_model_digest");
        requireDigest(domain.catalog_digest, path + ".catalog_digest");
        requireIdentifier(domain.owner_shard, path + ".owner_shard");
        if (!domain_keys.emplace(domain.tenant_id, domain.domain,
                                 domain.base_model_digest).second) {
            throw std::invalid_argument(path + " duplicates a (tenant, domain, base digest) key");
        }
        if (domain.catalog_digest != actual_catalog_digest) {
            throw std::invalid_argument(path + ".catalog_digest does not match the configured catalog");
        }
        if (std::none_of(models.begin(), models.end(), [&](const auto& model) {
                return model.sha256 == domain.base_model_digest;
            })) {
            throw std::invalid_argument(path + ".base_model_digest is absent from the catalog");
        }
        if (shard_ids.find(domain.owner_shard) == shard_ids.end()) {
            throw std::invalid_argument(path + ".owner_shard references an unknown shard");
        }
        if (!item["consumer_shards"].is_array()) {
            throw std::invalid_argument(path + ".consumer_shards must be an array");
        }
        std::set<std::string> consumers;
        for (const auto& consumer_value : item["consumer_shards"]) {
            if (!consumer_value.is_string()) {
                throw std::invalid_argument(path + ".consumer_shards entries must be strings");
            }
            const auto consumer = consumer_value.get<std::string>();
            requireIdentifier(consumer, path + ".consumer_shard");
            if (consumer == domain.owner_shard) {
                throw std::invalid_argument(path + " owner shard cannot also be a consumer");
            }
            if (shard_ids.find(consumer) == shard_ids.end()) {
                throw std::invalid_argument(path + ".consumer_shards references an unknown shard");
            }
            if (!consumers.insert(consumer).second) {
                throw std::invalid_argument(path + ".consumer_shards contains duplicate shard '" +
                                            consumer + "'");
            }
        }
        domain.consumer_shards.assign(consumers.begin(), consumers.end());
        domains.push_back(std::move(domain));
    }
    std::sort(domains.begin(), domains.end(), [](const auto& lhs, const auto& rhs) {
        return std::tie(lhs.tenant_id, lhs.domain, lhs.base_model_digest) <
               std::tie(rhs.tenant_id, rhs.domain, rhs.base_model_digest);
    });

    const auto canonical = toCanonicalJson(
        cluster_id, authority_shard_id, shards, models,
        actual_catalog_digest, domains).dump();
    auto digest = sha256Hex(canonical);
    return StaticFederationConfig(
        cluster_id, authority_shard_id, authority_voters, std::move(shards),
        std::move(models), actual_catalog_digest, std::move(domains),
        canonical, std::move(digest));
}

bool StaticFederationConfig::matchesShardVoters(
    std::string_view shard_id,
    const std::vector<std::string>& configured_voters) const {
    if (!isIdentifier(shard_id) || configured_voters.empty()) {
        return false;
    }
    const auto shard = std::lower_bound(
        shards_.begin(), shards_.end(), shard_id,
        [](const auto& configured, const auto id) {
            return configured.shard_id < id;
        });
    if (shard == shards_.end() || shard->shard_id != shard_id) {
        return false;
    }
    auto normalized_voters = configured_voters;
    for (const auto& voter : normalized_voters) {
        if (!isIdentifier(voter)) {
            return false;
        }
    }
    std::sort(normalized_voters.begin(), normalized_voters.end());
    if (std::adjacent_find(normalized_voters.begin(), normalized_voters.end()) !=
        normalized_voters.end()) {
        return false;
    }
    return normalized_voters == shard->voters;
}

}  // namespace themis::sharding
