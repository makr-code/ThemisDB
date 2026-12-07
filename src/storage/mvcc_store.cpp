/**
 * @file mvcc_store.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


// Copyright 2025 ThemisDB
// Licensed under MIT License

#include "storage/mvcc_store.h"
#include "storage/mvcc_snapshot_pins.h"
#include <algorithm>
#include <map>
#include <limits>
#include <stdexcept>

namespace themis {
namespace {

constexpr std::string_view kIdentityMvccNamespace = "\x01themis.mvcc.v2:";
constexpr std::size_t kMaxVersionIdentityFieldBytes = 256;

void appendLengthPrefixed(std::string& output, std::string_view field) {
    const auto length = static_cast<uint32_t>(field.size());
    output.push_back(static_cast<char>((length >> 24) & 0xff));
    output.push_back(static_cast<char>((length >> 16) & 0xff));
    output.push_back(static_cast<char>((length >> 8) & 0xff));
    output.push_back(static_cast<char>(length & 0xff));
    output.append(field.data(), field.size());
}

void validateIdentityVersionInput(
    std::string_view key,
    HLCTimestamp timestamp,
    const MVCCStore::VersionIdentity& identity) {
    if (key.empty() || key.size() > std::numeric_limits<uint32_t>::max()) {
        throw std::invalid_argument("MVCC v2 logical key must be non-empty and fit the key encoding");
    }
    if (timestamp.value == 0) {
        throw std::invalid_argument("MVCC v2 timestamp must be non-zero");
    }
    if (identity.coordinator_id.empty() || identity.transaction_id.empty() ||
        identity.coordinator_id.size() > kMaxVersionIdentityFieldBytes ||
        identity.transaction_id.size() > kMaxVersionIdentityFieldBytes) {
        throw std::invalid_argument("MVCC v2 identity fields must be non-empty and at most 256 bytes");
    }
}

std::string encodeIdentity(const MVCCStore::VersionIdentity& identity) {
    std::string encoded;
    encoded.reserve(8 + identity.coordinator_id.size() +
                    identity.transaction_id.size());
    appendLengthPrefixed(encoded, identity.coordinator_id);
    appendLengthPrefixed(encoded, identity.transaction_id);
    return encoded;
}

std::string identitySlotKey(std::string_view key, HLCTimestamp timestamp) {
    std::string encoded(kIdentityMvccNamespace);
    encoded.push_back('S');
    appendLengthPrefixed(encoded, key);
    encoded.append(timestamp.encodeToString());
    return encoded;
}

std::string identityOwnerKey(
    std::string_view key,
    const MVCCStore::VersionIdentity& identity) {
    std::string encoded(kIdentityMvccNamespace);
    encoded.push_back('I');
    appendLengthPrefixed(encoded, key);
    encoded.append(encodeIdentity(identity));
    return encoded;
}

std::string identityVersionKey(
    std::string_view key,
    HLCTimestamp timestamp,
    const MVCCStore::VersionIdentity& identity) {
    std::string encoded(kIdentityMvccNamespace);
    encoded.push_back('V');
    appendLengthPrefixed(encoded, key);
    encoded.append(timestamp.encodeToString());
    encoded.append(encodeIdentity(identity));
    return encoded;
}

bool isIdentityMvccNamespaceKey(std::string_view key) noexcept {
    return key.starts_with(kIdentityMvccNamespace);
}

std::string_view bytesView(const std::vector<uint8_t>& bytes) {
    if (bytes.empty()) {
        return {};
    }
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

} // namespace

// ─────────────────────────────────────────────────────────────────────────────
// Constructor
// ─────────────────────────────────────────────────────────────────────────────

MVCCStore::MVCCStore(
    std::shared_ptr<RocksDBWrapper> db,
    std::shared_ptr<HybridLogicalClock> clock
)
    : db_(std::move(db))
    , clock_(clock ? std::move(clock) : std::make_shared<HybridLogicalClock>())
{
    // uncaught_exception scanner alert (line 31): throws std::invalid_argument when
    // db is null; callers must supply a non-null database instance — intentional API
    // contract enforcement — false positive.
    if (!db_) {
        throw std::invalid_argument("MVCCStore: db cannot be null");
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Key encoding helpers
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Encode Versioned Key.
 * @param[in] base_key Input parameter.
 * @param[in] ts Input parameter.
 * @return Return value.
 * @details Calls: reserve(), size(), append(), data(), push_back(), encodeToString().
 */
std::string MVCCStore::encodeVersionedKey(std::string_view base_key, HLCTimestamp ts) {
    std::string key = {};
    key.reserve(base_key.size() + 1 + 8);
    key.append(base_key.data(),base_key.size());
    key.push_back('\x00');
    key.append(ts.encodeToString());
    return key;
}

/**
 * @brief Encode Version Prefix.
 * @param[in] base_key Input parameter.
 * @return Return value.
 * @details Calls: reserve(), size(), append(), data(), push_back().
 */
std::string MVCCStore::encodeVersionPrefix(std::string_view base_key) {
    std::string prefix = {};
    prefix.reserve(base_key.size() + 1);
    prefix.append(base_key.data(),base_key.size());
    prefix.push_back('\x00');
    return prefix;
}

