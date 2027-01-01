/**
 * @file vector_index.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 81/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


// Vector ANN index implementation

#include "index/vector_index.h"
#include "index/detail/vector_write_validation.h"
#include "index/detail/vector_ownership_schema.h"
#include "themis/base/interfaces/query_interface.h"
#include <stdexcept>
#include "index/advanced_vector_index.h"
#include "index/ann_index.h"
#include "index/rotary_embeddings.h"
#include "index/product_quantizer.h"
#include "index/secondary_index.h"
#include "index/hnsw_layer_optimizer.h"
#include "index/connection_guard.h"  // Phase 3 A-6: Connection leak prevention
#include "storage/rocksdb_wrapper.h"
#include "storage/key_schema.h"
#include "storage/base_entity.h"
#include "utils/logger.h"
#include "utils/simd_distance.h"
#include "utils/audit_logger.h"  // Phase 1: Knowledge Graph Protection
#include "config/config_path_resolver.h"

// EXPERIMENTAL: Lossless vector compression support
// NOTE: This is a scientific experiment and may be rolled back.
// See docs/performance/performance_vector_compression_lossless.md for details
#include "utils/lossless_vector_integration.h"

// Phase 1: Vector encryption support
#include "security/encryption.h"

#include <shared_mutex>
#if defined(_WIN32) && !defined(THEMIS_HNSW_ENABLED) && defined(THEMIS_ROCKSDB_AVAILABLE)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#ifdef IN
#undef IN
#endif

#if defined(_MSC_VER)
#include <immintrin.h>
#endif

#ifdef THEMIS_HNSW_ENABLED
#include <hnswlib/hnswlib.h>
#endif

#include <algorithm>
#include <bit>
#include <charconv>
#include <cstdio>
#include <cstdint>
#include <queue>
#include <limits>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <system_error>
#include <unordered_set>
#include <chrono>
#include <nlohmann/json.hpp>
#include <openssl/sha.h>
#include <yaml-cpp/yaml.h>

#if !defined(THEMIS_HNSW_ENABLED) && defined(THEMIS_ROCKSDB_AVAILABLE)
#include <rocksdb/utilities/transaction_db.h>
#include <array>
#include <atomic>
#include <bit>
#include <cstdint>
#endif

namespace themis {

namespace {

RocksDBWrapper::ReadResult checkedVectorRead(
	RocksDBWrapper& db, std::string_view key) {
	return db.get(key);
}

using detail::isFiniteVectorValue;
using detail::validateVectorWrite;

using VectorOwnership = index::detail::VectorOwnership;

std::mutex scopedNamespaceInitMutex;

bool validNamespaceComponent(std::string_view value) {
	if (value.empty() || value.size() > VectorOwnership::kMaxComponentBytes) return false;
	for (const unsigned char byte : value) {
		if (byte == 0 || byte < 0x20 || byte == 0x7f) return false;
	}
	return true;
}

void appendLengthPrefixed(std::string& output, std::string_view value) {
	const auto length = static_cast<std::uint32_t>(value.size());
	output.push_back(static_cast<char>((length >> 24) & 0xff));
	output.push_back(static_cast<char>((length >> 16) & 0xff));
	output.push_back(static_cast<char>((length >> 8) & 0xff));
	output.push_back(static_cast<char>(length & 0xff));
	output.append(value.data(), value.size());
}

std::string makeScopedVectorPrefix(const VectorNamespaceIdentity& scope,
								   std::string_view objectName) {
	// Deliberately use a top-level domain distinct from legacy `vec:<name>:`
	// keys; a legacy object named "v2" must not alias this keyspace.
	std::string prefix("v2:vec:", 7);
	appendLengthPrefixed(prefix, scope.tenant_id);
	appendLengthPrefixed(prefix, scope.collection);
	appendLengthPrefixed(prefix, objectName);
	return prefix;
}

std::string makeScopedVectorKey(const VectorNamespaceIdentity& scope,
								std::string_view objectName, std::string_view pk) {
	auto key = makeScopedVectorPrefix(scope, objectName);
	appendLengthPrefixed(key, pk);
	return key;
}

std::string makeScopedVectorManifestKey(const VectorNamespaceIdentity& scope,
										std::string_view objectName) {
	std::string key("v2:vec-meta:", 12);
	appendLengthPrefixed(key, scope.tenant_id);
	appendLengthPrefixed(key, scope.collection);
	appendLengthPrefixed(key, objectName);
	return key;
}

std::string makeScopedVectorGenerationKey(std::string_view manifestKey) {
	std::string key(manifestKey);
	key.append(":generation");
	return key;
}

std::vector<uint8_t> encodeScopedVectorGeneration(uint64_t generation) {
	const auto value =
		std::string("themis.scoped-vector-generation:v1:") +
		std::to_string(generation);
	return std::vector<uint8_t>(value.begin(), value.end());
}

VectorIndexManager::Status decodeScopedVectorGeneration(
	std::string_view value, uint64_t& generation) {
	constexpr std::string_view prefix = "themis.scoped-vector-generation:v1:";
	if (!value.starts_with(prefix)) {
		return VectorIndexManager::Status::Error(
			"scoped vector generation has an unsupported format");
	}
	const auto encoded = value.substr(prefix.size());
	if (encoded.empty()) {
		return VectorIndexManager::Status::Error(
			"scoped vector generation is empty");
	}
	uint64_t parsed = 0;
	const auto [end, error] = std::from_chars(
		encoded.data(), encoded.data() + encoded.size(), parsed);
	if (error != std::errc{} || end != encoded.data() + encoded.size() ||
		std::to_string(parsed) != encoded) {
		return VectorIndexManager::Status::Error(
			"scoped vector generation is malformed");
	}
	generation = parsed;
	return VectorIndexManager::Status::OK();
}

const char* scopedVectorMetricName(VectorIndexManager::Metric metric) noexcept {
	switch (metric) {
		case VectorIndexManager::Metric::L2:
			return "L2";
		case VectorIndexManager::Metric::COSINE:
			return "COSINE";
		case VectorIndexManager::Metric::DOT:
			return "DOT";
	}
	return nullptr;
}

const char* scopedVectorAnnBackendName() noexcept {
#ifdef THEMIS_HNSW_ENABLED
	return "hnsw";
#else
	return "brute-force";
#endif
}

std::string makeScopedVectorManifestValue(const VectorNamespaceIdentity& scope,
										  std::string_view objectName, int dim,
										  const char* metric, uint64_t entryCount,
										  std::string_view contentSha256,
										  const VectorGenerationContract& contract) {
	return nlohmann::json{
		{"format", "themis.scoped-vector-namespace"},
		{"schema_version", 2},
		{"tenant_id", scope.tenant_id},
		{"collection", scope.collection},
		{"logical_index", objectName},
		{"dimension", dim},
		{"metric", metric},
		{"entry_count", entryCount},
		{"content_sha256", contentSha256},
		{"generation_contract",
		 nlohmann::json{
		  {"embedding_model_id", contract.embedding_model_id},
		  {"embedding_model_hash", contract.embedding_model_hash},
		  {"embedding_dim", contract.embedding_dim},
		  {"chunking_profile_id", contract.chunking_profile_id},
		  {"chunking_profile_hash", contract.chunking_profile_hash},
		  {"index_schema_version", contract.index_schema_version},
		  {"ann_backend", contract.ann_backend},
		 }},
	}.dump();
}

VectorIndexManager::Status validateScopedVectorManifest(
	std::string_view value, const VectorNamespaceIdentity& scope,
	std::string_view objectName, int dim, const char* metric,
	uint64_t& entryCount, std::string& contentSha256,
	VectorGenerationContract& contract) {
	try {
		const auto manifest = nlohmann::json::parse(value, nullptr, false);
		if (manifest.is_discarded() || !manifest.is_object()) {
			return VectorIndexManager::Status::Error(
				"scoped vector manifest is malformed");
		}
		if (manifest.value("format", "") != "themis.scoped-vector-namespace" ||
			manifest.value("schema_version", 0) != 2 ||
			manifest.value("tenant_id", "") != scope.tenant_id ||
			manifest.value("collection", "") != scope.collection ||
			manifest.value("logical_index", "") != objectName ||
			manifest.value("dimension", 0) != dim ||
			manifest.value("metric", "") != metric ||
			!manifest.contains("entry_count") ||
			!manifest["entry_count"].is_number_unsigned() ||
			!manifest.contains("content_sha256") ||
			!manifest["content_sha256"].is_string() ||
			!manifest.contains("generation_contract") ||
			!manifest["generation_contract"].is_object()) {
			return VectorIndexManager::Status::Error(
				"scoped vector manifest is malformed or does not match the requested namespace contract");
		}
		entryCount = manifest["entry_count"].get<uint64_t>();
		contentSha256 = manifest["content_sha256"].get<std::string>();
		const auto& generationContract = manifest["generation_contract"];
		contract.embedding_model_id =
			generationContract.value("embedding_model_id", "");
		contract.embedding_model_hash =
			generationContract.value("embedding_model_hash", "");
		contract.embedding_dim =
			generationContract.value("embedding_dim", 0u);
		contract.chunking_profile_id =
			generationContract.value("chunking_profile_id", "");
		contract.chunking_profile_hash =
			generationContract.value("chunking_profile_hash", "");
		contract.index_schema_version =
			generationContract.value("index_schema_version", "");
		contract.ann_backend =
			generationContract.value("ann_backend", "");
		if (contentSha256.size() != 64) {
			return VectorIndexManager::Status::Error(
				"scoped vector manifest content digest is malformed");
		}
		for (const unsigned char byte : contentSha256) {
			if (!((byte >= '0' && byte <= '9') ||
				  (byte >= 'a' && byte <= 'f'))) {
				return VectorIndexManager::Status::Error(
					"scoped vector manifest content digest is malformed");
			}
		}
	} catch (const std::exception& ex) {
		return VectorIndexManager::Status::Error(
			std::string("scoped vector manifest is malformed: ") + ex.what());
	}
	return VectorIndexManager::Status::OK();
}

std::string sha256Hex(const std::vector<uint8_t>& bytes) {
	std::array<unsigned char, SHA256_DIGEST_LENGTH> digest{};
	static constexpr unsigned char empty = 0;
	const auto* input = bytes.empty() ? &empty : bytes.data();
	if (!SHA256(input, bytes.size(), digest.data())) {
		throw std::runtime_error("cannot calculate scoped vector content checksum");
	}
	static constexpr char hex[] = "0123456789abcdef";
	std::string result;
	result.reserve(digest.size() * 2);
	for (const unsigned char byte : digest) {
		result.push_back(hex[byte >> 4]);
		result.push_back(hex[byte & 0x0f]);
	}
	return result;
}

std::string sha256Hex(std::string_view bytes) {
	return sha256Hex(std::vector<uint8_t>(bytes.begin(), bytes.end()));
}

constexpr std::string_view kScopedSnapshotFile = "scoped-ann-snapshot.json";

struct ScopedSnapshotState {
	uint64_t generation = 0;
	uint64_t entry_count = 0;
	std::string content_sha256;
	std::map<std::string, std::vector<uint8_t>> records;
};

std::string computeScopedManifestDigest(
	const std::map<std::string, std::vector<uint8_t>>& records);

VectorIndexManager::Status readScopedSnapshotState(
	RocksDBWrapper& db, const VectorNamespaceIdentity& scope,
	std::string_view objectName, int dim, VectorIndexManager::Metric metric,
	const VectorGenerationContract& contract, ScopedSnapshotState& state) {
	const auto* metricName = scopedVectorMetricName(metric);
	if (!metricName) {
		return VectorIndexManager::Status::Error(
			"scoped snapshot: unsupported distance metric");
	}
	const auto snapshot = db.createSnapshot();
	if (!snapshot) {
		return VectorIndexManager::Status::Error(
			"scoped snapshot: cannot create storage snapshot: " +
			snapshot.error().message());
	}
	auto iteratorResult = db.newSafeIterator(snapshot.value());
	if (!iteratorResult) {
		return VectorIndexManager::Status::Error(
			"scoped snapshot: cannot create snapshot iterator: " +
			iteratorResult.error().message());
	}
	auto iterator = std::move(iteratorResult.value());
	const auto manifestKey = makeScopedVectorManifestKey(scope, objectName);
	iterator.Seek(manifestKey);
	if (!iterator.Valid() || iterator.key() != manifestKey) {
		return VectorIndexManager::Status::Error(
			"scoped snapshot: namespace manifest is missing");
	}
	VectorGenerationContract manifestContract;
	if (auto status = validateScopedVectorManifest(
			iterator.value(), scope, objectName, dim, metricName,
			state.entry_count, state.content_sha256, manifestContract);
		!status.ok) {
		return status;
	}
	if (!manifestContract.isBound() || manifestContract != contract) {
		return VectorIndexManager::Status::Error(
			"scoped snapshot: persisted generation contract does not match");
	}

	const auto generationKey = makeScopedVectorGenerationKey(manifestKey);
	iterator.Seek(generationKey);
	if (!iterator.Valid() || iterator.key() != generationKey) {
		return VectorIndexManager::Status::Error(
			"scoped snapshot: namespace generation is missing");
	}
	if (auto status = decodeScopedVectorGeneration(
			iterator.value(), state.generation);
		!status.ok) {
		return VectorIndexManager::Status::Error(
			"scoped snapshot: " + status.message);
	}

	const auto prefix = makeScopedVectorPrefix(scope, objectName);
	iterator.Seek(prefix);
	while (iterator.Valid() && iterator.key().starts_with(prefix)) {
		const auto key = std::string(iterator.key());
		state.records.emplace(
			key, std::vector<uint8_t>(
					 iterator.value().begin(), iterator.value().end()));
		iterator.Next();
	}
	if (const auto error = iterator.statusMessage(); !error.empty()) {
		return VectorIndexManager::Status::Error(
			"scoped snapshot: storage scan failed: " + error);
	}
	if (state.records.size() != state.entry_count) {
		return VectorIndexManager::Status::Error(
			"scoped snapshot: namespace entry count does not match the manifest");
	}
	if (computeScopedManifestDigest(state.records) != state.content_sha256) {
		return VectorIndexManager::Status::Error(
			"scoped snapshot: namespace content digest does not match the manifest");
	}
	return VectorIndexManager::Status::OK();
}

VectorIndexManager::Status publishScopedSnapshot(
	const std::filesystem::path& directory, const std::string& envelope) {
	namespace fs = std::filesystem;
	std::error_code ec;
	const auto targetStatus = fs::symlink_status(directory, ec);
	if (!ec || fs::exists(targetStatus)) {
		return VectorIndexManager::Status::Error(
			"saveIndex: scoped snapshot target already exists");
	}
	if (ec != std::errc::no_such_file_or_directory) {
		return VectorIndexManager::Status::Error(
			"saveIndex: cannot inspect scoped snapshot target: " + ec.message());
	}
	ec.clear();
	const auto parent = directory.has_parent_path()
		? directory.parent_path() : fs::path(".");
	fs::create_directories(parent, ec);
	if (ec) {
		return VectorIndexManager::Status::Error(
			"saveIndex: cannot create scoped snapshot parent: " + ec.message());
	}

	fs::path temporaryDirectory;
	for (int attempt = 0; attempt < 64; ++attempt) {
		temporaryDirectory = parent /
			(".scoped-ann-snapshot-" +
			 std::to_string(std::chrono::steady_clock::now()
				.time_since_epoch().count()) + "-" +
			 std::to_string(attempt));
		if (fs::create_directory(temporaryDirectory, ec)) break;
		if (ec != std::errc::file_exists) {
			return VectorIndexManager::Status::Error(
				"saveIndex: cannot create temporary snapshot directory: " +
				ec.message());
		}
		temporaryDirectory.clear();
		ec.clear();
	}
	if (temporaryDirectory.empty()) {
		return VectorIndexManager::Status::Error(
			"saveIndex: cannot create temporary snapshot directory");
	}
	bool targetCreated = false;
	bool targetFileCreated = false;
	struct Cleanup {
		fs::path temporary_file;
		fs::path temporary_directory;
		fs::path target_file;
		fs::path target_directory;
		bool* target_created;
		bool* target_file_created;
		~Cleanup() {
			std::error_code ignore;
			fs::remove(temporary_file, ignore);
			fs::remove(temporary_directory, ignore);
			if (*target_file_created) fs::remove(target_file, ignore);
			if (*target_created) {
				fs::remove(target_directory, ignore);
			}
		}
	} cleanup{
		temporaryDirectory / std::string(kScopedSnapshotFile),
		temporaryDirectory,
		directory / std::string(kScopedSnapshotFile),
		directory,
		&targetCreated,
		&targetFileCreated,
	};

	{
		std::ofstream output(cleanup.temporary_file, std::ios::binary | std::ios::trunc);
		if (!output) {
			return VectorIndexManager::Status::Error(
				"saveIndex: cannot open temporary scoped snapshot");
		}
		output.write(envelope.data(), static_cast<std::streamsize>(envelope.size()));
		output.flush();
		output.close();
		if (!output) {
			return VectorIndexManager::Status::Error(
				"saveIndex: cannot write temporary scoped snapshot");
		}
	}

	ec.clear();
	if (!fs::create_directory(directory, ec)) {
		if (!ec) ec = std::make_error_code(std::errc::file_exists);
		return VectorIndexManager::Status::Error(
			"saveIndex: scoped snapshot target appeared before publication: " +
			ec.message());
	}
	targetCreated = true;
	ec.clear();
	fs::create_hard_link(cleanup.temporary_file, cleanup.target_file, ec);
	if (ec) {
		return VectorIndexManager::Status::Error(
			"saveIndex: cannot atomically publish scoped snapshot: " + ec.message());
	}
	targetFileCreated = true;
	targetCreated = false;
	targetFileCreated = false;
	return VectorIndexManager::Status::OK();
}

std::string computeScopedManifestDigest(
	const std::map<std::string, std::vector<uint8_t>>& records) {
	std::vector<uint8_t> canonical;
	for (const auto& [key, value] : records) {
		std::array<uint8_t, 8> keySize{};
		for (size_t i = 0; i < keySize.size(); ++i) {
			keySize[i] = static_cast<uint8_t>(
				(key.size() >> ((keySize.size() - i - 1) * 8)) & 0xff);
		}
		canonical.insert(canonical.end(), keySize.begin(), keySize.end());
		canonical.insert(canonical.end(), key.begin(), key.end());
		std::array<uint8_t, 8> valueSize{};
		for (size_t i = 0; i < valueSize.size(); ++i) {
			valueSize[i] = static_cast<uint8_t>(
				(value.size() >> ((valueSize.size() - i - 1) * 8)) & 0xff);
		}
		canonical.insert(canonical.end(), valueSize.begin(), valueSize.end());
		canonical.insert(canonical.end(), value.begin(), value.end());
	}
	return sha256Hex(canonical);
}

VectorIndexManager::Status buildScopedManifestState(
	RocksDBWrapper& db, std::string_view prefix,
	const std::map<std::string, std::optional<std::vector<uint8_t>>>& mutations,
	uint64_t& entryCount, std::string& contentSha256) {
	auto snapshot = db.createSnapshot();
	if (!snapshot) {
		return VectorIndexManager::Status::Error(
			"scoped manifest: cannot create storage snapshot: " +
			snapshot.error().message());
	}
	auto iteratorResult = db.newSafeIterator(snapshot.value());
	if (!iteratorResult) {
		return VectorIndexManager::Status::Error(
			"scoped manifest: cannot create snapshot iterator: " +
			iteratorResult.error().message());
	}
	auto iterator = std::move(iteratorResult.value());
	std::map<std::string, std::vector<uint8_t>> records;
	iterator.Seek(std::string(prefix));
	while (iterator.Valid() && iterator.key().starts_with(prefix)) {
		records.emplace(
			iterator.key(),
			std::vector<uint8_t>(iterator.value().begin(), iterator.value().end()));
		iterator.Next();
	}
	if (!iterator.statusMessage().empty()) {
		return VectorIndexManager::Status::Error(
			"scoped manifest: storage scan failed: " +
			iterator.statusMessage());
	}
	for (const auto& [key, value] : mutations) {
		if (value) records.insert_or_assign(key, *value);
		else records.erase(key);
	}
	entryCount = static_cast<uint64_t>(records.size());
	contentSha256 = computeScopedManifestDigest(records);
	return VectorIndexManager::Status::OK();
}

bool decodeScopedVectorKey(std::string_view key, std::string_view expectedPrefix,
						   std::string& pk) {
	if (!key.starts_with(expectedPrefix) || key.size() - expectedPrefix.size() < 4) return false;
	std::size_t offset = expectedPrefix.size();
	const auto length =
		(static_cast<std::uint32_t>(static_cast<unsigned char>(key[offset])) << 24) |
		(static_cast<std::uint32_t>(static_cast<unsigned char>(key[offset + 1])) << 16) |
		(static_cast<std::uint32_t>(static_cast<unsigned char>(key[offset + 2])) << 8) |
		static_cast<std::uint32_t>(static_cast<unsigned char>(key[offset + 3]));
	offset += 4;
	if (length == 0 || key.size() - offset != length) return false;
	pk.assign(key.data() + offset, length);
	return validNamespaceComponent(pk);
}

VectorIndexManager::Status decodeEntityOwnership(
	const BaseEntity& entity, std::string_view expectedPk,
	std::optional<VectorOwnership>& ownership) {
	ownership.reset();
	if (!entity.hasField("vector_ownership")) return VectorIndexManager::Status::OK();

	const auto encoded = entity.getFieldAsString("vector_ownership");
	if (!encoded) {
		return VectorIndexManager::Status::Error(
			"vector ownership guard: ownership metadata is not a string");
	}
	const auto decoded = index::detail::decodeVectorOwnership(*encoded);
	if (!decoded) {
		return VectorIndexManager::Status::Error(
			"vector ownership guard: malformed or unsupported ownership metadata");
	}
	if (decoded.value->logical_pk != expectedPk) {
		return VectorIndexManager::Status::Error(
			"vector ownership guard: logical primary key does not match entity key");
	}
	ownership = *decoded.value;
	return VectorIndexManager::Status::OK();
}

VectorIndexManager::Status compareEntityOwnership(
	bool existingRecord,
	const std::optional<VectorOwnership>& existing,
	const std::optional<VectorOwnership>& incoming) {
	if (!existingRecord || (!existing && !incoming)) {
		return VectorIndexManager::Status::OK();
	}
	if (!existing || !incoming) {
		return VectorIndexManager::Status::Error(
			"vector ownership guard: cannot adopt an unowned record or remove existing ownership");
	}
	if (*existing != *incoming) {
		return VectorIndexManager::Status::Error(
			"vector ownership guard: primary key is already owned by a different identity");
	}
	return VectorIndexManager::Status::OK();
}

VectorIndexManager::Status serializeSq8(
	const BaseEntity& entity, std::string_view field, const std::vector<float>& vector,
	std::vector<uint8_t>& serialized) {
	std::uint32_t maximumBits = 0;
	for (float value : vector) {
		maximumBits = std::max(maximumBits, std::bit_cast<std::uint32_t>(value) & 0x7fffffffu);
	}

	float scale = 1.0f;
	if (maximumBits != 0) {
		// Subnormal scales can become zero under flush-to-zero/fast-math.
		constexpr auto minimumMaximum = std::bit_cast<std::uint32_t>(
			std::numeric_limits<float>::min() * 127.0f);
		if (maximumBits < minimumMaximum) {
			return VectorIndexManager::Status::Error(
				"SQ8 quantization: vector magnitude requires a subnormal scale");
		}
		scale = std::bit_cast<float>(maximumBits) / 127.0f;
		auto scaleBits = std::bit_cast<std::uint32_t>(scale);
		if ((scaleBits & 0x7f800000u) == 0) {
			return VectorIndexManager::Status::Error(
				"SQ8 quantization: scale is zero or subnormal");
		}
		// The rounded float scale must not overflow when a code is decoded.
		if (static_cast<double>(scale) * 127.0 > std::numeric_limits<float>::max()) {
			scale = std::bit_cast<float>(scaleBits - 1);
		}
	}

	std::vector<uint8_t> codes(vector.size());
	for (size_t i = 0; i < vector.size(); ++i) {
		const double ratio = static_cast<double>(vector[i]) / static_cast<double>(scale);
		const int q = static_cast<int>(std::round(std::clamp(ratio, -127.0, 127.0)));
		codes[i] = static_cast<uint8_t>(static_cast<int8_t>(q));
	}
	auto fields = entity.getAllFields();
	fields.erase(std::string(field));
	fields["embedding_q"] = std::move(codes);
	fields["embedding_scale"] = static_cast<double>(scale);
	serialized = BaseEntity::fromFields(entity.getPrimaryKey(), fields).serialize();
	return VectorIndexManager::Status::OK();
}

#if !defined(THEMIS_HNSW_ENABLED) && defined(THEMIS_ROCKSDB_AVAILABLE)
using VectorStatus = VectorIndexManager::Status;

bool isFiniteSnapshotValue(float value) {
	static_assert(sizeof(float) == sizeof(std::uint32_t) && std::numeric_limits<float>::is_iec559);
	// Release builds use fast-math, under which std::isfinite may be optimized away.
	return (std::bit_cast<std::uint32_t>(value) & 0x7f800000u) != 0x7f800000u;
}

VectorStatus validatePlaintextVectorPersistence(RocksDBWrapper& db) {
	auto* raw = db.getRawDB();
	if (!raw) return VectorStatus::Error("vector persistence: database is not open");
	for (const auto* key : {"config:vector", "config:hnsw"}) {
		std::string value;
		const auto status = raw->Get(rocksdb::ReadOptions{}, key, &value);
		if (status.IsNotFound()) continue;
		if (!status.ok()) return VectorStatus::Error("vector persistence: cannot read encryption configuration: " + status.ToString());
		try {
			const auto config = nlohmann::json::parse(value);
			if (!config.is_object()) return VectorStatus::Error("vector persistence: invalid encryption configuration");
			const auto it = config.find("encryption_enabled");
			if (it != config.end() && (!it->is_boolean() || it->get<bool>())) {
				return VectorStatus::Error("vector persistence: plaintext fallback does not support enabled or invalid encryption");
			}
		} catch (const nlohmann::json::exception& e) {
			return VectorStatus::Error(std::string("vector persistence: invalid encryption configuration: ") + e.what());
		}
	}
	return VectorStatus::OK();
}

std::string vectorSnapshotDigest(const std::string& payload) {
	std::array<unsigned char, SHA256_DIGEST_LENGTH> digest{};
	if (!SHA256(reinterpret_cast<const unsigned char*>(payload.data()), payload.size(), digest.data())) {
		throw std::runtime_error("cannot calculate vector snapshot checksum");
	}
	constexpr char hex[] = "0123456789abcdef";
	std::string result;
	result.reserve(digest.size() * 2);
	for (const auto byte : digest) {
		result.push_back(hex[byte >> 4]);
		result.push_back(hex[byte & 0x0f]);
	}
	return result;
}

VectorStatus writeVectorSnapshot(const std::filesystem::path& directory, const std::string& payload) {
	namespace fs = std::filesystem;
	static std::atomic<uint64_t> counter{0};
	fs::create_directories(directory);
	fs::path temporary_dir;
	for (int attempt = 0; attempt < 64; ++attempt) {
		const auto id = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
		                "-" + std::to_string(counter.fetch_add(1, std::memory_order_relaxed));
		temporary_dir = directory / (".vector-snapshot-" + id);
		if (fs::create_directory(temporary_dir)) break;
		temporary_dir.clear();
	}
	if (temporary_dir.empty()) return VectorStatus::Error("saveIndex: cannot create temporary snapshot directory");
	const auto temporary = temporary_dir / "snapshot";
	struct Cleanup {
		fs::path file;
		fs::path dir;
		~Cleanup() {
			std::error_code ec;
			fs::remove(file, ec);
			fs::remove(dir, ec);
		}
	} cleanup{temporary, temporary_dir};
	{
		std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
		if (!out) return VectorStatus::Error("saveIndex: cannot open temporary snapshot");
		out << vectorSnapshotDigest(payload) << '\n' << payload;
		out.close();
		if (!out) return VectorStatus::Error("saveIndex: cannot write temporary snapshot");
	}
	const auto target = directory / "fallback-index.json";
#ifdef _WIN32
	if (!MoveFileExW(temporary.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
		return VectorStatus::Error("saveIndex: cannot replace snapshot: " +
		                           std::error_code(static_cast<int>(GetLastError()), std::system_category()).message());
	}
#else
	fs::rename(temporary, target);
#endif
	return VectorStatus::OK();
}
#endif

// A-2.2: Iterator Invalidation Prevention
// Use index-based access with explicit bounds checks to avoid iterator invalidation
size_t assignVectorLabelId(std::unordered_map<std::string, size_t>& pkToId,
                           std::vector<std::string>& idToPk,
                           const std::string& pk) {
	auto it = pkToId.find(pk);
	if (it == pkToId.end()) {
		const size_t id = idToPk.size();
		pkToId.emplace(pk, id);
		idToPk.push_back(pk);
		return id;
	}

	const size_t id = it->second;
	// Defensive bounds check before accessing vector by index (A-2.2)
	if (idToPk.size() > id) {
		idToPk[id] = pk;
	}
	return id;
}

VectorIndexManager::Status inspectSnapshotPath(const std::string& directory,
                                               std::initializer_list<const char*> names,
                                               std::string_view backend, bool& found) {
	namespace fs = std::filesystem;
	found = false;
	if (directory.empty()) return VectorIndexManager::Status::OK();
	std::error_code ec;
	const auto dir = fs::status(fs::path(directory), ec);
	if (ec == std::errc::no_such_file_or_directory) return VectorIndexManager::Status::OK();
	if (ec) return VectorIndexManager::Status::Error(std::string(backend) + " snapshot path is unreadable: " + ec.message());
	if (!fs::exists(dir)) return VectorIndexManager::Status::OK();
	if (!fs::is_directory(dir)) return VectorIndexManager::Status::Error(std::string(backend) + " snapshot path is not a directory");
	for (const char* name : names) {
		const auto file = fs::symlink_status(fs::path(directory) / name, ec);
		if (ec == std::errc::no_such_file_or_directory) {
			ec.clear();
			continue;
		}
		if (ec) return VectorIndexManager::Status::Error(std::string(backend) + " snapshot path is unreadable: " + ec.message());
		if (fs::exists(file) || fs::is_symlink(file)) {
			found = true;
			break;
		}
	}
	return VectorIndexManager::Status::OK();
}

VectorIndexManager::Status requireEmptyIndexStorage(RocksDBWrapper& db, std::string_view objectName,
                                                    std::string_view backend) {
	auto result = db.newSafeIterator();
	if (!result) return VectorIndexManager::Status::Error("init: cannot verify " + std::string(backend) + " storage");
	auto it = std::move(result.value());
	const auto prefix = KeySchema::makeVectorKey(objectName, "");
	it.Seek(prefix);
	if (const auto error = it.statusMessage(); !error.empty()) {
		return VectorIndexManager::Status::Error("init: cannot verify " + std::string(backend) + " storage: " + error);
	}
	if (it.Valid() && it.key().starts_with(prefix)) {
		return VectorIndexManager::Status::Error("init: " + std::string(backend) + " storage is not empty and no verified restore is available");
	}
	return VectorIndexManager::Status::OK();
}

#ifdef THEMIS_HNSW_ENABLED
VectorIndexManager::Status inspectHnswSnapshotPath(const std::string& directory, bool& found) {
	return inspectSnapshotPath(directory, {"meta.txt", "labels.txt", "index.bin", "index.bin.encrypted",
	                                      "index.bin.tmp", "fallback-index.json"}, "HNSW", found);
}
#endif

} // namespace

VectorIndexManager::VectorIndexManager(RocksDBWrapper& db) : db_(db) {}

VectorIndexManager::Status VectorIndexManager::checkHnswReadable_() const {
	if (cache_inconsistent_) {
		return Status::Error("vector cache is inconsistent; search and snapshot are unavailable");
	}
	if (ann_inconsistent_) {
		return Status::Error("ANN state is inconsistent; search and snapshot are unavailable");
	}
	if (hnsw_inconsistent_) {
		return Status::Error("HNSW state is inconsistent; search and snapshot are unavailable");
	}
	if (useHnsw_) {
		if (auto pending = flushEncBatch(); !pending.ok) {
			return Status::Error("HNSW read: " + pending.message);
		}
	}
	return Status::OK();
}

void VectorIndexManager::publishHnswAdd_(const std::string& pk, const std::vector<float>& vector) {
#ifdef THEMIS_HNSW_ENABLED
	if (!useHnsw_) return;
	auto* index = static_cast<hnswlib::HierarchicalNSW<float>*>(hnswIndex_);
	if (!index) throw std::runtime_error("HNSW index is not available");
	const bool newLabel = pkToId_.find(pk) == pkToId_.end();
	if (newLabel && index->getCurrentElementCount() >= index->getMaxElements()) {
		const auto maximum = index->getMaxElements();
		const auto limit = static_cast<size_t>(std::numeric_limits<hnswlib::tableint>::max());
		if (maximum >= limit) {
			throw std::runtime_error("HNSW capacity cannot be increased");
		}
		index->resizeIndex(maximum > limit / 2 ? limit : std::max<size_t>(1, maximum * 2));
	}
	const auto id = assignVectorLabelId(pkToId_, idToPk_, pk);
	if (metric_ == Metric::COSINE) {
		auto normalized = vector;
		normalizeL2(normalized);
		index->addPoint(normalized.data(), id);
	} else {
		index->addPoint(vector.data(), id);
	}
#else
	(void)pk;
	(void)vector;
#endif
}

void VectorIndexManager::publishHnswRemove_(const std::string& pk) {
#ifdef THEMIS_HNSW_ENABLED
	if (!useHnsw_) return;
	auto it = pkToId_.find(pk);
	if (it == pkToId_.end()) return;
	auto* index = static_cast<hnswlib::HierarchicalNSW<float>*>(hnswIndex_);
	if (!index) throw std::runtime_error("HNSW index is not available");
	index->markDelete(it->second);
	if (it->second >= idToPk_.size()) throw std::runtime_error("HNSW label mapping is invalid");
	idToPk_[it->second].clear();
	pkToId_.erase(it);
#else
	(void)pk;
#endif
}

VectorIndexManager::Status VectorIndexManager::validateAnnRemoval_(std::string_view pk) const {
	if (advanced_index_) {
		return Status::Error(
			"ANN deletion is not supported by manager-managed FAISS");
	}
	if (!ann_backend_) return Status::OK();
	if (!dynamic_cast<index::ScaNN*>(ann_backend_.get())) {
		return Status::Error("ANN deletion is supported only for ScaNN");
	}
	if (pkToId_.find(std::string(pk)) != pkToId_.end()) return Status::OK();
	auto stored = db_.get(makeObjectKey(pk));
	if (!stored) return Status::Error("ANN deletion: storage read failed: " + stored.error().message());
	if (stored.value()) {
		return Status::Error("ANN deletion: stored vector has no verified label mapping");
	}
	return Status::OK();
}

void VectorIndexManager::publishAnnRemove_(const std::string& pk) {
	if (!ann_backend_) return;
	auto it = pkToId_.find(pk);
	if (it == pkToId_.end()) return;
	auto* scann = dynamic_cast<index::ScaNN*>(ann_backend_.get());
	if (!scann || it->second >= idToPk_.size() || idToPk_[it->second] != pk) {
		throw std::runtime_error("ANN deletion: label mapping is inconsistent");
	}
	if (!scann->remove(static_cast<int64_t>(it->second))) {
		throw std::runtime_error("ANN deletion: ScaNN state is inconsistent");
	}
	idToPk_[it->second].clear();
	pkToId_.erase(it);
}

VectorIndexManager::Status VectorIndexManager::rebuildAdvancedFaiss_() {
	if (!advanced_index_) return Status::Error("FAISS backend is not initialized");
	if (cache_.empty()) {
		advanced_index_dirty_ = false;
		return Status::OK();
	}

	AdvancedVectorIndex::Config config = advanced_index_->getConfig();
	auto candidate = std::make_unique<AdvancedVectorIndex>(
		static_cast<size_t>(dim_), config);
	if (!candidate->isInitialized()) {
		return Status::Error("FAISS rebuild failed: runtime backend is unavailable");
	}

	std::vector<float> flat;
	std::vector<int64_t> ids;
	ids.reserve(idToPk_.size());
	flat.reserve(idToPk_.size() * static_cast<size_t>(dim_));
	for (size_t id = 0; id < idToPk_.size(); ++id) {
		const auto& pk = idToPk_[id];
		const auto it = cache_.find(pk);
		if (pk.empty() || it == cache_.end() ||
		    it->second.size() != static_cast<size_t>(dim_)) {
			return Status::Error("FAISS rebuild failed: cache/label mapping is incomplete");
		}
		ids.push_back(static_cast<int64_t>(id));
		flat.insert(flat.end(), it->second.begin(), it->second.end());
	}

	const bool requires_training =
		config.index_type == AdvancedVectorIndex::Config::Type::IVF_FLAT ||
		config.index_type == AdvancedVectorIndex::Config::Type::IVF_PQ;
	if (requires_training &&
	    !candidate->train(flat.data(), ids.size())) {
		const auto error = candidate->getLastError();
		return Status::Error(
			"FAISS training failed" +
			(error.empty() ? std::string{} : ": " + error));
	}
	if (!candidate->addWithIds(flat.data(), ids.data(), ids.size())) {
		const auto error = candidate->getLastError();
		return Status::Error(
			"FAISS publication failed" +
			(error.empty() ? std::string{} : ": " + error));
	}
	advanced_index_ = std::move(candidate);
	advanced_index_dirty_ = false;
	return Status::OK();
}

VectorIndexManager::Status VectorIndexManager::publishAdvancedFaissAdd_(
	const std::string& pk, const std::vector<float>& vector) {
	if (!advanced_index_) return Status::OK();
	advanced_index_dirty_ = true;
	if (advanced_config_.index_type ==
	    AdvancedIndexConfig::Type::HNSW_FLAT) {
		const auto id = static_cast<int64_t>(
			assignVectorLabelId(pkToId_, idToPk_, pk));
		if (!advanced_index_->addWithIds(
				vector.data(), &id, 1)) {
			const auto error = advanced_index_->getLastError();
			return Status::Error(
				"FAISS HNSW publication failed" +
				(error.empty() ? std::string{} : ": " + error));
		}
		advanced_index_dirty_ = false;
		return Status::OK();
	}
	(void)assignVectorLabelId(pkToId_, idToPk_, pk);
	const auto threshold = advanced_config_.nlist > 0
		? advanced_config_.nlist * 40
		: 1;
	if (cache_.size() < threshold) {
		return Status::OK(); // Explicitly pending; search fails closed below.
	}
	return rebuildAdvancedFaiss_();
}

const std::string& VectorIndexManager::hnswLabelPk_(size_t id) const {
	if (id >= idToPk_.size()) throw std::runtime_error("HNSW label is not mapped");
	const auto& pk = idToPk_[id];
	auto it = pkToId_.find(pk);
	if (it == pkToId_.end() || it->second != id) {
		throw std::runtime_error("HNSW label mapping is inconsistent");
	}
	return pk;
}

VectorIndexManager::~VectorIndexManager() noexcept {
	{
		std::lock_guard<std::mutex> lifetimeLock(
			publication_lifetime_->mutex);
		publication_lifetime_->alive = false;
	}
	const auto reportFailure = [](const char* message) noexcept {
		// Logger may be uninitialized, disabled or throw; stderr is best-effort
		// evidence that an uncommitted in-memory batch cannot survive destruction.
		std::fprintf(stderr, "VectorIndexManager destructor: shutdown failed; pending writes, if any, are lost: %s\n", message);
		try {
			THEMIS_ERROR("VectorIndexManager destructor: shutdown failed; pending writes, if any, are lost: {}", message);
		} catch (...) {}
	};
	try {
		const auto status = shutdown();
		if (!status.ok) reportFailure(status.message.c_str());
	} catch (const std::exception& e) {
		reportFailure(e.what());
	} catch (...) {
		reportFailure("unknown exception");
	}
	releaseHnswResources_();
}

/**
 * @brief Phase 1: Set audit logger for tracking vector operations
 * @param[in] logger Input parameter.
 * @param[in] user_context Input parameter.
 * @details Calls: std::move().
 */
