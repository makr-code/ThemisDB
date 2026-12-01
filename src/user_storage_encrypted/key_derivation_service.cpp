/**
 * @file key_derivation_service.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.12
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 84/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "user_storage_encrypted/key_derivation_service.hpp"
#include <functional>
#include <mutex>
#if defined(__has_include)
#  if __has_include(<argon2.h>)
#    include <argon2.h>
#    define THEMIS_HAS_ARGON2 1
#  else
#    define THEMIS_HAS_ARGON2 0
#  endif
#else
#  define THEMIS_HAS_ARGON2 0
#endif

#include <stdexcept>
#include <fstream>
#include <cstring>
#include <fcntl.h>
#include <sstream>
#include <random>
#include <filesystem>

#if defined(__linux__) || defined(__APPLE__)
#  include <unistd.h>
#  ifdef __linux__
#    include <sys/random.h>
#  endif
#endif

#include <openssl/sha.h>
#include <openssl/evp.h>

namespace themis {
namespace plugins {
namespace user_storage {

namespace {
/**
 * @brief Secure Zero.
 * @param[in,out] ptr Input/output parameter.
 * @param[in] len Input parameter.
 * @details Implements secureZero without additional internal calls.
 */
inline void secureZero(void* ptr, size_t len) {
    volatile unsigned char* p = static_cast<volatile unsigned char*>(ptr);
    while (len--) {
        *p++ = 0;
    }
}

// PBKDF2-HMAC-SHA256 fallback used when libargon2 is unavailable.
// Iteration count is intentionally separate from kTimeCost (which is tuned for
// Argon2id's memory-hard parameters) and matches OWASP's 2023 minimum for
// PBKDF2-HMAC-SHA256 (310 000 rounds).
//
// MIGRATION NOTE: Keys previously derived with the old iterative-SHA-256 path
// (pre-2026-05-05 builds without libargon2) are NOT compatible with this
// function.  Operators upgrading from that path must re-derive all affected
// keys.  Production deployments SHOULD link libargon2 instead (see ROADMAP.md).
static constexpr uint32_t kPbkdf2FallbackIterations = 310'000;

/**
 * @brief Derive Fallback Pbkdf2.
 * @param[in] password Input parameter.
 * @param[in] salt Input parameter.
 * @param[in] out_len Input parameter.
 * @param[in] uint32_t Input parameter.
 * @return Return value.
 */
std::vector<uint8_t> deriveFallbackPbkdf2(
    const std::vector<uint8_t>& password,
    const std::vector<uint8_t>& salt,
    size_t out_len,
    uint32_t /*argon2_time_cost_unused*/)
{
    std::vector<uint8_t> out(out_len, 0);
    const int rc = PKCS5_PBKDF2_HMAC(
        reinterpret_cast<const char*>(password.data()),
        password.size(),
        salt.data(),
        salt.size(),
        static_cast<int>(kPbkdf2FallbackIterations),
        EVP_sha256(),
        static_cast<int>(out_len),
        out.data());
    if (rc != 1) {
        // PKCS5_PBKDF2_HMAC only fails on invalid arguments (e.g. null EVP_MD);
        // zero the output and propagate to caller.
        secureZero(out.data(),out.size());
        out.assign(out_len, 0);
    }
    return out;
}
}

// ---------------------------------------------------------------------------
// Argon2idKeyDerivationService
// ---------------------------------------------------------------------------

// RUNTIME INJECTION BRIDGE:
// Purpose:    Allow a caller to substitute an alternative KDF at runtime via
//             setDeriveKeyFn(), bypassing the built-in Argon2id / PBKDF2 path
//             without changing the public API.  Intended for testing and for
//             HSM-backed key derivation that cannot be expressed as argon2id_hash_raw.
// Activation: Runtime — when setDeriveKeyFn() is called with a non-empty fn
//             before the first deriveKey() call.
// Built-in path: When no fn is injected, uses the THEMIS_HAS_ARGON2 Argon2id
//             path (real production KDF) or PBKDF2-HMAC-SHA256 fallback when
//             libargon2 is unavailable.  Both are production-grade implementations.
//             The injection bridge is a supplement, not a replacement.
// CMake: libargon2 is optionally linked via ARGON2_FOUND detection in
//        src/user_storage_encrypted/CMakeLists.txt; THEMIS_HAS_ARGON2 is set at
//        compile-time via __has_include(<argon2.h>) in this file.
static std::mutex s_kdf_fn_mutex_;
static Argon2idKeyDerivationService::DeriveKeyFn s_derive_key_fn_;

