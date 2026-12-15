/** @file content_fs.cpp @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata. @author makr-code @version 0.0.1 @date 2026-09-18 21:43:08 @note Maturity: 🟢 PRODUCTION-READY @note Score: 100/100 @note Lines: 337 @note Module Context: src/content @note Ownership Scope: production-code @note Primary Symbols: toHex @note PR History (last 5): #5950 [CP-1] Content Module Batch... (2026-08-15) | #5255 fix(content): CONTENT modul... (2026-05-24) | #747 Phase 3: Migrate TSStore, P... (2026-03-11) | #710 Phase 3: Migrate IndexManag... (2026-03-11) @note Governance: BranchModel=develop-first; CanonicalBranches=develop,community,military @note Release Context: GateModel=WaveA→B→C→D on develop @note Status: Production Ready @note Generator: .github/scripts/code_maturity_header_writer.py @note This block is auto-generated and will be overwritten. */

#include "content/content_fs.h"

#include <algorithm>
#include <fmt/format.h>
#include <iomanip>
#include <nlohmann/json.hpp>
#include <openssl/evp.h>
#include <sstream>

#include "storage/key_schema.h"
#include "utils/expected.h"
#include <fmt/format.h>
#include <algorithm>
#include <exception>
#include <sstream>
#include <iomanip>

#include <nlohmann/json.hpp>

#include <openssl/evp.h>
#include <stdexcept>

namespace themis {

/**
 * @brief To Hex.
 * @param[in] data Input parameter.
 * @param[in] len Input parameter.
 * @return Return value.
 * @details Calls: std::setfill(), std::setw(), str().
 */
static std::string toHex(const uint8_t *data, size_t len) {
    std::ostringstream oss = {};
    oss << std::hex << std::setfill('0');
    for (size_t i = 0; i < len; ++i) {
        oss << std::setw(2) << static_cast<int>(data[i]);
    }
    return oss.str();
}

/**
 * @brief Sha256 Hex.
 * @param[in] data Input parameter.
 * @return Return value.
 * @details Calls: mdctx(), EVP_MD_CTX_new(), EVP_DigestInit_ex(), get(), EVP_sha256(), empty(), EVP_DigestUpdate(), data().
 */
std::string ContentFS::sha256Hex(const std::vector<uint8_t> &data) {
    unsigned char md[EVP_MAX_MD_SIZE];
    unsigned int mdLen = 0;

    // RAII wrapper — EVP_MD_CTX_free() called automatically on all exit paths.
    using EvpCtxPtr = std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)>;
    EvpCtxPtr mdctx(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!mdctx) {
      return "";
    }

    if (EVP_DigestInit_ex(mdctx.get(), EVP_sha256(), nullptr) != 1) {
      return "";
    }

    if (!data.empty()) {
        if (EVP_DigestUpdate(mdctx.get(), data.data(),data.size()) != 1) {
          return "";
        }
    }

    if (EVP_DigestFinal_ex(mdctx.get(), md, &mdLen) != 1) {
      return "";
    }

    return toHex(md, mdLen);
}

/**
 * @brief Put.
 * @param[in] pk Input parameter.
 * @param[in] data Input parameter.
 * @param[in] mime Input parameter.
 * @param[in] sha256_expected_hex Input parameter.
 * @return Return value.
 * @details Calls: empty(), ErrVoid(), sha256Hex(), fmt::format(), size(), insert(), end(), begin().
 */