/**
 * @brief Decode Timestamp.
 * @param[in] versioned_key Input parameter.
 * @return Return value.
 * @details Calls: size(), data(), HLCTimestamp::decodeFromBytes().
 */
HLCTimestamp MVCCStore::decodeTimestamp(std::string_view versioned_key) {
    // The timestamp is always the last 8 bytes of the versioned key.
    // The separator '\x00' is at position (size - 9); the timestamp follows it.
    // We use a fixed offset from the end (not rfind) because the 8-byte
    // big-endian timestamp may itself contain '\x00' bytes.
    if (versioned_key.size() < 9) {
        return HLCTimestamp{};  // not a valid versioned key
    }
    const auto* ts_bytes = reinterpret_cast<const uint8_t*>(
        versioned_key.data() + versioned_key.size() - 8
    );
    return HLCTimestamp::decodeFromBytes(ts_bytes);
}

// ─────────────────────────────────────────────────────────────────────────────
// Write
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Put.
 * @param[in] key Input parameter.
 * @param[in] value Input parameter.
 * @return Return value.
 * @details Calls: now(), putWithTimestamp().
 */
HLCTimestamp MVCCStore::put(std::string_view key, const std::vector<uint8_t>& value) {
    HLCTimestamp ts = clock_->now();
    putWithTimestamp(key, value, ts);
    return ts;
}

/**
 * @brief Put With Timestamp.
 * @param[in] key Input parameter.
 * @param[in] value Input parameter.
 * @param[in] ts Input parameter.
 * @details Calls: update(), encodeVersionedKey(), put().
 */
void MVCCStore::putWithTimestamp(
    std::string_view key,
    const std::vector<uint8_t>& value,
    HLCTimestamp ts
) {
    // Advance the local clock to be strictly greater than the received timestamp.
    clock_->update(ts);
    std::string vkey = encodeVersionedKey(key, ts);
    if (!db_->put(vkey, value)) {
        throw std::runtime_error("MVCCStore: failed to write version");
    }

}

/**
 * @brief Put In Txn.
 * @param[in,out] txn Input/output parameter.
 * @param[in] key Input parameter.
 * @param[in] value Input parameter.
 * @return Return value.
 * @details Calls: now(), encodeVersionedKey(), put().
 */
HLCTimestamp MVCCStore::putInTxn(
    RocksDBWrapper::TransactionWrapper& txn,
    std::string_view key,
    const std::vector<uint8_t>& value
) {
    HLCTimestamp ts = clock_->now();
    std::string vkey = encodeVersionedKey(key, ts);
    if (!txn.put(vkey, value)) {
        throw std::runtime_error("MVCCStore: failed to stage version in transaction");
    }
    return ts;
}

/**
 * @brief Del In Txn.
 * @param[in,out] txn Input/output parameter.
 * @param[in] key Input parameter.
 * @return Return value.
 * @details Calls: now(), encodeVersionedKey(), put().
 */
HLCTimestamp MVCCStore::delInTxn(
    RocksDBWrapper::TransactionWrapper& txn,
    std::string_view key
) {
    HLCTimestamp ts = clock_->now();
    // Write a tombstone: a versioned key with empty value signals deletion.
    std::string vkey = encodeVersionedKey(key, ts);
    if (!txn.put(vkey, std::vector<uint8_t>{})) {
        throw std::runtime_error("MVCCStore: failed to stage tombstone in transaction");
    }
    return ts;
}

