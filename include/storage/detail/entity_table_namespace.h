#pragma once

#include <algorithm>
#include <string_view>

namespace themis::detail {

/// Identifies the physical table names reserved for tenant-mapped entity rows.
/// The encoding uses a non-empty, even-length lowercase hexadecimal tenant ID
/// followed by an underscore and a non-empty logical table name.
[[nodiscard]] inline bool isTenantMappedRelationalTable(std::string_view table) {
    constexpr std::string_view prefix = "tenant_";
    if (!table.starts_with(prefix)) {
        return false;
    }

    const auto separator = table.find('_', prefix.size());
    if (separator == std::string_view::npos || separator + 1 == table.size()) {
        return false;
    }

    const auto tenant_hex = table.substr(prefix.size(), separator - prefix.size());
    if (tenant_hex.empty() || tenant_hex.size() % 2 != 0) {
        return false;
    }

    return std::all_of(tenant_hex.begin(), tenant_hex.end(), [](unsigned char ch) {
        return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
    });
}

} // namespace themis::detail