Result<void> ContentFS::put(const std::string &pk, const std::vector<uint8_t> &data, const std::string &mime,
                            const std::optional<std::string> &sha256_expected_hex) {
    if (pk.empty()) {
        return ErrVoid(errors::ErrorCode::ERR_API_INVALID_REQUEST, "put: pk must not be empty");
    }

    // Compute checksum
    std::string hex = sha256Hex(data);
    if (sha256_expected_hex && !sha256_expected_hex->empty() && *sha256_expected_hex != hex) {
        return ErrVoid(
            errors::ErrorCode::ERR_API_INVALID_REQUEST,
            fmt::format("put: checksum mismatch for '{}': expected {}, got {}", pk, *sha256_expected_hex, hex));
    }

    // Decide storage layout: chunked for large payloads
    const uint64_t total_size = static_cast<uint64_t>(data.size());
    const bool use_chunked    = total_size > chunk_size_bytes_;

    // Write payload
    uint64_t chunk_sz = 0;
    uint64_t chunks   = 0;
    if (use_chunked) {
        chunk_sz = chunk_size_bytes_;
        chunks   = (total_size + chunk_sz - 1) / chunk_sz;
        // Write chunks sequentially
        for (uint64_t i = 0; i < chunks; ++i) {
            uint64_t off = i * chunk_sz;
            uint64_t end = std::min<uint64_t>(total_size, off + chunk_sz);
            std::vector<uint8_t> part;
            part.insert(part.end(), data.begin() + static_cast<ptrdiff_t>(off),
                        data.begin() + static_cast<ptrdiff_t>(end));
            if (!db_.put(chunkKey(pk, i), part)) {
                return ErrVoid(errors::ErrorCode::ERR_STORAGE_DISK_FULL,
                               fmt::format("put: failed to write chunk {} for '{}'", i, pk));
            }
        }
        // Ensure legacy blob key is removed to avoid confusion
        db_.del(blobKey(pk));
    } else {
        // Single blob write
        if (!db_.put(blobKey(pk), data)) {
            return ErrVoid(errors::ErrorCode::ERR_STORAGE_DISK_FULL,
                           fmt::format("put: failed to write blob for '{}'", pk));
        }
        // Optionally remove old chunks if any existed (best-effort): read old meta to know chunk count
        auto oldMeta = db_.get(metaKey(pk));
        if (!oldMeta) {
            return ErrVoid(oldMeta.error().code(),
                           oldMeta.error().context());
        }
        if (oldMeta.value()) {
            try {
                auto jm = nlohmann::json::from_cbor(
                    *oldMeta.value());
                uint64_t old_chunks = jm.value("chunks", static_cast<uint64_t>(0));
                for (uint64_t i = 0; i < old_chunks; ++i) {
                  db_.del(chunkKey(pk, i));
                }
            } catch (const nlohmann::json::exception&) {
            } catch (...) {
            }
        }
    }

    // Serialize metadata as CBOR JSON
    nlohmann::json j;
    j["pk"]         = pk;
    j["mime"]       = mime;
    j["size"]       = total_size;
    j["sha256_hex"] = hex;
    j["chunk_size"] = use_chunked ? chunk_sz : 0;
    j["chunks"]     = use_chunked ? chunks : 0;
    auto metaBytes  = nlohmann::json::to_cbor(j);

    if (!db_.put(metaKey(pk), metaBytes)) {
        return ErrVoid(errors::ErrorCode::ERR_STORAGE_DISK_FULL,
                       fmt::format("put: failed to write metadata for '{}'", pk));
    }
    return OkVoid();
}