void VectorIndexManager::setAuditLogger(std::shared_ptr<utils::AuditLogger> logger, std::string user_context) {
	audit_logger_ = std::move(logger);
	user_context_ = std::move(user_context);
}

/**
 * @brief Set User Context.
 * @param[in] user_id Identifier of the user.
 * @details Calls: std::move().
 */
void VectorIndexManager::setUserContext(std::string user_id) {
	user_context_ = std::move(user_id);
}

/**
 * @brief Phase 4: Set expression evaluator for advanced filtering
 * @param[in] evaluator Input parameter.
 * @details Calls: std::move().
 */
void VectorIndexManager::setExpressionEvaluator(std::shared_ptr<IExpressionEvaluator> evaluator) {
	expression_evaluator_ = std::move(evaluator);
}

std::shared_ptr<IExpressionEvaluator> VectorIndexManager::getExpressionEvaluator() const {
	return expression_evaluator_;
}

/**
 * @brief Advanced Vector Index Integration (v1.
 * @param[in] config Input parameter.
 * @return Return value.
 * @details 5.0+) Calls: empty(), Status::Error(), THEMIS_INFO(), THEMIS_WARN(), Status::OK().
 */
VectorIndexManager::Status VectorIndexManager::setAdvancedIndexConfig(const AdvancedIndexConfig& config) {
	if (config.enabled && !objectName_.empty()) {
		return Status::Error("Cannot enable advanced index after init() has been called. Call setAdvancedIndexConfig() before init()");
	}
	if (config.enabled && config.index_type == AdvancedIndexConfig::Type::SCANN &&
	    (config.scann_num_leaves == 0 || config.scann_leaves_to_search == 0 ||
	     config.pq_m == 0 || config.pq_nbits == 0 || config.pq_nbits > 8)) {
		return Status::Error("ScaNN requires positive leaf counts and PQ subspaces, and PQ bits in [1, 8]");
	}
	if (config.enabled &&
	    config.index_type != AdvancedIndexConfig::Type::SCANN &&
	    config.index_type != AdvancedIndexConfig::Type::DISKANN) {
		if (config.index_type == AdvancedIndexConfig::Type::IVF_HNSW_PQ) {
			return Status::Error(
				"FAISS IVF_HNSW_PQ is not available through VectorIndexManager");
		}
		if (config.nlist == 0 || config.nprobe == 0 ||
		    config.nprobe > config.nlist) {
			return Status::Error("FAISS requires positive nlist and nprobe, with nprobe <= nlist");
		}
		if (config.nlist > std::numeric_limits<size_t>::max() / 40) {
			return Status::Error("FAISS nlist exceeds the bounded training requirement");
		}
		if ((config.index_type == AdvancedIndexConfig::Type::IVF_FLAT ||
		     config.index_type == AdvancedIndexConfig::Type::IVF_PQ) &&
		    config.train_size < config.nlist * 40) {
			return Status::Error("FAISS train_size must be at least 40 * nlist");
		}
		if ((config.index_type == AdvancedIndexConfig::Type::IVF_PQ ||
		     config.index_type == AdvancedIndexConfig::Type::IVF_HNSW_PQ) &&
		    (config.pq_m == 0 || config.pq_nbits == 0 || config.pq_nbits > 8)) {
			return Status::Error("FAISS PQ requires positive pq_m and pq_nbits in [1, 8]");
		}
		if (config.use_gpu) {
			return Status::Error(
				"VectorIndexManager FAISS integration is CPU-backed; GPU requests are managed by the primary Vulkan path");
		}
#ifndef THEMIS_HAS_FAISS
		advanced_config_ = config;
		advanced_configuration_error_ =
			"FAISS requested but this build was compiled without THEMIS_HAS_FAISS";
		return Status::Error(advanced_configuration_error_);
#endif
	}
	if (config.enabled &&
	    config.index_type == AdvancedIndexConfig::Type::DISKANN) {
		if (config.diskann_index_path.empty()) {
			return Status::Error("DiskANN requires a non-empty diskann_index_path");
		}
#ifndef THEMIS_ENABLE_DISKANN
		advanced_config_ = config;
		advanced_configuration_error_ =
			"DiskANN requested but this build was compiled without THEMIS_ENABLE_DISKANN";
		return Status::Error(advanced_configuration_error_);
#endif
	}

	advanced_config_ = config;
	advanced_configuration_error_.clear();
	if (config.enabled) {
		THEMIS_INFO("Advanced vector indexing enabled: type={}, nlist={}, nprobe={}, use_pq={}, gpu={}",
		           static_cast<int>(config.index_type), config.nlist, config.nprobe, 
		           config.use_pq, config.use_gpu);
		
	}
	
	return Status::OK();
}

// Helper: Log audit event if audit logger is configured
void VectorIndexManager::logAuditEvent_(const std::string& event_type, const std::string& resource,
                                        const std::string& operation, size_t count) const {
	if (!audit_logger_) {
	  return;
	}
	
	try {
		nlohmann::json details = {
			{"operation", operation},
			{"resource", resource}
		};
		
		if (count > 0) {
			details["count"] = count;
		}
		
		// Map event_type string to SecurityEventType enum
		utils::SecurityEventType event;
		if (event_type == "EMBEDDING_QUERY") {
			event = utils::SecurityEventType::EMBEDDING_QUERY;
		} else if (event_type == "EMBEDDING_EXPORT") {
			event = utils::SecurityEventType::EMBEDDING_EXPORT;
		} else {
			event = utils::SecurityEventType::CUSTOM_EVENT;
			details["custom_event_type"] = event_type;
		}
		
		audit_logger_->logSecurityEvent(event, user_context_, resource, details);
	} catch (const std::exception& e) {
		// Don't fail vector operations if audit logging fails
		THEMIS_WARN("Failed to log audit event: {}", e.what());
	}
}

/**
 * @brief Phase 4: Load HNSW optimization configuration from YAML
 * @details Calls: themis::config::ConfigPathResolver::mapLegacyToNew(), std::filesystem::exists(), THEMIS_DEBUG(), YAML::LoadFile(), THEMIS_WARN(), reset(), THEMIS_INFO(), what().
 */
void VectorIndexManager::loadHnswOptimizationConfig_() {
	try {
		// Try to load configuration from scaling_optimizations.yaml (new path first, then legacy)
		std::string config_path = themis::config::ConfigPathResolver::mapLegacyToNew("./config/scaling_optimizations.yaml");
		if (!std::filesystem::exists(config_path)) {
			config_path = "./config/scaling_optimizations.yaml";
		}
		if (!std::filesystem::exists(config_path)) {
			THEMIS_DEBUG("HNSW optimization config not found at {}, using defaults", config_path);
			return;
		}
		
		YAML::Node config = YAML::LoadFile(config_path);
		if (!config["hnsw_optimization"]) {
			THEMIS_DEBUG("No hnsw_optimization section in config");
			return;
		}
		
		HnswOptimizationConfig opt_config;
		auto hnsw_opt = config["hnsw_optimization"];
		
		opt_config.enabled = hnsw_opt["enabled"].as<bool>(false);
		
		if (hnsw_opt["layer_pruning"]) {
			auto lp = hnsw_opt["layer_pruning"];
			opt_config.layer_pruning.enabled = lp["enabled"].as<bool>(false);
			opt_config.layer_pruning.threshold_multiplier = lp["threshold_multiplier"].as<double>(5.0);
			opt_config.layer_pruning.min_samples = lp["min_samples"].as<size_t>(5);
		}
		
		if (hnsw_opt["adaptive_layer_selection"]) {
			auto als = hnsw_opt["adaptive_layer_selection"];
			opt_config.adaptive_layer_selection.enabled = als["enabled"].as<bool>(false);
			opt_config.adaptive_layer_selection.stats_window_size = als["stats_window_size"].as<size_t>(1000);
			opt_config.adaptive_layer_selection.min_samples = als["min_samples"].as<size_t>(10);
		}
		
		if (hnsw_opt["batch_insert"]) {
			auto bi = hnsw_opt["batch_insert"];
			opt_config.batch_insert.enabled = bi["enabled"].as<bool>(false);
			opt_config.batch_insert.batch_size = bi["batch_size"].as<size_t>(100);
		}
		
		// Create optimizer if configuration is enabled
		if (opt_config.enabled) {
			try {
				hnsw_optimizer_ = std::make_unique<HnswLayerOptimizer>(opt_config);
				if (!hnsw_optimizer_) {
					THEMIS_WARN("Failed to create HNSW optimizer for index '{}'", objectName_);
					hnsw_optimizer_.reset();
				} else {
					THEMIS_INFO("HNSW optimization enabled for index '{}'", objectName_);
				}
			} catch (const std::exception& opt_error) {
				THEMIS_WARN("Failed to create HNSW optimizer for index '{}': {}", objectName_, opt_error.what());
				hnsw_optimizer_.reset();
			}
		} else {
			THEMIS_DEBUG("HNSW optimization disabled in configuration");
		}
		
	} catch (const std::exception& e) {
		THEMIS_WARN("Failed to load HNSW optimization config: {}", e.what());
	}
}

/**
 * @brief Shutdown.
 * @return Return value.
 * @details Calls: stateLock(), flushEncBatch(), empty(), fs::create_directories(), save(), THEMIS_INFO(), THEMIS_WARN(), what().
 */
VectorIndexManager::Status VectorIndexManager::shutdown() {
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	// Flush pending encrypted batch writes before shutdown
	if (const auto status = flushEncBatch(); !status.ok) {
		return Status::Error("shutdown: " + status.message);
	}
	
	if (autoSave_ && !savePath_.empty() && !objectName_.empty() &&
	    (scoped_namespace_ || useHnsw_)) {
		THEMIS_INFO("VectorIndexManager::shutdown - Auto-saving index for '{}' to '{}'", objectName_, savePath_);
		auto status = saveIndex(savePath_);
		if (!status.ok) {
			THEMIS_WARN("VectorIndexManager::shutdown - Failed to save index: {}", status.message);
			return status;
		}
		THEMIS_INFO("VectorIndexManager::shutdown - Index saved successfully");
	}
	// Persist ScaNN / DiskANN backend if a save path is configured
	Status annSaveStatus = Status::OK();
	if (cache_inconsistent_) {
		annSaveStatus = Status::Error("shutdown: vector cache is inconsistent; snapshot not saved");
	} else if (ann_inconsistent_) {
		annSaveStatus = Status::Error("shutdown: ANN state is inconsistent; snapshot not saved");
	} else if (ann_backend_ && !savePath_.empty()) {
		try {
			namespace fs = std::filesystem;
			fs::create_directories(savePath_);
			std::string ann_path = savePath_ + "/ann_backend.bin";
			if (ann_backend_->save(ann_path)) {
				THEMIS_INFO("ANN backend saved to '{}'", ann_path);
			} else {
				THEMIS_WARN("ANN backend save returned false for '{}'", ann_path);
				annSaveStatus = Status::Error("shutdown: ANN backend save failed: " + ann_path);
			}
		} catch (const std::exception& ex) {
			THEMIS_WARN("Exception while saving ANN backend: {}", ex.what());
			annSaveStatus = Status::Error("shutdown: ANN backend save failed: " + std::string(ex.what()));
		}
	}
	// Release the HNSW index to avoid memory leaks (Phase 5: RAII safety fix)
	releaseHnswResources_();
	return annSaveStatus;
}

// Phase 5: Safe HNSW resource cleanup (RAII safety fix)
void VectorIndexManager::releaseHnswResources_() noexcept {
#ifdef THEMIS_HNSW_ENABLED
	if (hnswIndex_) {
		try {
			delete static_cast<hnswlib::HierarchicalNSW<float>*>(hnswIndex_);
		} catch (const std::exception& e) {
			THEMIS_ERROR("Exception deleting HNSW index (ignored): {}", e.what());
		}
		hnswIndex_ = nullptr;
		useHnsw_ = false;
	}
	if (hnswSpace_) {
		try {
			delete static_cast<hnswlib::SpaceInterface<float>*>(hnswSpace_);
		} catch (const std::exception& e) {
			THEMIS_ERROR("Exception deleting HNSW space (ignored): {}", e.what());
		}
		hnswSpace_ = nullptr;
	}
#endif
}



/**
 * @brief Set Auto Save Path.
 * @param[in] savePath Input parameter.
 * @param[in] autoSave Input parameter.
 * @details Calls: empty(), fs::exists(), fs::path(), THEMIS_INFO(), loadIndex(), getVectorCount(), THEMIS_WARN().
 */
void VectorIndexManager::setAutoSavePath(const std::string& savePath, bool autoSave) {
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (scoped_namespace_ && !savePath.empty()) {
		std::error_code ec;
		const auto status = std::filesystem::symlink_status(savePath, ec);
		if (!ec || std::filesystem::exists(status)) {
			throw std::runtime_error(
				"setAutoSavePath: scoped snapshot target already exists");
		}
		if (ec != std::errc::no_such_file_or_directory) {
			throw std::runtime_error(
				"setAutoSavePath: cannot inspect scoped snapshot target: " +
				ec.message());
		}
		if (!scoped_generation_contract_.isBound()) {
			throw std::runtime_error(
				"setAutoSavePath: scoped snapshots require a complete generation contract");
		}
	}
#ifdef THEMIS_HNSW_ENABLED
	if (!scoped_namespace_ && !savePath.empty() &&
	    (useHnsw_ || (objectName_.empty() && !advanced_config_.enabled))) {
		bool found = false;
		const auto status = inspectHnswSnapshotPath(savePath, found);
		if (!status.ok) throw std::runtime_error("setAutoSavePath: " + status.message);
		if (found) throw std::runtime_error("setAutoSavePath: HNSW restore requires a verified database generation and index contract");
	}
#endif
	savePath_ = savePath;
	autoSave_ = autoSave;
	
	// Versuche existierenden Index zu laden, wenn Pfad gesetzt wird
	if (!savePath_.empty() && !objectName_.empty()) {
		namespace fs = std::filesystem;
		if (fs::exists(fs::path(savePath_) / "meta.txt")) {
			THEMIS_INFO("VectorIndexManager::setAutoSavePath - Found existing index at '{}', loading...", savePath_);
			auto loadStatus = loadIndex(savePath_);
			if (loadStatus.ok) {
				THEMIS_INFO("VectorIndexManager::setAutoSavePath - Index loaded successfully ({} vectors)", getVectorCount());
			} else {
				THEMIS_WARN("VectorIndexManager::setAutoSavePath - Failed to load index: {}", loadStatus.message);
			}
		}
	}
}

// Phase 1: Vector encryption configuration
namespace {
VectorIndexManager::Status readVectorConfig(RocksDBWrapper& db, nlohmann::json& config) {
	using Status = VectorIndexManager::Status;
	config = nlohmann::json::object();
	auto result = db.newSafeIterator();
	if (!result) return Status::Error("config:vector read failed");
	auto it = std::move(result.value());
	it.Seek("config:vector");
	const auto error = it.statusMessage();
	if (!error.empty()) return Status::Error("config:vector read failed: " + error);
	if (!it.Valid() || it.key() != "config:vector") return Status::OK();
	try {
		config = nlohmann::json::parse(it.value());
		if (!config.is_object()) return Status::Error("config:vector must be an object");
		auto setting = config.find("encryption_enabled");
		if (setting != config.end() && !setting->is_boolean())
			return Status::Error("config:vector encryption_enabled must be boolean");
		auto quantization = config.find("quantization");
		if (quantization != config.end() && !quantization->is_string())
			return Status::Error("config:vector quantization must be string");
		auto threshold = config.find("auto_threshold");
		if (threshold != config.end() && !threshold->is_number_integer())
			return Status::Error("config:vector auto_threshold must be integer");
		auto whitelist_prefilter = config.find("whitelist_prefilter_enabled");
		if (whitelist_prefilter != config.end() &&
			!whitelist_prefilter->is_boolean())
			return Status::Error(
				"config:vector whitelist_prefilter_enabled must be boolean");
		for (const auto* field : {
				"whitelist_initial_factor", "whitelist_min_candidates",
				"whitelist_max_attempts", "max_filter_scan_size"}) {
			const auto it = config.find(field);
			if (it != config.end() && !it->is_number_integer())
				return Status::Error(
					std::string("config:vector ") + field + " must be integer");
		}
		auto growth = config.find("whitelist_growth_factor");
		if (growth != config.end() && !growth->is_number())
			return Status::Error(
				"config:vector whitelist_growth_factor must be number");
		return Status::OK();
	} catch (const std::exception& ex) {
		return Status::Error("config:vector parse failed: " + std::string(ex.what()));
	}
}
}

VectorIndexManager::Status VectorIndexManager::readVectorEncryptionSetting(bool& enabled) const {
	nlohmann::json config;
	auto status = readVectorConfig(db_, config);
	if (!status.ok) return status;
	enabled = config.value("encryption_enabled", false);
	return Status::OK();
}

bool VectorIndexManager::isVectorEncryptionEnabled() const {
	bool enabled = false;
	if (auto status = readVectorEncryptionSetting(enabled); !status.ok)
		throw std::runtime_error("isVectorEncryptionEnabled: " + status.message);
	return enabled;
}

void VectorIndexManager::setVectorEncryptionEnabled(bool enabled) {
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (scoped_namespace_) {
		throw std::runtime_error("setVectorEncryptionEnabled: global encryption settings cannot be changed by a scoped manager");
	}
	nlohmann::json config;
	if (auto status = readVectorConfig(db_, config); !status.ok)
		throw std::runtime_error("setVectorEncryptionEnabled: " + status.message);
	config["encryption_enabled"] = enabled;
	const std::string json_str = config.dump();
	const std::vector<uint8_t> data(json_str.begin(), json_str.end());
	if (!db_.put("config:vector", data))
		throw std::runtime_error("setVectorEncryptionEnabled: config:vector write failed");
	THEMIS_INFO("VectorIndexManager: Vector encryption {}", enabled ? "ENABLED" : "DISABLED");
}

// Phase 2: HNSW index encryption configuration
bool VectorIndexManager::isHnswEncryptionEnabled() const {
	auto read = db_.get("config:hnsw");
	if (!read) {
		throw std::runtime_error(
			"isHnswEncryptionEnabled: " + read.error().message());
	}
	if (!read.value()) {
		return false;
	}
	const std::string value(
		read.value()->begin(), read.value()->end());
	const auto config = nlohmann::json::parse(value);
	return config.value("encryption_enabled", false);
}

void VectorIndexManager::setHnswEncryptionEnabled([[maybe_unused]] bool enabled) {
	if (scoped_namespace_) {
		throw std::runtime_error("setHnswEncryptionEnabled: global HNSW settings cannot be changed by a scoped manager");
	}
	try {
		nlohmann::json j = nlohmann::json::object();
		auto read = db_.get("config:hnsw");
		if (!read) {
			throw std::runtime_error(read.error().message());
		}
		if (read.value()) {
			const std::string value(
				read.value()->begin(), read.value()->end());
			j = nlohmann::json::parse(value);
		}
		
		// Update encryption setting
		j["encryption_enabled"] = enabled;
		
		// Write back to database
		std::string json_str = j.dump();
		std::vector<uint8_t> data(json_str.begin(), json_str.end());
		if (!db_.put("config:hnsw", data)) {
			THEMIS_WARN("VectorIndexManager: Failed to persist HNSW encryption config");
		}
		
		THEMIS_INFO("VectorIndexManager: HNSW index encryption {}", enabled ? "ENABLED" : "DISABLED");
	} catch (const std::exception& ex) {
		THEMIS_ERROR("VectorIndexManager: Failed to set HNSW encryption config: {}", ex.what());
		throw;
	}
}

/**
 * @brief L2.
 * @param[in] a Input parameter.
 * @param[in] b Input parameter.
 * @return Return value.
 * @details Calls: size(), infinity(), simd::l2_distance_sq(), data().
 */
float VectorIndexManager::l2(const std::vector<float>& a, const std::vector<float>& b) {
	if (a.size() != b.size()) {
	  return std::numeric_limits<float>::infinity();
	}
	// Return squared L2 to match existing distance semantics (lower is better)
	return simd::l2_distance_sq(a.data(), b.data(),a.size());
}

/**
 * @brief Cosine One Minus.
 * @param[in] a Input parameter.
 * @param[in] b Input parameter.
 * @return Return value.
 * @details Calls: size(), defined(), unroll_count(), std::sqrt(), std::max().
 */
float VectorIndexManager::cosineOneMinus(const std::vector<float>& a, const std::vector<float>& b) {
	float dot = 0.0f, na = 0.0f, nb = 0.0f;
	size_t n = a.size();
	const size_t simd_width = 8;
	
	// SIMD-optimized loop
	for (size_t i = 0; i + simd_width <= n; i += simd_width) {
#if defined(__clang__)
#pragma clang loop unroll_count(8)
#elif defined(__GNUC__)
#pragma GCC unroll 8
#endif
		for (size_t j = 0; j < simd_width; ++j) {
			dot += a[i+j] * b[i+j];
			na += a[i+j] * a[i+j];
			nb += b[i+j] * b[i+j];
		}
	}
	
	// Remainder loop
	for (size_t i = (n / simd_width) * simd_width; i < n; ++i) {
		dot += a[i] * b[i];
		na += a[i] * a[i];
		nb += b[i] * b[i];
	}
	
	float denom = std::sqrt(std::max(na * nb, 1e-12f));
	float cosv = denom > 0 ? (dot / denom) : 0.0f;
	return 1.0f - cosv;
}

/**
 * @brief Compute the dot product of two vectors.
 * @param[in] a Input parameter.
 * @param[in] b Input parameter.
 * @return Dot product of the input vectors.
 * @details Calls: size().
 */
float VectorIndexManager::dotProduct(const std::vector<float>& a, const std::vector<float>& b) {
	float dot = 0.0f;
	size_t n = a.size();
	const size_t simd_width = 8;
	
	// SIMD-optimized loop
	for (size_t i = 0; i + simd_width <= n; i += simd_width) {
		for (size_t j = 0; j < simd_width; ++j) {
			dot += a[i+j] * b[i+j];
		}
	}
	
	// Remainder loop
	for (size_t i = (n / simd_width) * simd_width; i < n; ++i) {
		dot += a[i] * b[i];
	}
	
	// Return negative dot product so that "lower is better" ordering works
	// (higher dot product = more similar → negate for distance semantics)
	return -dot;
}

// Mean-centered cosine distance (1 - cosine) – improves matching for near-constant queries
// Note: Currently unused, kept for future implementation
#if 0
/**
 * @brief Cosine One Minus Mean Centered.
 * @param[in] a Input parameter.
 * @param[in] b Input parameter.
 * @return Return value.
 * @details Calls: size(), empty(), ac(), bc(), std::sqrt(), std::max().
 */
static float cosineOneMinusMeanCentered(const std::vector<float>& a, const std::vector<float>& b) {
	if (a.size() != b.size() || a.empty()) {
	  return 1.0f;
	}
	std::vector<float> ac(a), bc(b);
	float meanA = 0.0f, meanB = 0.0f;
	for (float x : ac) {
	  meanA += x;
	}
	meanA /= static_cast<float>(ac.size());
	for (float y : bc) {
	  meanB += y;
	}
	meanB /= static_cast<float>(bc.size());
	for (float& x : ac) {
	  x -= meanA;
	}
	for (float& y : bc) {
	  y -= meanB;
	}
	// Compute cosine directly
	float dot = 0.0f, na = 0.0f, nb = 0.0f;
	for (size_t i = 0; i < ac.size(); ++i) {
		dot += ac[i] * bc[i];
		na += ac[i] * ac[i];
		nb += bc[i] * bc[i];
	}
	float denom = std::sqrt(std::max(na * nb, 1e-12f));
	float cosv = denom > 0 ? (dot / denom) : 0.0f;
	return 1.0f - cosv;
}
#endif

/**
 * @brief Normalize L2.
 * @param[in,out] v Input/output parameter.
 * @details Calls: std::sqrt(), std::max().
 */
void VectorIndexManager::normalizeL2(std::vector<float>& v) {
	float n2 = 0.0f;
	for (float x : v) {
	  n2 += x * x;
	}
	float n = std::sqrt(std::max(n2, 1e-12f));
	if (n > 0.f) {
		for (float& x : v) {
		  x /= n;
		}
	}
}

float VectorIndexManager::distance(const std::vector<float>& a, const std::vector<float>& b, [[maybe_unused]] bool encryptVectors) const {
	if (metric_ == Metric::L2) {
	  return l2(a, b);
	}
	if (metric_ == Metric::DOT) {
	  return dotProduct(a, b);
	}
	return cosineOneMinus(a, b);
}

std::string VectorIndexManager::makeObjectKey(std::string_view pk) const {
	if (scoped_namespace_) {
		return makeScopedVectorKey(*scoped_namespace_, objectName_, pk);
	}
	return KeySchema::makeVectorKey(objectName_, pk);
}

VectorIndexManager::Status VectorIndexManager::validateScopedEntity_(
	const BaseEntity& entity, std::string_view pk,
	std::optional<std::vector<float>>& vector) const {
	vector.reset();
	if (!scoped_namespace_) return Status::OK();
	if (entity.getPrimaryKey() != pk) {
		return Status::Error("scoped vector namespace: entity primary key does not match physical key");
	}
	std::optional<VectorOwnership> ownership;
	if (auto status = decodeEntityOwnership(entity, pk, ownership); !status.ok) return status;
	if (!ownership ||
		ownership->tenant_id != scoped_namespace_->tenant_id ||
		ownership->collection != scoped_namespace_->collection ||
		ownership->logical_pk != pk) {
		return Status::Error("scoped vector namespace: missing or mismatched TVOWN v1 ownership");
	}
	if (entity.hasField("embedding_encrypted") ||
		entity.hasField("embedding_q") ||
		entity.hasField("embedding_scale") ||
		entity.hasField("compression_method") ||
		entity.hasField("embedding_csr") ||
		entity.hasField("embedding_varint") ||
		entity.hasField("embedding_dict") ||
		entity.hasField("embedding_dict_indices")) {
		return Status::Error(
			"scoped vector namespace: encoded vector representations are unsupported");
	}
	vector = entity.extractVector("embedding");
	if (!vector || vector->size() != static_cast<size_t>(dim_)) {
		return Status::Error("scoped vector namespace: missing or invalid embedding dimension");
	}
	for (const float value : *vector) {
		if (!isFiniteVectorValue(value)) {
			return Status::Error("scoped vector namespace: embedding contains a non-finite value");
		}
	}
	return Status::OK();
}