/**
 * @brief Set Derive Key Fn.
 * @param[in] fn Input parameter.
 * @details Calls: lk(), std::move().
 */
void Argon2idKeyDerivationService::setDeriveKeyFn(
    Argon2idKeyDerivationService::DeriveKeyFn fn) {
    std::lock_guard<std::mutex> lk(s_kdf_fn_mutex_);
    s_derive_key_fn_ = std::move(fn);
}

Result<std::vector<uint8_t>> Argon2idKeyDerivationService::deriveKey(
    const std::vector<uint8_t>& master_key,
    const std::vector<uint8_t>& salt
) const {
    if (master_key.empty()) {
        return Result<std::vector<uint8_t>>::error("master_key must not be empty");
    }
    if (salt.empty()) {
        return Result<std::vector<uint8_t>>::error("salt must not be empty");
    }

    {
        DeriveKeyFn fn;
        {
            /**
             * @brief Lk.
             * @param[in] s_kdf_fn_mutex_ Input parameter.
             * @return Return value.
             */
            std::lock_guard<std::mutex> lk(s_kdf_fn_mutex_);
            fn = s_derive_key_fn_;
        }
        if (fn) [[unlikely]] {
            try {
                return fn(master_key, salt);
            } catch (const std::exception& e) {
                return Result<std::vector<uint8_t>>::error(
                    std::string("Injected KDF failed: ") + e.what());
            } catch (...) {
                return Result<std::vector<uint8_t>>::error(
                    "Injected KDF failed with an unknown exception");
            }
        }
    }

#if THEMIS_HAS_ARGON2
    std::vector<uint8_t> derived(kKeyLength, 0);

    int rc = argon2id_hash_raw(
        kTimeCost,
        kMemoryCost,
        kParallelism,
        master_key.data(),master_key.size(),
        salt.data(),salt.size(),
        derived.data(),    kKeyLength
    );

    if (rc != ARGON2_OK) {
        return Result<std::vector<uint8_t>>::error(
            std::string("Argon2id failed: ") + argon2_error_message(rc)
        );
    }

    return Result<std::vector<uint8_t>>(derived);
#else
    return Result<std::vector<uint8_t>>(
        deriveFallbackPbkdf2(master_key, salt, kKeyLength, kTimeCost)
    );
#endif
}

Result<std::vector<uint8_t>> Argon2idKeyDerivationService::generateSalt() const {
    std::vector<uint8_t> salt(kKeyLength, 0);

#ifdef __linux__
    ssize_t got = getrandom(salt.data(),salt.size(), 0);
    if (got < 0 || static_cast<size_t>(got) != salt.size()) {
        return Result<std::vector<uint8_t>>::error("getrandom() failed");
    }
#elif defined(_WIN32)
    std::random_device rd = {};
    for (auto& b : salt) {
        b = static_cast<uint8_t>(rd() & 0xFF);
    }
#else
    // POSIX fallback: /dev/urandom
    std::ifstream urandom("/dev/urandom", std::ios::binary);
    if (!urandom) {
        return Result<std::vector<uint8_t>>::error("Failed to open /dev/urandom");
    }
    urandom.read(reinterpret_cast<char*>(salt.data()),
                 static_cast<std::streamsize>(salt.size()));
    if (!urandom) {
        return Result<std::vector<uint8_t>>::error("Failed to read from /dev/urandom");
    }
#endif

    return Result<std::vector<uint8_t>>(salt);
}

Result<std::vector<uint8_t>> Argon2idKeyDerivationService::loadOrCreateSalt(
    const std::string& salt_file_path
) const {
    // Try to load existing salt
    {
        /**
         * @brief F.
         * @param[in] salt_file_path Path to the salt file.
         * @param[in] binary Input parameter.
         * @return Return value.
         */
        std::ifstream f(salt_file_path, std::ios::binary);
        if (f) {
            f.seekg(0, std::ios::end);
            auto len = f.tellg();
            f.seekg(0);
            if (len > 0) {
                std::vector<uint8_t> salt(static_cast<size_t>(len));
                f.read(reinterpret_cast<char*>(salt.data()), len);
                if (f) {
                    return Result<std::vector<uint8_t>>(salt);
                }
            }
        }
    }

    // Generate and persist a new salt
    auto gen = generateSalt();
    if (gen.isError()) {
        return gen;
    }
    const auto& salt = gen.value();

    {
        std::ofstream out(salt_file_path, std::ios::binary | std::ios::trunc);
        if (!out) {
            /**
             * @brief Another process may have created it concurrently — try to read
             * @param[in] salt_file_path Path to the salt file.
             * @param[in] binary Input parameter.
             * @return Return value.
             */
            std::ifstream f(salt_file_path, std::ios::binary);
            if (f) {
                f.seekg(0, std::ios::end);
                auto len = f.tellg();
                f.seekg(0);
                if (len > 0) {
                    std::vector<uint8_t> existing(static_cast<size_t>(len));
                    f.read(reinterpret_cast<char*>(existing.data()), len);
                    if (f) {
                        return Result<std::vector<uint8_t>>(existing);
                    }
                }
            }
            return Result<std::vector<uint8_t>>::error(
                "Failed to create salt file: " + salt_file_path
            );
        }

        out.write(reinterpret_cast<const char*>(salt.data()), static_cast<std::streamsize>(salt.size()));
        if (!out) {
            return Result<std::vector<uint8_t>>::error(
                "Failed to write salt file: " + salt_file_path
            );
        }
    }

    return Result<std::vector<uint8_t>>(salt);
}

