#pragma once

#include <cstdint>
#include <stdexcept>

namespace themis::auth::detail {

inline int generateLdapRetryJitterMilliseconds(int (*random_bytes)(unsigned char *, int)) {
    if (random_bytes == nullptr) {
        throw std::invalid_argument("LDAP retry jitter random-byte provider is missing");
    }

    std::uint8_t random_byte = 0;
    do {
        if (random_bytes(&random_byte, static_cast<int>(sizeof(random_byte))) != 1) {
            throw std::runtime_error("LDAP connection pool: failed to generate retry jitter");
        }
    } while (random_byte >= 240);

    return static_cast<int>(random_byte % 40) - 20;
}

} // namespace themis::auth::detail