VectorIndexManager::Status VectorIndexManager::validateOwnershipWrite_(
	const BaseEntity& entity, std::string_view pk) const {
	std::optional<VectorOwnership> incoming;
	if (auto status = decodeEntityOwnership(entity, pk, incoming); !status.ok) {
		return status;
	}
	if (scoped_namespace_ &&
		(!incoming ||
		 incoming->tenant_id != scoped_namespace_->tenant_id ||
		 incoming->collection != scoped_namespace_->collection)) {
		return Status::Error("scoped vector namespace: write requires matching TVOWN v1 ownership");
	}

	std::optional<VectorOwnership> existing;
	bool existingRecord = false;
	const auto pending = pendingVectorOwnership_.find(std::string(pk));
	if (pending != pendingVectorOwnership_.end()) {
		existingRecord = true;
		if (pending->second) {
			const auto decoded = index::detail::decodeVectorOwnership(*pending->second);
			if (!decoded || decoded.value->logical_pk != pk) {
				return Status::Error(
					"vector ownership guard: pending ownership metadata is invalid");
			}
			existing = *decoded.value;
		}
	} else {
		const auto stored = db_.get(makeObjectKey(pk));
		if (!stored) {
			return Status::Error(
				"vector ownership guard: storage read failed: " +
				stored.error().message());
		}
		if (stored.value()) {
			existingRecord = true;
			try {
				const auto storedEntity = BaseEntity::deserialize(
					std::string(pk), *stored.value());
				if (auto status = decodeEntityOwnership(
						storedEntity, pk, existing);
					!status.ok) {
					return status;
				}
			} catch (const std::exception& ex) {
				return Status::Error(
					"vector ownership guard: stored entity cannot be decoded: " +
					std::string(ex.what()));
			} catch (...) {
				return Status::Error(
					"vector ownership guard: stored entity cannot be decoded");
			}
		}
	}
	return compareEntityOwnership(existingRecord, existing, incoming);
}

VectorIndexManager::Status VectorIndexManager::initScoped(
	const VectorNamespaceIdentity& identity, std::string_view objectName, int dim,
	Metric metric, int M, int efConstruction, int efSearch,
	const std::string& savePath) {
	VectorGenerationContract contract;
	contract.embedding_dim = static_cast<std::uint32_t>(std::max(dim, 0));
	contract.index_schema_version = "2.0";
	contract.ann_backend = scopedVectorAnnBackendName();
	return initScopedImpl(
		identity, objectName, dim, metric, M, efConstruction, efSearch,
		savePath, contract);
}

VectorIndexManager::Status VectorIndexManager::initScoped(
	const VectorNamespaceIdentity& identity, std::string_view objectName, int dim,
	Metric metric, int M, int efConstruction, int efSearch,
	const std::string& savePath, const VectorGenerationContract& contract) {
	if (!contract.isBound()) {
		return Status::Error(
			"initScoped: generation contract is incomplete; use the unbound initScoped overload");
	}
	if (contract.embedding_dim != static_cast<std::uint32_t>(dim)) {
		return Status::Error(
			"initScoped: generation contract embedding dimension does not match");
	}
	if (contract.index_schema_version != "2.0") {
		return Status::Error(
			"initScoped: generation contract index schema is unsupported");
	}
	if (contract.ann_backend != scopedVectorAnnBackendName()) {
		return Status::Error(
			"initScoped: generation contract ANN backend does not match");
	}
	return initScopedImpl(
		identity, objectName, dim, metric, M, efConstruction, efSearch,
		savePath, contract);
}

VectorIndexManager::Status VectorIndexManager::initScopedImpl(
	const VectorNamespaceIdentity& identity, std::string_view objectName, int dim,
	Metric metric, int M, int efConstruction, int efSearch,
	const std::string& savePath, const VectorGenerationContract& contract) {
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	std::lock_guard<std::mutex> namespaceInitLock(scopedNamespaceInitMutex);
	if (!objectName_.empty() || scoped_namespace_) {
		return Status::Error("initScoped: manager is already initialized");
	}
	if (!validNamespaceComponent(identity.tenant_id) ||
		!validNamespaceComponent(identity.collection)) {
		return Status::Error("initScoped: tenant and collection must be valid nonempty components");
	}
	if (objectName.empty() || !validNamespaceComponent(objectName)) {
		return Status::Error("initScoped: logical index name must be a valid nonempty component");
	}
	if (dim <= 0 || M <= 0 || efConstruction <= 0 || efSearch <= 0) {
		return Status::Error("initScoped: dimension and HNSW parameters must be positive");
	}
	const auto* metricName = scopedVectorMetricName(metric);
	if (metricName == nullptr) {
		return Status::Error("initScoped: unsupported distance metric");
	}
	if (!savePath.empty() || !savePath_.empty()) {
		return Status::Error("initScoped: snapshot save/restore is unsupported without a verified generation contract");
	}
	if (advanced_config_.enabled) {
		return Status::Error("initScoped: alternative ANN backends are not supported");
	}
	bool encrypted = false;
	if (auto status = readVectorEncryptionSetting(encrypted); !status.ok) return status;
	if (encrypted) {
		return Status::Error("initScoped: encrypted vector persistence is not supported");
	}

	const auto manifestKey = makeScopedVectorManifestKey(identity, objectName);
	const auto generationKey = makeScopedVectorGenerationKey(manifestKey);
	const auto vectorPrefix = makeScopedVectorPrefix(identity, objectName);
	auto scopedWriteGuard =
		db_.acquireScopedVectorWriteGuard(vectorPrefix, manifestKey, generationKey);
	if (!scopedWriteGuard) {
		return Status::Error(
			"initScoped: another manager already owns this scoped namespace");
	}
	const auto snapshot = db_.createSnapshot();
	if (!snapshot) {
		return Status::Error("initScoped: cannot inspect namespace metadata: " +
		                     snapshot.error().message());
	}
	auto iteratorResult = db_.newSafeIterator(snapshot.value());
	if (!iteratorResult) {
		return Status::Error("initScoped: cannot inspect namespace metadata: " +
		                     iteratorResult.error().message());
	}
	auto iterator = std::move(iteratorResult.value());
	iterator.Seek(manifestKey);
	const bool manifestExists = iterator.Valid() && iterator.key() == manifestKey;
	if (manifestExists) {
		uint64_t manifestEntryCount = 0;
		std::string manifestContentSha256;
		VectorGenerationContract manifestContract;
		if (auto status = validateScopedVectorManifest(
				iterator.value(), identity, objectName, dim, metricName,
				manifestEntryCount, manifestContentSha256, manifestContract);
			!status.ok) {
			return status;
		}
		if (manifestContract != contract) {
			return Status::Error(
				"initScoped: persisted generation contract does not match the requested contract");
		}
		scoped_entry_count_ = manifestEntryCount;
		scoped_content_sha256_ = std::move(manifestContentSha256);
		scoped_generation_contract_ = manifestContract;
		iterator.Seek(generationKey);
		if (!iterator.Valid() || iterator.key() != generationKey) {
			return Status::Error(
				"initScoped: namespace generation record is missing");
		}
		if (auto status = decodeScopedVectorGeneration(
				iterator.value(), scoped_generation_);
			!status.ok) {
			return Status::Error("initScoped: " + status.message);
		}
	} else {
		iterator.Seek(generationKey);
		if (iterator.Valid() && iterator.key() == generationKey) {
			return Status::Error(
				"initScoped: generation record exists without a namespace manifest");
		}
		iterator.Seek(vectorPrefix);
		if (iterator.Valid() && iterator.key().starts_with(vectorPrefix)) {
			return Status::Error(
				"initScoped: existing scoped records have no namespace manifest");
		}
		const std::string emptyDigest = sha256Hex(std::vector<uint8_t>{});
		const auto manifestValue = makeScopedVectorManifestValue(
			identity, objectName, dim, metricName, 0, emptyDigest, contract);
		const std::vector<uint8_t> manifestBytes(
			manifestValue.begin(), manifestValue.end());
		const auto generationBytes = encodeScopedVectorGeneration(0);
		auto batch = db_.createScopedVectorWriteBatch(*scopedWriteGuard);
		if (!batch) {
			return Status::Error("initScoped: cannot create namespace metadata batch");
		}
		batch->put(manifestKey, manifestBytes);
		batch->put(generationKey, generationBytes);
		if (!batch->commit()) {
			return Status::Error("initScoped: cannot persist namespace metadata");
		}
		scoped_generation_ = 0;
		scoped_entry_count_ = 0;
		scoped_content_sha256_ = emptyDigest;
		scoped_generation_contract_ = contract;
	}

	scoped_namespace_ = identity;
	scoped_write_guard_ = std::move(scopedWriteGuard);
	const auto initialized = init(objectName, dim, metric, M, efConstruction, efSearch, "");
	if (!initialized.ok) {
		if (objectName_.empty()) scoped_namespace_.reset();
		return initialized;
	}
	try {
		const auto rebuilt = rebuildScopedFromStorage_();
		if (!rebuilt.ok) {
			cache_inconsistent_ = true;
			ann_inconsistent_ = true;
			hnsw_inconsistent_ = true;
			return rebuilt;
		}
	} catch (const std::exception& ex) {
		cache_inconsistent_ = true;
		ann_inconsistent_ = true;
		hnsw_inconsistent_ = true;
		return Status::Error(std::string("initScoped: scoped recovery failed: ") + ex.what());
	} catch (...) {
		cache_inconsistent_ = true;
		ann_inconsistent_ = true;
		hnsw_inconsistent_ = true;
		return Status::Error("initScoped: scoped recovery failed");
	}
	return Status::OK();
}

VectorIndexManager::Status VectorIndexManager::rebuildScopedFromStorage_() {
	if (!scoped_namespace_ || objectName_.empty() || dim_ <= 0) {
		return Status::Error("scoped rebuild: manager is not initialized");
	}
	// Any scan or candidate-build failure leaves the scoped manager unavailable;
	// prior cache/ANN data is not exposed as if it represented current storage.
	cache_inconsistent_ = true;
	ann_inconsistent_ = true;
	hnsw_inconsistent_ = true;

	const auto prefix = makeScopedVectorPrefix(*scoped_namespace_, objectName_);
	std::unordered_map<std::string, std::vector<float>> loaded;
	std::map<std::string, std::vector<uint8_t>> manifestRecords;
	std::string scanError;
	const auto snapshot = db_.createSnapshot();
	if (!snapshot) {
		return Status::Error("scoped rebuild: cannot create storage snapshot: " +
		                     snapshot.error().message());
	}
	auto iteratorResult = db_.newSafeIterator(snapshot.value());
	if (!iteratorResult) {
		return Status::Error("scoped rebuild: cannot create snapshot iterator: " +
		                     iteratorResult.error().message());
	}
	auto iterator = std::move(iteratorResult.value());
	const auto manifestKey =
		makeScopedVectorManifestKey(*scoped_namespace_, objectName_);
	iterator.Seek(manifestKey);
	if (!iterator.Valid() || iterator.key() != manifestKey) {
		return Status::Error("scoped rebuild: namespace manifest is missing");
	}
	uint64_t manifestEntryCount = 0;
	std::string manifestContentSha256;
	VectorGenerationContract manifestContract;
	if (const auto status = validateScopedVectorManifest(
			iterator.value(), *scoped_namespace_, objectName_, dim_,
			scopedVectorMetricName(metric_), manifestEntryCount,
			manifestContentSha256, manifestContract);
		!status.ok) {
		return status;
	}
	if (manifestContract != scoped_generation_contract_) {
		return Status::Error(
			"scoped rebuild: persisted generation contract does not match the initialized contract");
	}
	const auto generationKey = makeScopedVectorGenerationKey(manifestKey);
	iterator.Seek(generationKey);
	if (!iterator.Valid() || iterator.key() != generationKey) {
		return Status::Error("scoped rebuild: namespace generation is missing");
	}
	uint64_t snapshotGeneration = 0;
	if (const auto status = decodeScopedVectorGeneration(
			iterator.value(), snapshotGeneration);
		!status.ok) {
		return Status::Error("scoped rebuild: " + status.message);
	}
	if (snapshotGeneration != scoped_generation_) {
		return Status::Error(
			"scoped rebuild: namespace generation changed since manager initialization");
	}

	iterator.Seek(prefix);
	while (iterator.Valid() && iterator.key().starts_with(prefix)) {
		const auto key = iterator.key();
		const auto value = iterator.value();
		manifestRecords.emplace(
			key, std::vector<uint8_t>(value.begin(), value.end()));
		std::string pk;
		if (!decodeScopedVectorKey(key, prefix, pk)) {
			scanError = "scoped rebuild: malformed or ambiguous physical key";
			break;
		}
		try {
			const std::vector<uint8_t> bytes(value.begin(), value.end());
			const auto entity = BaseEntity::deserialize(pk, bytes);
			std::optional<std::vector<float>> vector;
			if (auto status = validateScopedEntity_(entity, pk, vector); !status.ok) {
				scanError = status.message;
				break;
			}
			if (!loaded.emplace(pk, std::move(*vector)).second) {
				scanError = "scoped rebuild: duplicate logical primary key";
				break;
			}
		} catch (const std::exception& ex) {
			scanError = std::string("scoped rebuild: invalid entity: ") + ex.what();
			break;
		} catch (...) {
			scanError = "scoped rebuild: invalid entity";
			break;
		}
		iterator.Next();
	}
	if (scanError.empty()) {
		if (const auto error = iterator.statusMessage(); !error.empty()) {
			return Status::Error("scoped rebuild: storage scan failed: " + error);
		}
	}
	if (!scanError.empty()) return Status::Error(std::move(scanError));
	if (manifestRecords.size() != manifestEntryCount ||
		manifestEntryCount != scoped_entry_count_) {
		return Status::Error(
			"scoped rebuild: namespace entry count does not match the persisted manifest");
	}
	const auto actualContentSha256 = computeScopedManifestDigest(manifestRecords);
	if (actualContentSha256 != manifestContentSha256 ||
		manifestContentSha256 != scoped_content_sha256_) {
		return Status::Error(
			"scoped rebuild: namespace content digest does not match the persisted manifest");
	}

	std::unordered_map<std::string, std::vector<float>> candidateCache;
	std::unordered_map<std::string, size_t> candidatePkToId;
	std::vector<std::string> candidateIdToPk;
	candidateCache.reserve(loaded.size());
	candidatePkToId.reserve(loaded.size());
	candidateIdToPk.reserve(loaded.size());
	std::vector<std::vector<float>> vectorsByLabel;
	vectorsByLabel.reserve(loaded.size());
	for (auto& [pk, vector] : loaded) {
		if (metric_ == Metric::COSINE) normalizeL2(vector);
		const size_t id = candidateIdToPk.size();
		candidatePkToId.emplace(pk, id);
		candidateIdToPk.push_back(pk);
		candidateCache.emplace(pk, vector);
		vectorsByLabel.push_back(std::move(vector));
	}

#ifdef THEMIS_HNSW_ENABLED
	std::unique_ptr<hnswlib::SpaceInterface<float>> candidateSpace;
	std::unique_ptr<hnswlib::HierarchicalNSW<float>> candidateIndex;
	if (useHnsw_) {
		const auto labelLimit =
			static_cast<size_t>(std::numeric_limits<hnswlib::tableint>::max());
		if (loaded.size() >= labelLimit) {
			return Status::Error("scoped rebuild: vector count exceeds HNSW label capacity");
		}
		if (metric_ == Metric::L2) candidateSpace = std::make_unique<hnswlib::L2Space>(dim_);
		else candidateSpace = std::make_unique<hnswlib::InnerProductSpace>(dim_);
		candidateIndex = std::make_unique<hnswlib::HierarchicalNSW<float>>(
			candidateSpace.get(), std::max<size_t>(1000, loaded.size()), m_, efConstruction_);
		candidateIndex->ef_ = efSearch_;
		for (size_t id = 0; id < vectorsByLabel.size(); ++id) {
			candidateIndex->addPoint(vectorsByLabel[id].data(), id);
		}
	}
#endif

	cache_.swap(candidateCache);
	pkToId_.swap(candidatePkToId);
	idToPk_.swap(candidateIdToPk);
#ifdef THEMIS_HNSW_ENABLED
	if (useHnsw_) {
		auto* oldIndex = static_cast<hnswlib::HierarchicalNSW<float>*>(hnswIndex_);
		auto* oldSpace = static_cast<hnswlib::SpaceInterface<float>*>(hnswSpace_);
		hnswIndex_ = candidateIndex.release();
		hnswSpace_ = candidateSpace.release();
		delete oldIndex;
		delete oldSpace;
	}
#endif
	cache_inconsistent_ = false;
	ann_inconsistent_ = false;
	hnsw_inconsistent_ = false;
	return Status::OK();
}

/**
 * @brief Init.
 * @param[in] objectName Input parameter.
 * @param[in] dim Input parameter.
 * @param[in] metric Input parameter.
 * @param[in] M Input parameter.
 * @param[in] efConstruction Input parameter.
 * @param[in] efSearch Input parameter.
 * @param[in] savePath Input parameter.
 * @return Return value.
 * @details Calls: stateLock(), empty(), Status::Error(), std::string(), THEMIS_INFO(), std::filesystem::exists(), load(), THEMIS_WARN().
 */
VectorIndexManager::Status VectorIndexManager::init(std::string_view objectName, int dim, Metric metric,
													int M, int efConstruction, int efSearch,
													const std::string& savePath) {
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (scoped_namespace_ && !objectName_.empty()) {
		return Status::Error("init: scoped manager is already initialized");
	}
	if (cache_inconsistent_) return Status::Error("init: vector cache is inconsistent");
	if (ann_inconsistent_) return Status::Error("init: ANN state is inconsistent");
	if (hnsw_inconsistent_) return Status::Error("init: HNSW state is inconsistent");
	if (!advanced_configuration_error_.empty()) {
		return Status::Error("init: " + advanced_configuration_error_);
	}
	if (objectName.empty()) {
	  return Status::Error("init: objectName darf nicht leer sein");
	}
	if (dim <= 0) {
	  return Status::Error("init: dim muss > 0 sein");
	}
	if (M <= 0 || efConstruction <= 0 || efSearch <= 0) {
		return Status::Error("init: M, efConstruction and efSearch must be positive");
	}
	if (advanced_config_.enabled && advanced_config_.index_type == AdvancedIndexConfig::Type::SCANN) {
		bool found = false;
		const auto& candidatePath = savePath.empty() ? savePath_ : savePath;
		if (const auto status = inspectSnapshotPath(candidatePath, {"ann_backend.bin", "ann_backend.bin.tmp"},
		                                            "ScaNN", found); !status.ok) return status;
		if (found) return Status::Error("init: ScaNN restore requires a verified database generation, model and label mapping");
		if (!scoped_namespace_) {
			if (const auto status = requireEmptyIndexStorage(db_, objectName, "ScaNN"); !status.ok) return status;
		}
	}
#ifdef THEMIS_HNSW_ENABLED
	if (!advanced_config_.enabled) {
		bool found = false;
		const auto& candidatePath = savePath.empty() ? savePath_ : savePath;
		if (const auto status = inspectHnswSnapshotPath(candidatePath, found); !status.ok) return status;
		if (found) return Status::Error("init: HNSW restore requires a verified database generation and index contract");
		if (!scoped_namespace_) {
			if (const auto status = requireEmptyIndexStorage(db_, objectName, "HNSW"); !status.ok) return status;
		}
	}
#endif
	objectName_ = std::string(objectName);
	dim_ = dim;
	metric_ = metric;
	efSearch_ = efSearch;
    m_ = M;
    efConstruction_ = efConstruction;
	// Apply save path only if provided; otherwise keep previously configured path
	if (!savePath.empty()) {
		savePath_ = savePath;
		autoSave_ = true;
	}

	// Initialize the selected production backend. No manager fallback is
	// performed when a requested optional backend is unavailable.
	if (advanced_config_.enabled &&
	    advanced_config_.index_type != AdvancedIndexConfig::Type::SCANN &&
	    advanced_config_.index_type != AdvancedIndexConfig::Type::DISKANN) {
		if (metric == Metric::DOT) {
			return Status::Error("init: manager-managed FAISS supports L2 and COSINE only");
		}
		AdvancedVectorIndex::Config faiss_config;
		if ((advanced_config_.index_type ==
		         AdvancedIndexConfig::Type::IVF_PQ) &&
		    static_cast<size_t>(dim) % advanced_config_.pq_m != 0) {
			objectName_.clear();
			dim_ = 0;
			return Status::Error(
				"init: FAISS PQ dimension must be divisible by pq_m");
		}
		faiss_config.nlist = advanced_config_.nlist;
		faiss_config.nprobe = advanced_config_.nprobe;
		faiss_config.use_pq = advanced_config_.use_pq;
		faiss_config.pq_m = advanced_config_.pq_m;
		faiss_config.pq_nbits = advanced_config_.pq_nbits;
		faiss_config.train_size = advanced_config_.train_size;
		faiss_config.use_gpu = false;
		switch (advanced_config_.index_type) {
			case AdvancedIndexConfig::Type::IVF_FLAT:
				faiss_config.index_type = AdvancedVectorIndex::Config::Type::IVF_FLAT;
				break;
			case AdvancedIndexConfig::Type::IVF_PQ:
				faiss_config.index_type = AdvancedVectorIndex::Config::Type::IVF_PQ;
				break;
			case AdvancedIndexConfig::Type::HNSW_FLAT:
				faiss_config.index_type = AdvancedVectorIndex::Config::Type::HNSW_FLAT;
				break;
			default:
				return Status::Error("init: unsupported FAISS index type");
		}
		try {
			advanced_index_ = std::make_unique<AdvancedVectorIndex>(
				static_cast<size_t>(dim), faiss_config);
			if (!advanced_index_->isInitialized()) {
				const auto error = advanced_index_->getLastError();
				advanced_index_.reset();
				objectName_.clear();
				dim_ = 0;
				advanced_configuration_error_ =
					"init: FAISS runtime initialization failed" +
					(error.empty() ? std::string{} : ": " + error);
				return Status::Error(advanced_configuration_error_);
			}
			advanced_index_dirty_ = true;
			useHnsw_ = false;
			return Status::OK();
		} catch (const std::exception& e) {
			advanced_index_.reset();
			objectName_.clear();
			dim_ = 0;
			advanced_configuration_error_ =
				"init: FAISS runtime initialization failed: " + std::string(e.what());
			return Status::Error(advanced_configuration_error_);
		}
	}
	if (advanced_config_.enabled &&
	    (advanced_config_.index_type == AdvancedIndexConfig::Type::SCANN ||
	     advanced_config_.index_type == AdvancedIndexConfig::Type::DISKANN) &&
	    metric != Metric::L2) {
		objectName_.clear();
		dim_ = 0;
		return Status::Error("init: ScaNN and DiskANN support L2 metric only");
	}

	// Initialize Advanced Vector Index if enabled
	// ScaNN and DiskANN are pure-C++ backends that don't require THEMIS_GPU_ENABLED
	if (advanced_config_.enabled &&
	    (advanced_config_.index_type == AdvancedIndexConfig::Type::SCANN ||
	     advanced_config_.index_type == AdvancedIndexConfig::Type::DISKANN)) {
		try {
			if (advanced_config_.index_type == AdvancedIndexConfig::Type::SCANN) {
				index::ScaNNConfig scann_cfg;
				scann_cfg.num_leaves           = advanced_config_.scann_num_leaves;
				scann_cfg.num_leaves_to_search = advanced_config_.scann_leaves_to_search;
				scann_cfg.reorder_num_neighbors = advanced_config_.scann_reorder_num_neighbors;
				scann_cfg.pq_num_subspaces     = advanced_config_.pq_m;
				scann_cfg.pq_bits_per_subspace = advanced_config_.pq_nbits;
				ann_backend_ = std::make_unique<index::ScaNN>(scann_cfg);
				THEMIS_INFO("ScaNN index backend initialized for '{}'", objectName_);
			}
#ifdef THEMIS_ENABLE_DISKANN
			else if (advanced_config_.index_type == AdvancedIndexConfig::Type::DISKANN) {
				if (advanced_config_.diskann_index_path.empty()) {
					THEMIS_ERROR("DiskANN index_path must be set in AdvancedIndexConfig");
					ann_inconsistent_ = true;
					return Status::Error("init: DiskANN index_path must be set");
				} else {
					namespace fs = std::filesystem;
					std::error_code ec;
					const auto graph_path =
						fs::path(advanced_config_.diskann_index_path);
					const bool has_existing_graph =
						fs::exists(graph_path, ec) &&
						fs::file_size(graph_path, ec) > 0;
					const bool has_existing_meta =
						fs::exists(graph_path.string() + ".meta", ec);
					if (ec || has_existing_graph || has_existing_meta) {
						objectName_.clear();
						dim_ = 0;
						advanced_configuration_error_ =
							"init: DiskANN restore requires a verified generation and label mapping");
						return Status::Error(advanced_configuration_error_);
					}
					ann_backend_ = std::make_unique<index::DiskAnnAdapter>(
					    advanced_config_.diskann_index_path,
					    advanced_config_.diskann_cache_mb);
					auto* diskann =
					    dynamic_cast<index::DiskAnnAdapter*>(ann_backend_.get());
					if (!diskann || !diskann->initialize(static_cast<size_t>(dim))) {
						ann_backend_.reset();
						objectName_.clear();
						dim_ = 0;
						advanced_configuration_error_ =
							"init: DiskANN runtime initialization failed for '" +
							advanced_config_.diskann_index_path + "'";
						return Status::Error(advanced_configuration_error_);
					}
					THEMIS_INFO("DiskANN index backend initialized for '{}' at '{}'",
					            objectName_, advanced_config_.diskann_index_path);
				}
			}
#else
			else if (advanced_config_.index_type == AdvancedIndexConfig::Type::DISKANN) {
				THEMIS_WARN("DiskANN requires THEMIS_ENABLE_DISKANN.");
				ann_inconsistent_ = true;
				return Status::Error("init: DiskANN requested but THEMIS_ENABLE_DISKANN is not enabled");
			}
#endif
			if (ann_backend_) {
				useHnsw_ = false;
				return Status::OK();
			}
		} catch (const std::exception& e) {
			THEMIS_ERROR("Failed to initialize ANN backend: {}", e.what());
			ann_backend_.reset();
			ann_inconsistent_ = true;
			return Status::Error("init: ANN backend initialization failed: " + std::string(e.what()));
		}
	}

	// Advanced backends may have fallen back to HNSW after the initial check.
	// Also detect an interrupted snapshot that appeared during initialization.
#ifdef THEMIS_HNSW_ENABLED
	{
		bool found = false;
		const auto status = inspectHnswSnapshotPath(savePath_, found);
		if (!status.ok || found) {
			hnsw_inconsistent_ = true;
			return status.ok ? Status::Error("init: HNSW restore requires a verified database generation and index contract") : status;
		}
		if (!scoped_namespace_) {
			if (const auto empty = requireEmptyIndexStorage(db_, objectName_, "HNSW"); !empty.ok) {
			hnsw_inconsistent_ = true;
			return empty;
			}
		}
	}
#endif
	// Versuche Index zu laden, falls vorhanden (savePath kann aus Param oder vorheriger Konfiguration stammen)
	if (!scoped_namespace_ && !savePath_.empty()) {
		namespace fs = std::filesystem;
		if (fs::exists(fs::path(savePath_) / "meta.txt")) {
			THEMIS_INFO("VectorIndexManager::init - Found existing index at '{}', loading...", savePath_);
			auto loadStatus = loadIndex(savePath_);
			if (loadStatus.ok) {
				THEMIS_INFO("VectorIndexManager::init - Index loaded successfully ({} vectors)", getVectorCount());
				return Status::OK();
			} else {
#ifdef THEMIS_HNSW_ENABLED
				hnsw_inconsistent_ = true;
				return loadStatus;
#endif
				if (hnsw_inconsistent_) return loadStatus;
				THEMIS_WARN("VectorIndexManager::init - Failed to load index: {}, creating new index", loadStatus.message);
			}
		}
	}

#ifdef THEMIS_HNSW_ENABLED
	try {
		std::unique_ptr<hnswlib::SpaceInterface<float>> space;
		if (metric == Metric::L2) {
			space = std::make_unique<hnswlib::L2Space>(dim);
		} else if (metric == Metric::DOT) {
			// DOT uses InnerProductSpace (same as COSINE, but without normalization)
			space = std::make_unique<hnswlib::InnerProductSpace>(dim);
		} else { // COSINE
			space = std::make_unique<hnswlib::InnerProductSpace>(dim);
		}
		auto* rawSpace = space.get();
		// Use unique_ptr so the HierarchicalNSW allocation is freed on exception
		// before hnswIndex_ is assigned (INDEX-VI-HNSW-RAW-01).
		auto appr = std::make_unique<hnswlib::HierarchicalNSW<float>>(rawSpace, 1000 /*initial*/, M, efConstruction);
		// Transfer ownership: store space in hnswSpace_ so it outlives the index.
		hnswSpace_ = static_cast<void*>(space.release());
		appr->ef_ = efSearch;
		hnswIndex_ = static_cast<void*>(appr.release());
		useHnsw_ = true;
		
		// Phase 4: Load HNSW optimization configuration
		loadHnswOptimizationConfig_();
	} catch (const std::exception& ex) {
		hnsw_inconsistent_ = true;
		return Status::Error(std::string("init: HNSW initialization failed: ") + ex.what());
	} catch (...) {
		hnsw_inconsistent_ = true;
		return Status::Error("init: HNSW initialization failed");
	}
#else
	useHnsw_ = false;
#endif
	return Status::OK();
}

	VectorIndexManager::Status VectorIndexManager::setEfSearch([[maybe_unused]] int efSearch) {
		if (efSearch <= 0) {
		  return Status::Error("setEfSearch: efSearch muss > 0 sein");
		}
		efSearch_ = efSearch;
	#ifdef THEMIS_HNSW_ENABLED
		if (useHnsw_) {
			try {
				auto* appr = static_cast<hnswlib::HierarchicalNSW<float>*>(hnswIndex_);
				appr->ef_ = efSearch_;
			} catch (...) {
				return Status::Error("setEfSearch: HNSW ef_-Update fehlgeschlagen");
			}
		}
	#endif
		return Status::OK();
	}

/**
 * @brief Rebuild From Storage.
 * @return Return value.
 */
VectorIndexManager::Status VectorIndexManager::rebuildFromStorage() {
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (scoped_namespace_) {
		try {
			return rebuildScopedFromStorage_();
		} catch (const std::exception& ex) {
			return Status::Error(std::string("rebuildFromStorage: scoped recovery failed: ") + ex.what());
		} catch (...) {
			return Status::Error("rebuildFromStorage: scoped recovery failed");
		}
	}
	if (ann_inconsistent_) return Status::Error("rebuildFromStorage: ANN state is inconsistent");
	if (objectName_.empty() || dim_ <= 0) {
	  return Status::Error("rebuildFromStorage: Manager nicht initialisiert");
	}
	return Status::Error("rebuildFromStorage: storage namespace ownership and generation cannot be verified");
}

std::pair<VectorIndexManager::Status, VectorIndexManager::IncrementalReindexStats>
VectorIndexManager::incrementalReindex([[maybe_unused]] float rebuild_threshold,
                                       [[maybe_unused]] std::string_view vectorField) {
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	IncrementalReindexStats stats = {};
	if (ann_inconsistent_) return {Status::Error("incrementalReindex: ANN state is inconsistent"), stats};
	if (objectName_.empty() || dim_ <= 0)
		return {Status::Error("incrementalReindex: Manager nicht initialisiert"), stats};
	return {Status::Error("incrementalReindex: storage namespace ownership and generation cannot be verified"), stats};
}

/**
 * @brief Add Entity.
 * @param[in] e Input parameter.
 * @param[in] vectorField Input parameter.
 * @return Return value.
 * @details Calls: stateLock(), empty(), Status::Error(), getPrimaryKey(), extractVector(), isVectorEncryptionEnabled(), experimental::VectorCompressionHelper::tryLosslessCompression(), has_value().
 */