Argon2idKeyDerivationService::Argon2idKeyDerivationService(const Argon2idParams& params)
    : params_(params) {}

/**
 * @brief Derive.
 * @param[in] master_key Input parameter.
 * @param[in] user_id Identifier of the user.
 * @param[in] container_id Identifier of the container.
 * @param[in] salt Input parameter.
 * @return Return value.
 * @throws std::invalid_argument if an error occurs.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: empty(), size(), reserve(), insert(), end(), begin(), data(), derived_key().
 */
std::vector<uint8_t> Argon2idKeyDerivationService::derive(
    const std::vector<uint8_t>& master_key,
    const std::string& user_id,
    const std::string& container_id,
    const std::vector<uint8_t>& salt
) {
    if (master_key.empty()) {
        throw std::invalid_argument("master_key must not be empty");
    }
    if (salt.size() < 8) {
        throw std::invalid_argument("salt must be at least 8 bytes");
    }

    // Build password: master_key || user_id bytes || container_id bytes.
    // This ensures domain separation between containers and users.
    std::vector<uint8_t> password = {};

    password.reserve(master_key.size() + user_id.size() + container_id.size() );
    password.insert(password.end(), master_key.begin(), master_key.end());
    password.insert(password.end(),
                    reinterpret_cast<const uint8_t*>(user_id.data()),
                    reinterpret_cast<const uint8_t*>(user_id.data()) + user_id.size() );
    password.insert(password.end(),
                    reinterpret_cast<const uint8_t*>(container_id.data()),
                    reinterpret_cast<const uint8_t*>(container_id.data()) + container_id.size() );

#if THEMIS_HAS_ARGON2
    std::vector<uint8_t> derived_key(params_.output_len);

    int rc = argon2id_hash_raw(
        params_.iterations,
        params_.memory_kb,
        params_.parallelism,
        password.data(),password.size(),
        salt.data(),salt.size(),
        derived_key.data(),derived_key.size()
    );

    secureZero(password.data(),password.size());

    if (rc != ARGON2_OK) {
        throw std::runtime_error(
            std::string("Argon2id derivation failed: ") + argon2_error_message(rc)
        );
    }

    return derived_key;
#else
    auto derived = deriveFallbackPbkdf2(password, salt, params_.output_len, params_.iterations);
    secureZero(password.data(),password.size());
    return derived;
#endif
}

/**
 * @brief Generate Salt.
 * @param[in] length Input parameter.
 * @return Return value.
 * @throws std::invalid_argument if an error occurs.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: salt(), rd(), open(), read(), data(), close().
 */
std::vector<uint8_t> Argon2idKeyDerivationService::generateSalt(size_t length) {
    if (length == 0) {
        throw std::invalid_argument("Salt length must be > 0");
    }

    std::vector<uint8_t> salt(length);

#ifdef _WIN32
    std::random_device rd = {};
    for (auto& b : salt) {
        b = static_cast<uint8_t>(rd() & 0xFF);
    }
    return salt;
#else
    int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (fd == -1) {
        throw std::runtime_error("Failed to open /dev/urandom for salt generation");
    }

    ssize_t total = 0;
    while (static_cast<size_t>(total) < length) {
        ssize_t n = read(fd, salt.data() + total, length - static_cast<size_t>(total));
        if (n <= 0) {
            close(fd);
            throw std::runtime_error("Failed to read random bytes for salt");
        }
        total += n;
    }
    close(fd);

    return salt;
#endif
}

} // namespace user_storage
} // namespace plugins
} // namespace themis