Result<std::vector<uint8_t>> ContentFS::get(const std::string &pk) const {
    // Read meta first to decide storage format
    auto meta = db_.get(metaKey(pk));
    if (!meta) {
        return Err<std::vector<uint8_t>>(
            meta.error().code(), meta.error().context());
    }
    if (!meta.value()) {
        return Err<std::vector<uint8_t>>(errors::ErrorCode::ERR_STORAGE_FILE_NOT_FOUND,
                                         fmt::format("get: content '{}' not found", pk));
    }

    try {
        auto j          = nlohmann::json::from_cbor(*meta.value());
        uint64_t chunks = j.value("chunks", static_cast<uint64_t>(0));
        if (chunks == 0) {
            auto blob = db_.get(blobKey(pk));
            if (!blob) {
                return Err<std::vector<uint8_t>>(
                    blob.error().code(), blob.error().context());
            }
            if (!blob.value()) {
                return Err<std::vector<uint8_t>>(errors::ErrorCode::ERR_STORAGE_FILE_NOT_FOUND,
                                                 fmt::format("get: blob for '{}' not found", pk));
            }
            return Ok(std::move(*blob.value()));
        } else {
            uint64_t total = j.value("size", static_cast<uint64_t>(0));
            std::vector<uint8_t> out;
            out.reserve(static_cast<size_t>(total));
            for (uint64_t i = 0; i < chunks; ++i) {
                auto part = db_.get(chunkKey(pk, i));
                if (!part) {
                    return Err<std::vector<uint8_t>>(
                        part.error().code(), part.error().context());
                }
                if (!part.value()) {
                    return Err<std::vector<uint8_t>>(errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                                                     fmt::format("get: missing chunk {} for '{}'", i, pk));
                }
                out.insert(out.end(), part.value()->begin(), part.value()->end());
            }
            return Ok(std::move(out));
        }
    } catch (const nlohmann::json::exception&) {
        return Err<std::vector<uint8_t>>(errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                                           fmt::format("get: invalid metadata for '{}'", pk));
    } catch (...) {
        return Err<std::vector<uint8_t>>(errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                                           fmt::format("get: invalid metadata for '{}'", pk));
    }
}

Result<std::vector<uint8_t>> ContentFS::getRange(const std::string &pk, uint64_t offset, uint64_t length) const {
    auto meta = db_.get(metaKey(pk));
    if (!meta) {
        return Err<std::vector<uint8_t>>(
            meta.error().code(), meta.error().context());
    }
    if (!meta.value()) {
        return Err<std::vector<uint8_t>>(errors::ErrorCode::ERR_STORAGE_FILE_NOT_FOUND,
                                         fmt::format("getRange: content '{}' not found", pk));
    }

    try {
        auto j          = nlohmann::json::from_cbor(*meta.value());
        uint64_t total  = j.value("size", static_cast<uint64_t>(0));
        uint64_t chunks = j.value("chunks", static_cast<uint64_t>(0));

        if (offset > total) {
            return Err<std::vector<uint8_t>>(
                errors::ErrorCode::ERR_API_INVALID_REQUEST,
                fmt::format("getRange: offset {} beyond end {} for '{}'", offset, total, pk));
        }

        uint64_t end = (length == 0) ? total : std::min(total, offset + length);
        if (end < offset)
            end = offset;
        std::vector<uint8_t> out;
        out.reserve(static_cast<size_t>(end - offset));

        if (chunks == 0) {
            // Unchunked: slice from full blob (fallback)
            auto blob = db_.get(blobKey(pk));
            if (!blob) {
                return Err<std::vector<uint8_t>>(
                    blob.error().code(), blob.error().context());
            }
            if (!blob.value()) {
                return Err<std::vector<uint8_t>>(errors::ErrorCode::ERR_STORAGE_FILE_NOT_FOUND,
                                                 fmt::format("getRange: blob for '{}' not found", pk));
            }
            out.insert(out.end(), blob.value()->begin() + static_cast<ptrdiff_t>(offset),
                       blob.value()->begin() + static_cast<ptrdiff_t>(end));
            return Ok(std::move(out));
        } else {
            uint64_t chunk_sz  = j.value("chunk_size", chunk_size_bytes_);
            uint64_t start_idx = offset / chunk_sz;
            uint64_t end_idx   = (end == 0) ? 0 : ((end - 1) / chunk_sz);

            if (start_idx >= chunks) {
                return Err<std::vector<uint8_t>>(errors::ErrorCode::ERR_API_INVALID_REQUEST,
                                                 fmt::format("getRange: offset beyond end for '{}'", pk));
            }
            if (end_idx >= chunks)
                end_idx = chunks - 1;

            for (uint64_t i = start_idx; i <= end_idx; ++i) {
                auto part = db_.get(chunkKey(pk, i));
                if (!part) {
                    return Err<std::vector<uint8_t>>(
                        part.error().code(), part.error().context());
                }
                if (!part.value()) {
                    return Err<std::vector<uint8_t>>(errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                                                     fmt::format("getRange: missing chunk {} for '{}'", i, pk));
                }
                uint64_t chunk_off  = i * chunk_sz;
                uint64_t part_start = (i == start_idx) ? (offset - chunk_off) : 0;
                uint64_t part_end   = (i == end_idx) ? (end - chunk_off) : static_cast<uint64_t>(part.value()->size());
                if (part_end > part.value()->size())
                    part_end = static_cast<uint64_t>(part.value()->size());
                if (part_start > part_end)
                    part_start = part_end;
                out.insert(out.end(), part.value()->begin() + static_cast<ptrdiff_t>(part_start),
                           part.value()->begin() + static_cast<ptrdiff_t>(part_end));
            }
            return Ok(std::move(out));
        }
    } catch (const nlohmann::json::exception&) {
        return Err<std::vector<uint8_t>>(errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                                           fmt::format("getRange: invalid metadata for '{}'", pk));
    } catch (...) {
        return Err<std::vector<uint8_t>>(errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                                           fmt::format("getRange: invalid metadata for '{}'", pk));
    }
}