VectorIndexManager::Status VectorIndexManager::addEntity(const BaseEntity& e, std::string_view vectorField) {
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (pending_transaction_publications_ != 0) return Status::Error(
		"addEntity: transaction publication is pending");
	if (cache_inconsistent_) return Status::Error("addEntity: vector cache is inconsistent");
	if (ann_inconsistent_) return Status::Error("addEntity: ANN state is inconsistent");
	if (hnsw_inconsistent_) return Status::Error("addEntity: HNSW state is inconsistent");
	if (objectName_.empty()) {
	  return Status::Error("addEntity: Manager nicht initialisiert");
	}
	if (ann_backend_ &&
	    (advanced_config_.index_type != AdvancedIndexConfig::Type::SCANN &&
	     advanced_config_.index_type != AdvancedIndexConfig::Type::DISKANN)) {
		return Status::Error("addEntity: unsupported alternative ANN backend");
	}
	if (ann_backend_ && metric_ != Metric::L2) {
		return Status::Error("addEntity: ScaNN and DiskANN writes require L2 metric");
	}
	if (auto validation = validateVectorWrite(e, vectorField, dim_); !validation.ok) return validation;
	const std::string& pk = e.getPrimaryKey();
	if (advanced_index_ && pkToId_.find(pk) != pkToId_.end()) {
		return Status::Error(
			"addEntity: manager-managed FAISS replacement requires a rebuild; update rejected");
	}
	auto v = e.extractVector(vectorField);
	if (!v) {
	  return Status::Error("addEntity: Vektor-Feld fehlt oder hat falsches Format");
	}
	if (auto ownership = validateOwnershipWrite_(e, pk); !ownership.ok) {
		return ownership;
	}
	if (scoped_namespace_) {
		std::optional<std::vector<float>> scopedVector;
		if (auto status = validateScopedEntity_(e, pk, scopedVector); !status.ok) return status;
	}
	
	// Phase 1: Check if encryption is enabled
	bool encryptVectors = false;
	if (auto config = readVectorEncryptionSetting(encryptVectors); !config.ok) return config;
	if (scoped_namespace_ && encryptVectors) {
		return Status::Error("addEntity: encrypted vector persistence is unsupported in scoped mode");
	}
	
	// EXPERIMENTAL: Try lossless compression first (if enabled)
	// NOTE: Scientific experiment - may be rolled back
	// Priority: Encryption > Lossless > SQ8 > Raw storage
	// Skip lossless compression attempt when encryption is enabled to reduce overhead
	std::optional<std::vector<uint8_t>> losslessCompressed;
	if (!encryptVectors && !scoped_namespace_) {
		auto losslessResult =
			experimental::VectorCompressionHelper::tryLosslessCompression(e, *v, db_);
		if (!losslessResult) {
			return Status::Error(
				"addEntity: cannot load vector compression config: " +
				losslessResult.error().message());
		}
		losslessCompressed = std::move(losslessResult.value());
		if (!losslessCompressed.has_value()) {
			THEMIS_DEBUG("VectorIndexManager: Lossless compression not applicable for pk={}, falling back", pk);
		}
	}
	
	// Decide on SQ8 quantization based on config in DB
	// NOTE: This is the EXISTING implementation (preserved, not deleted)
	// If encryption is enabled, quantization is disabled (they are mutually exclusive)
	// If lossless compression succeeded, this code path is skipped
	nlohmann::json vector_config;
	if (auto config_status = readVectorConfig(db_, vector_config);
		!config_status.ok) {
		return config_status;
	}
	auto shouldQuantize = [&]() -> bool {
		if (scoped_namespace_) return false;
		if (encryptVectors) return false; // Disable quantization when encryption is enabled
		if (losslessCompressed.has_value()) return false; // Lossless takes precedence
		
		std::string mode = "auto"; int64_t threshold = 1000000;
		mode = vector_config.value("quantization", std::string("auto"));
		threshold = vector_config.value("auto_threshold", 1000000);
		if (mode == "none") {
		  return false;
		}
		if (mode == "sq8") {
		  return true;
		}
		return static_cast<int64_t>(getVectorCount()) >= threshold;
	}();


	// Persistenz in RocksDB
	std::string key = makeObjectKey(pk);
	std::vector<uint8_t> serialized;
	
	if (encryptVectors) {
		// Phase 1: Encrypt vector and store
		// Note: Uses global FieldEncryption state set via EncryptedField::setFieldEncryption()
		// This pattern is consistent with existing EncryptedField usage throughout the codebase
		try {
			EncryptedField<std::vector<float>> enc_field;
			enc_field.encrypt(*v, vectorKeyId_);
			
			// Create storage entity with encrypted vector
			auto fields = e.getAllFields();
			fields.erase(std::string(vectorField));  // Remove plaintext vector
			fields["embedding_encrypted"] = enc_field.toBase64();
			
			BaseEntity encrypted_entity = BaseEntity::fromFields(pk, fields);
			serialized = encrypted_entity.serialize();
			
			THEMIS_DEBUG("VectorIndexManager: Encrypted vector for pk={}", pk);
		} catch (const std::exception& ex) {
			return Status::Error("addEntity: Vector encryption failed: " + std::string(ex.what()));
		}
	} else if (losslessCompressed.has_value()) {
		// EXPERIMENTAL: Use lossless compressed data
		serialized = std::move(*losslessCompressed);
		THEMIS_DEBUG("VectorIndexManager: Using experimental lossless compression for pk={}", pk);
	} else if (shouldQuantize) {
		auto status = serializeSq8(e, vectorField, *v, serialized);
		if (!status.ok) return status;
	} else {
		// EXISTING RAW STORAGE (preserved, not deleted)
		serialized = e.serialize();
	}
	
	// Flush previously accepted writes separately before a threshold write.
	// A rejected threshold write must never remain queued for a later retry.
	bool storageCommitted = false;
	if (encryptVectors) {
		if (encBatchCount_ + 1 >= encBatchSize_) {
			if (auto pending = flushEncBatch(); !pending.ok) return pending;
			auto triggering = db_.createWriteBatch();
			triggering->put(key, serialized);
			if (!triggering->commit()) {
				return Status::Error("addEntity: Encrypted batch commit failed");
			}
			storageCommitted = true;
		} else {
			if (!encBatch_) {
				encBatch_ = db_.createWriteBatch();
				encBatchCount_ = 0;
			}
			const auto encodedOwnership =
				e.hasField("vector_ownership")
					? e.getFieldAsString("vector_ownership")
					: std::optional<std::string>{};
			pendingVectorOwnership_[pk] = encodedOwnership;
			encBatch_->put(key, serialized);
			++encBatchCount_;
		}
	} else {
		// A later direct plaintext write must not be overwritten by an older
		// encrypted write still buffered by this manager.
		if (auto pending = flushEncBatch(); !pending.ok) return pending;
		bool stored = false;
		if (scoped_namespace_) {
			if (!scoped_write_guard_) {
				return Status::Error("addEntity: scoped writer lease is unavailable");
			}
			if (scoped_generation_ == std::numeric_limits<uint64_t>::max()) {
				return Status::Error("addEntity: scoped generation is exhausted");
			}
			const auto manifestKey =
				makeScopedVectorManifestKey(*scoped_namespace_, objectName_);
			const auto generationKey = makeScopedVectorGenerationKey(manifestKey);
			const auto nextGeneration = scoped_generation_ + 1;
			uint64_t nextEntryCount = 0;
			std::string nextContentSha256;
			const auto manifestStatus = buildScopedManifestState(
				db_,
				makeScopedVectorPrefix(*scoped_namespace_, objectName_),
				{{key, serialized}},
				nextEntryCount, nextContentSha256);
			if (!manifestStatus.ok) return manifestStatus;
			const auto manifestValue = makeScopedVectorManifestValue(
				*scoped_namespace_, objectName_, dim_,
				scopedVectorMetricName(metric_), nextEntryCount,
				nextContentSha256, scoped_generation_contract_);
			const std::vector<uint8_t> manifestBytes(
				manifestValue.begin(), manifestValue.end());
			stored = db_.putScopedVector(
				*scoped_write_guard_, key, serialized, generationKey,
				encodeScopedVectorGeneration(nextGeneration),
				manifestKey, manifestBytes);
			if (stored) {
				scoped_generation_ = nextGeneration;
				scoped_entry_count_ = nextEntryCount;
				scoped_content_sha256_ = nextContentSha256;
			}
		} else {
			stored = db_.put(key, serialized);
		}
		if (!stored) {
			return Status::Error("addEntity: RocksDB put fehlgeschlagen");
		}
		storageCommitted = true;
	}

	if (ann_backend_) {
		ann_inconsistent_ = true;
		if (!storageCommitted) {
			if (auto pending = flushEncBatch(); !pending.ok) {
				return Status::Error("addEntity: write staged in pending encrypted batch; ANN publication unavailable: " + pending.message);
			}
			storageCommitted = true;
		}
	}

	// In-Memory Cache aktualisieren (nur COSINE normalisiert; DOT/L2 bleiben raw)
	cache_inconsistent_ = true;
	if (useHnsw_) hnsw_inconsistent_ = true;
	std::vector<float> vv;
	try {
		vv = *v;
		if (metric_ == Metric::COSINE && !encryptVectors) normalizeL2(vv);
		cache_[pk] = vv;
		publishHnswAdd_(pk, vv);
		if (advanced_index_) {
			ann_inconsistent_ = true;
			if (auto status = publishAdvancedFaissAdd_(pk, vv); !status.ok) {
				return Status::Error("addEntity: storage committed; " + status.message);
			}
		}
		if (ann_backend_) {
			const auto id = static_cast<int64_t>(assignVectorLabelId(pkToId_, idToPk_, pk));
			if (!ann_backend_->add(id, vv.data(), static_cast<size_t>(dim_))) {
				return Status::Error("addEntity: storage committed; ANN publication failed");
			}
		}
		if (useHnsw_) hnsw_inconsistent_ = false;
		ann_inconsistent_ = false;
		cache_inconsistent_ = false;
	} catch (const std::exception& ex) {
		return Status::Error(std::string("addEntity: ") +
			(storageCommitted ? "storage committed" : "write staged in pending encrypted batch") +
			"; publication failed: " + ex.what());
	} catch (...) {
		return Status::Error(std::string("addEntity: ") +
			(storageCommitted ? "storage committed" : "write staged in pending encrypted batch") +
			"; publication failed");
	}
	return Status::OK();
}

/**
 * @brief Rejects vector additions through an externally managed write batch.
 * @param[in] e Entity retained for API compatibility; not read.
 * @param[in,out] batch External batch; left unchanged.
 * @param[in] vectorField Vector field retained for API compatibility; not read.
 * @return Error with write_staged=false until commit-aware publication exists.
 */
VectorIndexManager::Status VectorIndexManager::addEntity(const BaseEntity& e, RocksDBWrapper::WriteBatchWrapper& batch,
                                                          std::string_view vectorField) {
	(void)e;
	(void)batch;
	(void)vectorField;
	return Status::Error("addEntity(batch): external vector writes require commit-aware publication");
}

/**
 * @brief Update Entity.
 * @param[in] e Input parameter.
 * @param[in] vectorField Input parameter.
 * @return Return value.
 * @details Calls: removeByPk(), getPrimaryKey(), THEMIS_WARN(), addEntity().
 */
VectorIndexManager::Status VectorIndexManager::updateEntity(const BaseEntity& e, std::string_view vectorField) {
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (objectName_.empty()) return Status::Error("updateEntity: manager not initialized");
	if (auto validation = validateVectorWrite(e, vectorField, dim_); !validation.ok) return validation;
	bool encryptVectors = false;
	if (auto config = readVectorEncryptionSetting(encryptVectors); !config.ok) return config;
	// A put replaces the value without a separately committed deletion.
	return addEntity(e, vectorField);
}

/**
 * @brief Rejects vector updates through an externally managed write batch.
 * @param[in] e Entity retained for API compatibility; not read.
 * @param[in,out] batch External batch; left unchanged.
 * @param[in] vectorField Vector field retained for API compatibility; not read.
 * @return Error with write_staged=false until commit-aware publication exists.
 */
VectorIndexManager::Status VectorIndexManager::updateEntity(const BaseEntity& e, RocksDBWrapper::WriteBatchWrapper& batch,
                                                             std::string_view vectorField) {
	(void)e;
	(void)batch;
	(void)vectorField;
	return Status::Error("updateEntity(batch): external vector writes require commit-aware publication");
}

/**
 * @brief Remove By Pk.
 * @param[in] pk Input parameter.
 * @return Return value.
 * @details Calls: stateLock(), makeObjectKey(), del(), THEMIS_WARN(), erase(), std::string(), find(), end().
 */
VectorIndexManager::Status VectorIndexManager::removeByPk(std::string_view pk) {
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (pending_transaction_publications_ != 0) return Status::Error(
		"removeByPk: transaction publication is pending");
	if (cache_inconsistent_) return Status::Error("removeByPk: vector cache is inconsistent");
	if (ann_inconsistent_) return Status::Error("removeByPk: ANN state is inconsistent");
	if (hnsw_inconsistent_) return Status::Error("removeByPk: HNSW state is inconsistent");
	if (auto status = validateAnnRemoval_(pk); !status.ok) return status;
	if (scoped_namespace_) {
		auto stored = db_.get(makeObjectKey(pk));
		if (!stored) return Status::Error("removeByPk: scoped storage read failed: " + stored.error().message());
		if (stored.value()) {
			try {
				const std::vector<uint8_t> bytes(stored.value()->begin(), stored.value()->end());
				const auto entity = BaseEntity::deserialize(std::string(pk), bytes);
				std::optional<std::vector<float>> vector;
				if (auto status = validateScopedEntity_(entity, pk, vector); !status.ok) return status;
			} catch (const std::exception& ex) {
				return Status::Error(std::string("removeByPk: invalid scoped entity: ") + ex.what());
			} catch (...) {
				return Status::Error("removeByPk: invalid scoped entity");
			}
		}
	}
	// Preserve call order: a pending encrypted add must not resurrect this key.
	if (auto pending = flushEncBatch(); !pending.ok) return pending;
	// RocksDB löschen
	std::string key = makeObjectKey(pk);
	bool deleted = false;
	if (scoped_namespace_) {
		if (!scoped_write_guard_) {
			return Status::Error("removeByPk: scoped writer lease is unavailable");
		}
		if (scoped_generation_ == std::numeric_limits<uint64_t>::max()) {
			return Status::Error("removeByPk: scoped generation is exhausted");
		}
		const auto manifestKey =
			makeScopedVectorManifestKey(*scoped_namespace_, objectName_);
		const auto generationKey = makeScopedVectorGenerationKey(manifestKey);
		const auto nextGeneration = scoped_generation_ + 1;
		uint64_t nextEntryCount = 0;
		std::string nextContentSha256;
		const auto manifestStatus = buildScopedManifestState(
			db_,
			makeScopedVectorPrefix(*scoped_namespace_, objectName_),
			{{key, std::nullopt}},
			nextEntryCount, nextContentSha256);
		if (!manifestStatus.ok) return manifestStatus;
		const auto manifestValue = makeScopedVectorManifestValue(
			*scoped_namespace_, objectName_, dim_,
			scopedVectorMetricName(metric_), nextEntryCount,
			nextContentSha256, scoped_generation_contract_);
		const std::vector<uint8_t> manifestBytes(
			manifestValue.begin(), manifestValue.end());
		deleted = db_.delScopedVector(
			*scoped_write_guard_, key, generationKey,
			encodeScopedVectorGeneration(nextGeneration),
			manifestKey, manifestBytes);
		if (deleted) {
			scoped_generation_ = nextGeneration;
			scoped_entry_count_ = nextEntryCount;
			scoped_content_sha256_ = nextContentSha256;
		}
	} else {
		deleted = db_.del(key);
	}
	if (!deleted) {
		return Status::Error("removeByPk: RocksDB delete failed");
	}

	// In-Memory Cache löschen
	cache_inconsistent_ = true;
	if (useHnsw_) hnsw_inconsistent_ = true;
	if (ann_backend_) ann_inconsistent_ = true;
	try {
		const std::string keyPk(pk);
		cache_.erase(keyPk);
		publishHnswRemove_(keyPk);
		publishAnnRemove_(keyPk);
		if (useHnsw_) hnsw_inconsistent_ = false;
		ann_inconsistent_ = false;
		cache_inconsistent_ = false;
	} catch (const std::exception& ex) {
		return Status::Error("removeByPk: storage committed; publication failed: " + std::string(ex.what()));
	} catch (...) {
		return Status::Error("removeByPk: storage committed; publication failed");
	}
	return Status::OK();
}

/**
 * @brief Rejects vector deletion through an externally managed write batch.
 * @param[in] pk Primary key retained for API compatibility; not read.
 * @param[in,out] batch External batch; left unchanged.
 * @return Error with write_staged=false until commit-aware publication exists.
 */
VectorIndexManager::Status VectorIndexManager::removeByPk(std::string_view pk, RocksDBWrapper::WriteBatchWrapper& batch) {
	(void)pk;
	(void)batch;
	return Status::Error("removeByPk(batch): external vector writes require commit-aware publication");
}

std::vector<VectorIndexManager::Result>
VectorIndexManager::bruteForceSearch_(const std::vector<float>& query, size_t k,
									  bool encryptVectors,
									  const std::vector<std::string>* whitelist,
									  const ::themis::query::RequestContext* request,
									  ::themis::query::StopReason* stop_reason,
									  Status* error) const {
	/**
	 * @brief State Lock.
	 * @param[in] index_state_mutex_ Input parameter.
	 * @return Return value.
	 */
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (stop_reason) {
		*stop_reason = ::themis::query::StopReason::None;
	}
	const auto stopRequested = [&]() {
		if (!request) {
			return false;
		}
		const auto reason = request->stopReason();
		if (reason == ::themis::query::StopReason::None) {
			return false;
		}
		if (stop_reason) {
			*stop_reason = reason;
		}
		return true;
	};
	if (stopRequested()) {
		return {};
	}

	const size_t expected_dim = static_cast<size_t>(dim_);
	const size_t cache_size = cache_.size();
	const std::string object_prefix = scoped_namespace_
		? makeScopedVectorPrefix(*scoped_namespace_, objectName_)
		: KeySchema::makeVectorKey(objectName_, "");
	// Cache-aware optimized implementation with prefetching and partial sort
	// Cache Optimization: Cache-blocking for 1536D vectors
	// - Block size: 8 vectors (~48KB) to fit in L1 cache
	// - Prefetch ahead: 2 blocks (16 vectors) into L2 cache
	// - Multi-level prefetch: start, middle, and end of each 1536D vector
	// - Expected improvement: 10-15% reduction in cache misses
	std::vector<Result> heap;
	heap.reserve(k * 2);  // Reserve extra space to reduce reallocations
	float threshold = std::numeric_limits<float>::infinity();

	auto prefetch = [](const void* ptr) {
		#if defined(_MSC_VER)
			_mm_prefetch(reinterpret_cast<const char*>(ptr), _MM_HINT_T0);
		#elif defined(__GNUC__) || defined(__clang__)
			__builtin_prefetch(ptr, 0, 3);
		#else
		#endif
	};
	
	auto consider = [&](const std::string& pk, const std::vector<float>& vec) {
		// Prefetch next vector for cache locality
		prefetch(&vec.front());
		
		float dist = distance(query, vec, encryptVectors);
		
		// Skip vectors that can't possibly be in top-k
		if (dist > threshold && heap.size() >= k) {
			return;
		}
		
		heap.push_back({pk, dist});
		
		// Update threshold periodically using nth_element (partial sort)
		if (heap.size() >= k && heap.size() % 32 == 0) {
			std::nth_element(heap.begin(), heap.begin() + static_cast<std::ptrdiff_t>(k), heap.end(),
				[](const Result& a, const Result& b) { return a.distance < b.distance; });
			threshold = heap[k - 1].distance;
			heap.resize(k);
		}
	};

	if (whitelist && !whitelist->empty()) {
		for (size_t i = 0; i < whitelist->size(); ++i) {
			if ((i % 64) == 0 && stopRequested()) {
				return {};
			}
			const auto& pk = (*whitelist)[i];
			auto [status, vector] = readVectorByPk_(pk);
			if (!status.ok) {
				if (error) *error = std::move(status);
				return {};
			}
			if (!vector) {
				if (error) {
					*error = Status::Error(
						"vector search whitelist candidate is missing: " + pk);
				}
				return {};
			}
			consider(pk, *vector);
		}
	} else {
		// If cache is empty (e.g., after restart and only HNSW was loaded),
		// fall back to scanning storage to build candidates on-the-fly.
		if (cache_.empty()) {
				if (scoped_namespace_) {
					// Scoped managers publish only a completely validated namespace
					// generation. Never use an ad-hoc storage scan as query fallback.
					return {};
				}
			const std::string& prefix = object_prefix;
			size_t scanned = 0;
			std::string scanFailure;
			const auto scan = db_.scanPrefix(prefix, [&](std::string_view key, std::string_view value) {
				if ((scanned++ % 64) == 0 && stopRequested()) {
					return false;
				}
				try {
					const auto parsed_key = KeySchema::parseKey(key);
					if (!parsed_key) {
						scanFailure = "vector search scan encountered a non-canonical key: " +
							std::string(key);
						return false;
					}
					const std::string pk(parsed_key->primary_key);
					std::vector<uint8_t> bytes(value.begin(), value.end());
					BaseEntity e = BaseEntity::deserialize(pk, bytes);
					std::vector<float> v = {};

					// Try encrypted embedding first
					if (auto encFieldOpt = e.getField("embedding_encrypted")) {
						const auto* enc_str = std::get_if<std::string>(&(*encFieldOpt));
						if (enc_str && !enc_str->empty()) {
							try {
								auto enc_field = EncryptedField<std::vector<float>>::fromBase64(*enc_str);
								v = enc_field.decrypt();
							} catch (const std::exception& ex) {
								scanFailure =
									"vector search candidate decryption failed for " +
									pk + ": " + ex.what();
								return false;
							} catch (...) {
								scanFailure =
									"vector search candidate decryption failed for " + pk;
								return false;
							}
						}
					}
					else if (auto losslessVec = experimental::VectorCompressionHelper::decompressVector(e); losslessVec.has_value()) {
						v = std::move(*losslessVec);
					}
					else if (auto vecOpt = e.extractVector("embedding")) {
						if (vecOpt->size() == expected_dim) {
						  v = *vecOpt;
						}
					}
					else {
						auto qbufOpt = e.getField("embedding_q");
						auto scaleOpt = e.getFieldAsDouble("embedding_scale");
						if (qbufOpt && scaleOpt) {
							const auto* qv = std::get_if<std::vector<uint8_t>>(&(*qbufOpt));
							if (qv && qv->size() == expected_dim) {
								v.resize(expected_dim);
								float s = static_cast<float>(*scaleOpt);
								for (size_t i = 0; i < qv->size(); ++i) {
									int8_t code = static_cast<int8_t>((*qv)[i]);
									v[i] = static_cast<float>(code) * s;
								}
							}
						}
					}

					if (v.size() == expected_dim) {
						consider(pk, v);
					} else {
						scanFailure =
							"vector search candidate has no valid vector for " + pk;
						return false;
					}
				} catch (const std::exception& ex) {
					scanFailure =
						"vector search candidate decode failed: " +
						std::string(ex.what());
					return false;
				} catch (...) {
					scanFailure = "vector search candidate decode failed";
					return false;
				}
				return true;
			});
			if (!scanFailure.empty()) {
				if (error) *error = Status::Error(std::move(scanFailure));
				return {};
			}
			if (!scan) {
				if (error) *error = Status::Error("vector search storage scan failed: " + scan.error().message());
				return {};
			}
			if (stopRequested()) {
				return {};
			}
		} else {
			// Cache-blocking optimization for 1536D vectors
			// Process cache entries in blocks to improve temporal locality
			// For 1536D float vectors (6KB each), process 8 vectors at a time (~48KB per block)
			constexpr size_t BLOCK_SIZE = 8;  // Process 8 vectors at a time
			constexpr size_t PREFETCH_AHEAD = 2;  // Prefetch 2 blocks ahead
			
			std::vector<const std::pair<const std::string, std::vector<float>>*> cache_ptrs;
			cache_ptrs.reserve(cache_size);
			size_t scanned = 0;
			for (const auto& entry : cache_) {
				if ((scanned++ % 64) == 0 && stopRequested()) {
					return {};
				}
				cache_ptrs.push_back(&entry);
			}
			
			for (size_t block_start = 0; block_start < cache_ptrs.size(); block_start += BLOCK_SIZE) {
				// Prefetch next block of vectors into L2 cache
				size_t prefetch_start = block_start + BLOCK_SIZE * PREFETCH_AHEAD;
				if (cache_ptrs.size() > prefetch_start) {
					size_t prefetch_end = std::min(prefetch_start + BLOCK_SIZE, cache_ptrs.size());
					for (size_t i = prefetch_start; i < prefetch_end; ++i) {
						const auto& vec = cache_ptrs[i]->second;
						if (!vec.empty()) {
							// Use prefetch lambda defined earlier in this function
							prefetch(&vec.front());
							// Prefetch middle and end of 1536D vector (spans 6KB / ~96 cache lines)
							if (vec.size() > 384) {
							  prefetch(&vec[384]);
							}
							if (vec.size() > 768) {
							  prefetch(&vec[768]);
							}
							if (vec.size() > 1152) {
							  prefetch(&vec[1152]);
							}
						}
					}
				}
				
				// Process current block
				size_t block_end = std::min(block_start + BLOCK_SIZE, cache_ptrs.size());
				for (size_t i = block_start; i < block_end; ++i) {
					if ((i % 64) == 0 && stopRequested()) {
						return {};
					}
					const auto& [pk, vec] = *cache_ptrs[i];
					if (vec.size() == expected_dim) {
						consider(pk, vec);
					} else {
						if (error) {
							*error = Status::Error(
								"vector search cache candidate has invalid dimension: " +
								pk);
						}
						return {};
					}
				}
			}
		}
	}
	
	// Final partial sort: O(n log k) instead of O(n log n)
	if (heap.size() > k) {
		std::partial_sort(heap.begin(), heap.begin() + static_cast<std::ptrdiff_t>(k), heap.end(),
			[](const Result& a, const Result& b) { return a.distance < b.distance; });
		heap.resize(k);
	} else {
		std::sort(heap.begin(), heap.end(),
			[](const Result& a, const Result& b) { return a.distance < b.distance; });
	}
	
	return heap;
}

std::pair<VectorIndexManager::Status, std::vector<VectorIndexManager::Result>>
VectorIndexManager::searchKnn(const std::vector<float>& query, size_t k, const std::vector<std::string>* whitelist) const {
	return searchKnnImpl_(query, k, whitelist, nullptr, nullptr);
}

std::pair<VectorIndexManager::Status, std::vector<VectorIndexManager::Result>>
VectorIndexManager::searchKnn(const std::vector<float>& query, size_t k,
							  const std::vector<std::string>* whitelist,
							  const ::themis::query::RequestContext& request,
							  ::themis::query::StopReason* stop_reason) const {
	return searchKnnImpl_(query, k, whitelist, &request, stop_reason);
}