MVCCStore::VersionWriteOutcome MVCCStore::putVersionInTxn(
    RocksDBWrapper::TransactionWrapper& txn,
    std::string_view key,
    const std::vector<uint8_t>& value,
    HLCTimestamp timestamp,
    const VersionIdentity& identity) {
    validateIdentityVersionInput(key, timestamp, identity);
    if (!txn.isActive()) {
        throw std::runtime_error("MVCC v2 write requires an active transaction");
    }

    // Clock advancement is process state and intentionally survives a storage
    // transaction rollback, matching the explicit remote-timestamp contract.
    clock_->update(timestamp);
    const auto slot_key = identitySlotKey(key, timestamp);
    const auto identity_key = identityOwnerKey(key, identity);
    const auto version_key = identityVersionKey(key, timestamp, identity);
    const auto encoded_identity = encodeIdentity(identity);
    const auto encoded_timestamp = timestamp.encodeToString();

    if (!txn.getForUpdate(slot_key)) {
        throw std::runtime_error("MVCC v2 could not lock the logical key/timestamp slot");
    }
    const auto existing_slot = txn.getChecked(slot_key);
    if (!existing_slot) {
        throw std::runtime_error(
            "MVCC v2 failed to read the locked slot: " +
            existing_slot.error().message());
    }

    if (existing_slot.value()) {
        if (bytesView(*existing_slot.value()) != encoded_identity) {
            return VersionWriteOutcome::CONFLICT;
        }
        if (!txn.getForUpdate(identity_key)) {
            throw std::runtime_error("MVCC v2 could not lock the stable identity");
        }
        const auto stored_timestamp = txn.getChecked(identity_key);
        if (!stored_timestamp) {
            throw std::runtime_error(
                "MVCC v2 failed to read the stable identity: " +
                stored_timestamp.error().message());
        }
        if (!stored_timestamp.value() ||
            bytesView(*stored_timestamp.value()) != encoded_timestamp) {
            throw std::runtime_error("MVCC v2 identity slot has no matching timestamp index");
        }
        const auto existing_version = txn.getChecked(version_key);
        if (!existing_version) {
            throw std::runtime_error(
                "MVCC v2 failed to read the existing version: " +
                existing_version.error().message());
        }
        if (!existing_version.value()) {
            throw std::runtime_error("MVCC v2 identity slot has no matching version");
        }
        if (*existing_version.value() != value) {
            return VersionWriteOutcome::CONFLICT;
        }
        return VersionWriteOutcome::ALREADY_PRESENT;
    }

    if (!txn.getForUpdate(identity_key)) {
        throw std::runtime_error("MVCC v2 could not lock the stable identity");
    }
    const auto stored_timestamp = txn.getChecked(identity_key);
    if (!stored_timestamp) {
        throw std::runtime_error(
            "MVCC v2 failed to read the stable identity: " +
            stored_timestamp.error().message());
    }
    if (stored_timestamp.value()) {
        if (bytesView(*stored_timestamp.value()) != encoded_timestamp) {
            return VersionWriteOutcome::CONFLICT;
        }
        throw std::runtime_error("MVCC v2 stable identity has no matching timestamp slot");
    }

    // An unindexed version row indicates corruption or an incomplete external
    // write. Never adopt it as a valid retry.
    const auto orphan_version = txn.getChecked(version_key);
    if (!orphan_version) {
        throw std::runtime_error(
            "MVCC v2 failed to check for an existing version: " +
            orphan_version.error().message());
    }
    if (orphan_version.value()) {
        throw std::runtime_error("MVCC v2 found a version without its identity slot");
    }
    if (!txn.put(version_key, value)) {
        throw std::runtime_error("MVCC v2 failed to stage the version value");
    }
    const std::vector<uint8_t> slot_value(
        encoded_identity.begin(), encoded_identity.end());
    if (!txn.put(slot_key, slot_value)) {
        throw std::runtime_error("MVCC v2 failed to stage the identity slot");
    }
    const std::vector<uint8_t> timestamp_value(
        encoded_timestamp.begin(), encoded_timestamp.end());
    if (!txn.put(identity_key, timestamp_value)) {
        throw std::runtime_error("MVCC v2 failed to stage the stable identity index");
    }
    return VersionWriteOutcome::APPLIED;
}

std::optional<std::vector<uint8_t>> MVCCStore::getVersionInTxn(
    RocksDBWrapper::TransactionWrapper& txn,
    std::string_view key,
    HLCTimestamp timestamp,
    const VersionIdentity& identity) const {
    validateIdentityVersionInput(key, timestamp, identity);
    if (!txn.isActive()) {
        throw std::runtime_error("MVCC v2 read requires an active transaction");
    }
    const auto slot = txn.getChecked(identitySlotKey(key, timestamp));
    if (!slot) {
        throw std::runtime_error(
            "MVCC v2 failed to read the identity slot: " +
            slot.error().message());
    }
    if (!slot.value() || bytesView(*slot.value()) != encodeIdentity(identity)) {
        return std::nullopt;
    }
    const auto stored_timestamp = txn.getChecked(identityOwnerKey(key, identity));
    if (!stored_timestamp) {
        throw std::runtime_error(
            "MVCC v2 failed to read the stable identity index: " +
            stored_timestamp.error().message());
    }
    if (!stored_timestamp.value() ||
        bytesView(*stored_timestamp.value()) != timestamp.encodeToString()) {
        throw std::runtime_error("MVCC v2 identity slot has no matching timestamp index");
    }
    const auto version = txn.getChecked(
        identityVersionKey(key, timestamp, identity));
    if (!version) {
        throw std::runtime_error(
            "MVCC v2 failed to read the version value: " +
            version.error().message());
    }
    if (!version.value()) {
        throw std::runtime_error("MVCC v2 identity slot has no matching version");
    }
    return version.value();
}

// ─────────────────────────────────────────────────────────────────────────────
// Read
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Get Latest.
 * @param[in] key Input parameter.
 * @return Return value.
 * @details The shared committed version chain is authoritative across stores.
 */
std::optional<std::vector<uint8_t>> MVCCStore::getLatest(std::string_view key) {
    // A per-store write cache cannot observe commits by other transactions or stores.
    auto latest = getAtTimestamp(key, HLCTimestamp(UINT64_MAX));
    if (latest && latest->empty()) {
        return std::nullopt;
    }
    return latest;
}

/**
 * @brief Get At Timestamp.
 * @param[in] key Input parameter.
 * @param[in] ts Input parameter.
 * @return Return value.
 * @details Calls: encodeVersionPrefix(), std::string(), data(), size(), push_back(), encodeVersionedKey(), HLCTimestamp(), newSafeIterator().
 */