Result<ContentMeta> ContentFS::head(const std::string &pk) const {
    auto meta = db_.get(metaKey(pk));
    if (!meta) {
        return Err<ContentMeta>(meta.error().code(), meta.error().context());
    }
    if (!meta.value()) {
        return Err<ContentMeta>(errors::ErrorCode::ERR_STORAGE_FILE_NOT_FOUND,
                                fmt::format("head: content '{}' not found", pk));
    }

    try {
        auto j = nlohmann::json::from_cbor(*meta.value());
        ContentMeta m;
        m.pk         = j.value("pk", pk);
        m.mime       = j.value("mime", std::string{});
        m.size       = j.value("size", static_cast<uint64_t>(0));
        m.sha256_hex = j.value("sha256_hex", std::string{});
        m.chunk_size = j.value("chunk_size", static_cast<uint64_t>(0));
        m.chunks     = j.value("chunks", static_cast<uint64_t>(0));
        return Ok(std::move(m));
    } catch (const nlohmann::json::exception&) {
        return Err<ContentMeta>(errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                                 fmt::format("head: invalid metadata encoding for '{}'", pk));
    } catch (...) {
        return Err<ContentMeta>(errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                                 fmt::format("head: invalid metadata encoding for '{}'", pk));
    }
}

/**
 * @brief Remove.
 * @param[in] pk Input parameter.
 * @return Return value.
 * @details Calls: get(), metaKey(), nlohmann::json::from_cbor(), value(), del(), blobKey(), chunkKey(), OkVoid().
 */
Result<void> ContentFS::remove(const std::string &pk) {
    // Read meta to know if chunked
    uint64_t chunks = 0;
    auto meta = db_.get(metaKey(pk));
    if (!meta) {
        return ErrVoid(meta.error().code(), meta.error().context());
    }
    if (meta.value()) {
        try {
            auto j = nlohmann::json::from_cbor(*meta.value());
            chunks = j.value("chunks", static_cast<uint64_t>(0));
        } catch (const nlohmann::json::exception&) {
        } catch (...) {
        }
    }

    db_.del(metaKey(pk));
    db_.del(blobKey(pk));
    bool ok3 = false;
    if (chunks > 0) {
        ok3 = true;
        for (uint64_t i = 0; i < chunks; ++i) {
            bool r = db_.del(chunkKey(pk, i));
            ok3    = ok3 && r;
        }
    }

    // Note: delete operations are best-effort, we succeed even if nothing was found
    // This makes remove() idempotent
    return OkVoid();
}

} // namespace themis