std::pair<VectorIndexManager::Status, std::vector<VectorIndexManager::Result>>
VectorIndexManager::searchKnnImpl_(const std::vector<float>& query, size_t k,
								   const std::vector<std::string>* whitelist,
								   const ::themis::query::RequestContext* request,
								   ::themis::query::StopReason* stop_reason) const {
	if (stop_reason) {
		*stop_reason = ::themis::query::StopReason::None;
	}
	const auto stopIfRequested = [&]() {
		if (!request) {
			return false;
		}
		const auto reason = request->stopReason();
		if (reason == ::themis::query::StopReason::None) {
			return false;
		}
		if (stop_reason) {
			*stop_reason = reason;
		}
		return true;
	};
	if (stopIfRequested()) {
		return {Status::OK(), {}};
	}

	/**
	 * @brief State Lock.
	 * @param[in] index_state_mutex_ Input parameter.
	 * @return Return value.
	 */
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (auto readable = checkHnswReadable_(); !readable.ok) return {readable, {}};
	if (pending_transaction_publications_ != 0) {
		return {
			Status::Error(
				"searchKnn: vector cache publication is pending a transaction decision"),
			{}
		};
	}
	if (!advanced_configuration_error_.empty()) {
		return {Status::Error(
			"searchKnn: selected advanced backend is unavailable: " +
			advanced_configuration_error_), {}};
	}
	const size_t expected_dim = static_cast<size_t>(dim_);
	if (query.size() != expected_dim) {
		return {Status::Error("searchKnn: Query-Dimension passt nicht"), std::vector<Result>()};
	}
	if (!std::all_of(query.begin(), query.end(), isFiniteVectorValue)) {
		return {Status::Error("searchKnn: query contains NaN or Inf values"), std::vector<Result>()};
	}
	if (k == 0) return {Status::SearchComplete("none"), {}};
	bool encryptVectors = false;
	if (auto config = readVectorEncryptionSetting(encryptVectors); !config.ok) return {config, {}};
	if (whitelist && whitelist->empty()) {
		return {Status::SearchComplete("secondary-filter"), {}};
	}

	const auto bruteForce = [&]() {
#ifdef THEMIS_HNSW_ENABLED
		// A restored HNSW index may have no complete cache. Compute whitelist
		// fallbacks from live labels in the index, using its own distance space.
		if (useHnsw_ && whitelist && !whitelist->empty()) {
			try {
				auto* index = static_cast<hnswlib::HierarchicalNSW<float>*>(hnswIndex_);
				auto* space = static_cast<hnswlib::SpaceInterface<float>*>(hnswSpace_);
				if (!index || !space) throw std::runtime_error("HNSW index is not available");
				auto q = query;
				if (metric_ == Metric::COSINE) normalizeL2(q);
				std::vector<Result> results;
				std::unordered_set<std::string> seen;
				for (const auto& pk : *whitelist) {
					if (stopIfRequested()) return std::pair<Status, std::vector<Result>>{Status::OK(), {}};
					if (!seen.insert(pk).second) continue;
					auto it = pkToId_.find(pk);
					if (it == pkToId_.end()) continue;
					auto vector = index->getDataByLabel<float>(it->second);
					float dist = space->get_dist_func()(q.data(), vector.data(), space->get_dist_func_param());
					if (metric_ == Metric::DOT) dist -= 1.0f;
					results.push_back({pk, dist});
				}
				std::sort(results.begin(), results.end(),
				          [](const Result& a, const Result& b) { return a.distance < b.distance; });
				if (results.size() > k) results.resize(k);
				return std::pair<Status, std::vector<Result>>{Status::OK(), std::move(results)};
			} catch (const std::exception& ex) {
				hnsw_inconsistent_ = true;
				return std::pair<Status, std::vector<Result>>{
					Status::Error(std::string("searchKnn: HNSW whitelist lookup failed: ") + ex.what()), {}};
			} catch (...) {
				hnsw_inconsistent_ = true;
				return std::pair<Status, std::vector<Result>>{
					Status::Error("searchKnn: HNSW whitelist lookup failed"), {}};
			}
		}
#endif
		::themis::query::StopReason brute_force_stop = ::themis::query::StopReason::None;
		auto error = Status::OK();
		auto results = bruteForceSearch_(query, k, encryptVectors, whitelist, request, &brute_force_stop, &error);
		if (!error.ok) return std::pair<Status, std::vector<Result>>{std::move(error), {}};
		if (brute_force_stop != ::themis::query::StopReason::None) {
			if (stop_reason) {
				*stop_reason = brute_force_stop;
			}
			return std::pair<Status, std::vector<Result>>{Status::OK(), {}};
		}
		if (stopIfRequested()) {
			return std::pair<Status, std::vector<Result>>{Status::OK(), {}};
		}
		const bool fallback = advanced_config_.enabled || useHnsw_;
		return std::pair<Status, std::vector<Result>>{
			Status::SearchComplete("brute-force", fallback), std::move(results)};
	};
    
	// Preserve the existing encrypted brute-force behavior for non-HNSW
	// managers. HNSW managers use the same live graph for all configurations.
	if (encryptVectors && !useHnsw_) {
		return bruteForce();
	}

#ifdef THEMIS_HNSW_ENABLED
	// Fall 1: HNSW-Suche ohne Whitelist
	if ((useHnsw_ && (!whitelist || whitelist->empty()))) {
		try {
			auto* appr = static_cast<hnswlib::HierarchicalNSW<float>*>(hnswIndex_);
			std::vector<float> q = query;
			if (metric_ == Metric::COSINE) {
			  normalizeL2(q);
			}
			
			// Phase 4: Use adaptive ef parameter if optimizer is enabled
			int ef_to_use = efSearch_;
			if (hnsw_optimizer_ && hnsw_optimizer_->isEnabled()) {
				int optimal_ef = hnsw_optimizer_->getOptimalEf(k);
				if (optimal_ef > 0) {
					ef_to_use = optimal_ef;
					appr->ef_ = ef_to_use;
					THEMIS_DEBUG("Using adaptive ef={} for k={}", ef_to_use, k);
				}
			}
			
			// Phase 4: Record query start time
			auto query_start = std::chrono::steady_clock::now();

			if (stopIfRequested()) {
				return {Status::OK(), {}};
			}
			auto topk = appr->searchKnn(q.data(), static_cast<size_t>(k));
			if (stopIfRequested()) {
				return {Status::OK(), {}};
			}
			
			// Phase 4: Record query statistics
			if (hnsw_optimizer_ && hnsw_optimizer_->isEnabled()) {
				auto query_end = std::chrono::steady_clock::now();
				double query_time_ms = std::chrono::duration<double, std::milli>(query_end - query_start).count();
				
				// Estimate layers traversed (HNSW formula: log2(N))
				// Note: This is an approximation based on the probabilistic layer model.
				// For more accurate layer information, consider using actual layer data from the HNSW index.
				int estimated_layers = static_cast<int>(std::log2(idToPk_.size() + 1));
				hnsw_optimizer_->recordQueryStats(estimated_layers, ef_to_use, estimated_layers, k, query_time_ms);
			}
			
			std::vector<Result> out = {};

			out.reserve(topk.size());
			size_t visited = 0;
			while (!topk.empty()) {
				if ((visited++ % 64) == 0 && stopIfRequested()) {
					return {Status::OK(), {}};
				}
				auto p = topk.top();
				topk.pop();
				size_t id = p.second;
				float d = p.first - (metric_ == Metric::DOT ? 1.0f : 0.0f);
				out.push_back({hnswLabelPk_(id), d});
			}
			std::reverse(out.begin(), out.end()); // kleinste Distanz zuerst
			if (stopIfRequested()) {
				return {Status::OK(), {}};
			}
			const auto expected =
				std::min(k, idToPk_.size());
			if (out.size() < expected) {
				return {Status::SearchIncomplete(
					"searchKnn: HNSW returned fewer than the requested available top-k results",
					"hnsw"), std::move(out)};
			}
			return {Status::SearchComplete("hnsw"), std::move(out)};
		} catch (const std::exception& ex) {
			hnsw_inconsistent_ = true;
			return {Status::Error(std::string("searchKnn: HNSW search failed: ") + ex.what()), {}};
		} catch (...) {
			hnsw_inconsistent_ = true;
			return {Status::Error("searchKnn: HNSW search failed"), {}};
		}
	}

	// Fall 2: HNSW vorhanden + Whitelist → iterativ Kandidaten vergrößern und filtern
	if (useHnsw_ && whitelist && !whitelist->empty()) {
		try {
			auto* appr = static_cast<hnswlib::HierarchicalNSW<float>*>(hnswIndex_);
			std::vector<float> q = query;
			if (metric_ == Metric::COSINE) {
			  normalizeL2(q);
			}

			std::unordered_set<std::string> wl;
			wl.reserve(whitelist->size());
			size_t whitelist_scanned = 0;
			for (const auto& pk : *whitelist) {
				if ((whitelist_scanned++ % 64) == 0 && stopIfRequested()) {
					return {Status::OK(), {}};
				}
				wl.insert(pk);
			}
			// Optimierte Prefilter-Parameter für Memory-Bandwidth-Constraints
			int initialFactor = 2;           // k * initialFactor (reduziert von 3)
			int minCandidatesFloor = 16;     // Untergrenze (reduziert von 32)
			int maxAttempts = 4;             // Iterationen
			double growthFactor = 1.5;       // Multiplikator (reduziert von 2.0 für sanfteres Wachstum)
			bool prefilterEnabled = true;    // Kann deaktiviert werden
			nlohmann::json vector_config;
			if (auto config_status = readVectorConfig(db_, vector_config);
				!config_status.ok) {
				return {config_status, {}};
			}
			prefilterEnabled =
				vector_config.value("whitelist_prefilter_enabled", true);
			initialFactor =
				vector_config.value("whitelist_initial_factor", 3);
			minCandidatesFloor =
				vector_config.value("whitelist_min_candidates", 32);
			maxAttempts =
				vector_config.value("whitelist_max_attempts", 4);
			growthFactor =
				vector_config.value("whitelist_growth_factor", 2.0);
			if (initialFactor <= 0 || minCandidatesFloor <= 0 ||
			    maxAttempts <= 0 || maxAttempts > 32 ||
			    !std::isfinite(growthFactor) || growthFactor <= 1.0 || growthFactor > 8.0) {
				return {Status::Error("searchKnn: invalid whitelist prefilter configuration"), {}};
			}

			if (!prefilterEnabled) {
				// Prefilter deaktiviert → exakter (langsamer) Brute-Force über Whitelist
				THEMIS_INFO("searchKnn: Prefilter deaktiviert, Brute-Force über Whitelist");
				return bruteForce();
			}

			const auto initialFactorSize = static_cast<size_t>(initialFactor);
			if (k > std::numeric_limits<size_t>::max() / initialFactorSize) {
				return {Status::Error("searchKnn: candidate count overflow"), {}};
			}
			const auto efCandidates = static_cast<size_t>(efSearch_);
			const auto baseline = efCandidates > std::numeric_limits<size_t>::max() / 2
				? std::numeric_limits<size_t>::max()
				: efCandidates * 2;
			const size_t whitelistCandidateCap = whitelist->size() >
				(std::numeric_limits<size_t>::max() / 2)
				? std::numeric_limits<size_t>::max()
				: whitelist->size() * 2;
			size_t candidateCount = std::min(
				std::max(k * initialFactorSize,
				         std::max(baseline, static_cast<size_t>(minCandidatesFloor))),
				whitelistCandidateCap);
			if (candidateCount == 0) {
				return {Status::Error("searchKnn: candidate count is zero"), {}};
			}

			std::vector<Result> filtered;
			filtered.reserve(k);
			std::unordered_set<std::string> seen;

			for (size_t attempt = 0; attempt < static_cast<size_t>(maxAttempts) && filtered.size() < k; ++attempt) {
				if (stopIfRequested()) {
					return {Status::OK(), {}};
				}
				auto top = appr->searchKnn(q.data(), candidateCount);
				if (stopIfRequested()) {
					return {Status::OK(), {}};
				}
				std::vector<Result> tmp = {};

				tmp.reserve(top.size());
				size_t visited = 0;
				while (!top.empty()) {
					if ((visited++ % 64) == 0 && stopIfRequested()) {
						return {Status::OK(), {}};
					}
					auto p = top.top();
					top.pop();
					size_t id = p.second;
					float d = p.first - (metric_ == Metric::DOT ? 1.0f : 0.0f);
					const std::string& pk = hnswLabelPk_(id);
					if (wl.find(pk) != wl.end()) {
						tmp.push_back({pk, d});
					}
				}
				for (size_t i = 0; i < tmp.size() / 2; ++i) {
					if ((i % 64) == 0 && stopIfRequested()) {
						return {Status::OK(), {}};
					}
					std::swap(tmp[i], tmp[tmp.size() - 1 - i]);
				} // kleinste Distanz zuerst
				
				// Early termination if we have enough candidates
				if (tmp.size() >= k) {
					filtered.clear();
					for (size_t i = 0; i < k; ++i) {
						if ((i % 64) == 0 && stopIfRequested()) {
							return {Status::OK(), {}};
						}
						filtered.push_back(tmp[i]);
					}
					break;
				}

				for (size_t i = 0; i < tmp.size(); ++i) {
					if ((i % 64) == 0 && stopIfRequested()) {
						return {Status::OK(), {}};
					}
					if (seen.insert(tmp[i].pk).second) {
						filtered.push_back(tmp[i]);
					}
				}

				// Nächster Versuch mit Wachstum
				const auto grown = static_cast<double>(candidateCount) * growthFactor;
				candidateCount = grown >= static_cast<double>(whitelistCandidateCap)
					? whitelistCandidateCap
					: static_cast<size_t>(grown);
			}

			if (filtered.size() >= k) {
				std::sort(filtered.begin(), filtered.end(),
				          [](const Result& a, const Result& b) { return a.distance < b.distance; });
				if (filtered.size() > k) {
				  filtered.resize(k);
				}
				if (stopIfRequested()) {
					return {Status::OK(), {}};
				}
				return {Status::SearchComplete("hnsw"), std::move(filtered)};
			}
			// Wenn nicht genügend Treffer: Fallback für Rest via Brute-Force über Whitelist (korrekt und vollständig)
			THEMIS_INFO("searchKnn: HNSW+Whitelist lieferte nur {} von {} – ergänze via Brute-Force",filtered.size(), k);
			return bruteForce();
		} catch (const std::exception& ex) {
			hnsw_inconsistent_ = true;
			return {Status::Error(std::string("searchKnn: HNSW whitelist search failed: ") + ex.what()), {}};
		} catch (...) {
			hnsw_inconsistent_ = true;
			return {Status::Error("searchKnn: HNSW whitelist search failed"), {}};
		}
	}
#endif
	if (stopIfRequested()) {
		return {Status::OK(), {}};
	}
	// Manager-managed FAISS uses only real, synchronized backend state.
	// Pending IVF training and backend faults never become exact/fallback results.
	if (advanced_index_ && (!whitelist || whitelist->empty())) {
		if (advanced_index_dirty_) {
			return {Status::Error(
				"searchKnn: FAISS backend is pending training; add at least 40 * nlist vectors before querying"), {}};
		}
		std::vector<float> q = query;
		if (metric_ == Metric::COSINE) normalizeL2(q);
		AdvancedVectorIndex::SearchResult raw;
		try {
			raw = request
				? advanced_index_->search(
					q.data(), static_cast<size_t>(k), *request, stop_reason)
				: advanced_index_->search(
					q.data(), static_cast<size_t>(k));
		} catch (const std::exception& ex) {
			ann_inconsistent_ = true;
			return {Status::Error(
				"searchKnn: FAISS search failed: " + std::string(ex.what())), {}};
		}
		if (request && request->shouldStop()) return {Status::OK(), {}};
		if (!advanced_index_->getLastError().empty()) {
			ann_inconsistent_ = true;
			return {Status::Error(
				"searchKnn: FAISS search failed: " +
				advanced_index_->getLastError()), {}};
		}
		const auto count = std::min(raw.ids.size(), raw.distances.size());
		std::vector<Result> out;
		out.reserve(count);
		for (size_t i = 0; i < count; ++i) {
			if (raw.ids[i] < 0) continue;
			const auto id = static_cast<size_t>(raw.ids[i]);
			if (id >= idToPk_.size() || idToPk_[id].empty()) {
				ann_inconsistent_ = true;
				return {Status::Error("searchKnn: FAISS returned an unknown label"), {}};
			}
			const auto distance =
				metric_ == Metric::COSINE ? raw.distances[i] * 0.5f
										  : raw.distances[i];
			out.push_back({idToPk_[id], distance});
		}
		const auto expected = std::min(k, idToPk_.size());
		if (out.size() < expected) {
			return {Status::SearchIncomplete(
				"searchKnn: FAISS returned fewer than the requested available top-k results",
				"faiss"), std::move(out)};
		}
		return {Status::SearchComplete("faiss"), std::move(out)};
	}
	// Alternative ANN backend (ScaNN / DiskANN)
	if ((ann_backend_ && (!whitelist || whitelist->empty()))) {
		auto* ann_backend = ann_backend_.get();
		const auto id_to_pk_snapshot = idToPk_;
		std::vector<float> q = query;
		if (metric_ == Metric::COSINE) {
		  normalizeL2(q);
		}
		if (stopIfRequested()) {
			return {Status::OK(), {}};
		}
		std::vector<index::AnnSearchResult> raw;
		try {
			raw = ann_backend->search(q.data(), expected_dim, static_cast<int>(k));
		} catch (const std::exception& ex) {
			ann_inconsistent_ = true;
			return {Status::Error("searchKnn: ANN search failed: " + std::string(ex.what())), {}};
		}
		if (stopIfRequested()) {
			return {Status::OK(), {}};
		}
		std::vector<Result> out = {};

		out.reserve(raw.size());
		size_t visited = 0;
		for (const auto& r : raw) {
			if ((visited++ % 64) == 0 && stopIfRequested()) {
				return {Status::OK(), {}};
			}
			size_t idx = static_cast<size_t>(r.id);
			if (id_to_pk_snapshot.size() > idx) {
				out.push_back({id_to_pk_snapshot[idx], r.distance});
			}
		}
		if (stopIfRequested()) {
			return {Status::OK(), {}};
		}
		logAuditEvent_("EMBEDDING_QUERY", objectName_, "searchKnn_ann",out.size());
		const auto expected = std::min(k, id_to_pk_snapshot.size());
		if (out.size() < expected) {
			return {Status::SearchIncomplete(
				"searchKnn: ANN returned fewer than the requested available top-k results",
				advanced_config_.index_type == AdvancedIndexConfig::Type::DISKANN
					? "diskann"
					: "scann"),
				std::move(out)};
		}
		return {Status::SearchComplete(
			advanced_config_.index_type == AdvancedIndexConfig::Type::DISKANN
				? "diskann"
				: "scann"),
			std::move(out)};
	}

	// Fallback oder Whitelist-Fall: Brute-Force
	auto [status, results] = bruteForce();
	if (!status.ok) {
		return {status, {}};
	}
	
	// Phase 1: Audit log for embedding queries (threshold: 10+ results or whitelist usage)
	if ((results.size() >= 10 || (whitelist && !whitelist->empty()))) {
		logAuditEvent_("EMBEDDING_QUERY", objectName_, "searchKnn",results.size());
	}
	
	return {status, std::move(results)};
}

std::pair<VectorIndexManager::Status, std::vector<VectorIndexManager::Result>>
VectorIndexManager::searchKnnEvaluated(
	const std::vector<float>& query,
	size_t k,
	const IExpressionEvaluator* evaluator,
	size_t candidateMultiplier,
	const std::vector<std::string>* whitelist
) const {
	return searchKnnEvaluatedImpl_(query, k, evaluator, candidateMultiplier,
								   whitelist, nullptr, nullptr);
}

std::pair<VectorIndexManager::Status, std::vector<VectorIndexManager::Result>>
VectorIndexManager::searchKnnEvaluated(
	const std::vector<float>& query,
	size_t k,
	const IExpressionEvaluator* evaluator,
	size_t candidateMultiplier,
	const std::vector<std::string>* whitelist,
	const ::themis::query::RequestContext& request,
	::themis::query::StopReason* stop_reason
) const {
	return searchKnnEvaluatedImpl_(query, k, evaluator, candidateMultiplier,
								   whitelist, &request, stop_reason);
}

std::pair<VectorIndexManager::Status, std::vector<VectorIndexManager::Result>>
VectorIndexManager::searchKnnEvaluatedImpl_(
	const std::vector<float>& query,
	size_t k,
	const IExpressionEvaluator* evaluator,
	size_t candidateMultiplier,
	const std::vector<std::string>* whitelist,
	const ::themis::query::RequestContext* request,
	::themis::query::StopReason* stop_reason
) const {
	if (stop_reason) {
		*stop_reason = ::themis::query::StopReason::None;
	}
	const auto stopIfRequested = [&]() {
		if (!request) {
			return false;
		}
		const auto reason = request->stopReason();
		if (reason == ::themis::query::StopReason::None) {
			return false;
		}
		if (stop_reason) {
			*stop_reason = reason;
		}
		return true;
	};
	if (stopIfRequested()) {
		return {Status::OK(), {}};
	}

	if (!evaluator || k == 0) {
		return searchKnnImpl_(query, k, whitelist, request, stop_reason);
	}

	const std::string evaluator_type = evaluator->get_expression_type();
	if (evaluator_type != "themis_json_context_v1") {
		THEMIS_WARN("searchKnnEvaluated: unsupported evaluator type '{}'", evaluator_type);
		return {Status::Error("searchKnnEvaluated: unsupported evaluator type '" + evaluator_type + "'"), {}};
	}

	const size_t safe_multiplier = std::max<size_t>(1, candidateMultiplier);
	if (k > std::numeric_limits<size_t>::max() / safe_multiplier) {
		return {Status::Error("searchKnnEvaluated: candidate count overflow"), {}};
	}
	const size_t candidate_count = std::max(k, k * safe_multiplier);
	::themis::query::StopReason candidate_stop = ::themis::query::StopReason::None;
	auto [status, candidates] = searchKnnImpl_(
		query, candidate_count, whitelist, request, &candidate_stop);
	if (candidate_stop != ::themis::query::StopReason::None) {
		if (stop_reason) {
			*stop_reason = candidate_stop;
		}
		return {status, {}};
	}
	if (!status.ok) {
		return {status, std::vector<Result>()};
	}
	if (stopIfRequested()) {
		return {Status::OK(), {}};
	}

	std::vector<Result> filtered = {};

	filtered.reserve(std::min(k, candidates.size()));
	for (size_t i = 0; i < candidates.size(); ++i) {
		if ((i % 32) == 0 && stopIfRequested()) {
			return {Status::OK(), {}};
		}
		const auto& candidate = candidates[i];
		auto entity_blob = checkedVectorRead(
			db_, makeObjectKey(candidate.pk));
		if (!entity_blob) {
			return {Status::Error(
				"searchKnnEvaluated: storage read failed: " +
					entity_blob.error().message()), {}};
		}
		if (!entity_blob.value()) {
			return {Status::Error(
				"searchKnnEvaluated: candidate entity is missing from storage"), {}};
		}

		nlohmann::json doc_json;
		try {
			BaseEntity entity = BaseEntity::deserialize(
				candidate.pk, *entity_blob.value());
			doc_json = nlohmann::json::parse(entity.toJson());
			if (!doc_json.is_object()) {
				return {Status::Error(
					"searchKnnEvaluated: candidate entity is not a JSON object"), {}};
			}
			doc_json["_key"] = candidate.pk;
			doc_json["_id"] = std::string(objectName_) + "/" + candidate.pk;
		} catch (const std::exception& ex) {
			return {Status::Error(
				"searchKnnEvaluated: candidate entity decode failed: " +
				std::string(ex.what())), {}};
		}

		if (evaluator->evaluate(evaluator_type, &doc_json)) {
			filtered.push_back(candidate);
			if (filtered.size() >= k) {
				break;
			}
		}
	}
	if (stopIfRequested()) {
		return {Status::OK(), {}};
	}

	const size_t population = whitelist ? whitelist->size() : pkToId_.size();
	if (!status.complete) {
		return {status, std::move(filtered)};
	}
	if (filtered.size() < k &&
		candidate_count < population) {
		return {Status::SearchIncomplete(
			"searchKnnEvaluated: candidate multiplier exhausted before top-k completion",
			status.backend, status.fallback), std::move(filtered)};
	}
	return {Status::SearchComplete(status.backend, status.fallback),
		std::move(filtered)};
}

std::pair<VectorIndexManager::Status, std::vector<VectorIndexManager::Result>>
VectorIndexManager::searchKnnRadiusEvaluated(
	const std::vector<float>& query,
	float epsilon,
	size_t max_results,
	const IExpressionEvaluator* evaluator,
	const std::vector<std::string>* whitelist
) const {
	if (!evaluator) {
		return searchKnnRadius(query, epsilon, max_results, whitelist);
	}

	const std::string evaluator_type = evaluator->get_expression_type();
	if (evaluator_type != "themis_json_context_v1") {
		THEMIS_WARN("searchKnnRadiusEvaluated: unsupported evaluator type '{}'", evaluator_type);
		return {Status::Error("searchKnnRadiusEvaluated: unsupported evaluator type '" + evaluator_type + "'"), {}};
	}

	auto [status, candidates] = searchKnnRadius(query, epsilon, max_results, whitelist);
	if (!status.ok) {
		return {status, std::vector<Result>()};
	}

	std::vector<Result> filtered = {};

	filtered.reserve(candidates.size());
	for (const auto& candidate : candidates) {
		auto entity_blob = checkedVectorRead(
			db_, makeObjectKey(candidate.pk));
		if (!entity_blob) {
			return {Status::Error(
				"searchKnnRadiusEvaluated: storage read failed: " +
					entity_blob.error().message()), {}};
		}
		if (!entity_blob.value()) {
			return {Status::Error(
				"searchKnnRadiusEvaluated: candidate entity is missing from storage"), {}};
		}

		nlohmann::json doc_json;
		try {
			BaseEntity entity = BaseEntity::deserialize(
				candidate.pk, *entity_blob.value());
			doc_json = nlohmann::json::parse(entity.toJson());
			if (!doc_json.is_object()) {
				return {Status::Error(
					"searchKnnRadiusEvaluated: candidate entity is not a JSON object"), {}};
			}
			doc_json["_key"] = candidate.pk;
			doc_json["_id"] = std::string(objectName_) + "/" + candidate.pk;
		} catch (const std::exception& ex) {
			return {Status::Error(
				"searchKnnRadiusEvaluated: candidate entity decode failed: " +
				std::string(ex.what())), {}};
		}

		if (evaluator->evaluate(evaluator_type, &doc_json)) {
			filtered.push_back(candidate);
			if (max_results > 0 && filtered.size() >= max_results) {
				break;
			}
		}
	}

	if (!status.complete) {
		return {status, std::move(filtered)};
	}
	return {Status::SearchComplete(status.backend, status.fallback),
		std::move(filtered)};
}

// =============================================================================
// Filtered KNN Search with Attribute Filtering (Post-Filtering)
// =============================================================================

std::pair<VectorIndexManager::Status, std::vector<VectorIndexManager::Result>>
VectorIndexManager::searchKnnFiltered(
	const std::vector<float>& query,
	size_t k,
	const std::vector<AttributeFilter>& filters,
	size_t candidateMultiplier
) const {
	/**
	 * @brief State Lock.
	 * @param[in] index_state_mutex_ Input parameter.
	 * @return Return value.
	 */
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (auto readable = checkHnswReadable_(); !readable.ok) return {readable, {}};
	const size_t expected_dim = static_cast<size_t>(dim_);
	if (query.size() != expected_dim) {
		return {Status::Error("searchKnnFiltered: Query-Dimension passt nicht"), std::vector<Result>()};
	}
	if (!std::all_of(query.begin(), query.end(), isFiniteVectorValue)) {
		return {Status::Error("searchKnnFiltered: query contains NaN or Inf values"), std::vector<Result>()};
	}
	if (k == 0) return {Status::OK(), {}};

	if (filters.empty()) {
		// No filters: fallback to standard KNN
		return searchKnn(query, k, nullptr);
	}
	bool encryptVectors = false;
	if (auto config = readVectorEncryptionSetting(encryptVectors); !config.ok) return {config, {}};

	// Strategy: Fetch k * candidateMultiplier candidates from HNSW, then post-filter
	const auto multiplier = std::max<size_t>(1, candidateMultiplier);
	if (k > std::numeric_limits<size_t>::max() / multiplier) {
		return {Status::Error("searchKnnFiltered: candidate count overflow"), {}};
	}
	const size_t candidateCount = k * multiplier;

#ifdef THEMIS_HNSW_ENABLED
	if (useHnsw_) {
		try {
			auto* appr = static_cast<hnswlib::HierarchicalNSW<float>*>(hnswIndex_);
			std::vector<float> q = query;
			if (metric_ == Metric::COSINE) {
			  normalizeL2(q);
			}
			
			auto topk = appr->searchKnn(q.data(), candidateCount);
			std::vector<Result> candidates = {};

			candidates.reserve(topk.size());
			
			while (!topk.empty()) {
				auto p = topk.top();
				topk.pop();
				size_t id = p.second;
				float d = p.first - (metric_ == Metric::DOT ? 1.0f : 0.0f);
				candidates.push_back({hnswLabelPk_(id), d});
			}
			std::reverse(candidates.begin(), candidates.end());
			
			// Post-filter: Load entities and check attributes
			std::vector<Result> filtered = {};

			for (const auto& candidate : candidates) {
				std::string objKey = makeObjectKey(candidate.pk);
				auto entity_opt = checkedVectorRead(db_, objKey);
				if (!entity_opt) {
					return {Status::Error(
						"searchKnnFiltered: storage read failed: " +
							entity_opt.error().message()), {}};
				}
				if (!entity_opt.value()) {
				  continue;
				}
				
				BaseEntity entity = BaseEntity::deserialize(
					candidate.pk, *entity_opt.value());
				
				// Apply all filters
				bool passes = true;
				for (const auto& filter : filters) {
					auto val_opt = entity.getFieldAsString(filter.field);
					if (!val_opt.has_value()) {
						passes = false;
						break;
					}
					
					std::string fieldValue = val_opt.value();
					
					switch (filter.op) {
						case AttributeFilter::Op::EQUALS:
							if (fieldValue != filter.value) {
							  passes = false;
							}
							break;
						case AttributeFilter::Op::NOT_EQUALS:
							if (fieldValue == filter.value) {
							  passes = false;
							}
							break;
						case AttributeFilter::Op::CONTAINS:
							if (fieldValue.find(filter.value) == std::string::npos) {
							  passes = false;
							}
							break;
					}
					
					if (!passes) {
					  break;
					}
				}
				
				if (passes) {
					filtered.push_back(candidate);
					if (filtered.size() >= k) {
					  break;
					}
				}
			}
			
			if (filtered.size() < k && candidateCount < pkToId_.size()) {
				return {Status::SearchIncomplete(
					"searchKnnFiltered: candidate multiplier exhausted before "
					"top-k completion",
					"hnsw"), std::move(filtered)};
			}
			return {Status::SearchComplete("hnsw"), std::move(filtered)};
			
		} catch (const std::exception& ex) {
			hnsw_inconsistent_ = true;
			THEMIS_WARN("searchKnnFiltered: HNSW-Suche fehlgeschlagen: {}", ex.what());
			return {Status::Error(std::string("HNSW exception: ") + ex.what()), std::vector<Result>()};
		} catch (...) {
			hnsw_inconsistent_ = true;
			return {Status::Error("searchKnnFiltered: HNSW search failed"), {}};
		}
	}
#endif

	// Fallback: Brute-force with filtering. A candidate scan failure is an
	// operational error, not an empty successful fallback.
	auto fallback_status = Status::OK();
	std::vector<Result> allResults = bruteForceSearch_(
		query, candidateCount, encryptVectors, nullptr, nullptr, nullptr,
		&fallback_status);
	if (!fallback_status.ok) {
		return {std::move(fallback_status), {}};
	}
	std::vector<Result> filtered;
	
	for (const auto& candidate : allResults) {
		std::string objKey = makeObjectKey(candidate.pk);
		auto entity_opt = checkedVectorRead(db_, objKey);
		if (!entity_opt) {
			return {Status::Error(
				"searchKnnFiltered: storage read failed: " +
					entity_opt.error().message()), {}};
		}
		if (!entity_opt.value()) {
		  continue;
		}
		
		BaseEntity entity = BaseEntity::deserialize(
			candidate.pk, *entity_opt.value());
		
		bool passes = true;
		for (const auto& filter : filters) {
			auto val_opt = entity.getFieldAsString(filter.field);
			if (!val_opt.has_value()) {
				passes = false;
				break;
			}
			
			std::string fieldValue = val_opt.value();
			
			switch (filter.op) {
				case AttributeFilter::Op::EQUALS:
					if (fieldValue != filter.value) {
					  passes = false;
					}
					break;
				case AttributeFilter::Op::NOT_EQUALS:
					if (fieldValue == filter.value) {
					  passes = false;
					}
					break;
				case AttributeFilter::Op::CONTAINS:
					if (fieldValue.find(filter.value) == std::string::npos) {
					  passes = false;
					}
					break;
			}
			
			if (!passes) {
			  break;
			}
		}
		
		if (passes) {
			filtered.push_back(candidate);
			if (filtered.size() >= k) {
			  break;
			}
		}
	}
	
	if (filtered.size() < k && allResults.size() == candidateCount) {
		return {Status::SearchIncomplete(
			"searchKnnFiltered: candidate multiplier exhausted before top-k completion",
			"brute-force"), std::move(filtered)};
	}
	return {Status::SearchComplete("brute-force"), std::move(filtered)};
}

// =============================================================================
// Pre-Filtered Vector Search (AttributeFilterV2 + SecondaryIndexManager)
// =============================================================================

std::pair<VectorIndexManager::Status, std::vector<VectorIndexManager::Result>>
VectorIndexManager::searchKnnPreFiltered(
	const std::vector<float>& query,
	size_t k,
	const std::vector<AttributeFilterV2>& filters,
	SecondaryIndexManager* secondaryIdx
) const {
	return searchKnnPreFiltered(
		query, k, filters, secondaryIdx, ::themis::query::RequestContext{});
}

std::pair<VectorIndexManager::Status, std::vector<VectorIndexManager::Result>>
VectorIndexManager::searchKnnPreFiltered(
	const std::vector<float>& query,
	size_t k,
	const std::vector<AttributeFilterV2>& filters,
	SecondaryIndexManager* secondaryIdx,
	const ::themis::query::RequestContext& request,
	::themis::query::StopReason* stop_reason
) const {
	/**
	 * @brief State Lock.
	 * @param[in] index_state_mutex_ Input parameter.
	 * @return Return value.
	 */
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (auto readable = checkHnswReadable_(); !readable.ok) return {readable, {}};
	const size_t expected_dim = static_cast<size_t>(dim_);
	if (query.size() != expected_dim) {
		return {Status::Error("searchKnnPreFiltered: Query-Dimension passt nicht"), std::vector<Result>()};
	}
	if (!std::all_of(query.begin(), query.end(), isFiniteVectorValue)) {
		return {Status::Error("searchKnnPreFiltered: query contains NaN or Inf values"), {}};
	}

	if (filters.empty()) {
		// No filters: standard KNN
		return searchKnn(query, k, nullptr, request, stop_reason);
	}

	if (!secondaryIdx) {
		THEMIS_WARN("searchKnnPreFiltered: SecondaryIndexManager not available");
		return {Status::Error("searchKnnPreFiltered: SecondaryIndexManager is required when filters are provided"), {}};
	}

	// Strategy: Generate whitelist from SecondaryIndex scans, then HNSW with whitelist
	std::vector<std::string> whitelist;
	std::unordered_set<std::string> whitelistSet;

	// Read config for max filter scan size
	size_t maxFilterScanSize = 100000; // Default: 100k entities
	nlohmann::json vector_config;
	if (auto config_status = readVectorConfig(db_, vector_config);
		!config_status.ok) {
		return {config_status, {}};
	}
	maxFilterScanSize =
		vector_config.value<size_t>("max_filter_scan_size", 100000);
	if (maxFilterScanSize == 0) {
		return {Status::Error("searchKnnPreFiltered: max_filter_scan_size must be positive"), {}};
	}

	// Process filters and build whitelist
	bool isFirstFilter = true;
	for (const auto& filter : filters) {
		if (request.shouldStop()) {
			return {Status::OK(), {}};
		}
		std::vector<std::string> filterResults;

		switch (filter.op) {
			case AttributeFilterV2::Op::EQUALS: {
				auto [st, pks] = secondaryIdx->scanKeysEqual(
					objectName_, filter.field, filter.value, request, stop_reason);
				if (st.ok) {
					filterResults = std::move(pks);
				} else {
					THEMIS_WARN("searchKnnPreFiltered: SecondaryIndex scan failed for {}={}: {}", 
						filter.field, filter.value, st.message);
					return {Status::Error("searchKnnPreFiltered: secondary equality scan failed: " + st.message), {}};
				}
				break;
			}
			case AttributeFilterV2::Op::RANGE: {
				auto [st, pks] = secondaryIdx->scanKeysRange(
					objectName_, 
					filter.field,
					std::optional<std::string>(filter.value_min),
					std::optional<std::string>(filter.value_max),
					true,  // includeLower
					true,  // includeUpper
					maxFilterScanSize,
					false,
					request,
					stop_reason
				);
				if (st.ok) {
					filterResults = std::move(pks);
				} else {
					THEMIS_WARN("searchKnnPreFiltered: Range scan failed for {} [{}, {}]: {}", 
						filter.field, filter.value_min, filter.value_max, st.message);
					return {Status::Error("searchKnnPreFiltered: secondary range scan failed: " + st.message), {}};
				}
				break;
			}
			case AttributeFilterV2::Op::IN: {
				std::unordered_set<std::string> inResults = {};

				for (const auto& val : filter.values) {
					auto [st, pks] = secondaryIdx->scanKeysEqual(
						objectName_, filter.field, val, request, stop_reason);
					if (st.ok) {
						inResults.insert(pks.begin(), pks.end());
					} else {
						return {Status::Error("searchKnnPreFiltered: secondary IN scan failed: " + st.message), {}};
					}
				}
				filterResults.assign(inResults.begin(), inResults.end());
				break;
			}
			case AttributeFilterV2::Op::GREATER_THAN:
				[[fallthrough]];
			case AttributeFilterV2::Op::GREATER_EQUAL:
				[[fallthrough]];
			case AttributeFilterV2::Op::LESS_THAN:
				[[fallthrough]];
			case AttributeFilterV2::Op::LESS_EQUAL: {
				// Use range scan with appropriate bounds
				std::optional<std::string> lower, upper;
				bool includeLower = false, includeUpper = false;

				if (filter.op == AttributeFilterV2::Op::GREATER_THAN) {
					lower = filter.value;
					includeLower = false;
				} else if (filter.op == AttributeFilterV2::Op::GREATER_EQUAL) {
					lower = filter.value;
					includeLower = true;
				} else if (filter.op == AttributeFilterV2::Op::LESS_THAN) {
					upper = filter.value;
					includeUpper = false;
				} else { // LESS_EQUAL
					upper = filter.value;
					includeUpper = true;
				}

				auto [st, pks] = secondaryIdx->scanKeysRange(
					objectName_, 
					filter.field,
					lower,
					upper,
					includeLower,
					includeUpper,
					maxFilterScanSize,
					false,
					request,
					stop_reason
				);
				if (st.ok) {
					filterResults = std::move(pks);
				} else {
					return {Status::Error("searchKnnPreFiltered: secondary range scan failed: " + st.message), {}};
				}
				break;
			}
			case AttributeFilterV2::Op::NOT_EQUALS:
				[[fallthrough]];
			case AttributeFilterV2::Op::CONTAINS: {
				return {Status::Error("searchKnnPreFiltered: operator requires unsupported full-scan prefilter"), {}};
			}
		}

		// Intersect with existing whitelist (AND logic)
		if (isFirstFilter) {
			whitelistSet.insert(filterResults.begin(), filterResults.end());
			isFirstFilter = false;
		} else {
			std::unordered_set<std::string> intersection = {};

			for (const auto& pk : filterResults) {
				if (whitelistSet.count(pk)) {
					intersection.insert(pk);
				}
			}
			whitelistSet = std::move(intersection);
		}

		// Early exit if whitelist is empty
		if (whitelistSet.empty()) {
			THEMIS_INFO("searchKnnPreFiltered: Whitelist empty after filter on {}", filter.field);
			return {Status::SearchComplete("secondary-filter"), std::vector<Result>()};
		}
	}

	// Convert set to vector for searchKnn
	whitelist.assign(whitelistSet.begin(), whitelistSet.end());

	THEMIS_INFO("searchKnnPreFiltered: Generated whitelist with {} candidates from {} filters", 
		whitelist.size(),filters.size());

	// Check if whitelist is too large (inefficient for HNSW prefilter)
	if (whitelist.size() > maxFilterScanSize) {
		THEMIS_WARN("searchKnnPreFiltered: Whitelist size {} exceeds max {}",
			whitelist.size(), maxFilterScanSize);
		return {Status::Error("searchKnnPreFiltered: whitelist exceeds configured max_filter_scan_size"), {}};
	}

	// Execute HNSW with whitelist
	return searchKnn(query, k, &whitelist, request, stop_reason);
}