std::optional<std::vector<uint8_t>> MVCCStore::getAtTimestamp(
    std::string_view key,
    HLCTimestamp ts
) {
    std::string prefix = encodeVersionPrefix(key);

    // Build the exclusive seek target that is strictly greater than every
    // versioned key for `key` with timestamp <= ts.
    //
    // For ts < UINT64_MAX:
    //   seek_key = encodeVersionedKey(key, ts + 1)   [first key AFTER ts]
    //
    // For ts == UINT64_MAX:
    //   seek_key = base_key + '\x01'   [which sorts after all base_key + '\x00' + ... entries]
    //
    // We then step backward one entry; if it still has `prefix`, that is
    // the most-recent version committed at or before ts.
    std::string seek_key = {};
    if (ts.value == UINT64_MAX) {
        // Append '\x01' (> '\x00') to step past all versions of this base key.
        seek_key = std::string(key.data(),key.size());
        seek_key.push_back('\x01');
    } else {
        seek_key = encodeVersionedKey(key, HLCTimestamp(ts.value + 1));
    }

    auto iter_result = db_->newSafeIterator();
    if (!iter_result.has_value()) {
        return std::nullopt;
    }
    auto& it = iter_result.value();
    if (!it) {
        return std::nullopt;
    }

    it.Seek(seek_key);

    // Step back to find the entry just before seek_key.
    if (!it.Valid()) {
        // seek_key is past the end of the DB – step back from the last entry.
        it.SeekToLast();
    } else {
        it.Prev();
    }

    while (it.Valid()) {
        const auto found_key = it.key();
        if (found_key.substr(0, prefix.size()) != prefix) {
            break;
        }
        if (found_key.size() == prefix.size() + 8 && decodeTimestamp(found_key) <= ts) {
            const auto raw_val = it.value();
            return std::vector<uint8_t>(raw_val.begin(), raw_val.end());
        }
        it.Prev();
    }
    return std::nullopt;
}

// ─────────────────────────────────────────────────────────────────────────────
// Version scan
// ─────────────────────────────────────────────────────────────────────────────

