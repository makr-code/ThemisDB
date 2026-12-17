#pragma once

#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace themis::index::detail {

// Length-prefixed v2 graph storage codec. Production activation is explicit:
// GraphIndexManager selects it only for a fresh-v2 database and never falls
// back to delimiter-based legacy keys.
enum class GraphKeyFamily : std::uint8_t { index = 1, property = 2 };
enum class GraphKeyKind : std::uint8_t { node = 1, edge = 2, out = 3, in = 4, label = 5, type = 6 };

struct DecodedGraphKey {
    GraphKeyFamily family;
    GraphKeyKind kind;
    std::vector<std::string> components;
};

inline std::optional<std::size_t> graphKeyArity(GraphKeyFamily family, GraphKeyKind kind) {
    switch (family) {
    case GraphKeyFamily::index:
        switch (kind) {
        case GraphKeyKind::node:
        case GraphKeyKind::edge:
            return 1;
        case GraphKeyKind::out:
        case GraphKeyKind::in:
            return 2;
        default:
            return std::nullopt;
        }
    case GraphKeyFamily::property:
        switch (kind) {
        case GraphKeyKind::node:
        case GraphKeyKind::edge:
            return 2;
        case GraphKeyKind::out:
        case GraphKeyKind::in:
        case GraphKeyKind::label:
        case GraphKeyKind::type:
            return 3;
        default:
            return std::nullopt;
        }
    default:
        return std::nullopt;
    }
}

// Length-prefixed binary components preserve exact prefix scans and avoid delimiter ambiguity.
inline std::string graphKeyPrefix(GraphKeyFamily family, GraphKeyKind kind,
                                  const std::vector<std::string_view>& components) {
    const auto arity = graphKeyArity(family, kind);
    if (!arity || components.size() > *arity) {
        throw std::invalid_argument("invalid graph key family, kind or component count");
    }
    std::string key = "graph:v2:";
    key.push_back(static_cast<char>(family));
    key.push_back(static_cast<char>(kind));
    for (const auto component : components) {
        if (component.size() > std::numeric_limits<std::uint32_t>::max()) {
            throw std::length_error("graph key component exceeds uint32 length");
        }
        const auto size = static_cast<std::uint32_t>(component.size());
        for (int shift = 24; shift >= 0; shift -= 8) {
            key.push_back(static_cast<char>((size >> shift) & 0xff));
        }
        if (!component.empty()) {
            key.append(component.data(), component.size());
        }
    }
    return key;
}

inline std::string graphKey(GraphKeyFamily family, GraphKeyKind kind,
                            const std::vector<std::string_view>& components) {
    const auto arity = graphKeyArity(family, kind);
    if (!arity || components.size() != *arity) {
        throw std::invalid_argument("invalid graph key family, kind or component count");
    }
    return graphKeyPrefix(family, kind, components);
}

inline std::optional<DecodedGraphKey> decodeGraphKey(std::string_view key) {
    constexpr std::string_view magic = "graph:v2:";
    if (!key.starts_with(magic) || key.size() < magic.size() + 2) {
        return std::nullopt;
    }
    const auto family = static_cast<GraphKeyFamily>(static_cast<std::uint8_t>(key[magic.size()]));
    const auto kind = static_cast<GraphKeyKind>(static_cast<std::uint8_t>(key[magic.size() + 1]));
    const auto arity = graphKeyArity(family, kind);
    if (!arity) {
        return std::nullopt;
    }
    auto offset = magic.size() + 2;
    std::vector<std::string> components;
    components.reserve(*arity);
    for (std::size_t i = 0; i < *arity; ++i) {
        if (key.size() - offset < 4) {
            return std::nullopt;
        }
        std::uint32_t size = 0;
        for (int j = 0; j < 4; ++j) {
            size = (size << 8) | static_cast<unsigned char>(key[offset++]);
        }
        if (size > key.size() - offset) {
            return std::nullopt;
        }
        components.emplace_back(key.substr(offset, size));
        offset += size;
    }
    if (offset != key.size()) {
        return std::nullopt;
    }
    return DecodedGraphKey{family, kind, std::move(components)};
}

} // namespace themis::index::detail