// =============================================================================
// Radius Search (Epsilon Neighbors)
// =============================================================================

std::pair<VectorIndexManager::Status, std::vector<VectorIndexManager::Result>>
VectorIndexManager::searchKnnRadius(
	const std::vector<float>& query,
	float epsilon,
	size_t max_results,
	const std::vector<std::string>* whitelistPks
) const {
	/**
	 * @brief State Lock.
	 * @param[in] index_state_mutex_ Input parameter.
	 * @return Return value.
	 */
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (auto readable = checkHnswReadable_(); !readable.ok) return {readable, {}};
	if (pending_transaction_publications_ != 0) {
		return {
			Status::Error(
				"searchKnnRadius: vector cache publication is pending a transaction decision"),
			{}
		};
	}
	if (dim_ <= 0) {
		return {Status::Error("searchKnnRadius: Invalid index dimension"), std::vector<Result>()};
	}
	if (!std::isfinite(epsilon) || epsilon < 0.0f) {
		return {Status::Error("searchKnnRadius: epsilon must be finite and non-negative"), {}};
	}
	const auto expected_dim = static_cast<size_t>(dim_);
	if (query.size() != expected_dim) {
		return {Status::Error("searchKnnRadius: Query dimension mismatch"), std::vector<Result>()};
	}
	if (!std::all_of(query.begin(), query.end(), isFiniteVectorValue)) {
		return {Status::Error("searchKnnRadius: query contains NaN or Inf values"), std::vector<Result>()};
	}
	bool encryptVectors = false;
	if (metric_ == Metric::COSINE) {
		if (auto config = readVectorEncryptionSetting(encryptVectors); !config.ok) return {config, {}};
	}

	std::vector<Result> results;

#ifdef THEMIS_HNSW_ENABLED
	if (useHnsw_) {
		// HNSW unterstützt keine native radius search; nutze searchKnn mit großem k und filter
		if (max_results > std::numeric_limits<size_t>::max() / 2) {
			return {Status::Error("searchKnnRadius: candidate count overflow"), {}};
		}
		size_t fetchK = max_results > 0 ? std::max(max_results * 2, size_t(100)) : pkToId_.size();
		auto [st, candidates] = searchKnn(query, fetchK, whitelistPks);
		if (!st.ok) return {st, std::vector<Result>()};
		
		for (const auto& c : candidates) {
			if (c.distance <= epsilon) {
				results.push_back(c);
				if (max_results > 0 && results.size() >= max_results) {
				  break;
				}
			}
		}
		return {Status::OK(), results};
	}
#endif

	// Fallback: Brute-Force über Cache/Storage
	const auto byDistance = [](const Result& a, const Result& b) {
		return a.distance < b.distance;
	};
	const auto considerResult = [&](const std::string& pk, float dist) {
		if (max_results == 0) {
			results.push_back({pk, dist});
		} else if (results.size() < max_results) {
			results.push_back({pk, dist});
			std::push_heap(results.begin(), results.end(), byDistance);
		} else if (dist < results.front().distance) {
			std::pop_heap(results.begin(), results.end(), byDistance);
			results.back() = {pk, dist};
			std::push_heap(results.begin(), results.end(), byDistance);
		}
	};
	const auto& searchSpace = whitelistPks ? *whitelistPks : std::vector<std::string>{};
	bool useWhitelist = (whitelistPks != nullptr);

	if (!useWhitelist) {
		// Scan über cache_
		for (const auto& [pk, vec] : cache_) {
			float dist = distance(query, vec, encryptVectors);
			if (dist <= epsilon) {
				considerResult(pk, dist);
			}
		}
	} else {
		// Nur Whitelist prüfen
		for (const auto& pk : searchSpace) {
			auto [status, vector] = readVectorByPk_(pk);
			if (!status.ok) return {status, {}};
			if (vector) {
				float dist = distance(query, *vector, encryptVectors);
				if (dist <= epsilon) {
					considerResult(pk, dist);
				}
			}
		}
	}

	// Sortiere nach Distanz
	std::sort(results.begin(), results.end(), byDistance);

	return {Status::OK(), results};
}