void MVCCStore::scanVersions(
    std::string_view key,
    std::function<bool(const VersionEntry&)> callback
) {
    std::string prefix = encodeVersionPrefix(key);

    auto scan = db_->scanPrefixChecked(prefix, [&](std::string_view vkey, std::string_view raw_val) -> bool {
        if (vkey.size() != prefix.size() + 8) return true;
        VersionEntry entry;
        entry.timestamp = decodeTimestamp(vkey);
        entry.value.assign(
            reinterpret_cast<const uint8_t*>(raw_val.data()),
            reinterpret_cast<const uint8_t*>(raw_val.data()) + raw_val.size() 
        );
        return callback(entry);
    });
    if (!scan) {
        throw std::runtime_error("MVCCStore: version scan failed: " + scan.error().context());
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Garbage collection
// ─────────────────────────────────────────────────────────────────────────────

/**
 * @brief Gc Versions Before.
 * @param[in] key Input parameter.
 * @param[in] min_ts Input parameter.
 * @param[in] opts Input parameter.
 * @return Return value.
 * @details Calls: encodeVersionPrefix(), scanPrefix(), emplace_back(), empty(), size(), decodeTimestamp(), std::min(), del().
 */
uint64_t MVCCStore::gcVersionsBefore(
    std::string_view key,
    HLCTimestamp min_ts,
    GCOptions opts
) {
    // Snapshot-pin interlock: hold the registry's GC guard while selecting
    // and deleting so that a concurrently acquired pin cannot be bypassed.
    auto pins = snapshotPinRegistry();
    std::shared_lock<std::shared_mutex> pin_guard;
    std::vector<HLCTimestamp> pinned;
    if (pins) {
        pin_guard = pins->gcGuard();
        pinned = pins->pinnedTimestamps();
    }

    std::string prefix = encodeVersionPrefix(key);

    // Collect all versioned keys for this base key (ascending timestamp
    // order thanks to the big-endian encoding).
    std::vector<std::string> all_keys;
    std::vector<HLCTimestamp> all_ts;
    auto scan = db_->scanPrefixChecked(prefix, [&](std::string_view vkey, std::string_view) -> bool {
        if (vkey.size() != prefix.size() + 8) return true;
        all_keys.emplace_back(vkey);
        all_ts.push_back(decodeTimestamp(vkey));
        return true;
    });
    if (!scan) {
        throw std::runtime_error("MVCCStore: GC version scan failed: " + scan.error().context());
    }

    if (all_keys.empty()) {
        return 0;
    }

    const auto victims = selectGcVictims(all_ts, min_ts, opts.min_versions_to_keep, pinned);
    uint64_t deleted = 0;
    for (size_t idx : victims) {
        if (!db_->del(all_keys[idx])) {
            throw std::runtime_error("MVCCStore: GC version deletion failed");
        }
        ++deleted;
    }
    return deleted;
}

std::vector<size_t> MVCCStore::selectGcVictims(
    const std::vector<HLCTimestamp>& ascending_ts,
    HLCTimestamp min_ts,
    uint32_t min_keep,
    const std::vector<HLCTimestamp>& pinned
) {
    const size_t total = ascending_ts.size();
    const size_t keep = min_keep > 0 ? min_keep : 1;
    const size_t max_index = total > keep ? total - keep : 0;  // exclusive

    // Mark the version visible at each pinned timestamp P: the newest
    // version with ts <= P.  Tombstones are protected too, otherwise an older
    // live version would become visible at P after GC.
    std::vector<bool> is_protected(total, false);
    for (const auto& p : pinned) {
        auto it = std::upper_bound(ascending_ts.begin(), ascending_ts.end(), p);
        if (it == ascending_ts.begin()) {
            continue;  // key did not exist at P
        }
        is_protected[static_cast<size_t>(std::distance(ascending_ts.begin(), it)) - 1] = true;
    }

    std::vector<size_t> victims;
    for (size_t i = 0; i < max_index; ++i) {
        if (!(ascending_ts[i] < min_ts)) {
            break;  // ascending: no later version is below the watermark
        }
        if (!is_protected[i]) {
            victims.push_back(i);
        }
    }
    return victims;
}

uint64_t MVCCStore::deleteVersions(std::string_view key,
                                   const std::vector<HLCTimestamp>& timestamps) {
    if (timestamps.empty()) {
        return 0;
    }
    auto pins = snapshotPinRegistry();
    std::shared_lock<std::shared_mutex> pin_guard;
    if (pins) {
        pin_guard = pins->gcGuard();
    }
    return deleteVersionsGuarded(key, timestamps);
}

uint64_t MVCCStore::deleteVersionsGuarded(std::string_view key,
                                          const std::vector<HLCTimestamp>& timestamps) {
    if (timestamps.empty()) {
        return 0;
    }
    std::vector<HLCTimestamp> pinned;
    if (auto pins = snapshotPinRegistry()) {
        pinned = pins->pinnedTimestamps();
    }
    std::vector<HLCTimestamp> chain;
    const auto prefix = encodeVersionPrefix(key);
    auto scan = db_->scanPrefixChecked(prefix, [&](std::string_view vkey, std::string_view) -> bool {
        if (vkey.size() != prefix.size() + 8) return true;
        chain.push_back(decodeTimestamp(vkey));
        return true;
    });
    if (!scan) {
        throw std::runtime_error("MVCCStore: guarded version scan failed: " + scan.error().context());
    }
    std::vector<bool> is_protected(chain.size(), false);
    for (const auto& p : pinned) {
        auto it = std::upper_bound(chain.begin(), chain.end(), p);
        if (it != chain.begin()) {
            is_protected[static_cast<size_t>(std::distance(chain.begin(), it)) - 1] = true;
        }
    }

    uint64_t deleted = 0;
    for (const auto& ts : timestamps) {
        auto it = std::lower_bound(chain.begin(), chain.end(), ts);
        if (it == chain.end() || *it != ts) {
            continue;  // already gone
        }
        const size_t idx = static_cast<size_t>(std::distance(chain.begin(), it));
        if (is_protected[idx] || idx + 1 == chain.size()) {
            continue;  // pinned, or the latest version (never deleted)
        }
        if (!db_->del(encodeVersionedKey(key, ts))) {
            throw std::runtime_error("MVCCStore: guarded version deletion failed");
        }
        ++deleted;
    }
    return deleted;
}

/**
 * @brief Gc All Before.
 * @param[in] min_ts Input parameter.
 * @param[in] opts Input parameter.
 * @return Return value.
 * @details Calls: scanBaseKeys(), emplace_back(), gcVersionsBefore().
 */
uint64_t MVCCStore::gcAllBefore(HLCTimestamp min_ts, GCOptions opts) {
    std::vector<std::string> base_keys;
    scanBaseKeys([&](std::string_view bk) -> bool {
        base_keys.emplace_back(bk);
        return true;
    });

    uint64_t total_deleted = 0;
    for (const auto& bk : base_keys) {
        total_deleted += gcVersionsBefore(bk, min_ts, opts);
    }
    return total_deleted;
}

void MVCCStore::scanBaseKeys(std::function<bool(std::string_view base_key)> callback) {
    // Collect all versioned keys (those using the versioned key format:
    // <base_key> '\x00' <8-byte-ts>).
    // A key is treated as versioned if it is at least 9 bytes long AND
    // the byte at position (size - 9) is '\x00' (the version separator).
    // Note: the separator position is always at size-9 (fixed width suffix),
    // NOT the last '\x00' found by rfind, because the 8-byte timestamp can
    // itself contain '\x00' bytes.
    std::vector<std::string> base_keys;

    {
        auto iter_result = db_->newSafeIterator();
        if (!iter_result) {
            throw std::runtime_error("MVCCStore: base-key iterator failed: " + iter_result.error().context());
        }
        auto& it = iter_result.value();
        for (it.SeekToFirst(); it.Valid(); it.Next()) {
            const auto vkey = it.key();
            if (!isIdentityMvccNamespaceKey(vkey) && vkey.size() >= 9 &&
                static_cast<unsigned char>(vkey[vkey.size() - 9]) == '\x00') {
                base_keys.emplace_back(vkey.data(), vkey.size() - 9);
            }
        }
        const auto status = it.statusMessage();
        if (!status.empty()) {
            throw std::runtime_error("MVCCStore: base-key scan failed: " + status);
        }
    }

    // Deduplicate (the scan is ordered, but interleaved non-versioned keys may
    // cause duplicate base keys in the list).
    std::sort(base_keys.begin(), base_keys.end());
    base_keys.erase(std::unique(base_keys.begin(), base_keys.end()), base_keys.end());

    for (const auto& bk : base_keys) {
        if (!callback(bk)) {
            break;
        }
    }
}

Result<void> MVCCStore::scanBaseKeysWithPrefix(
    std::string_view prefix,
    std::function<bool(std::string_view base_key)> callback
) {
    std::vector<std::string> base_keys;
    auto scan = db_->scanPrefixChecked(prefix, [&](std::string_view vkey, std::string_view) -> bool {
        if (!isIdentityMvccNamespaceKey(vkey) &&
            vkey.size() >= prefix.size() + 9 &&
            static_cast<unsigned char>(vkey[vkey.size() - 9]) == '\x00') {
            std::string_view bk(vkey.data(), vkey.size() - 9);
            if (base_keys.empty() || base_keys.back() != bk) {
                base_keys.emplace_back(bk);
            }
        }
        return true;
    });
    if (!scan) return tl::unexpected(scan.error());
    std::sort(base_keys.begin(), base_keys.end());
    base_keys.erase(std::unique(base_keys.begin(), base_keys.end()), base_keys.end());
    for (const auto& bk : base_keys) {
        if (!callback(bk)) {
            break;
        }
    }
    return OkVoid();
}

MVCCStore::SnapshotReader::SnapshotReader(
    std::shared_ptr<RocksDBWrapper> db,
    RocksDBWrapper::SnapshotHandle snapshot,
    HLCTimestamp watermark
)
    : db_(std::move(db))
    , snapshot_(std::move(snapshot))
    , watermark_(watermark) {}

uint64_t MVCCStore::SnapshotReader::sequenceNumber() const {
    return snapshot_.sequenceNumber();
}

Result<MVCCStore::SnapshotReader> MVCCStore::beginSnapshot() const {
    auto snapshot_result = db_->createSnapshot();
    if (!snapshot_result) {
        return Err<SnapshotReader>(
            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
            "Unable to acquire RocksDB snapshot for MVCC export"
        );
    }
    auto snapshot = std::move(snapshot_result).value();
    const auto watermark = clock_->peek();
    return Ok(SnapshotReader(db_, std::move(snapshot), watermark));
}

Result<MVCCStore::SnapshotExport> MVCCStore::exportSnapshot(
    const SnapshotExportOptions& options
) {
    auto reader_result = beginSnapshot();
    if (!reader_result) {
        return Err<SnapshotExport>(
            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
            "Unable to capture MVCC export snapshot"
        );
    }
    auto reader = std::move(reader_result).value();
    return reader.exportRecords(options);
}

Result<std::vector<MVCCStore::SnapshotRecord>>
MVCCStore::SnapshotReader::selectVisiblePrefix(
    std::string_view prefix, HLCTimestamp timestamp, size_t limit,
    size_t max_key_scan_bytes, size_t max_record_bytes, size_t max_scanned_entries
) const {
    if (limit == 0 || max_key_scan_bytes == 0 || max_record_bytes == 0 ||
        max_scanned_entries == 0) {
        return Err<std::vector<SnapshotRecord>>(
            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
            "MVCC snapshot selection requires nonzero limits"
        );
    }
    auto iterator_result = db_->newSafeIterator(snapshot_);
    if (!iterator_result) return tl::unexpected(iterator_result.error());
    auto& iterator = iterator_result.value();
    const std::string prefix_string(prefix);
    std::vector<std::string> keys;
    size_t key_bytes = 0;
    size_t scanned_entries = 0;
    for (iterator.Seek(prefix_string); iterator.Valid(); iterator.Next()) {
        const auto key = iterator.key();
        if (key.substr(0, prefix.size()) != prefix) break;
        if (scanned_entries == max_scanned_entries) {
            return Err<std::vector<SnapshotRecord>>(
                errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                "MVCC snapshot selection exceeds scanned entry limit"
            );
        }
        ++scanned_entries;
        if (!isIdentityMvccNamespaceKey(key) &&
            key.size() >= prefix.size() + 9 && key[key.size() - 9] == '\0') {
            const std::string_view base_key(key.data(), key.size() - 9);
            if (keys.empty() || keys.back() != base_key) {
                if (max_key_scan_bytes < sizeof(std::string) ||
                    base_key.size() > max_key_scan_bytes - sizeof(std::string) ||
                    sizeof(std::string) + base_key.size() > max_key_scan_bytes - key_bytes) {
                    return Err<std::vector<SnapshotRecord>>(
                        errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                        "MVCC snapshot key scan exceeds byte limit"
                    );
                }
                key_bytes += sizeof(std::string) + base_key.size();
                keys.emplace_back(base_key);
            }
        }
    }
    auto error = iterator.statusMessage();
    if (!error.empty()) {
        return Err<std::vector<SnapshotRecord>>(
            errors::ErrorCode::ERR_STORAGE_CORRUPTION,
            "MVCC snapshot key scan failed: " + error
        );
    }
    std::sort(keys.begin(), keys.end());
    keys.erase(std::unique(keys.begin(), keys.end()), keys.end());

    std::vector<SnapshotRecord> records;
    size_t record_bytes = 0;
    for (const auto& key : keys) {
        const auto version_prefix = MVCCStore::encodeVersionPrefix(key);
        std::optional<HLCTimestamp> visible_ts;
        for (iterator.Seek(version_prefix); iterator.Valid(); iterator.Next()) {
            const auto version_key = iterator.key();
            if (version_key.substr(0, version_prefix.size()) != version_prefix) break;
            if (scanned_entries == max_scanned_entries) {
                return Err<std::vector<SnapshotRecord>>(
                    errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                    "MVCC snapshot selection exceeds scanned entry limit"
                );
            }
            ++scanned_entries;
            if (version_key.size() != version_prefix.size() + 8) continue;
            const auto ts = MVCCStore::decodeTimestamp(version_key);
            if (ts > timestamp) break;
            visible_ts = ts;
        }
        error = iterator.statusMessage();
        if (!error.empty()) {
            return Err<std::vector<SnapshotRecord>>(
                errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                "MVCC snapshot version scan failed: " + error
            );
        }
        if (visible_ts) {
            iterator.Seek(MVCCStore::encodeVersionedKey(key, *visible_ts));
            error = iterator.statusMessage();
            if (!error.empty() || !iterator.Valid() ||
                iterator.key() != MVCCStore::encodeVersionedKey(key, *visible_ts)) {
                return Err<std::vector<SnapshotRecord>>(
                    errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                    "MVCC snapshot selected version unavailable: " + error
                );
            }
            const auto value = iterator.value();
            if (value.empty()) continue;
            if (max_record_bytes < sizeof(SnapshotRecord) ||
                key.size() > max_record_bytes - sizeof(SnapshotRecord) ||
                value.size() > max_record_bytes - sizeof(SnapshotRecord) - key.size() ||
                sizeof(SnapshotRecord) + key.size() + value.size() > max_record_bytes - record_bytes) {
                return Err<std::vector<SnapshotRecord>>(
                    errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                    "MVCC snapshot selected records exceed byte limit"
                );
            }
            record_bytes += sizeof(SnapshotRecord) + key.size() + value.size();
            records.push_back(SnapshotRecord{
                SnapshotRecordKind::Put, key, *visible_ts,
                std::vector<uint8_t>(value.begin(), value.end())
            });
            if (records.size() == limit) break;
        }
    }
    return Ok(std::move(records));
}

Result<MVCCStore::SnapshotExport> MVCCStore::SnapshotReader::exportRecords(
    const SnapshotExportOptions& options
) const {
    constexpr size_t kRecordOverhead = 1 + 8 + 8 + 8;
    if (!options.include_key || options.max_records == 0 ||
        options.max_encoded_bytes < kRecordOverhead) {
        return Err<SnapshotExport>(
            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
            "MVCC snapshot export requires a key predicate and sufficient nonzero limits"
        );
    }

    SnapshotExport exported;
    exported.rocksdb_sequence = snapshot_.sequenceNumber();
    exported.hlc_watermark = watermark_;

    auto iterator_result = db_->newSafeIterator(snapshot_);
    if (!iterator_result) {
        return Err<SnapshotExport>(
            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
            "Unable to create snapshot-bound MVCC iterator"
        );
    }
    auto& iterator = iterator_result.value();

    std::map<std::string, SnapshotRecord> latest_by_key;
    size_t encoded_bytes = 0;
    try {
        if (options.is_cancelled && options.is_cancelled()) {
            return Err<SnapshotExport>(
                errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                "MVCC snapshot export cancelled"
            );
        }
        iterator.SeekToFirst();
        while (iterator.Valid()) {
            if (options.is_cancelled && options.is_cancelled()) {
                return Err<SnapshotExport>(
                    errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
                    "MVCC snapshot export cancelled"
                );
            }

            const std::string_view versioned_key = iterator.key();
            if (versioned_key.size() >= 9 &&
                static_cast<unsigned char>(versioned_key[versioned_key.size() - 9]) == 0) {
                const std::string_view base_key(
                    versioned_key.data(), versioned_key.size() - 9);
                const auto timestamp = decodeTimestamp(versioned_key);
                if (timestamp <= exported.hlc_watermark && options.include_key(base_key)) {
                    if (base_key.empty()) {
                        return Err<SnapshotExport>(
                            errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                            "MVCC snapshot export rejected an empty logical key"
                        );
                    }
                    const std::string_view raw_value = iterator.value();
                    if (base_key.size() > options.max_encoded_bytes - kRecordOverhead ||
                        raw_value.size() > options.max_encoded_bytes - kRecordOverhead -
                                               base_key.size()) {
                        return Err<SnapshotExport>(
                            errors::ErrorCode::ERR_UTIL_ALLOCATION_FAILED,
                            "MVCC snapshot export record exceeds byte limit"
                        );
                    }
                    const size_t record_size =
                        kRecordOverhead + base_key.size() + raw_value.size();
                    const std::string key(base_key);
                    auto existing = latest_by_key.find(key);
                    std::vector<uint8_t> value;
                    if (!raw_value.empty()) {
                        value.assign(
                            reinterpret_cast<const uint8_t*>(raw_value.data()),
                            reinterpret_cast<const uint8_t*>(raw_value.data()) +
                                raw_value.size());
                    }
                    if (existing == latest_by_key.end()) {
                        if (latest_by_key.size() >= options.max_records ||
                            record_size > options.max_encoded_bytes - encoded_bytes) {
                            return Err<SnapshotExport>(
                                errors::ErrorCode::ERR_UTIL_ALLOCATION_FAILED,
                                "MVCC snapshot export exceeds configured bounds"
                            );
                        }
                        SnapshotRecord record{
                            raw_value.empty() ? SnapshotRecordKind::Delete
                                              : SnapshotRecordKind::Put,
                            key,
                            timestamp,
                            std::move(value)
                        };
                        latest_by_key.emplace(key, std::move(record));
                        encoded_bytes += record_size;
                    } else if (timestamp > existing->second.timestamp) {
                        const size_t old_size = kRecordOverhead +
                            existing->second.key.size() + existing->second.value.size();
                        const size_t bytes_without_old = encoded_bytes - old_size;
                        if (record_size > options.max_encoded_bytes - bytes_without_old) {
                            return Err<SnapshotExport>(
                                errors::ErrorCode::ERR_UTIL_ALLOCATION_FAILED,
                                "MVCC snapshot export exceeds configured byte limit"
                            );
                        }
                        existing->second = SnapshotRecord{
                            raw_value.empty() ? SnapshotRecordKind::Delete
                                              : SnapshotRecordKind::Put,
                            key,
                            timestamp,
                            std::move(value)
                        };
                        encoded_bytes = bytes_without_old + record_size;
                    }
                }
            }
            iterator.Next();
        }

        const std::string iterator_error = iterator.statusMessage();
        if (!iterator_error.empty()) {
            return Err<SnapshotExport>(
                errors::ErrorCode::ERR_STORAGE_CORRUPTION,
                "MVCC snapshot iterator failed: " + iterator_error
            );
        }

        exported.records.reserve(latest_by_key.size());
        for (auto& [key, record] : latest_by_key) {
            exported.records.push_back(std::move(record));
        }
    } catch (const std::exception& e) {
        return Err<SnapshotExport>(
            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
            std::string("MVCC snapshot export callback or allocation failed: ") + e.what()
        );
    } catch (...) {
        return Err<SnapshotExport>(
            errors::ErrorCode::ERR_STORAGE_TRANSACTION_FAILED,
            "MVCC snapshot export failed with an unknown exception"
        );
    }

    return Ok(std::move(exported));
}

Result<std::optional<MVCCStore::VersionEntry>> MVCCStore::getVersionAtTimestamp(
    std::string_view key,
    HLCTimestamp ts
) {
    std::optional<VersionEntry> visible;
    const auto prefix = encodeVersionPrefix(key);
    auto scan = db_->scanPrefixChecked(prefix, [&](std::string_view vkey, std::string_view raw_val) -> bool {
        if (vkey.size() != prefix.size() + 8) return true;
        const auto timestamp = decodeTimestamp(vkey);
        if (timestamp > ts) {
            return false;  // ascending order: nothing later can be visible
        }
        VersionEntry entry;
        entry.timestamp = timestamp;
        entry.value.assign(raw_val.begin(), raw_val.end());
        visible = std::move(entry);
        return true;
    });
    if (!scan) return tl::unexpected(scan.error());
    return Ok(std::move(visible));
}

void MVCCStore::setSnapshotPinRegistry(std::shared_ptr<MVCCSnapshotPinRegistry> pins) {
    std::shared_ptr<MVCCSnapshotPinRegistry> current;
    std::lock_guard<std::mutex> lk(db_->mvcc_pin_mutex_);
    if (db_->mvcc_pin_configured_) {
        if (db_->mvcc_pin_is_null_) {
            if (pins) throw std::logic_error("MVCC snapshot pin registry is already fixed to null");
        } else {
            current = db_->mvcc_pin_registry_.lock();
            if (!current) throw std::logic_error("MVCC snapshot pin registry expired");
            if (current != pins) throw std::logic_error("MVCC snapshot pin registry is already fixed");
        }
    } else {
        db_->mvcc_pin_registry_ = pins;
        db_->mvcc_pin_is_null_ = !pins;
        db_->mvcc_pin_configured_ = true;
    }
    pins_ = std::move(pins);
}

std::shared_ptr<MVCCSnapshotPinRegistry> MVCCStore::snapshotPinRegistry() const {
    std::shared_ptr<MVCCSnapshotPinRegistry> current;
    std::lock_guard<std::mutex> lk(db_->mvcc_pin_mutex_);
    if (!db_->mvcc_pin_configured_) {
        db_->mvcc_pin_configured_ = true;
        db_->mvcc_pin_is_null_ = true;
    }
    if (db_->mvcc_pin_is_null_) return nullptr;
    current = db_->mvcc_pin_registry_.lock();
    if (!current) throw std::logic_error("MVCC snapshot pin registry expired");
    pins_ = std::move(current);
    return pins_;
}

// ─────────────────────────────────────────────────────────────────────────────
// Clock access
// ─────────────────────────────────────────────────────────────────────────────

HLCTimestamp MVCCStore::currentTimestamp() const {
    return clock_->peek();
}

/**
 * @brief Update Clock.
 * @param[in] received Input parameter.
 * @return Return value.
 * @details Calls: update().
 */
HLCTimestamp MVCCStore::updateClock(HLCTimestamp received) {
    return clock_->update(received);
}

} // namespace themis