std::pair<VectorIndexManager::Status, std::vector<VectorIndexManager::Result>>
VectorIndexManager::searchKnnRadiusPreFiltered(
	const std::vector<float>& query,
	float epsilon,
	size_t max_results,
	const std::vector<AttributeFilterV2>& filters,
	SecondaryIndexManager* secondaryIdx
) const {
	/**
	 * @brief State Lock.
	 * @param[in] index_state_mutex_ Input parameter.
	 * @return Return value.
	 */
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (auto readable = checkHnswReadable_(); !readable.ok) return {readable, {}};
	if (dim_ <= 0) {
		return {Status::Error("searchKnnRadiusPreFiltered: Invalid index dimension"), std::vector<Result>()};
	}
	const auto expected_dim = static_cast<size_t>(dim_);
	if (query.size() != expected_dim) {
		return {Status::Error("searchKnnRadiusPreFiltered: Query dimension mismatch"), std::vector<Result>()};
	}
	if (!std::all_of(query.begin(), query.end(), isFiniteVectorValue)) {
		return {Status::Error("searchKnnRadiusPreFiltered: query contains NaN or Inf values"), {}};
	}
	if (!std::isfinite(epsilon) || epsilon < 0.0f) {
		return {Status::Error("searchKnnRadiusPreFiltered: epsilon must be finite and non-negative"), {}};
	}

	if (filters.empty()) {
		return searchKnnRadius(query, epsilon, max_results, nullptr);
	}

	if (!secondaryIdx) {
		THEMIS_WARN("searchKnnRadiusPreFiltered: SecondaryIndexManager not available");
		return {Status::Error("searchKnnRadiusPreFiltered: SecondaryIndexManager is required when filters are provided"), {}};
	}

	// Reuse whitelist generation from searchKnnPreFiltered
	std::vector<std::string> whitelist;
	std::unordered_set<std::string> whitelistSet;

	size_t maxFilterScanSize = 100000;
	nlohmann::json vector_config;
	if (auto config_status = readVectorConfig(db_, vector_config);
		!config_status.ok) {
		return {config_status, {}};
	}
	maxFilterScanSize =
		vector_config.value<size_t>("max_filter_scan_size", 100000);
	if (maxFilterScanSize == 0) {
		return {Status::Error("searchKnnRadiusPreFiltered: max_filter_scan_size must be positive"), {}};
	}

	bool isFirstFilter = true;
	for (const auto& filter : filters) {
		std::vector<std::string> filterResults;

		switch (filter.op) {
			case AttributeFilterV2::Op::EQUALS: {
				auto [st, pks] = secondaryIdx->scanKeysEqual(objectName_, filter.field, filter.value);
				if (st.ok) {
				  filterResults = std::move(pks);
				} else {
				  return {Status::Error("searchKnnRadiusPreFiltered: secondary equality scan failed: " + st.message), {}};
				}
				break;
			}
			case AttributeFilterV2::Op::RANGE: {
				auto [st, pks] = secondaryIdx->scanKeysRange(
					objectName_, filter.field,
					std::optional<std::string>(filter.value_min),
					std::optional<std::string>(filter.value_max),
					true, true, maxFilterScanSize
				);
				if (st.ok) {
				  filterResults = std::move(pks);
				} else {
				  return {Status::Error("searchKnnRadiusPreFiltered: secondary range scan failed: " + st.message), {}};
				}
				break;
			}
			case AttributeFilterV2::Op::IN: {
				std::unordered_set<std::string> inResults = {};

				for (const auto& val : filter.values) {
					auto [st, pks] = secondaryIdx->scanKeysEqual(objectName_, filter.field, val);
					if (st.ok) {
					  inResults.insert(pks.begin(), pks.end());
					} else {
					  return {Status::Error("searchKnnRadiusPreFiltered: secondary IN scan failed: " + st.message), {}};
					}
				}
				filterResults.assign(inResults.begin(), inResults.end());
				break;
			}
			case AttributeFilterV2::Op::GREATER_THAN:
				[[fallthrough]];
			case AttributeFilterV2::Op::GREATER_EQUAL:
				[[fallthrough]];
			case AttributeFilterV2::Op::LESS_THAN:
				[[fallthrough]];
			case AttributeFilterV2::Op::LESS_EQUAL: {
				std::optional<std::string> lower, upper;
				bool includeLower = false, includeUpper = false;
				if (filter.op == AttributeFilterV2::Op::GREATER_THAN) {
					lower = filter.value; includeLower = false;
				} else if (filter.op == AttributeFilterV2::Op::GREATER_EQUAL) {
					lower = filter.value; includeLower = true;
				} else if (filter.op == AttributeFilterV2::Op::LESS_THAN) {
					upper = filter.value; includeUpper = false;
				} else {
					upper = filter.value; includeUpper = true;
				}
				auto [st, pks] = secondaryIdx->scanKeysRange(
					objectName_, filter.field, lower, upper,
					includeLower, includeUpper, maxFilterScanSize
				);
				if (st.ok) {
				  filterResults = std::move(pks);
				} else {
				  return {Status::Error("searchKnnRadiusPreFiltered: secondary range scan failed: " + st.message), {}};
				}
				break;
			}
			default:
				return {Status::Error("searchKnnRadiusPreFiltered: unsupported filter operator for pre-filter"), {}};
		}

		if (isFirstFilter) {
			whitelistSet.insert(filterResults.begin(), filterResults.end());
			isFirstFilter = false;
		} else {
			std::unordered_set<std::string> intersection = {};

			for (const auto& pk : filterResults) {
				if (whitelistSet.count(pk)) {
				  intersection.insert(pk);
				}
			}
			whitelistSet = std::move(intersection);
		}

		if (whitelistSet.empty()) {
			THEMIS_INFO("searchKnnRadiusPreFiltered: Whitelist empty after filter on {}", filter.field);
			return {Status::OK(), std::vector<Result>()};
		}
	}

	whitelist.assign(whitelistSet.begin(), whitelistSet.end());
	THEMIS_INFO("searchKnnRadiusPreFiltered: Generated whitelist with {} candidates",whitelist.size());
	if (whitelist.size() > maxFilterScanSize) {
		return {Status::Error("searchKnnRadiusPreFiltered: whitelist exceeds configured max_filter_scan_size"), {}};
	}

	return searchKnnRadius(query, epsilon, max_results, &whitelist);
}

	// =============================================================================
	// Persistenz: saveIndex / loadIndex (HNSW + Mapping + Meta)
	// =============================================================================

	VectorIndexManager::Status VectorIndexManager::saveIndex(const std::string& directory) const {
		namespace fs = std::filesystem;
		std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
		if (cache_inconsistent_) return Status::Error("saveIndex: vector cache is inconsistent");
		if (ann_inconsistent_) return Status::Error("saveIndex: ANN state is inconsistent");
		if (hnsw_inconsistent_) return Status::Error("saveIndex: HNSW state is inconsistent");
		if (scoped_namespace_) {
			try {
				if (objectName_.empty() || dim_ <= 0 || m_ <= 0 ||
					efConstruction_ <= 0 || efSearch_ <= 0 ||
					isAdvancedIndexEnabled() || !scoped_generation_contract_.isBound()) {
					return Status::Error(
						"saveIndex: scoped manager or generation contract is unavailable");
				}
				ScopedSnapshotState state;
				if (auto status = readScopedSnapshotState(
						db_, *scoped_namespace_, objectName_, dim_, metric_,
						scoped_generation_contract_, state);
					!status.ok) {
					return status;
				}
				if (state.generation != scoped_generation_ ||
					state.entry_count != scoped_entry_count_ ||
					state.content_sha256 != scoped_content_sha256_) {
					return Status::Error(
						"saveIndex: scoped storage state changed since manager initialization");
				}

				const auto prefix =
					makeScopedVectorPrefix(*scoped_namespace_, objectName_);
				std::map<std::string, std::string> storageHashes;
				for (const auto& [physicalKey, bytes] : state.records) {
					std::string pk;
					if (!decodeScopedVectorKey(physicalKey, prefix, pk)) {
						return Status::Error(
							"saveIndex: scoped storage contains a malformed physical key");
					}
					const auto entity = BaseEntity::deserialize(pk, bytes);
					std::optional<std::vector<float>> storedVector;
					if (auto status =
							validateScopedEntity_(entity, pk, storedVector);
						!status.ok) {
						return Status::Error("saveIndex: " + status.message);
					}
					if (metric_ == Metric::COSINE) normalizeL2(*storedVector);
					const auto cached = cache_.find(pk);
					if (cached == cache_.end() || cached->second != *storedVector) {
						return Status::Error(
							"saveIndex: scoped cache differs from authoritative storage");
					}
					storageHashes.emplace(pk, sha256Hex(bytes));
				}
				if (storageHashes.size() != cache_.size()) {
					return Status::Error(
						"saveIndex: scoped cache contains vectors missing from storage");
				}
#ifdef THEMIS_HNSW_ENABLED
				if (scoped_generation_contract_.ann_backend != "hnsw" ||
					!useHnsw_) {
					return Status::Error(
						"saveIndex: scoped HNSW backend is not active");
				}
#else
				if (scoped_generation_contract_.ann_backend != "brute-force" ||
					useHnsw_) {
					return Status::Error(
						"saveIndex: scoped brute-force backend is not active");
				}
#endif

				nlohmann::json records = nlohmann::json::array();
				for (const auto& [pk, digest] : storageHashes) {
					records.push_back(
						{{"pk", pk}, {"storage_sha256", digest}});
				}
				const auto payload = nlohmann::json{
					{"format", "themis.scoped-ann-snapshot"},
					{"schema_version", 1},
					{"scope",
					 nlohmann::json{
					  {"tenant_id", scoped_namespace_->tenant_id},
					  {"collection", scoped_namespace_->collection}}},
					{"logical_index", objectName_},
					{"dimension", dim_},
					{"metric", scopedVectorMetricName(metric_)},
					{"ann_backend", scoped_generation_contract_.ann_backend},
					{"ann_parameters",
					 nlohmann::json{{"M", m_},
					                {"efConstruction", efConstruction_},
					                {"efSearch", efSearch_}}},
					{"generation_contract",
					 nlohmann::json{
					  {"embedding_model_id",
					   scoped_generation_contract_.embedding_model_id},
					  {"embedding_model_hash",
					   scoped_generation_contract_.embedding_model_hash},
					  {"embedding_dim",
					   scoped_generation_contract_.embedding_dim},
					  {"chunking_profile_id",
					   scoped_generation_contract_.chunking_profile_id},
					  {"chunking_profile_hash",
					   scoped_generation_contract_.chunking_profile_hash},
					  {"index_schema_version",
					   scoped_generation_contract_.index_schema_version},
					  {"ann_backend",
					   scoped_generation_contract_.ann_backend}}},
					{"generation", state.generation},
					{"manifest",
					 nlohmann::json{
					  {"entry_count", state.entry_count},
					  {"content_sha256", state.content_sha256}}},
					{"records", std::move(records)},
				};
				const auto serializedPayload = payload.dump();
				const auto envelope = nlohmann::json{
					{"format", "themis.scoped-ann-snapshot-envelope"},
					{"payload", payload},
					{"payload_sha256", sha256Hex(serializedPayload)},
				}.dump();
				return publishScopedSnapshot(fs::path(directory), envelope);
			} catch (const std::exception& ex) {
				return Status::Error(
					std::string("saveIndex: scoped snapshot failed: ") + ex.what());
			} catch (...) {
				return Status::Error("saveIndex: scoped snapshot failed");
			}
		}
		if (const auto status = flushEncBatch(); !status.ok) {
			return Status::Error("saveIndex: " + status.message);
		}
		if (!useHnsw_) {
#if !defined(THEMIS_HNSW_ENABLED) && defined(THEMIS_ROCKSDB_AVAILABLE)
			try {
				if (objectName_.empty() || dim_ <= 0 || efSearch_ <= 0 || m_ <= 0 ||
				    efConstruction_ <= 0 || isAdvancedIndexEnabled()) {
					return Status::Error("saveIndex: fallback index is uninitialized or an advanced backend is active");
				}
				if (const auto st = validatePlaintextVectorPersistence(db_); !st.ok) return st;
				if (fs::exists(fs::path(directory) / "meta.txt") ||
				    fs::exists(fs::path(directory) / "index.bin") ||
				    fs::exists(fs::path(directory) / "index.bin.encrypted")) {
					return Status::Error("saveIndex: directory contains a different index format");
				}
				const auto prefix = KeySchema::makeVectorKey(objectName_, "");
				std::unique_ptr<rocksdb::Iterator> it(db_.getRawDB()->NewIterator(rocksdb::ReadOptions{}));
				std::unordered_map<std::string, std::string> stored;
				for (it->Seek(prefix); it->Valid() && it->key().starts_with(prefix); it->Next()) {
					const auto key = it->key().ToString();
					const auto pk = key.substr(prefix.size());
					if (cache_.find(pk) == cache_.end()) {
						return Status::Error("saveIndex: cache does not include every stored vector");
					}
					const auto serialized = it->value().ToString();
					const std::vector<uint8_t> bytes(serialized.begin(), serialized.end());
					auto entity = BaseEntity::deserialize(pk, bytes);
					auto embedding = entity.extractVector("embedding");
					if (!embedding || embedding->size() != static_cast<size_t>(dim_)) {
						return Status::Error("saveIndex: fallback snapshots require uncompressed embedding fields");
					}
					if (metric_ == Metric::COSINE) normalizeL2(*embedding);
					if (*embedding != cache_.at(pk)) return Status::Error("saveIndex: cache differs from stored vector");
					stored.emplace(pk, vectorSnapshotDigest(serialized));
				}
				if (!it->status().ok()) return Status::Error("saveIndex: storage scan failed: " + it->status().ToString());
				if (stored.size() != cache_.size()) return Status::Error("saveIndex: cache contains vectors missing from storage");
				nlohmann::json vectors = nlohmann::json::array();
				for (const auto& [pk, vec] : cache_) {
					if (pk.empty() || vec.size() != static_cast<size_t>(dim_) ||
					    !std::all_of(vec.begin(), vec.end(), isFiniteSnapshotValue)) {
						return Status::Error("saveIndex: invalid cached vector");
					}
					vectors.push_back({{"pk", pk}, {"vector", vec}, {"storageDigest", stored.at(pk)}});
				}
				const char* metric = metric_ == Metric::L2 ? "L2" : metric_ == Metric::DOT ? "DOT" : "COSINE";
				const nlohmann::json snapshot = {
					{"format", "themis-fallback-vector-v1"}, {"objectName", objectName_},
					{"dimension", dim_}, {"metric", metric}, {"efSearch", efSearch_},
					{"M", m_}, {"efConstruction", efConstruction_}, {"vectors", std::move(vectors)}
				};
				return writeVectorSnapshot(fs::path(directory), snapshot.dump());
			} catch (const std::exception& e) {
				return Status::Error(std::string("saveIndex: ") + e.what());
			}
#else
			return Status::Error("saveIndex: HNSW index is not active; fallback persistence is unsupported");
#endif
		}
		// The old multi-file format is not crash atomic or bound to the
		// current database generation and model. Never overwrite snapshots
		// or report a recoverable save while those guarantees are unavailable.
		return Status::Error("saveIndex: HNSW persistence requires a verified database generation and index contract");
	}

	/**
	 * @brief Load Index.
	 * @param[in] directory Input parameter.
	 * @return Return value.
	 * @details Calls: metaFile(), fs::path(), Status::Error(), std::getline(), ignore(), max(), releaseHnswResources_(), string().
	 */
	VectorIndexManager::Status VectorIndexManager::loadIndex(const std::string& directory) {
		namespace fs = std::filesystem;
		std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
		if (cache_inconsistent_) return Status::Error("loadIndex: vector cache is inconsistent");
		if (ann_inconsistent_) return Status::Error("loadIndex: ANN state is inconsistent");
		if (hnsw_inconsistent_) return Status::Error("loadIndex: HNSW state is inconsistent");
		if (scoped_namespace_) {
			try {
				if (objectName_.empty() || dim_ <= 0 ||
					!scoped_generation_contract_.isBound()) {
					return Status::Error(
						"loadIndex: scoped manager or generation contract is unavailable");
				}
				std::error_code ec;
				const auto directoryStatus = fs::symlink_status(directory, ec);
				if (ec || fs::is_symlink(directoryStatus) ||
					!fs::is_directory(directoryStatus)) {
					return Status::Error(
						"loadIndex: scoped snapshot directory is not readable");
				}
				size_t entries = 0;
				const std::filesystem::path snapshotName{
					std::string(kScopedSnapshotFile)};
				for (const auto& entry : fs::directory_iterator(directory, ec)) {
					++entries;
					if (entry.path().filename() != snapshotName) {
						return Status::Error(
							"loadIndex: scoped snapshot directory contains unexpected entries");
					}
				}
				if (ec || entries != 1) {
					return Status::Error(
						"loadIndex: scoped snapshot directory is incomplete or unreadable");
				}
				const auto snapshotPath = fs::path(directory) / snapshotName;
				const auto fileStatus = fs::symlink_status(snapshotPath, ec);
				if (ec || fs::is_symlink(fileStatus) ||
					!fs::is_regular_file(fileStatus)) {
					return Status::Error(
						"loadIndex: scoped snapshot file is not a regular file");
				}
				std::ifstream input(snapshotPath, std::ios::binary);
				if (!input) {
					return Status::Error(
						"loadIndex: scoped snapshot file is unreadable");
				}
				const std::string encoded(
					(std::istreambuf_iterator<char>(input)),
					std::istreambuf_iterator<char>());
				if (input.bad()) {
					return Status::Error(
						"loadIndex: scoped snapshot file cannot be read");
				}
				const auto envelope = nlohmann::json::parse(encoded);
				if (!envelope.is_object() || envelope.size() != 3 ||
					envelope.value("format", "") !=
						"themis.scoped-ann-snapshot-envelope" ||
					!envelope.contains("payload") ||
					!envelope["payload"].is_object() ||
					!envelope.contains("payload_sha256") ||
					!envelope["payload_sha256"].is_string()) {
					return Status::Error(
						"loadIndex: scoped snapshot envelope is malformed");
				}
				const auto serializedPayload = envelope["payload"].dump();
				const auto checksum =
					envelope["payload_sha256"].get<std::string>();
				if (checksum.size() != SHA256_DIGEST_LENGTH * 2 ||
					sha256Hex(serializedPayload) != checksum) {
					return Status::Error(
						"loadIndex: scoped snapshot checksum mismatch");
				}

				ScopedSnapshotState state;
				if (auto status = readScopedSnapshotState(
						db_, *scoped_namespace_, objectName_, dim_, metric_,
						scoped_generation_contract_, state);
					!status.ok) {
					return status;
				}
				const auto prefix =
					makeScopedVectorPrefix(*scoped_namespace_, objectName_);
				nlohmann::json records = nlohmann::json::array();
				for (const auto& [physicalKey, bytes] : state.records) {
					std::string pk;
					if (!decodeScopedVectorKey(physicalKey, prefix, pk)) {
						return Status::Error(
							"loadIndex: scoped storage contains a malformed physical key");
					}
					const auto entity = BaseEntity::deserialize(pk, bytes);
					std::optional<std::vector<float>> storedVector;
					if (auto status =
							validateScopedEntity_(entity, pk, storedVector);
						!status.ok) {
						return Status::Error("loadIndex: " + status.message);
					}
					records.push_back(
						{{"pk", pk}, {"storage_sha256", sha256Hex(bytes)}});
				}
				const auto expectedPayload = nlohmann::json{
					{"format", "themis.scoped-ann-snapshot"},
					{"schema_version", 1},
					{"scope",
					 nlohmann::json{
					  {"tenant_id", scoped_namespace_->tenant_id},
					  {"collection", scoped_namespace_->collection}}},
					{"logical_index", objectName_},
					{"dimension", dim_},
					{"metric", scopedVectorMetricName(metric_)},
					{"ann_backend", scoped_generation_contract_.ann_backend},
					{"ann_parameters",
					 nlohmann::json{{"M", m_},
					                {"efConstruction", efConstruction_},
					                {"efSearch", efSearch_}}},
					{"generation_contract",
					 nlohmann::json{
					  {"embedding_model_id",
					   scoped_generation_contract_.embedding_model_id},
					  {"embedding_model_hash",
					   scoped_generation_contract_.embedding_model_hash},
					  {"embedding_dim",
					   scoped_generation_contract_.embedding_dim},
					  {"chunking_profile_id",
					   scoped_generation_contract_.chunking_profile_id},
					  {"chunking_profile_hash",
					   scoped_generation_contract_.chunking_profile_hash},
					  {"index_schema_version",
					   scoped_generation_contract_.index_schema_version},
					  {"ann_backend",
					   scoped_generation_contract_.ann_backend}}},
					{"generation", state.generation},
					{"manifest",
					 nlohmann::json{
					  {"entry_count", state.entry_count},
					  {"content_sha256", state.content_sha256}}},
					{"records", std::move(records)},
				};
				if (envelope["payload"] != expectedPayload ||
					state.generation != scoped_generation_ ||
					state.entry_count != scoped_entry_count_ ||
					state.content_sha256 != scoped_content_sha256_) {
					return Status::Error(
						"loadIndex: scoped snapshot does not match the authoritative storage state");
				}

				const bool priorCacheInconsistent = cache_inconsistent_;
				const bool priorAnnInconsistent = ann_inconsistent_;
				const bool priorHnswInconsistent = hnsw_inconsistent_;
				Status rebuilt;
				try {
					rebuilt = rebuildScopedFromStorage_();
				} catch (const std::exception& ex) {
					rebuilt = Status::Error(
						"scoped rebuild failed: " + std::string(ex.what()));
				} catch (...) {
					rebuilt = Status::Error("scoped rebuild failed");
				}
				if (!rebuilt.ok) {
					cache_inconsistent_ = priorCacheInconsistent;
					ann_inconsistent_ = priorAnnInconsistent;
					hnsw_inconsistent_ = priorHnswInconsistent;
					return Status::Error("loadIndex: " + rebuilt.message);
				}
				return Status::OK();
			} catch (const nlohmann::json::exception& ex) {
				return Status::Error(
					"loadIndex: scoped snapshot JSON is malformed: " +
					std::string(ex.what()));
			} catch (const std::exception& ex) {
				return Status::Error(
					"loadIndex: scoped snapshot failed: " + std::string(ex.what()));
			} catch (...) {
				return Status::Error("loadIndex: scoped snapshot failed");
			}
		}
	#ifndef THEMIS_HNSW_ENABLED
	#if defined(THEMIS_ROCKSDB_AVAILABLE)
		try {
			if (isAdvancedIndexEnabled()) return Status::Error("loadIndex: advanced backend is active");
			if (const auto st = validatePlaintextVectorPersistence(db_); !st.ok) return st;
			std::ifstream in(fs::path(directory) / "fallback-index.json", std::ios::binary);
			if (!in) return Status::Error("loadIndex: fallback snapshot is not readable");
			std::string checksum;
			if (!std::getline(in, checksum) || checksum.size() != SHA256_DIGEST_LENGTH * 2) {
				return Status::Error("loadIndex: invalid fallback snapshot checksum");
			}
			const std::string payload((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
			if (in.bad() || vectorSnapshotDigest(payload) != checksum) {
				return Status::Error("loadIndex: fallback snapshot checksum mismatch");
			}
			const auto snapshot = nlohmann::json::parse(payload);
			if (!snapshot.is_object() || snapshot.at("format") != "themis-fallback-vector-v1") {
				return Status::Error("loadIndex: unsupported fallback snapshot format");
			}
			if (!snapshot.at("dimension").is_number_integer() || !snapshot.at("efSearch").is_number_integer() ||
			    !snapshot.at("M").is_number_integer() || !snapshot.at("efConstruction").is_number_integer()) {
				return Status::Error("loadIndex: invalid fallback snapshot metadata types");
			}
			auto name = snapshot.at("objectName").get<std::string>();
			const auto dim = snapshot.at("dimension").get<int>();
			const auto metric_name = snapshot.at("metric").get<std::string>();
			const auto ef = snapshot.at("efSearch").get<int>();
			const auto m = snapshot.at("M").get<int>();
			const auto efc = snapshot.at("efConstruction").get<int>();
			if (name.empty() || dim <= 0 || ef <= 0 || m <= 0 || efc <= 0 ||
			    (metric_name != "L2" && metric_name != "COSINE" && metric_name != "DOT")) {
				return Status::Error("loadIndex: invalid fallback snapshot metadata");
			}
			const auto metric = metric_name == "L2" ? Metric::L2 : metric_name == "DOT" ? Metric::DOT : Metric::COSINE;
			if ((!objectName_.empty() && objectName_ != name) ||
			    (dim_ != 0 && (dim_ != dim || metric_ != metric))) {
				return Status::Error("loadIndex: fallback snapshot does not match the manager");
			}
			const auto& vectors = snapshot.at("vectors");
			if (!vectors.is_array()) return Status::Error("loadIndex: invalid fallback vector list");
			std::unordered_map<std::string, std::vector<float>> loaded;
			std::unordered_map<std::string, std::string> digests;
			loaded.reserve(vectors.size());
			digests.reserve(vectors.size());
			for (const auto& item : vectors) {
				auto pk = item.at("pk").get<std::string>();
				auto vec = item.at("vector").get<std::vector<float>>();
				auto digest = item.at("storageDigest").get<std::string>();
				if (pk.empty() || vec.size() != static_cast<size_t>(dim) ||
				    !std::all_of(vec.begin(), vec.end(), isFiniteSnapshotValue) ||
				    digest.size() != SHA256_DIGEST_LENGTH * 2 ||
				    !digests.emplace(pk, std::move(digest)).second ||
				    !loaded.emplace(std::move(pk), std::move(vec)).second) {
					return Status::Error("loadIndex: invalid or duplicate fallback vector");
				}
			}
			const auto prefix = KeySchema::makeVectorKey(name, "");
			std::unique_ptr<rocksdb::Iterator> it(db_.getRawDB()->NewIterator(rocksdb::ReadOptions{}));
			size_t stored = 0;
			for (it->Seek(prefix); it->Valid() && it->key().starts_with(prefix); it->Next()) {
				const auto key = it->key().ToString();
				const auto pk = key.substr(prefix.size());
				const auto digest = digests.find(pk);
				const auto serialized = it->value().ToString();
				if (digest == digests.end() || digest->second != vectorSnapshotDigest(serialized)) {
					return Status::Error("loadIndex: snapshot does not match stored vectors");
				}
				const std::vector<uint8_t> bytes(serialized.begin(), serialized.end());
				auto entity = BaseEntity::deserialize(pk, bytes);
				auto embedding = entity.extractVector("embedding");
				if (!embedding || embedding->size() != static_cast<size_t>(dim)) {
					return Status::Error("loadIndex: snapshot requires uncompressed embedding fields");
				}
				if (metric == Metric::COSINE) normalizeL2(*embedding);
				if (*embedding != loaded.at(pk)) return Status::Error("loadIndex: snapshot differs from stored vector");
				++stored;
			}
			if (!it->status().ok()) return Status::Error("loadIndex: storage scan failed: " + it->status().ToString());
			if (stored != loaded.size()) return Status::Error("loadIndex: snapshot does not match stored vectors");
			objectName_.swap(name);
			cache_.swap(loaded);
			pkToId_.clear();
			idToPk_.clear();
			dim_ = dim;
			metric_ = metric;
			efSearch_ = ef;
			m_ = m;
			efConstruction_ = efc;
			return Status::OK();
		} catch (const std::exception& e) {
			return Status::Error(std::string("loadIndex: ") + e.what());
		}
	#else
		(void)directory;
		return Status::Error("loadIndex: fallback persistence requires RocksDB");
	#endif
	#else
		(void)directory;
		// Old snapshots have no authoritative generation or model identity.
		// Reject before reading files or mutating any manager state.
		return Status::Error("loadIndex: HNSW restore requires a verified database generation and index contract");
	#endif
	}

	VectorIndexManager::Status VectorIndexManager::flushEncBatch() const {
		std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
		if (!encBatch_) return Status::OK();
		try {
			if (!encBatch_->commit()) return Status::Error("pending encrypted write commit failed");
		} catch (const std::exception& ex) {
			return Status::Error("pending encrypted write commit failed: " + std::string(ex.what()));
		} catch (...) {
			return Status::Error("pending encrypted write commit failed");
		}
		encBatch_.reset();
		encBatchCount_ = 0;
		pendingVectorOwnership_.clear();
		return Status::OK();
	}

	void VectorIndexManager::flushEncryptedWrites() const {
		auto status = flushEncBatch();
		if (!status.ok) throw std::runtime_error("flushEncryptedWrites: " + status.message);
	}

// ============================================================================
// MVCC Transaction Variants
// ============================================================================

#ifdef THEMIS_TEST_BUILD
void VectorIndexManager::failNextTestTransactionStage(
	TestTransactionStage stage) {
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	++pending_test_transaction_stage_faults_[static_cast<size_t>(stage)];
}

bool VectorIndexManager::consumeTestTransactionStageFault(
	TestTransactionStage stage) {
	auto& pending =
		pending_test_transaction_stage_faults_[static_cast<size_t>(stage)];
	if (pending == 0) return false;
	--pending;
	return true;
}
#endif

/**
 * @brief Rejects vector additions through an externally managed transaction.
 * @param[in] e Entity retained for API compatibility; not read.
 * @param[in,out] txn External transaction; left unchanged.
 * @param[in] vectorField Vector field retained for API compatibility; not read.
 * @return Error with write_staged=false until commit-aware publication exists.
 */
VectorIndexManager::Status VectorIndexManager::addEntity(const BaseEntity& e, RocksDBWrapper::TransactionWrapper& txn,
                                                          std::string_view vectorField,
														  std::string_view transactionTenant) {
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (!txn.isActive()) {
		return Status::Error("addEntity(mvcc): transaction is not active");
	}
	if (cache_inconsistent_) return Status::Error("addEntity(mvcc): vector cache is inconsistent");
	if (ann_inconsistent_) return Status::Error("addEntity(mvcc): ANN state is inconsistent");
	if (hnsw_inconsistent_) return Status::Error("addEntity(mvcc): HNSW state is inconsistent");
	if (objectName_.empty()) {
		return Status::Error("addEntity(mvcc): manager is not initialized");
	}
	if (!scoped_namespace_) {
		return Status::Error(
			"addEntity(mvcc): transactional publication requires a strict scoped namespace");
	}
	if (transactionTenant != scoped_namespace_->tenant_id) {
		return Status::Error(
			"addEntity(mvcc): transaction tenant does not match the scoped vector namespace");
	}
	if (ann_backend_ || advanced_index_) {
		return Status::Error("addEntity(mvcc): transactional alternative ANN publication is unsupported");
	}
	if (auto validation = validateVectorWrite(e, vectorField, dim_); !validation.ok) {
		return validation;
	}
	const auto pk = e.getPrimaryKey();
	auto vector = e.extractVector(vectorField);
	if (!vector) {
		return Status::Error("addEntity(mvcc): vector field is missing or invalid");
	}
	if (scoped_namespace_) {
		std::optional<std::vector<float>> scopedVector;
		if (auto status = validateScopedEntity_(e, pk, scopedVector); !status.ok) {
			return status;
		}
	}

	bool encrypted = false;
	if (auto status = readVectorEncryptionSetting(encrypted); !status.ok) {
		return status;
	}
	if (encrypted) {
		return Status::Error(
			"addEntity(mvcc): encrypted vector persistence requires a direct manager write");
	}

	const std::string storageKey = makeObjectKey(pk);
	const auto existing = txn.getForUpdateChecked(storageKey);
	if (!existing) {
		return Status::Error(
			"addEntity(mvcc): cannot lock current vector: " +
			existing.error().message());
	}
	std::optional<VectorOwnership> existingOwnership;
	const bool existingRecord = existing.value().has_value();
	if (existingRecord) {
		try {
			const auto stored = BaseEntity::deserialize(pk, *existing.value());
			if (auto status = decodeEntityOwnership(
					stored, pk, existingOwnership); !status.ok) {
				return status;
			}
		} catch (const std::exception& ex) {
			return Status::Error(
				"addEntity(mvcc): existing vector cannot be decoded: " +
				std::string(ex.what()));
		}
	}
	std::optional<VectorOwnership> incomingOwnership;
	if (auto status = decodeEntityOwnership(e, pk, incomingOwnership); !status.ok) {
		return status;
	}
	if (scoped_namespace_ &&
		(!incomingOwnership ||
		 incomingOwnership->tenant_id != scoped_namespace_->tenant_id ||
		 incomingOwnership->collection != scoped_namespace_->collection)) {
		return Status::Error(
			"addEntity(mvcc): scoped TVOWN v1 ownership does not match");
	}
	if (auto status = compareEntityOwnership(
			existingRecord, existingOwnership, incomingOwnership);
		!status.ok) {
		return status;
	}

	std::vector<uint8_t> serialized = e.serialize();
	std::optional<uint64_t> nextGeneration;
	std::optional<uint64_t> nextEntryCount;
	std::optional<std::string> nextContentSha256;
	std::optional<std::string> generationKey;
	std::optional<std::string> manifestKey;
	if (scoped_namespace_) {
		if (!scoped_write_guard_) {
			return Status::Error("addEntity(mvcc): scoped writer lease is unavailable");
		}
		manifestKey = makeScopedVectorManifestKey(
			*scoped_namespace_, objectName_);
		generationKey = makeScopedVectorGenerationKey(*manifestKey);
		if (!txn.acquireScopedVectorWriteCapability(*scoped_write_guard_)) {
			return Status::Error(
				"addEntity(mvcc): cannot acquire scoped transaction capability");
		}

		const auto generation = txn.getForUpdateChecked(*generationKey);
		if (!generation || !generation.value()) {
			return Status::Error(
				"addEntity(mvcc): cannot lock scoped generation");
		}
		uint64_t stagedGeneration = 0;
		const std::string generationText(
			reinterpret_cast<const char*>(generation.value()->data()),
			generation.value()->size());
		if (auto status = decodeScopedVectorGeneration(
				generationText, stagedGeneration); !status.ok) {
			return status;
		}
		if (stagedGeneration == std::numeric_limits<uint64_t>::max()) {
			return Status::Error("addEntity(mvcc): scoped generation is exhausted");
		}
		const auto manifest = txn.getForUpdateChecked(*manifestKey);
		if (!manifest || !manifest.value()) {
			return Status::Error("addEntity(mvcc): cannot lock scoped manifest");
		}
		uint64_t ignoredCount = 0;
		std::string ignoredDigest;
		VectorGenerationContract manifestContract;
		const std::string manifestText(
			reinterpret_cast<const char*>(manifest.value()->data()),
			manifest.value()->size());
		if (auto status = validateScopedVectorManifest(
				manifestText, *scoped_namespace_, objectName_, dim_,
				scopedVectorMetricName(metric_), ignoredCount, ignoredDigest,
				manifestContract); !status.ok) {
			return status;
		}
		if (!manifestContract.isBound() ||
			manifestContract != scoped_generation_contract_) {
			return Status::Error(
				"addEntity(mvcc): scoped generation contract does not match");
		}
		nextGeneration = stagedGeneration + 1;
		const auto prefix = makeScopedVectorPrefix(
			*scoped_namespace_, objectName_);
		std::map<std::string, std::optional<std::vector<uint8_t>>> mutations;
		for (const auto& [key, value] : txn.staged_values_) {
			if (key.starts_with(prefix)) {
				mutations.emplace(key, value);
			}
		}
		mutations.insert_or_assign(storageKey, serialized);
		uint64_t entryCount = 0;
		std::string contentSha256;
		if (auto status = buildScopedManifestState(
				db_, prefix, mutations, entryCount, contentSha256); !status.ok) {
			return status;
		}
		nextEntryCount = entryCount;
		nextContentSha256 = std::move(contentSha256);
	}

	if (
#ifdef THEMIS_TEST_BUILD
		consumeTestTransactionStageFault(TestTransactionStage::Record) ||
#endif
		false) {
		return Status::Error(
			"addEntity(mvcc): injected record staging failure");
	}
	if (auto staged = txn.putChecked(storageKey, serialized); !staged) {
		return Status::Error(
			"addEntity(mvcc): storage staging failed: " +
			staged.error().message());
	}
	bool metadataStaged = false;
	if (scoped_namespace_) {
		const auto manifestValue = makeScopedVectorManifestValue(
			*scoped_namespace_, objectName_, dim_,
			scopedVectorMetricName(metric_), *nextEntryCount,
			*nextContentSha256, scoped_generation_contract_);
#ifdef THEMIS_TEST_BUILD
		if (consumeTestTransactionStageFault(
				TestTransactionStage::Generation)) {
			return Status::StagedError(
				"addEntity(mvcc): injected generation staging failure");
		}
#endif
		const auto genStaged = txn.putChecked(
			*generationKey, encodeScopedVectorGeneration(*nextGeneration));
		if (!genStaged) {
			return Status::StagedError(
				"addEntity(mvcc): generation staging failed: " +
				genStaged.error().message());
		}
		metadataStaged = true;
#ifdef THEMIS_TEST_BUILD
		if (consumeTestTransactionStageFault(TestTransactionStage::Manifest)) {
			return Status::StagedError(
				"addEntity(mvcc): injected manifest staging failure");
		}
#endif
		const auto manifestStaged = txn.putChecked(
			*manifestKey,
			std::vector<uint8_t>(manifestValue.begin(), manifestValue.end()));
		if (!manifestStaged) {
			return Status::StagedError(
				"addEntity(mvcc): manifest staging failed: " +
				manifestStaged.error().message());
		}
	}
	(void)metadataStaged;
	const auto publicationLifetime = publication_lifetime_;
	try {
#ifdef THEMIS_TEST_BUILD
		if (consumeTestTransactionStageFault(
				TestTransactionStage::PublicationRegistration)) {
			throw std::runtime_error(
				"injected publication registration failure");
		}
#endif
		txn.registerCommitPublication(
			[publicationLifetime, manager = this, pk,
			 vector = std::move(*vector), nextGeneration,
			 nextEntryCount, nextContentSha256]() mutable {
				std::lock_guard<std::mutex> lifetimeLock(
					publicationLifetime->mutex);
				if (!publicationLifetime->alive) return;
				manager->publishCommittedTransactionMutation_(
					std::move(pk), std::move(vector), nextGeneration,
					nextEntryCount, nextContentSha256);
			},
			[publicationLifetime, manager = this] {
				std::lock_guard<std::mutex> lifetimeLock(
					publicationLifetime->mutex);
				if (!publicationLifetime->alive) return;
				manager->abortTransactionPublication_();
			});
		++pending_transaction_publications_;
	} catch (const std::exception& ex) {
		return Status::StagedError(
			"addEntity(mvcc): publication registration failed: " +
			std::string(ex.what()));
	}
	return Status::OK();
}

/**
 * @brief Rejects vector updates through an externally managed transaction.
 * @param[in] e Entity retained for API compatibility; not read.
 * @param[in,out] txn External transaction; left unchanged.
 * @param[in] vectorField Vector field retained for API compatibility; not read.
 * @return Error with write_staged=false until commit-aware publication exists.
 */
VectorIndexManager::Status VectorIndexManager::updateEntity(const BaseEntity& e, RocksDBWrapper::TransactionWrapper& txn,
                                                             std::string_view vectorField,
															 std::string_view transactionTenant) {
	return addEntity(e, txn, vectorField, transactionTenant);
}

/**
 * @brief Rejects vector deletion through an externally managed transaction.
 * @param[in] pk Primary key retained for API compatibility; not read.
 * @param[in,out] txn External transaction; left unchanged.
 * @return Error with write_staged=false until commit-aware publication exists.
 */
VectorIndexManager::Status VectorIndexManager::removeByPk(
	std::string_view pk, RocksDBWrapper::TransactionWrapper& txn,
	std::string_view transactionTenant) {
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (!txn.isActive()) {
		return Status::Error("removeByPk(mvcc): transaction is not active");
	}
	if (cache_inconsistent_) return Status::Error("removeByPk(mvcc): vector cache is inconsistent");
	if (ann_inconsistent_) return Status::Error("removeByPk(mvcc): ANN state is inconsistent");
	if (hnsw_inconsistent_) return Status::Error("removeByPk(mvcc): HNSW state is inconsistent");
	if (!scoped_namespace_) {
		return Status::Error(
			"removeByPk(mvcc): transactional publication requires a strict scoped namespace");
	}
	if (transactionTenant != scoped_namespace_->tenant_id) {
		return Status::Error(
			"removeByPk(mvcc): transaction tenant does not match the scoped vector namespace");
	}
	if (ann_backend_ || advanced_index_) {
		return Status::Error("removeByPk(mvcc): transactional alternative ANN publication is unsupported");
	}
	const std::string storageKey = makeObjectKey(pk);
	const auto existing = txn.getForUpdateChecked(storageKey);
	if (!existing) {
		return Status::Error(
			"removeByPk(mvcc): cannot lock current vector: " +
			existing.error().message());
	}
	if (scoped_namespace_ && existing.value()) {
		try {
			const auto entity = BaseEntity::deserialize(
				std::string(pk), *existing.value());
			std::optional<std::vector<float>> ignored;
			if (auto status = validateScopedEntity_(entity, pk, ignored);
				!status.ok) {
				return status;
			}
		} catch (const std::exception& ex) {
			return Status::Error(
				"removeByPk(mvcc): invalid scoped entity: " +
				std::string(ex.what()));
		}
	}

	std::optional<uint64_t> nextGeneration;
	std::optional<uint64_t> nextEntryCount;
	std::optional<std::string> nextContentSha256;
	std::optional<std::string> generationKey;
	std::optional<std::string> manifestKey;
	if (scoped_namespace_) {
		if (!scoped_write_guard_) {
			return Status::Error("removeByPk(mvcc): scoped writer lease is unavailable");
		}
		manifestKey = makeScopedVectorManifestKey(
			*scoped_namespace_, objectName_);
		generationKey = makeScopedVectorGenerationKey(*manifestKey);
		if (!txn.acquireScopedVectorWriteCapability(*scoped_write_guard_)) {
			return Status::Error(
				"removeByPk(mvcc): cannot acquire scoped transaction capability");
		}
		const auto generation = txn.getForUpdateChecked(*generationKey);
		if (!generation || !generation.value()) {
			return Status::Error(
				"removeByPk(mvcc): cannot lock scoped generation");
		}
		uint64_t stagedGeneration = 0;
		const std::string generationText(
			reinterpret_cast<const char*>(generation.value()->data()),
			generation.value()->size());
		if (auto status = decodeScopedVectorGeneration(
				generationText, stagedGeneration); !status.ok) {
			return status;
		}
		if (stagedGeneration == std::numeric_limits<uint64_t>::max()) {
			return Status::Error("removeByPk(mvcc): scoped generation is exhausted");
		}
		const auto manifest = txn.getForUpdateChecked(*manifestKey);
		if (!manifest || !manifest.value()) {
			return Status::Error(
				"removeByPk(mvcc): cannot lock scoped manifest");
		}
		uint64_t ignoredCount = 0;
		std::string ignoredDigest;
		VectorGenerationContract manifestContract;
		const std::string manifestText(
			reinterpret_cast<const char*>(manifest.value()->data()),
			manifest.value()->size());
		if (auto status = validateScopedVectorManifest(
				manifestText, *scoped_namespace_, objectName_, dim_,
				scopedVectorMetricName(metric_), ignoredCount, ignoredDigest,
				manifestContract); !status.ok) {
			return status;
		}
		if (manifestContract != scoped_generation_contract_) {
			return Status::Error(
				"removeByPk(mvcc): scoped generation contract does not match");
		}
		nextGeneration = stagedGeneration + 1;
		const auto prefix = makeScopedVectorPrefix(
			*scoped_namespace_, objectName_);
		std::map<std::string, std::optional<std::vector<uint8_t>>> mutations;
		for (const auto& [key, value] : txn.staged_values_) {
			if (key.starts_with(prefix)) mutations.emplace(key, value);
		}
		mutations.insert_or_assign(storageKey, std::nullopt);
		uint64_t entryCount = 0;
		std::string contentSha256;
		if (auto status = buildScopedManifestState(
				db_, prefix, mutations, entryCount, contentSha256); !status.ok) {
			return status;
		}
		nextEntryCount = entryCount;
		nextContentSha256 = std::move(contentSha256);
	}

	if (
#ifdef THEMIS_TEST_BUILD
		consumeTestTransactionStageFault(TestTransactionStage::Record) ||
#endif
		false) {
		return Status::Error(
			"removeByPk(mvcc): injected record staging failure");
	}
	if (auto staged = txn.delChecked(storageKey); !staged) {
		return Status::Error(
			"removeByPk(mvcc): delete staging failed: " +
			staged.error().message());
	}
	if (scoped_namespace_) {
		const auto manifestValue = makeScopedVectorManifestValue(
			*scoped_namespace_, objectName_, dim_,
			scopedVectorMetricName(metric_), *nextEntryCount,
			*nextContentSha256, scoped_generation_contract_);
#ifdef THEMIS_TEST_BUILD
		if (consumeTestTransactionStageFault(
				TestTransactionStage::Generation)) {
			return Status::StagedError(
				"removeByPk(mvcc): injected generation staging failure");
		}
#endif
		if (auto staged = txn.putChecked(
				*generationKey,
				encodeScopedVectorGeneration(*nextGeneration)); !staged) {
			return Status::StagedError(
				"removeByPk(mvcc): generation staging failed: " +
				staged.error().message());
		}
#ifdef THEMIS_TEST_BUILD
		if (consumeTestTransactionStageFault(TestTransactionStage::Manifest)) {
			return Status::StagedError(
				"removeByPk(mvcc): injected manifest staging failure");
		}
#endif
		if (auto staged = txn.putChecked(
				*manifestKey,
				std::vector<uint8_t>(
					manifestValue.begin(), manifestValue.end())); !staged) {
			return Status::StagedError(
				"removeByPk(mvcc): manifest staging failed: " +
				staged.error().message());
		}
	}
	const auto publicationLifetime = publication_lifetime_;
	try {
#ifdef THEMIS_TEST_BUILD
		if (consumeTestTransactionStageFault(
				TestTransactionStage::PublicationRegistration)) {
			throw std::runtime_error(
				"injected publication registration failure");
		}
#endif
		txn.registerCommitPublication(
			[publicationLifetime, manager = this, pk = std::string(pk),
			 nextGeneration, nextEntryCount,
			 nextContentSha256]() mutable {
				std::lock_guard<std::mutex> lifetimeLock(
					publicationLifetime->mutex);
				if (!publicationLifetime->alive) return;
				manager->publishCommittedTransactionMutation_(
					std::move(pk), std::nullopt, nextGeneration,
					nextEntryCount, nextContentSha256);
			},
			[publicationLifetime, manager = this] {
				std::lock_guard<std::mutex> lifetimeLock(
					publicationLifetime->mutex);
				if (!publicationLifetime->alive) return;
				manager->abortTransactionPublication_();
			});
		++pending_transaction_publications_;
	} catch (const std::exception& ex) {
		return Status::StagedError(
			"removeByPk(mvcc): publication registration failed: " +
			std::string(ex.what()));
	}
	return Status::OK();
}

void VectorIndexManager::publishCommittedTransactionMutation_(
	std::string pk, std::optional<std::vector<float>> vector,
	std::optional<uint64_t> generation,
	std::optional<uint64_t> entryCount,
	std::optional<std::string> contentSha256) noexcept {
	try {
		std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
		if (generation) {
			if (scoped_generation_ == std::numeric_limits<uint64_t>::max() ||
				*generation != scoped_generation_ + 1) {
				cache_inconsistent_ = true;
				ann_inconsistent_ = true;
				hnsw_inconsistent_ = true;
				THEMIS_ERROR(
					"Vector commit publication observed unexpected scoped generation");
				if (pending_transaction_publications_ != 0) {
					--pending_transaction_publications_;
				}
				return;
			}
		}
		cache_inconsistent_ = true;
		if (useHnsw_) hnsw_inconsistent_ = true;
		if (vector) {
			auto published = std::move(*vector);
			if (metric_ == Metric::COSINE) normalizeL2(published);
			cache_[pk] = published;
			publishHnswAdd_(pk, published);
		} else {
			cache_.erase(pk);
			publishHnswRemove_(pk);
		}
		if (generation) {
			scoped_generation_ = *generation;
			scoped_entry_count_ = *entryCount;
			scoped_content_sha256_ = std::move(*contentSha256);
		}
		cache_inconsistent_ = false;
		hnsw_inconsistent_ = false;
		ann_inconsistent_ = false;
		if (pending_transaction_publications_ != 0) {
			--pending_transaction_publications_;
		}
	} catch (const std::exception& ex) {
		cache_inconsistent_ = true;
		ann_inconsistent_ = true;
		hnsw_inconsistent_ = true;
		THEMIS_ERROR("Vector commit publication failed: {}", ex.what());
		if (pending_transaction_publications_ != 0) {
			--pending_transaction_publications_;
		}
	} catch (...) {
		cache_inconsistent_ = true;
		ann_inconsistent_ = true;
		hnsw_inconsistent_ = true;
		THEMIS_ERROR("Vector commit publication failed");
		if (pending_transaction_publications_ != 0) {
			--pending_transaction_publications_;
		}
	}
}

void VectorIndexManager::abortTransactionPublication_() noexcept {
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (pending_transaction_publications_ != 0) {
		--pending_transaction_publications_;
	}
}

// =============================================================================
// Batch Operations
// =============================================================================

/**
 * @brief Add Batch.
 * @param[in] entities Input parameter.
 * @param[in] vectorField Input parameter.
 * @return Return value.
 * @details Calls: empty(), Status::OK(), reserve(), size(), get(), s(), begin(), end().
 */
VectorIndexManager::Status VectorIndexManager::addBatch(
	const std::vector<BaseEntity>& entities,
	std::string_view vectorField
) {
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (pending_transaction_publications_ != 0) return Status::Error(
		"addBatch: transaction publication is pending");
	if (cache_inconsistent_) return Status::Error("addBatch: vector cache is inconsistent");
	if (ann_inconsistent_) return Status::Error("addBatch: ANN state is inconsistent");
	if (hnsw_inconsistent_) return Status::Error("addBatch: HNSW state is inconsistent");
	if (entities.empty()) {
		return Status::OK();
	}
	if (objectName_.empty()) return Status::Error("addBatch: manager not initialized");
	if (ann_backend_ &&
	    (advanced_config_.index_type != AdvancedIndexConfig::Type::SCANN &&
	     advanced_config_.index_type != AdvancedIndexConfig::Type::DISKANN)) {
		return Status::Error("addBatch: unsupported alternative ANN backend");
	}
	if (ann_backend_ && metric_ != Metric::L2) {
		return Status::Error("addBatch: ScaNN and DiskANN batches require L2 metric");
	}
	std::unordered_set<std::string> batchPrimaryKeys;
	for (const auto& entity : entities) {
		if (auto validation = validateVectorWrite(entity, vectorField, dim_); !validation.ok) return validation;
		if (advanced_index_ &&
		    !batchPrimaryKeys.insert(entity.getPrimaryKey()).second) {
			return Status::Error(
				"addBatch: manager-managed FAISS duplicate primary key rejected");
		}
		if (advanced_index_ &&
		    pkToId_.find(entity.getPrimaryKey()) != pkToId_.end()) {
			return Status::Error(
				"addBatch: manager-managed FAISS replacement requires a rebuild; update rejected");
		}
	}
	std::unordered_map<std::string, std::optional<VectorOwnership>> batchOwners;
	for (const auto& entity : entities) {
		const auto& pk = entity.getPrimaryKey();
		if (auto ownership = validateOwnershipWrite_(entity, pk); !ownership.ok) {
			return ownership;
		}
		if (scoped_namespace_) {
			std::optional<std::vector<float>> scopedVector;
			if (auto status = validateScopedEntity_(entity, pk, scopedVector); !status.ok) return status;
		}
		std::optional<VectorOwnership> incoming;
		if (auto status = decodeEntityOwnership(entity, pk, incoming); !status.ok) {
			return status;
		}
		const auto previous = batchOwners.find(pk);
		if (previous != batchOwners.end()) {
			if (auto status = compareEntityOwnership(true, previous->second, incoming);
				!status.ok) {
				return status;
			}
		}
		batchOwners[pk] = std::move(incoming);
	}
	bool encryptVectors = false;
	if (auto config = readVectorEncryptionSetting(encryptVectors); !config.ok) return config;
	if (scoped_namespace_ && encryptVectors) {
		return Status::Error("addBatch: encrypted vector persistence is unsupported in scoped mode");
	}

	// Batch Write Optimization: Pre-compute quantization before WriteBatch
	// This avoids inline computation during Put operations
	std::vector<std::vector<uint8_t>> batch_serialized;
	std::vector<std::string> batch_keys = {};
	std::vector<std::vector<float>> batch_vectors;

	batch_serialized.reserve(entities.size());
	batch_keys.reserve(entities.size());
	batch_vectors.reserve(entities.size());
	
	// Determine if quantization is needed (once for whole batch)
	bool shouldQuantize = false;
	std::string quantMode = "auto";
	int64_t quantThreshold = 1000000;
	nlohmann::json vector_config;
	if (auto config_status = readVectorConfig(db_, vector_config);
		!config_status.ok) {
		return config_status;
	}
	quantMode =
		vector_config.value("quantization", std::string("auto"));
	quantThreshold =
		vector_config.value("auto_threshold", 1000000);
	
	if (encryptVectors) {
		shouldQuantize = false;
	} else if (scoped_namespace_) {
		shouldQuantize = false;
	} else if (quantMode == "sq8") {
		shouldQuantize = true;
	} else if (quantMode != "none") {
		shouldQuantize = static_cast<int64_t>(getVectorCount()) >= quantThreshold;
	}
	
	// Serialize the entire batch before creating or committing a write batch.
	// In particular, encryption failures must not persist a plaintext prefix.
	for (size_t idx = 0; idx < entities.size(); ++idx) {
		const auto& entity = entities[idx];
		const std::string& pk = entity.getPrimaryKey();
		auto v = entity.extractVector(vectorField);
		
		std::vector<uint8_t> serialized = {};

		if (encryptVectors) {
			try {
				EncryptedField<std::vector<float>> enc_field;
				enc_field.encrypt(*v, vectorKeyId_);
				auto fields = entity.getAllFields();
				fields.erase(std::string(vectorField));
				fields["embedding_encrypted"] = enc_field.toBase64();
				serialized = BaseEntity::fromFields(pk, fields).serialize();
			} catch (const std::exception& ex) {
				return Status::Error("addBatch: Vector encryption failed: " + std::string(ex.what()));
			}
		} else if (shouldQuantize) {
			auto status = serializeSq8(entity, vectorField, *v, serialized);
			if (!status.ok) return status;
		} else {
			serialized = entity.serialize();
		}
		
		batch_serialized.push_back(std::move(serialized));
		batch_keys.push_back(makeObjectKey(pk));
		batch_vectors.push_back(std::move(*v));
	}

	// Earlier encrypted direct writes must commit before this batch, otherwise
	// a later flush can overwrite it. Keep the pending batch on failure.
	if (encBatch_) {
		if (!encBatch_->commit()) return Status::Error("addBatch: pending encrypted write commit failed");
		encBatch_.reset();
		encBatchCount_ = 0;
		pendingVectorOwnership_.clear();
	}
	std::optional<uint64_t> nextScopedGeneration;
	std::optional<uint64_t> nextScopedEntryCount;
	std::optional<std::string> nextScopedContentSha256;
	if (scoped_namespace_) {
		if (!scoped_write_guard_) {
			return Status::Error("addBatch: scoped writer lease is unavailable");
		}
		if (scoped_generation_ == std::numeric_limits<uint64_t>::max()) {
			return Status::Error("addBatch: scoped generation is exhausted");
		}
		nextScopedGeneration = scoped_generation_ + 1;
		std::map<std::string, std::optional<std::vector<uint8_t>>> mutations;
		for (size_t i = 0; i < batch_keys.size(); ++i) {
			mutations.insert_or_assign(
				batch_keys[i],
				std::optional<std::vector<uint8_t>>(batch_serialized[i]));
		}
		uint64_t nextEntryCount = 0;
		std::string nextContentSha256;
		const auto manifestStatus = buildScopedManifestState(
			db_, makeScopedVectorPrefix(*scoped_namespace_, objectName_),
			mutations, nextEntryCount, nextContentSha256);
		if (!manifestStatus.ok) return manifestStatus;
		nextScopedEntryCount = nextEntryCount;
		nextScopedContentSha256 = std::move(nextContentSha256);
	}

	// Phase 3 A-6: WriteBatch RAII exception-safety documentation
	// - db_.createWriteBatch() returns std::unique_ptr<WriteBatchWrapper>
	// - WriteBatchWrapper destructor is exception-safe and will rollback on error
	// - Early return: unique_ptr cleanup triggered automatically (SAFE)
	// - Exception throw: unique_ptr cleanup triggered during stack unwinding (SAFE)
	// - Commit failure: Error is checked immediately before scope exit (SAFE)
	// - No manual connection management needed; RocksDB handles atomicity
	// Gap A-6.1: WriteBatch lifecycle safety in vector index batch operations
	auto batch = scoped_namespace_
		? (scoped_write_guard_
			   ? db_.createScopedVectorWriteBatch(*scoped_write_guard_)
			   : nullptr)
		: db_.createWriteBatch();
	if (!batch) return Status::Error("addBatch: failed to create write batch");
	if (nextScopedGeneration) {
		const auto manifestKey =
			makeScopedVectorManifestKey(*scoped_namespace_, objectName_);
		batch->put(makeScopedVectorGenerationKey(manifestKey),
				   encodeScopedVectorGeneration(*nextScopedGeneration));
		const auto manifestValue = makeScopedVectorManifestValue(
			*scoped_namespace_, objectName_, dim_,
			scopedVectorMetricName(metric_), *nextScopedEntryCount,
			*nextScopedContentSha256, scoped_generation_contract_);
		batch->put(
			manifestKey,
			std::vector<uint8_t>(manifestValue.begin(), manifestValue.end()));
	}
	
	for (size_t i = 0; i < batch_keys.size(); ++i) {
		batch->put(batch_keys[i], batch_serialized[i]);
	}
	
	// Commit batch atomically
	if (!batch->commit()) {
		return Status::Error("addBatch: Failed to commit WriteBatch");
	}
	if (nextScopedGeneration) {
		scoped_generation_ = *nextScopedGeneration;
		scoped_entry_count_ = *nextScopedEntryCount;
		scoped_content_sha256_ = *nextScopedContentSha256;
	}
	cache_inconsistent_ = true;
	if (useHnsw_) hnsw_inconsistent_ = true;
	if (ann_backend_) ann_inconsistent_ = true;
	try {
		for (size_t i = 0; i < entities.size(); ++i) {
			const auto& entity = entities[i];
			auto vv = std::move(batch_vectors[i]);
			if (metric_ == Metric::COSINE && !encryptVectors) normalizeL2(vv);
			cache_[entity.getPrimaryKey()] = vv;
			publishHnswAdd_(entity.getPrimaryKey(), vv);
			if (advanced_index_) {
				ann_inconsistent_ = true;
				if (auto status = publishAdvancedFaissAdd_(
						entity.getPrimaryKey(), vv); !status.ok) {
					return Status::Error(
						"addBatch: storage committed; " + status.message);
				}
			}
			if (ann_backend_) {
				const auto id = static_cast<int64_t>(
					assignVectorLabelId(pkToId_, idToPk_, entity.getPrimaryKey()));
				if (!ann_backend_->add(id, vv.data(), static_cast<size_t>(dim_))) {
					return Status::Error("addBatch: storage committed; ANN publication failed");
				}
			}
		}
		if (useHnsw_) hnsw_inconsistent_ = false;
		ann_inconsistent_ = false;
		cache_inconsistent_ = false;
	} catch (const std::exception& ex) {
		return Status::Error("addBatch: storage committed; publication failed: " + std::string(ex.what()));
	} catch (...) {
		return Status::Error("addBatch: storage committed; publication failed");
	}
	
	return Status::OK();
}

/**
 * @brief Update Batch.
 * @param[in] entities Input parameter.
 * @param[in] vectorField Input parameter.
 * @return Return value.
 * @details Calls: empty(), Status::OK(), createWriteBatch(), updateEntity(), THEMIS_WARN(), getPrimaryKey(), commit(), Status::Error().
 */
VectorIndexManager::Status VectorIndexManager::updateBatch(
	const std::vector<BaseEntity>& entities,
	std::string_view vectorField
) {
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (entities.empty()) {
		return Status::OK();
	}
	if (objectName_.empty()) return Status::Error("updateBatch: manager not initialized");
	for (const auto& entity : entities) {
		if (auto validation = validateVectorWrite(entity, vectorField, dim_); !validation.ok) return validation;
	}
	// addBatch validates and serializes before flushing earlier pending writes.
	return addBatch(entities, vectorField);
}

/**
 * @brief Remove Batch.
 * @param[in] pks Input parameter.
 * @return Return value.
 * @details Calls: empty(), Status::OK(), createWriteBatch(), removeByPk(), THEMIS_WARN(), commit(), Status::Error().
 */
VectorIndexManager::Status VectorIndexManager::removeBatch(
	const std::vector<std::string>& pks
) {
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (pending_transaction_publications_ != 0) return Status::Error(
		"removeBatch: transaction publication is pending");
	if (cache_inconsistent_) return Status::Error("removeBatch: vector cache is inconsistent");
	if (ann_inconsistent_) return Status::Error("removeBatch: ANN state is inconsistent");
	if (hnsw_inconsistent_) return Status::Error("removeBatch: HNSW state is inconsistent");
	if (pks.empty()) {
		return Status::OK();
	}
	if (objectName_.empty()) return Status::Error("removeBatch: manager not initialized");
	for (const auto& pk : pks) {
		if (auto status = validateAnnRemoval_(pk); !status.ok) return status;
		if (scoped_namespace_) {
			auto stored = db_.get(makeObjectKey(pk));
			if (!stored) return Status::Error("removeBatch: scoped storage read failed: " + stored.error().message());
			if (stored.value()) {
				try {
					const std::vector<uint8_t> bytes(stored.value()->begin(), stored.value()->end());
					const auto entity = BaseEntity::deserialize(pk, bytes);
					std::optional<std::vector<float>> vector;
					if (auto status = validateScopedEntity_(entity, pk, vector); !status.ok) return status;
				} catch (const std::exception& ex) {
					return Status::Error(std::string("removeBatch: invalid scoped entity: ") + ex.what());
				} catch (...) {
					return Status::Error("removeBatch: invalid scoped entity");
				}
			}
		}
	}
	// A later flush of an earlier direct encrypted add must not resurrect a key.
	if (encBatch_) {
		if (!encBatch_->commit()) return Status::Error("removeBatch: pending encrypted write commit failed");
		encBatch_.reset();
		encBatchCount_ = 0;
		pendingVectorOwnership_.clear();
	}
	std::optional<uint64_t> nextScopedGeneration;
	std::optional<uint64_t> nextScopedEntryCount;
	std::optional<std::string> nextScopedContentSha256;
	if (scoped_namespace_) {
		if (!scoped_write_guard_) {
			return Status::Error("removeBatch: scoped writer lease is unavailable");
		}
		if (scoped_generation_ == std::numeric_limits<uint64_t>::max()) {
			return Status::Error("removeBatch: scoped generation is exhausted");
		}
		nextScopedGeneration = scoped_generation_ + 1;
		std::map<std::string, std::optional<std::vector<uint8_t>>> mutations;
		for (const auto& pk : pks) {
			mutations.insert_or_assign(makeObjectKey(pk), std::nullopt);
		}
		uint64_t nextEntryCount = 0;
		std::string nextContentSha256;
		const auto manifestStatus = buildScopedManifestState(
			db_, makeScopedVectorPrefix(*scoped_namespace_, objectName_),
			mutations, nextEntryCount, nextContentSha256);
		if (!manifestStatus.ok) return manifestStatus;
		nextScopedEntryCount = nextEntryCount;
		nextScopedContentSha256 = std::move(nextContentSha256);
	}
	auto batch = scoped_namespace_
		? (scoped_write_guard_
			   ? db_.createScopedVectorWriteBatch(*scoped_write_guard_)
			   : nullptr)
		: db_.createWriteBatch();
	if (!batch) return Status::Error("removeBatch: failed to create write batch");
	if (nextScopedGeneration) {
		const auto manifestKey =
			makeScopedVectorManifestKey(*scoped_namespace_, objectName_);
		batch->put(makeScopedVectorGenerationKey(manifestKey),
				   encodeScopedVectorGeneration(*nextScopedGeneration));
		const auto manifestValue = makeScopedVectorManifestValue(
			*scoped_namespace_, objectName_, dim_,
			scopedVectorMetricName(metric_), *nextScopedEntryCount,
			*nextScopedContentSha256, scoped_generation_contract_);
		batch->put(
			manifestKey,
			std::vector<uint8_t>(manifestValue.begin(), manifestValue.end()));
	}
	for (const auto& pk : pks) batch->del(makeObjectKey(pk));
	if (!batch->commit()) {
		return Status::Error("removeBatch: Failed to commit WriteBatch");
	}
	if (nextScopedGeneration) {
		scoped_generation_ = *nextScopedGeneration;
		scoped_entry_count_ = *nextScopedEntryCount;
		scoped_content_sha256_ = *nextScopedContentSha256;
	}
	cache_inconsistent_ = true;
	if (useHnsw_) hnsw_inconsistent_ = true;
	if (ann_backend_) ann_inconsistent_ = true;
	try {
		for (const auto& pk : pks) {
			cache_.erase(pk);
			publishHnswRemove_(pk);
			publishAnnRemove_(pk);
		}
		if (useHnsw_) hnsw_inconsistent_ = false;
		ann_inconsistent_ = false;
		cache_inconsistent_ = false;
	} catch (const std::exception& ex) {
		return Status::Error("removeBatch: storage committed; publication failed: " + std::string(ex.what()));
	} catch (...) {
		return Status::Error("removeBatch: storage committed; publication failed");
	}
	return Status::OK();
}

// =============================================================================
// Vector Statistics & Aggregation
// =============================================================================

std::pair<VectorIndexManager::Status, VectorIndexManager::Statistics>
VectorIndexManager::getStatistics() const {
	/**
	 * @brief State Lock.
	 * @param[in] index_state_mutex_ Input parameter.
	 * @return Return value.
	 */
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (cache_inconsistent_) return {Status::Error("getStatistics: vector cache is inconsistent"), {}};
	if (ann_inconsistent_) return {Status::Error("getStatistics: ANN state is inconsistent"), {}};
	if (hnsw_inconsistent_) return {Status::Error("getStatistics: HNSW state is inconsistent"), {}};
	Statistics stats;
	stats.vector_count = cache_.size();
	stats.dimension = dim_;
	stats.metric_name = (metric_ == Metric::L2) ? "L2" : 
	                    (metric_ == Metric::COSINE) ? "COSINE" : "DOT";

	if (cache_.empty()) {
		return {Status::OK(), stats};
	}
	bool encryptVectors = false;
	if (metric_ == Metric::COSINE) {
		if (auto config = readVectorEncryptionSetting(encryptVectors); !config.ok) return {config, stats};
	}

	// Compute pairwise distance statistics (sample-based for large datasets)
	std::vector<float> distances;
	const size_t MAX_SAMPLES = 1000;
	size_t sample_count = std::min(cache_.size(), MAX_SAMPLES);
	
	std::vector<std::string> pks = {};

	pks.reserve(cache_.size());
	for (const auto& [pk, vec] : cache_) {
		pks.push_back(pk);
	}

	// Sample random pairs
	for (size_t i = 0; i < sample_count  && i < pks.size(); ++i) {
		for (size_t j = i + 1; j < std::min(i + 10, pks.size()); ++j) {
			float dist = distance(cache_.at(pks[i]), cache_.at(pks[j]), encryptVectors);
			distances.push_back(dist);
		}
	}

	if (distances.empty()) {
		return {Status::OK(), stats};
	}

	// Calculate statistics
	stats.min_distance = *std::min_element(distances.begin(), distances.end());
	stats.max_distance = *std::max_element(distances.begin(), distances.end());
	
	float sum = 0.0f;
	for (float d : distances) {
		sum += d;
	}
	stats.mean_distance = sum / static_cast<float>(distances.size());
	
	// Standard deviation
	float sq_sum = 0.0f;
	for (float d : distances) {
		float diff = d - stats.mean_distance;
		sq_sum += diff * diff;
	}
	stats.std_dev_distance = std::sqrt(sq_sum / static_cast<float>(distances.size()));

	return {Status::OK(), stats};
}

std::pair<VectorIndexManager::Status, std::vector<float>>
VectorIndexManager::computeCentroid() const {
	/**
	 * @brief State Lock.
	 * @param[in] index_state_mutex_ Input parameter.
	 * @return Return value.
	 */
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (cache_inconsistent_) return {Status::Error("computeCentroid: vector cache is inconsistent"), {}};
	if (ann_inconsistent_) return {Status::Error("computeCentroid: ANN state is inconsistent"), {}};
	if (hnsw_inconsistent_) return {Status::Error("computeCentroid: HNSW state is inconsistent"), {}};
	if (cache_.empty()) {
		return {Status::Error("computeCentroid: No vectors in index"), std::vector<float>()};
	}

	std::vector<float> centroid(static_cast<size_t>(dim_), 0.0f);
	const size_t dim_size = static_cast<size_t>(dim_);
	
	for (const auto& [pk, vec] : cache_) {
		if (vec.size() != static_cast<size_t>(dim_)) {
			continue;
		}
		for (size_t i = 0; i < dim_size; ++i) {
			centroid[i] += vec[i];
		}
	}
	
	// Average
	for (size_t i = 0; i < dim_size; ++i) {
		centroid[i] /= static_cast<float>(cache_.size());
	}
	
	return {Status::OK(), centroid};
}

std::pair<VectorIndexManager::Status, std::vector<float>>
VectorIndexManager::computeVariance() const {
	/**
	 * @brief State Lock.
	 * @param[in] index_state_mutex_ Input parameter.
	 * @return Return value.
	 */
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (cache_inconsistent_) return {Status::Error("computeVariance: vector cache is inconsistent"), {}};
	if (ann_inconsistent_) return {Status::Error("computeVariance: ANN state is inconsistent"), {}};
	if (hnsw_inconsistent_) return {Status::Error("computeVariance: HNSW state is inconsistent"), {}};
	if (cache_.empty()) {
		return {Status::Error("computeVariance: No vectors in index"), std::vector<float>()};
	}

	auto [st, centroid] = computeCentroid();
	if (!st.ok) {
		return {st, std::vector<float>()};
	}

	std::vector<float> variance(static_cast<size_t>(dim_), 0.0f);
	const size_t dim_size = static_cast<size_t>(dim_);
	
	for (const auto& [pk, vec] : cache_) {
		if (vec.size() != static_cast<size_t>(dim_)) {
			continue;
		}
		for (size_t i = 0; i < dim_size; ++i) {
			float diff = vec[i] - centroid[i];
			variance[i] += diff * diff;
		}
	}
	
	// Divide by count
	for (size_t i = 0; i < dim_size; ++i) {
		variance[i] /= static_cast<float>(cache_.size());
	}
	
	return {Status::OK(), variance};
}

std::pair<VectorIndexManager::Status, std::vector<std::string>>
VectorIndexManager::findOutliers([[maybe_unused]] float threshold) const {
	/**
	 * @brief State Lock.
	 * @param[in] index_state_mutex_ Input parameter.
	 * @return Return value.
	 */
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (cache_inconsistent_) return {Status::Error("findOutliers: vector cache is inconsistent"), {}};
	if (ann_inconsistent_) return {Status::Error("findOutliers: ANN state is inconsistent"), {}};
	if (hnsw_inconsistent_) return {Status::Error("findOutliers: HNSW state is inconsistent"), {}};
	if (cache_.empty()) {
		return {Status::OK(), std::vector<std::string>()};
	}
	bool encryptVectors = false;
	if (metric_ == Metric::COSINE) {
		if (auto config = readVectorEncryptionSetting(encryptVectors); !config.ok) return {config, {}};
	}

	auto [st_cent, centroid] = computeCentroid();
	if (!st_cent.ok) {
		return {st_cent, std::vector<std::string>()};
	}

	auto [st_stats, stats] = getStatistics();
	if (!st_stats.ok) {
		return {st_stats, std::vector<std::string>()};
	}

	std::vector<std::string> outliers;
	float outlier_threshold = stats.mean_distance + threshold * stats.std_dev_distance;

	for (const auto& [pk, vec] : cache_) {
		if (vec.size() != static_cast<size_t>(dim_)) {
			continue;
		}
		
		float dist = distance(vec, centroid, encryptVectors);
		if (dist > outlier_threshold) {
			outliers.push_back(pk);
		}
	}

	return {Status::OK(), outliers};
}

/**
 * @brief ===== Vector Quantization Implementation (Feature #7) =====
 * @param[in] enable Input parameter.
 * @param[in] num_subquantizers Input parameter.
 * @return Return value.
 * @details Calls: stateLock(), Status::Error(), THEMIS_INFO(), Status::OK(), std::string(), what(), reset(), clear().
 */

VectorIndexManager::Status VectorIndexManager::enableQuantization(bool enable, int num_subquantizers) {
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (enable) {
		if (dim_ <= 0) {
			return Status::Error("Cannot enable quantization: index not initialized");
		}
		
		if (dim_ % num_subquantizers != 0) {
			return Status::Error("Dimension must be divisible by num_subquantizers");
		}
		
		try {
			ProductQuantizer::Config config;
			config.num_subquantizers = num_subquantizers;
			quantizer_ = std::make_unique<ProductQuantizer>(dim_, config);
			quantization_enabled_ = true;
			
			THEMIS_INFO("VectorIndexManager::enableQuantization - Enabled with {} subquantizers", 
			           num_subquantizers);
			return Status::OK();
		} catch (const std::exception& e) {
			return Status::Error(std::string("Failed to enable quantization: ") + e.what());
		}
	} else {
		quantization_enabled_ = false;
		quantizer_.reset();
		quantized_cache_.clear();
		
		THEMIS_INFO("VectorIndexManager::enableQuantization - Disabled");
		return Status::OK();
	}
}

/**
 * @brief Train Quantizer.
 * @param[in] training_vectors Input parameter.
 * @return Return value.
 * @details Calls: stateLock(), Status::Error(), empty(), reserve(), size(), push_back(), THEMIS_INFO(), train().
 */
VectorIndexManager::Status VectorIndexManager::trainQuantizer(
	const std::vector<std::vector<float>>& training_vectors) {
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (cache_inconsistent_) return Status::Error("trainQuantizer: vector cache is inconsistent");
	
	if (!quantization_enabled_ || !quantizer_) {
		return Status::Error("Quantization not enabled");
	}
	
	std::vector<std::vector<float>> train_data;
	
	if (training_vectors.empty()) {
		// Use existing vectors from cache
		if (cache_.empty()) {
			return Status::Error("No training data available");
		}
		
		train_data.reserve(cache_.size());
		for (const auto& [pk, vec] : cache_) {
			if (vec.size() == static_cast<size_t>(dim_)) {
				train_data.push_back(vec);
			}
		}
		
		THEMIS_INFO("VectorIndexManager::trainQuantizer - Using {} cached vectors for training",
		           train_data.size());
	} else {
		train_data = training_vectors;
		THEMIS_INFO("VectorIndexManager::trainQuantizer - Using {} provided vectors for training",
		           train_data.size());
	}
	
	if (train_data.empty()) {
		return Status::Error("No valid training data");
	}
	
	// Train the quantizer
	auto status = quantizer_->train(train_data);
	if (!status.ok) {
		return Status::Error(std::string("Quantizer training failed: ") + status.message);
	}
	
	// Quantize existing cached vectors
	if (!cache_.empty()) {
		THEMIS_INFO("VectorIndexManager::trainQuantizer - Quantizing {} cached vectors",
		           cache_.size());
		
		for (const auto& [pk, vec] : cache_) {
			if (vec.size() == static_cast<size_t>(dim_)) {
				auto codes = quantizer_->encode(vec);
				if (!codes.empty()) {
					quantized_cache_[pk] = std::move(codes);
				}
			}
		}
	}
	
	THEMIS_INFO("VectorIndexManager::trainQuantizer - Training complete. Compression: {:.1f}x",
	           quantizer_->getCompressionRatio());
	
	return Status::OK();
}

bool VectorIndexManager::isQuantizerTrained() const {
	return quantization_enabled_ && quantizer_ && quantizer_->isTrained();
}

VectorIndexManager::QuantizationStats VectorIndexManager::getQuantizationStats() const {
	/**
	 * @brief State Lock.
	 * @param[in] index_state_mutex_ Input parameter.
	 * @return Return value.
	 */
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	QuantizationStats stats;
	stats.enabled = quantization_enabled_;
	
	if (quantizer_) {
		stats.trained = quantizer_->isTrained();
		stats.num_subquantizers = quantizer_->getNumSubquantizers();
		stats.compression_ratio = quantizer_->getCompressionRatio();
		stats.memory_usage_bytes = quantizer_->getMemoryUsage();
	}
	
	return stats;
}

// ============================================================================
// Rotary Embeddings Support
// ============================================================================

/**
 * @brief Set Rotary Embedding Config.
 * @param[in] config Input parameter.
 * @return Return value.
 * @details Calls: stateLock(), isValid(), Status::Error(), store(), THEMIS_INFO(), logAuditEvent_(), Status::OK(), reset().
 */
VectorIndexManager::Status VectorIndexManager::setRotaryEmbeddingConfig(const RotationConfig& config) {
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (!config.isValid()) {
		return Status::Error("Invalid RotationConfig");
	}
	
	try {
		// Create new rotary embedding instance
		rotary_embedding_ = std::make_unique<RotaryEmbedding>(config);
		rotary_enabled_ = true;
		rotary_positional_rotations_.store(0);
		rotary_relational_rotations_.store(0);
		rotary_query_rotations_.store(0);
		rotary_total_rotation_time_us_.store(0);
		
		THEMIS_INFO("VectorIndexManager::setRotaryEmbeddingConfig - Rotary embeddings enabled: "
		           "dim={}, rotation_pairs={}, base_theta={}, normalize_after={}",
		           config.hidden_dim, config.num_rotation_pairs, config.base_theta, config.normalize_after);
		
		// Log audit event if logger is set
		logAuditEvent_("config", "rotary_embeddings", "enable", config.num_rotation_pairs);
		
		return Status::OK();
	} catch (const std::exception& e) {
		rotary_enabled_ = false;
		rotary_embedding_.reset();
		return Status::Error(std::string("Failed to enable rotary embeddings: ") + e.what());
	}
}

/**
 * @brief Disable Rotary Embedding.
 * @return Return value.
 * @details Calls: stateLock(), Status::Error(), reset(), store(), THEMIS_INFO(), logAuditEvent_(), Status::OK().
 */
VectorIndexManager::Status VectorIndexManager::disableRotaryEmbedding() {
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (!rotary_enabled_ && !rotary_embedding_) {
		return Status::Error("Rotary embeddings not enabled");
	}

	rotary_enabled_ = false;
	rotary_embedding_.reset();
	rotary_positional_rotations_.store(0, std::memory_order_relaxed);
	rotary_relational_rotations_.store(0, std::memory_order_relaxed);
	rotary_query_rotations_.store(0, std::memory_order_relaxed);
	rotary_total_rotation_time_us_.store(0, std::memory_order_relaxed);

	THEMIS_INFO("VectorIndexManager::disableRotaryEmbedding - Rotary embeddings disabled");
	logAuditEvent_("config", "rotary_embeddings", "disable", 0);
	return Status::OK();
}

std::optional<RotationConfig> VectorIndexManager::getRotaryEmbeddingConfig() const {
	/**
	 * @brief State Lock.
	 * @param[in] index_state_mutex_ Input parameter.
	 * @return Return value.
	 */
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (!rotary_enabled_ || !rotary_embedding_) {
		return std::nullopt;
	}
	return rotary_embedding_->getConfig();
}

std::optional<VectorIndexManager::RotaryEmbeddingStats> VectorIndexManager::getRotaryEmbeddingStats() const {
	/**
	 * @brief State Lock.
	 * @param[in] index_state_mutex_ Input parameter.
	 * @return Return value.
	 */
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (!rotary_enabled_ || !rotary_embedding_) {
		return std::nullopt;
	}
	const auto rope_stats = rotary_embedding_->getStats();
	RotaryEmbeddingStats stats;
	stats.total_rotated_entities = rope_stats.total_rotated_entities;
	stats.total_relational_rotations = rope_stats.total_relational_rotations;
	stats.avg_rotation_time_us = rope_stats.avg_rotation_time_us;
	return stats;
}

/**
 * @brief Add Entity With Rotation.
 * @param[in] e Input parameter.
 * @param[in] vectorField Input parameter.
 * @param[in] position Input parameter.
 * @return Return value.
 * @details Calls: stateLock(), Status::Error(), extractVector(), std::string(), std::chrono::steady_clock::now(), rotate(), count(), setField().
 */
VectorIndexManager::Status VectorIndexManager::addEntityWithRotation(
	const BaseEntity& e,
	std::string_view vectorField,
	size_t position
) {
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (!rotary_enabled_ || !rotary_embedding_) {
		return Status::Error("Rotary embeddings not enabled");
	}
	if (auto validation = validateVectorWrite(e, vectorField, dim_); !validation.ok) return validation;
	
	// Extract original vector
	auto vec_opt = e.extractVector(vectorField);
	if (!vec_opt) {
		return Status::Error("Vector field not found or invalid: " + std::string(vectorField));
	}
	
	try {
		const auto rotate_start = std::chrono::steady_clock::now();
		// Apply rotation
		auto rotated = rotary_embedding_->rotate(*vec_opt, position);
		const auto rotate_duration_us = std::chrono::duration_cast<std::chrono::microseconds>(
			std::chrono::steady_clock::now() - rotate_start).count();
		
		// Create new entity with rotated embedding and metadata
		BaseEntity rotated_entity = e;
		rotated_entity.setField(std::string(vectorField), rotated);
		rotated_entity.setField(std::string(vectorField) + "_rotation_pos", 
		                       static_cast<int64_t>(position));
		
		// Store using existing method
		auto status = addEntity(rotated_entity, vectorField);
		
		// Log audit event if logger is set
		if (status.ok) {
			rotary_positional_rotations_.fetch_add(1);
			rotary_total_rotation_time_us_.fetch_add(static_cast<uint64_t>(std::max<int64_t>(rotate_duration_us, 0)));
			logAuditEvent_("vector", e.getPrimaryKey(), "add_with_rotation", position);
		}
		
		return status;
	} catch (const std::exception& e) {
		return Status::Error(std::string("Rotation failed: ") + e.what());
	}
}

/**
 * @brief Add Entity With Relational Rotation.
 * @param[in] e Input parameter.
 * @param[in] vectorField Input parameter.
 * @param[in] relation_type Input parameter.
 * @return Return value.
 * @details Calls: stateLock(), Status::Error(), extractVector(), std::string(), std::chrono::steady_clock::now(), rotateRelational(), count(), setField().
 */
VectorIndexManager::Status VectorIndexManager::addEntityWithRelationalRotation(
	const BaseEntity& e,
	std::string_view vectorField,
	const std::string& relation_type
) {
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (!rotary_enabled_ || !rotary_embedding_) {
		return Status::Error("Rotary embeddings not enabled");
	}
	if (auto validation = validateVectorWrite(e, vectorField, dim_); !validation.ok) return validation;
	
	// Extract original vector
	auto vec_opt = e.extractVector(vectorField);
	if (!vec_opt) {
		return Status::Error("Vector field not found or invalid: " + std::string(vectorField));
	}
	
	try {
		const auto rotate_start = std::chrono::steady_clock::now();
		// Apply relational rotation
		auto rotated = rotary_embedding_->rotateRelational(*vec_opt, relation_type);
		const auto rotate_duration_us = std::chrono::duration_cast<std::chrono::microseconds>(
			std::chrono::steady_clock::now() - rotate_start).count();
		
		// Create new entity with rotated embedding and metadata
		BaseEntity rotated_entity = e;
		rotated_entity.setField(std::string(vectorField), rotated);
		rotated_entity.setField(std::string(vectorField) + "_rotation_type", relation_type);
		
		// Store using existing method
		auto status = addEntity(rotated_entity, vectorField);
		
		// Log audit event if logger is set
		if (status.ok) {
			rotary_relational_rotations_.fetch_add(1);
			rotary_total_rotation_time_us_.fetch_add(static_cast<uint64_t>(std::max<int64_t>(rotate_duration_us, 0)));
			logAuditEvent_("vector", e.getPrimaryKey(), "add_with_relational_rotation", 0);
		}
		
		return status;
	} catch (const std::exception& e) {
		return Status::Error(std::string("Relational rotation failed: ") + e.what());
	}
}

std::pair<VectorIndexManager::Status, std::vector<VectorIndexManager::Result>> 
VectorIndexManager::searchWithRotation(
	const std::vector<float>& query,
	int k,
	size_t query_position,
	const std::vector<std::string>* whitelistPks
) const {
	return searchWithRotation(query, k, query_position, whitelistPks,
							  ::themis::query::RequestContext{}, nullptr);
}

std::pair<VectorIndexManager::Status, std::vector<VectorIndexManager::Result>>
VectorIndexManager::searchWithRotation(
	const std::vector<float>& query,
	int k,
	size_t query_position,
	const std::vector<std::string>* whitelistPks,
	const ::themis::query::RequestContext& request,
	::themis::query::StopReason* stop_reason
) const {
	if (stop_reason) {
		*stop_reason = ::themis::query::StopReason::None;
	}
	const auto stopIfRequested = [&]() {
		const auto reason = request.stopReason();
		if (reason == ::themis::query::StopReason::None) {
			return false;
		}
		if (stop_reason) {
			*stop_reason = reason;
		}
		return true;
	};
	if (stopIfRequested()) {
		return {Status::OK(), {}};
	}

	/**
	 * @brief State Lock.
	 * @param[in] index_state_mutex_ Input parameter.
	 * @return Return value.
	 */
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (stopIfRequested()) {
		return {Status::OK(), {}};
	}
	if (!rotary_enabled_ || !rotary_embedding_) {
		return {Status::Error("Rotary embeddings not enabled"), std::vector<Result>()};
	}
	
	try {
		const auto rotate_start = std::chrono::steady_clock::now();
		// Rotate query vector
		auto rotated_query = rotary_embedding_->rotate(query, query_position);
		if (stopIfRequested()) {
			return {Status::OK(), {}};
		}
		const auto rotate_duration_us = std::chrono::duration_cast<std::chrono::microseconds>(
			std::chrono::steady_clock::now() - rotate_start).count();
		
		// Perform standard search with rotated query
		auto [status, results] = searchKnn(
			rotated_query, static_cast<size_t>(k), whitelistPks,
			request, stop_reason);
		if ((stop_reason &&
			 *stop_reason != ::themis::query::StopReason::None) ||
			stopIfRequested()) {
			return {Status::OK(), {}};
		}
		
		// Log audit event if logger is set
		if (status.ok) {
			rotary_query_rotations_.fetch_add(1);
			rotary_total_rotation_time_us_.fetch_add(static_cast<uint64_t>(std::max<int64_t>(rotate_duration_us, 0)));
			logAuditEvent_("vector", "query", "search_with_rotation",results.size());
		}
		
		return {status, results};
	} catch (const std::exception& e) {
		if (stopIfRequested()) {
			return {Status::OK(), {}};
		}
		return {Status::Error(std::string("Rotation search failed: ") + e.what()), std::vector<Result>()};
	}
}

std::optional<std::vector<float>> VectorIndexManager::getVectorByPk(std::string_view pk) const {
	const auto [status, vector] = readVectorByPk(pk);
	if (!status.ok) THEMIS_ERROR("getVectorByPk: {}", status.message);
	return vector;
}

std::pair<VectorIndexManager::Status, std::optional<std::vector<float>>>
VectorIndexManager::readVectorByPk(std::string_view pk) const {
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (pending_transaction_publications_ != 0) {
		return {
			Status::PublicationPending(
				"vector point read: publication is pending a transaction decision"),
			std::nullopt};
	}
	if (cache_inconsistent_) {
		return {
			Status::Error("vector point read: vector cache is inconsistent"),
			std::nullopt};
	}
	if (ann_inconsistent_) {
		return {
			Status::Error("vector point read: ANN state is inconsistent"),
			std::nullopt};
	}
	if (hnsw_inconsistent_) {
		return {
			Status::Error("vector point read: HNSW state is inconsistent"),
			std::nullopt};
	}
	return readVectorByPk_(pk);
}

std::pair<VectorIndexManager::Status, std::optional<std::vector<float>>>
VectorIndexManager::readVectorByPk(
	const RocksDBWrapper::SnapshotHandle& snapshot,
	std::string_view pk) const {
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (pending_transaction_publications_ != 0) {
		return {
			Status::PublicationPending(
				"vector point read: publication is pending a transaction decision"),
			std::nullopt};
	}
	if (cache_inconsistent_) {
		return {
			Status::Error("vector point read: vector cache is inconsistent"),
			std::nullopt};
	}
	if (ann_inconsistent_) {
		return {
			Status::Error("vector point read: ANN state is inconsistent"),
			std::nullopt};
	}
	if (hnsw_inconsistent_) {
		return {
			Status::Error("vector point read: HNSW state is inconsistent"),
			std::nullopt};
	}
	return readVectorByPk_(snapshot, pk);
}

std::vector<std::string> VectorIndexManager::listPrimaryKeys() const {
	std::lock_guard<std::recursive_mutex> stateLock(index_state_mutex_);
	if (cache_inconsistent_ || ann_inconsistent_ || hnsw_inconsistent_ ||
		pending_transaction_publications_ != 0 ||
		objectName_.empty() || dim_ <= 0) {
		return {};
	}

	std::vector<std::string> keys;
	const auto prefix = scoped_namespace_
		? makeScopedVectorPrefix(*scoped_namespace_, objectName_)
		: KeySchema::makeVectorKey(objectName_, "");
	const auto scan = db_.scanPrefix(prefix, [&](std::string_view key,
	                                                    std::string_view) {
		std::string pk;
		if (scoped_namespace_) {
			if (!decodeScopedVectorKey(key, prefix, pk)) {
				return false;
			}
		} else {
			pk.assign(key.substr(prefix.size()));
		}
		if (!pk.empty()) {
			keys.push_back(std::move(pk));
		}
		return true;
	});
	if (!scan) {
		return {};
	}
	return keys;
}

std::pair<VectorIndexManager::Status, std::optional<std::vector<float>>>
VectorIndexManager::readVectorByPk_(std::string_view pk) const {
	std::string pkStr(pk);
	auto it = cache_.find(pkStr);
	if (it != cache_.end()) {
		return {Status::OK(), it->second};
	}

	if (objectName_.empty() || dim_ <= 0) {
		return {Status::Error("vector point read: manager not initialized"), std::nullopt};
	}
	auto read = db_.get(makeObjectKey(pk));
	if (!read) {
		return {Status::Error("vector point read: " + read.error().message()), std::nullopt};
	}
	if (!read.value()) return {Status::OK(), std::nullopt};

	try {
		BaseEntity e = BaseEntity::deserialize(pkStr, *read.value());
		if (scoped_namespace_) {
			std::optional<std::vector<float>> scopedVector;
			if (auto scopedStatus = validateScopedEntity_(e, pkStr, scopedVector);
				!scopedStatus.ok) {
				return {scopedStatus, std::nullopt};
			}
		}
		std::optional<std::vector<float>> vec;
		if (auto encrypted = e.getField("embedding_encrypted")) {
			const auto* encoded = std::get_if<std::string>(&*encrypted);
			if (!encoded || encoded->empty()) {
				return {Status::Error("vector point read: invalid encrypted vector for pk=" + pkStr), std::nullopt};
			}
			vec = EncryptedField<std::vector<float>>::fromBase64(*encoded).decrypt();
		} else if (auto compressed = experimental::VectorCompressionHelper::decompressVector(e)) {
			vec = std::move(*compressed);
		} else if (auto quantized = e.getField("embedding_q")) {
			const auto* codes = std::get_if<std::vector<uint8_t>>(&*quantized);
			const auto scaleValue = e.getFieldAsDouble("embedding_scale");
			if (!codes || codes->size() != static_cast<size_t>(dim_) || !scaleValue) {
				return {Status::Error("vector point read: invalid quantized vector for pk=" + pkStr), std::nullopt};
			}
			const float scale = static_cast<float>(*scaleValue);
			if (!isFiniteVectorValue(scale) || scale <= 0.0f) {
				return {Status::Error("vector point read: invalid quantization scale for pk=" + pkStr), std::nullopt};
			}
			vec.emplace();
			vec->reserve(codes->size());
			for (const auto code : *codes) {
				const int signedCode = code < 128 ? static_cast<int>(code) : static_cast<int>(code) - 256;
				vec->push_back(static_cast<float>(signedCode) * scale);
			}
		} else {
			vec = e.extractVector("embedding");
		}
		if (!vec || vec->size() != static_cast<size_t>(dim_) ||
		    !std::all_of(vec->begin(), vec->end(), isFiniteVectorValue)) {
			return {Status::Error("vector point read: missing or invalid vector for pk=" + pkStr), std::nullopt};
		}
		// A single point read does not prove that the manager's cache is complete.
		return {Status::OK(), std::move(vec)};
	} catch (const std::exception& ex) {
		return {Status::Error("vector point read: failed to decode pk=" + pkStr + ": " + ex.what()), std::nullopt};
	}
}

std::pair<VectorIndexManager::Status, std::optional<std::vector<float>>>
VectorIndexManager::readVectorByPk_(
	const RocksDBWrapper::SnapshotHandle& snapshot,
	std::string_view pk) const {
	const std::string pkStr(pk);
	if (objectName_.empty() || dim_ <= 0) {
		return {
			Status::Error("vector point read: manager not initialized"),
			std::nullopt};
	}
	auto read = db_.getChecked(
		snapshot, makeObjectKey(pk), 64 * 1024 * 1024);
	if (!read) {
		return {
			Status::Error("vector point read: " + read.error().message()),
			std::nullopt};
	}
	if (!read.value()) return {Status::OK(), std::nullopt};
	try {
		BaseEntity e = BaseEntity::deserialize(pkStr, *read.value());
		if (scoped_namespace_) {
			std::optional<std::vector<float>> scopedVector;
			if (auto status = validateScopedEntity_(e, pkStr, scopedVector);
				!status.ok) {
				return {status, std::nullopt};
			}
		}
		auto vec = e.extractVector("embedding");
		if (!vec || vec->size() != static_cast<size_t>(dim_) ||
			!std::all_of(vec->begin(), vec->end(), isFiniteVectorValue)) {
			return {
				Status::Error(
					"vector point read: missing or invalid vector for pk=" +
					pkStr),
				std::nullopt};
		}
		return {Status::OK(), std::move(vec)};
	} catch (const std::exception& ex) {
		return {
			Status::Error(
				"vector point read: failed to decode pk=" + pkStr + ": " +
				ex.what()),
			std::nullopt};
	}
}

} // namespace themis
