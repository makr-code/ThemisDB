/*
╔═════════════════════════════════════════════════════════════════════╗
║ ThemisDB - Hybrid Database System                                   ║
╠═════════════════════════════════════════════════════════════════════╣
  File:            test_lora_training_snapshot_provenance.cpp
  Description:     WP H – MVCC training-data snapshot provenance:
                   Merkle fingerprint determinism, GC retention pins,
                   snapshot re-verification and adapter metadata signing.
╚═════════════════════════════════════════════════════════════════════╝
*/

#include <gtest/gtest.h>

#include "llm/lora_framework/adapter_provenance.h"
#include "llm/lora_framework/lora_safetensors_package.h"
#include "llm/lora_framework/lora_orchestrator.h"
#include "llm/lora_framework/training_snapshot.h"
#include "llm/multi_lora_manager.h"
#include "security/signing.h"
#include "storage/mvcc_snapshot_pins.h"
#include "storage/mvcc_store.h"
#include "storage/rocksdb_wrapper.h"

#include <nlohmann/json.hpp>
#include <openssl/evp.h>
#include <ggml.h>
#include <gguf.h>
#include <rocksdb/env.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using nlohmann::json;
using themis::HLCTimestamp;
using themis::MVCCSnapshotPinRegistry;
using themis::MVCCStore;
using themis::RocksDBWrapper;
using namespace themis::llm::lora;

namespace {

// ─── Real Ed25519 SigningService (OpenSSL EVP) ──────────────────────────────

class Ed25519SigningService final : public themis::SigningService {
public:
    Ed25519SigningService() {
        EVP_PKEY_CTX* ctx = EVP_PKEY_CTX_new_id(EVP_PKEY_ED25519, nullptr);
        if (ctx && EVP_PKEY_keygen_init(ctx) == 1) EVP_PKEY_keygen(ctx, &key_);
        EVP_PKEY_CTX_free(ctx);
    }
    ~Ed25519SigningService() override { EVP_PKEY_free(key_); }
    Ed25519SigningService(const Ed25519SigningService&) = delete;
    Ed25519SigningService& operator=(const Ed25519SigningService&) = delete;

    themis::SigningResult sign(const std::vector<uint8_t>& data, const std::string& key_id) override {
        themis::SigningResult r;
        if (!key_ || key_id != kKeyId) { r.error = "unknown key"; return r; }
        EVP_MD_CTX* md = EVP_MD_CTX_new();
        size_t len = 0;
        if (md && EVP_DigestSignInit(md, nullptr, nullptr, nullptr, key_) == 1 &&
            EVP_DigestSign(md, nullptr, &len, data.data(), data.size()) == 1) {
            r.signature.resize(len);
            if (EVP_DigestSign(md, r.signature.data(), &len, data.data(), data.size()) == 1) {
                r.signature.resize(len);
                r.algorithm = "Ed25519";
            } else {
                r.signature.clear();
                r.error = "sign failed";
            }
        } else {
            r.error = "sign init failed";
        }
        EVP_MD_CTX_free(md);
        return r;
    }

    bool verify(const std::vector<uint8_t>& data, const std::vector<uint8_t>& sig,
                const std::string& key_id) override {
        if (!key_ || key_id != kKeyId) return false;
        EVP_MD_CTX* md = EVP_MD_CTX_new();
        bool ok = md && EVP_DigestVerifyInit(md, nullptr, nullptr, nullptr, key_) == 1 &&
                  EVP_DigestVerify(md, sig.data(), sig.size(), data.data(), data.size()) == 1;
        EVP_MD_CTX_free(md);
        return ok;
    }

    static constexpr const char* kKeyId = "lora-test-ed25519";

private:
    EVP_PKEY* key_ = nullptr;
};

std::vector<uint8_t> bytes(const std::string& s) { return {s.begin(), s.end()}; }

std::string adapterTensorData() {
    return std::string("\x00\x00\x80\x3f\x00\x00\x00\x40", 8);
}

fs::path uniqueTempDir(const std::string& tag) {
    static std::atomic<int> counter{0};
    auto p = fs::temp_directory_path() /
             ("themis_wph_" + tag + "_" +
              std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "_" +
              std::to_string(counter++));
    fs::create_directories(p);
    return p;
}

std::shared_ptr<RocksDBWrapper> openDb(const fs::path& dir) {
    RocksDBWrapper::Config cfg;
    cfg.db_path = dir.string();
    cfg.enable_wal = false;
    cfg.enable_blobdb = false;
    cfg.level0_file_num_compaction_trigger = 100;
    auto db = std::make_shared<RocksDBWrapper>(cfg);
    if (!db->open()) return nullptr;
    return db;
}

fs::path largestSst(const fs::path& directory) {
    fs::path largest;
    std::uintmax_t largest_size = 0;
    for (const auto& entry : fs::directory_iterator(directory)) {
        if (entry.path().extension() == ".sst" && entry.file_size() > largest_size) {
            largest = entry.path();
            largest_size = entry.file_size();
        }
    }
    return largest;
}

SnapshotRecordRef ref(const std::string& key, uint64_t ts, const std::string& value) {
    return SnapshotRecordRef{"docs", key, ts, sha256Digest(value)};
}

std::string sample(const std::string& in, const std::string& out) {
    return json{{"input", in}, {"output", out}}.dump();
}

// Minimal valid safetensors file: one F32 tensor of 2 elements.
void writeSafetensors(const fs::path& path, const std::map<std::string, std::string>& md,
                      const std::string& data) {
    json h;
    h["lora_A.weight"] = {{"dtype", "F32"}, {"shape", {2}}, {"data_offsets", {0, data.size()}}};
    json m = json::object();
    for (const auto& [k, v] : md) m[k] = v;
    h["__metadata__"] = m;
    std::string header = h.dump();
    while (header.size() % 8 != 0) header.push_back(' ');
    std::ofstream out(path, std::ios::binary);
    uint64_t n = header.size();
    for (int i = 0; i < 8; ++i) out.put(static_cast<char>((n >> (8 * i)) & 0xff));
    out.write(header.data(), static_cast<std::streamsize>(header.size()));
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
}

std::map<std::string, std::string> baseAdapterMetadata(const std::string& tensor_sha) {
    TrainingSnapshotFingerprint fp;
    fp.collection = "docs";
    fp.hlc_ts = 123456789;
    fp.tenant_id = "tenant-a";
    SnapshotSelector sel{"tenant-a", "docs", 10};
    fp.query = sel.canonicalJson();
    fp.query_sha256 = sel.sha256();
    fp.record_count = 3;
    fp.merkle_root = std::string(64, 'a');
    fp.split_seed = 42;
    fp.holdout_fraction = 0.1;
    fp.pinned = true;
    auto md = fp.toMetadata();
    md["themis.adapter.id"] = "support-de";
    md["themis.adapter.method"] = "adalora";
    md["themis.adapter.base_model"] = "llama-3-8b";
    md["themis.base_model.name"] = "llama-3-8b";
    md["themis.adapter.rank"] = "16";
    md[provenance_keys::kTensorSha256] = tensor_sha;
    md["format"] = "pt";  // non-themis key: not signed
    return md;
}

void writeAdapterPackage(const fs::path& directory,
                         const std::map<std::string, std::string>& metadata) {
    fs::create_directories(directory);
    writeSafetensors(directory / "adapter_model.safetensors", metadata, adapterTensorData());
    std::ofstream config(directory / "adapter_config.json", std::ios::binary);
    config << R"({"peft_type":"LORA","r":1,"lora_alpha":1})";
}

bool writeGgufAdapter(const fs::path& path, const json& metadata,
                      bool include_tensors = true, const char* adapter_type = "lora") {
    std::unique_ptr<gguf_context, decltype(&gguf_free)> gguf(gguf_init_empty(), gguf_free);
    ggml_init_params params{1024 * 1024, nullptr, false};
    std::unique_ptr<ggml_context, decltype(&ggml_free)> tensors(ggml_init(params), ggml_free);
    if (!gguf || !tensors) {
        return false;
    }
    gguf_set_val_str(gguf.get(), "general.type", "adapter");
    gguf_set_val_str(gguf.get(), "general.architecture", "llama");
    gguf_set_val_str(gguf.get(), "adapter.type", adapter_type);
    gguf_set_val_f32(gguf.get(), "adapter.lora.alpha", 1.0f);
    for (auto it = metadata.begin(); it != metadata.end(); ++it) {
        if (it.key().rfind("themis.", 0) != 0 || !it.value().is_string()) {
            return false;
        }
        const auto value = it.value().get<std::string>();
        gguf_set_val_str(gguf.get(), it.key().c_str(), value.c_str());
    }
    if (!include_tensors) {
        return gguf_write_to_file(gguf.get(), path.string().c_str(), false);
    }
    auto* a = ggml_new_tensor_2d(tensors.get(), GGML_TYPE_F32, 2, 1);
    auto* b = ggml_new_tensor_2d(tensors.get(), GGML_TYPE_F32, 1, 2);
    if (!a || !b) {
        return false;
    }
    ggml_set_name(a, "blk.0.attn_q.weight.lora_a");
    ggml_set_name(b, "blk.0.attn_q.weight.lora_b");
    gguf_add_tensor(gguf.get(), a);
    gguf_add_tensor(gguf.get(), b);
    return gguf_write_to_file(gguf.get(), path.string().c_str(), false);
}

}  // namespace

TEST(LoRAReleaseGate, RequiresStrictHoldoutImprovementAndConsistentMetrics) {
    TrainingJobRequest request;
    request.require_improvement = true;
    request.require_golden_evaluation = false;
    TrainingJobResult result;
    result.train_loss = 1.4;
    result.eval_loss = 1.2;
    result.eval_perplexity = std::exp(result.eval_loss);
    result.baseline_eval_loss = 1.3;
    result.train_samples = 8;
    result.eval_samples = 2;
    result.slice_metrics = {
        {"global", {{"eval_loss", 1.2},
                    {"baseline_eval_loss", 1.3}}}};

    EXPECT_TRUE(LoRAOrchestrator::trainingReleaseMetricError(request, result).empty());
    EXPECT_TRUE(LoRAOrchestrator::trainingReleaseMetricError(
                    request, result, 1.25).empty());
    EXPECT_NE(LoRAOrchestrator::trainingReleaseMetricError(
                  request, result, result.eval_loss)
                  .find("incumbent regression"),
              std::string::npos);
    auto regressed = result.slice_metrics;
    regressed["global"]["eval_loss"] = 1.35;
    const auto valid_slices = result.slice_metrics;
    result.slice_metrics = regressed;
    EXPECT_NE(LoRAOrchestrator::trainingReleaseMetricError(request, result)
                  .find("golden slice regression"),
              std::string::npos);
    result.slice_metrics = valid_slices;

    request.min_eval_loss_improvement = 0.15;
    EXPECT_NE(LoRAOrchestrator::trainingReleaseMetricError(request, result)
                  .find("required_improvement"),
              std::string::npos);
    request.min_eval_loss_improvement = 0.0;

    result.eval_loss = 1.3;
    result.eval_perplexity = std::exp(result.eval_loss);
    EXPECT_NE(LoRAOrchestrator::trainingReleaseMetricError(request, result)
                  .find("release gate rejected"),
              std::string::npos);
}

TEST(LoRAReleaseGate, RejectsMissingAndNonFiniteQualityEvidence) {
    TrainingJobRequest request;
    request.require_improvement = false;
    request.require_golden_evaluation = false;
    TrainingJobResult result;

    EXPECT_NE(LoRAOrchestrator::trainingReleaseMetricError(request, result)
                  .find("non-finite"),
              std::string::npos);

    result.train_loss = 1.0;
    result.eval_loss = 1.0;
    result.eval_perplexity =
        std::numeric_limits<double>::quiet_NaN();
    result.baseline_eval_loss = 1.1;
    result.train_samples = 2;
    result.eval_samples = 1;
    result.slice_metrics = {
        {"global", {{"eval_loss", 1.0},
                    {"baseline_eval_loss", 1.1}}}};
    EXPECT_NE(LoRAOrchestrator::trainingReleaseMetricError(request, result)
                  .find("non-finite"),
              std::string::npos);

    result.eval_perplexity = std::exp(result.eval_loss);
    result.eval_samples = 0;
    EXPECT_NE(LoRAOrchestrator::trainingReleaseMetricError(request, result)
                  .find("empty train or holdout"),
              std::string::npos);
}

TEST(LoRAReleaseGate, RequiresThemisDbGoldenDatasetIdentityAndSampleCount) {
    TrainingJobRequest request;
    request.require_golden_evaluation = true;
    TrainingJobResult result;
    result.train_loss = 1.4;
    result.eval_loss = 1.1;
    result.eval_perplexity = std::exp(result.eval_loss);
    result.baseline_eval_loss = 1.3;
    result.train_samples = 8;
    result.eval_samples = 1;
    result.slice_metrics = {
        {"domain", {{"eval_loss", 1.1},
                    {"baseline_eval_loss", 1.3}}}};

    EXPECT_NE(LoRAOrchestrator::trainingReleaseMetricError(request, result)
                  .find("golden evaluation dataset"),
              std::string::npos);

    request.evaluation_data.samples.resize(1);
    request.evaluation_dataset_id = "domain-golden";
    request.evaluation_dataset_version = "hlc:merkle";
    result.evaluation_dataset_id = "domain-golden";
    result.evaluation_dataset_version = "hlc:merkle";
    EXPECT_TRUE(
        LoRAOrchestrator::trainingReleaseMetricError(request, result).empty());
}

TEST(LoRACanaryGate, PromotesOnlySufficientStableCandidateTraffic) {
    LoRAOrchestrator::LoRACanaryPolicy policy;
    policy.min_requests = 100;
    policy.max_error_rate = 0.01;
    policy.max_relative_p99_regression = 0.05;
    policy.max_nll_regression = 0.02;
    LoRAOrchestrator::LoRACanaryObservation incumbent{
        120, 1, 100.0, 9.49};
    LoRAOrchestrator::LoRACanaryObservation candidate{
        120, 1, 104.0, 9.50};

    EXPECT_TRUE(
        LoRAOrchestrator::evaluateLoRACanary(
            candidate, incumbent, policy).promote);

    candidate.p99_latency_ms = 110.0;
    EXPECT_FALSE(
        LoRAOrchestrator::evaluateLoRACanary(
            candidate, incumbent, policy).promote);
    candidate.p99_latency_ms = 100.0;
    candidate.request_count = 99;
    EXPECT_FALSE(
        LoRAOrchestrator::evaluateLoRACanary(
            candidate, incumbent, policy).promote);
    candidate.request_count = 120;
    candidate.golden_eval_nll = 9.52;
    EXPECT_FALSE(
        LoRAOrchestrator::evaluateLoRACanary(
            candidate, incumbent, policy).promote);
}

TEST(LoRACanaryGate, EmitsRollbackAuditWhenCandidateIsDenied) {
    LoRAOrchestrator::Config config;
    config.use_multi_lora_manager = false;
    LoRAOrchestrator orchestrator(config);
    bool rollback_event = false;
    orchestrator.registerEventCallback(
        [&](LoRAOrchestrator::EventType type,
            const std::string&, const json& payload) {
            if (type == LoRAOrchestrator::EventType::CanaryRolledBack) {
                rollback_event = payload.contains("decision_reason");
            }
        });
    LoRAOrchestrator::LoRACanaryObservation incumbent{
        120, 0, 100.0, 9.49};
    LoRAOrchestrator::LoRACanaryObservation candidate{
        120, 2, 100.0, 9.49};
    LoRAOrchestrator::LoRACanaryPolicy policy;
    policy.min_requests = 100;
    policy.max_error_rate = 0.01;
    const auto decision = orchestrator.promoteCanary(
        "missing", "v2", candidate, incumbent, policy);
    EXPECT_FALSE(decision.promote);
    EXPECT_TRUE(rollback_event);
}

// ─── Merkle root ────────────────────────────────────────────────────────────

TEST(LoraSnapshotMerkle, DeterministicAndOrderIndependent) {
    std::vector<SnapshotRecordRef> rows = {
        ref("a", 10, "va"), ref("b", 11, "vb"), ref("c", 12, "vc"), ref("d", 13, "vd"), ref("e", 14, "ve")};
    auto r1 = SnapshotMerkleTree::root(rows);
    ASSERT_TRUE(r1.has_value());
    EXPECT_EQ(r1->size(), 64u);
    EXPECT_EQ(*r1, *SnapshotMerkleTree::root(rows));

    std::mt19937 rng(7);
    for (int i = 0; i < 10; ++i) {
        auto shuffled = rows;
        std::shuffle(shuffled.begin(), shuffled.end(), rng);
        EXPECT_EQ(*SnapshotMerkleTree::root(shuffled), *r1);
    }
}

TEST(LoraSnapshotMerkle, SensitiveToEveryLeafField) {
    std::vector<SnapshotRecordRef> rows = {ref("a", 10, "va"), ref("b", 11, "vb"), ref("c", 12, "vc")};
    const auto base = *SnapshotMerkleTree::root(rows);

    auto v = rows; v[1].value_sha256 = sha256Digest("vB");
    EXPECT_NE(*SnapshotMerkleTree::root(v), base);
    auto t = rows; t[1].version_ts = 99;
    EXPECT_NE(*SnapshotMerkleTree::root(t), base);
    auto k = rows; k[1].key = "bb";
    EXPECT_NE(*SnapshotMerkleTree::root(k), base);
    auto c = rows; for (auto& r : c) r.collection = "other";
    EXPECT_NE(*SnapshotMerkleTree::root(c), base);
    auto dropped = rows; dropped.pop_back();
    EXPECT_NE(*SnapshotMerkleTree::root(dropped), base);
}

TEST(LoraSnapshotMerkle, RejectsDuplicateKeysAndHandlesEmpty) {
    std::string err;
    EXPECT_FALSE(SnapshotMerkleTree::root({ref("a", 1, "x"), ref("a", 2, "y")}, &err).has_value());
    EXPECT_FALSE(err.empty());
    auto empty = SnapshotMerkleTree::root({});
    ASSERT_TRUE(empty.has_value());
    EXPECT_EQ(*empty, sha256Hex(""));
}

TEST(LoraSnapshotFingerprint, MetadataRoundTripAndQueryHashBinding) {
    auto md = baseAdapterMetadata(std::string(64, 'b'));
    std::string err;
    auto fp = TrainingSnapshotFingerprint::fromMetadata(md, &err);
    ASSERT_TRUE(fp.has_value()) << err;
    EXPECT_EQ(fp->toMetadata().at(snapshot_keys::kMerkleRoot), md.at(snapshot_keys::kMerkleRoot));
    EXPECT_DOUBLE_EQ(fp->holdout_fraction, 0.1);

    auto bad = md;
    bad[snapshot_keys::kQuerySha256] = std::string(64, '0');
    EXPECT_FALSE(TrainingSnapshotFingerprint::fromMetadata(bad, &err).has_value());
}

TEST(LoraSnapshotFingerprint, RejectsUnscopedAndTamperedSelectors) {
    auto md = baseAdapterMetadata(std::string(64, 'b'));
    auto old = md;
    old.erase(snapshot_keys::kTenantId);
    old[snapshot_keys::kQuery] =
        R"({"collection":"docs","key_prefix":"lora_ds:docs:","limit":10,"order":"key_asc","source":"mvcc","v":1})";
    old[snapshot_keys::kQuerySha256] = sha256Hex(old[snapshot_keys::kQuery]);
    EXPECT_FALSE(TrainingSnapshotFingerprint::fromMetadata(old));
    old[snapshot_keys::kTenantId] = "tenant-a";
    EXPECT_FALSE(TrainingSnapshotFingerprint::fromMetadata(old));
    auto bad = md;
    bad[snapshot_keys::kTenantId] = "tenant-b";
    EXPECT_FALSE(TrainingSnapshotFingerprint::fromMetadata(bad));
    bad = md;
    auto query = json::parse(bad[snapshot_keys::kQuery]);
    query["tenant_id"] = "tenant-b";
    bad[snapshot_keys::kQuery] = query.dump();
    bad[snapshot_keys::kQuerySha256] = sha256Hex(bad[snapshot_keys::kQuery]);
    EXPECT_FALSE(TrainingSnapshotFingerprint::fromMetadata(bad));
    EXPECT_THROW((void)SnapshotSelector::keyPrefixFor("", "docs"), std::invalid_argument);
    EXPECT_FALSE((SnapshotSelector{"", "docs", 10}).validate());
    EXPECT_THROW((TrainingSnapshotReader(nullptr, "")), std::invalid_argument);
    EXPECT_NE(SnapshotSelector::keyPrefixFor("a:b", "c"),
              SnapshotSelector::keyPrefixFor("a", "b_c"));
    EXPECT_NE(SnapshotSelector::keyPrefixFor("a", "b"),
              SnapshotSelector::keyPrefixFor("a", "b_c"));
    EXPECT_NE(SnapshotSelector::keyPrefixFor("a", "b").rfind(
                  SnapshotSelector::keyPrefixFor("a", "b_c"), 0), 0u);
    EXPECT_NE(SnapshotSelector::keyPrefixFor("a", "b_c").rfind(
                  SnapshotSelector::keyPrefixFor("a", "b"), 0), 0u);
    EXPECT_NE(SnapshotSelector::keyPrefixFor("a", "b").rfind("lora_ds:", 0), 0u);
}

// ─── GC victim selection with pins ─────────────────────────────────────────

TEST(MvccSnapshotPins, SelectGcVictimsHonoursPins) {
    std::vector<HLCTimestamp> ts = {HLCTimestamp(10), HLCTimestamp(20), HLCTimestamp(30), HLCTimestamp(40)};
    auto none = MVCCStore::selectGcVictims(ts, HLCTimestamp(35), 1, {});
    EXPECT_EQ(none, (std::vector<size_t>{0, 1, 2}));

    // Pin at 25 protects the version visible at 25, i.e. ts=20.
    auto pinned = MVCCStore::selectGcVictims(ts, HLCTimestamp(35), 1, {HLCTimestamp(25)});
    EXPECT_EQ(pinned, (std::vector<size_t>{0, 2}));

    // Pin exactly on a version protects it; pin before all versions protects nothing.
    auto exact = MVCCStore::selectGcVictims(ts, HLCTimestamp(35), 1, {HLCTimestamp(10), HLCTimestamp(5)});
    EXPECT_EQ(exact, (std::vector<size_t>{1, 2}));
}

TEST(MvccSnapshotPins, ConditionalReleaseMatchesExactOwnerPrefixBytes) {
    MVCCSnapshotPinRegistry pins;
    const std::string owner("owner\0suffix", 12);
    const auto pin = pins.acquire(HLCTimestamp(10), owner);
    ASSERT_TRUE(pin);
    EXPECT_FALSE(pins.releaseIfOwnerStartsWith(pin->lease_id, ""));
    EXPECT_FALSE(pins.releaseIfOwnerStartsWith(pin->lease_id, "other"));
    EXPECT_FALSE(pins.releaseIfOwnerStartsWith(pin->lease_id, "owner-extra"));
    EXPECT_TRUE(pins.find(pin->lease_id));
    EXPECT_TRUE(pins.releaseIfOwnerStartsWith(pin->lease_id, std::string_view(owner.data(), 6)));
    EXPECT_FALSE(pins.release(pin->lease_id));
}

class MvccSnapshotStoreTest : public ::testing::Test {
protected:
    void SetUp() override {
        dir_ = uniqueTempDir("store");
        db_ = openDb(dir_ / "db");
        ASSERT_TRUE(db_);
        store_ = std::make_shared<MVCCStore>(db_);
        pins_ = std::make_shared<MVCCSnapshotPinRegistry>(db_);
        store_->setSnapshotPinRegistry(pins_);
    }
    void TearDown() override {
        store_.reset();
        pins_.reset();
        db_.reset();
        std::error_code ec;
        fs::remove_all(dir_, ec);
    }

    std::size_t versionCount(const std::string& key) {
        std::size_t n = 0;
        store_->scanVersions(key, [&](const MVCCStore::VersionEntry&) { ++n; return true; });
        return n;
    }

    fs::path dir_;
    std::shared_ptr<RocksDBWrapper> db_;
    std::shared_ptr<MVCCStore> store_;
    std::shared_ptr<MVCCSnapshotPinRegistry> pins_;
};

TEST_F(MvccSnapshotStoreTest, TenantIsolationAndDirectCallerFailClosed) {
    const SnapshotSelector a{"tenant-a", "docs", 10};
    const SnapshotSelector b{"tenant-b", "docs", 10};
    store_->putWithTimestamp(a.keyPrefix() + "same", bytes(sample("a", "one")), HLCTimestamp(10));
    store_->putWithTimestamp(b.keyPrefix() + "same", bytes(sample("b", "two")), HLCTimestamp(10));
    store_->putWithTimestamp("lora_ds:docs:old", bytes(sample("old", "old")), HLCTimestamp(10));
    store_->putWithTimestamp("lora_ds:v2:74656e616e742d61:646f6373:forged",
                             bytes(sample("old", "old")), HLCTimestamp(10));
    TrainingSnapshotReader ar(store_, "tenant-a");
    TrainingSnapshotReader br(store_, "tenant-b");
    auto ra = ar.readAt(a, HLCTimestamp(20), 1, 0.1, false);
    auto rb = br.readAt(b, HLCTimestamp(20), 1, 0.1, false);
    ASSERT_TRUE(ra.ok) << ra.error;
    ASSERT_TRUE(rb.ok) << rb.error;
    ASSERT_EQ(ra.rows.size(), 1u);
    ASSERT_EQ(rb.rows.size(), 1u);
    EXPECT_EQ(ra.rows[0]["input"], "a");
    EXPECT_EQ(rb.rows[0]["input"], "b");
    EXPECT_NE(ra.fingerprint.query_sha256, rb.fingerprint.query_sha256);
    EXPECT_FALSE(ar.readAt(b, HLCTimestamp(20), 1, 0.1, false).ok);
    EXPECT_FALSE(ar.capture(b, 1, 0.1, "wrong-tenant").ok);
    EXPECT_FALSE(br.verify(ra.fingerprint, true, "wrong-tenant").ok);
    auto tampered = ra.fingerprint;
    tampered.query = b.canonicalJson();
    tampered.query_sha256 = sha256Hex(tampered.query);
    EXPECT_FALSE(ar.verify(tampered, true, "tampered").ok);
    tampered = ra.fingerprint;
    tampered.query = R"({"collection":"docs","key_prefix":"lora_ds:docs:","limit":10,"order":"key_asc","source":"mvcc","v":1})";
    tampered.query_sha256 = sha256Hex(tampered.query);
    EXPECT_FALSE(ar.verify(tampered, true, "old").ok);
    EXPECT_TRUE(pins_->list().empty());

    LoRAOrchestrator::Config config;
    config.use_multi_lora_manager = false;
    LoRAOrchestrator orchestrator(config);
    orchestrator.setTrainingSnapshotReader(std::make_shared<TrainingSnapshotReader>(store_, "tenant-a"));
    for (const auto& tenant : {std::string{}, std::string{"tenant-b"}}) {
        const auto job = orchestrator.getJob(orchestrator.createAdapterFromSnapshot("adapter", tenant, "docs", 10));
        ASSERT_TRUE(job);
        EXPECT_EQ(job->status, LoRAOrchestrator::JobStatus::Failed);
        EXPECT_NE(job->error_message.find("tenant mismatch"), std::string::npos);
    }
    LoRAOrchestrator::RegenerationTarget target;
    target.adapter_id = "target";
    const auto job = orchestrator.getJob(orchestrator.regenerateAdapter("source", target));
    ASSERT_TRUE(job);
    EXPECT_EQ(job->status, LoRAOrchestrator::JobStatus::Failed);
    EXPECT_NE(job->error_message.find("tenant-scoped adapter registry"), std::string::npos);
    EXPECT_TRUE(pins_->list().empty());
}

TEST_F(MvccSnapshotStoreTest, RejectsSnapshotWhenDatasetValidationSkipsFingerprintRecords) {
    const std::string prefix = SnapshotSelector::keyPrefixFor("tenant-a", "docs");
    store_->putWithTimestamp(prefix + "valid-1", bytes(sample("q1", "answer-1")), HLCTimestamp(10));
    store_->putWithTimestamp(prefix + "valid-2", bytes(sample("q2", "answer-2")), HLCTimestamp(11));
    store_->putWithTimestamp(prefix + "invalid", bytes(json{{"input", "q3"}}.dump()), HLCTimestamp(12));

    LoRAOrchestrator::Config config;
    config.use_multi_lora_manager = false;
    LoRAOrchestrator orchestrator(config);
    orchestrator.setTrainingSnapshotReader(std::make_shared<TrainingSnapshotReader>(store_, "tenant-a"));

    const auto job_id = orchestrator.createAdapterFromSnapshot("incomplete", "tenant-a", "docs", 10);
    const auto job = orchestrator.getJob(job_id);

    ASSERT_TRUE(job);
    EXPECT_EQ(job->status, LoRAOrchestrator::JobStatus::Failed);
    EXPECT_NE(job->error_message.find(
                  "excluded records from the fingerprinted training input"),
              std::string::npos);
    EXPECT_TRUE(pins_->list().empty());
}

TEST_F(MvccSnapshotStoreTest, PinnedSnapshotBlocksGcOfNeededVersions) {
    const std::string key = SnapshotSelector::keyPrefixFor("tenant-a", "docs") + "r1";
    store_->putWithTimestamp(key, bytes(sample("q", "v1")), HLCTimestamp(1000));
    store_->putWithTimestamp(key, bytes(sample("q", "v2")), HLCTimestamp(2000));
    store_->putWithTimestamp(key, bytes(sample("q", "v3")), HLCTimestamp(3000));

    auto pin = pins_->acquire(HLCTimestamp(1500), "test");
    ASSERT_TRUE(pin.has_value());
    EXPECT_TRUE(pins_->isPinned(HLCTimestamp(1500)));

    EXPECT_EQ(store_->gcVersionsBefore(key, HLCTimestamp(5000)), 1u);  // only v2 removable
    auto at = store_->getVersionAtTimestamp(key, HLCTimestamp(1500));
    ASSERT_TRUE(at);
    ASSERT_TRUE(at->has_value());
    EXPECT_EQ(at->value().timestamp.value, 1000u);

    EXPECT_EQ(store_->deleteVersions(key, {HLCTimestamp(1000)}), 0u);
    EXPECT_EQ(versionCount(key), 2u);

    ASSERT_TRUE(pins_->release(pin->lease_id));
    EXPECT_EQ(store_->gcVersionsBefore(key, HLCTimestamp(5000)), 1u);
    EXPECT_EQ(versionCount(key), 1u);
}

TEST_F(MvccSnapshotStoreTest, RegistryCannotBeReplacedOrDetachedDuringGc) {
    const std::string key = SnapshotSelector::keyPrefixFor("tenant-a", "docs") + "registry";
    store_->putWithTimestamp(key, bytes(sample("q", "v1")), HLCTimestamp(1000));
    store_->putWithTimestamp(key, bytes(sample("q", "v2")), HLCTimestamp(2000));
    auto pin = pins_->acquire(HLCTimestamp(1500), "test");
    ASSERT_TRUE(pin);
    auto replacement = std::make_shared<MVCCSnapshotPinRegistry>();
    std::promise<void> start;
    auto gate = start.get_future().share();
    auto gc = std::async(std::launch::async, [&] {
        gate.wait();
        for (int i = 0; i < 100; ++i) {
            store_->gcVersionsBefore(key, HLCTimestamp(5000));
        }
    });
    start.set_value();
    for (int i = 0; i < 100; ++i) {
        EXPECT_THROW(store_->setSnapshotPinRegistry(replacement), std::logic_error);
        EXPECT_THROW(store_->setSnapshotPinRegistry(nullptr), std::logic_error);
    }
    gc.get();
    EXPECT_NO_THROW(store_->setSnapshotPinRegistry(pins_));
    auto version = store_->getVersionAtTimestamp(key, HLCTimestamp(1500));
    ASSERT_TRUE(version);
    ASSERT_TRUE(version->has_value());
    EXPECT_EQ(version->value().timestamp.value, 1000u);
    EXPECT_TRUE(pins_->release(pin->lease_id));
}

TEST_F(MvccSnapshotStoreTest, InitialBindingAndGcObservationAreSerialized) {
    auto observed_db = openDb(dir_ / "observed");
    ASSERT_TRUE(observed_db);
    auto observed = std::make_shared<MVCCStore>(observed_db);
    observed->gcVersionsBefore("no-versions", HLCTimestamp(5000));
    auto late_registry = std::make_shared<MVCCSnapshotPinRegistry>();
    EXPECT_THROW(observed->setSnapshotPinRegistry(late_registry), std::logic_error);
    EXPECT_NO_THROW(observed->setSnapshotPinRegistry(nullptr));

    for (int i = 0; i < 8; ++i) {
        auto race_db = openDb(dir_ / ("race-" + std::to_string(i)));
        ASSERT_TRUE(race_db);
        auto store = std::make_shared<MVCCStore>(race_db);
        auto gc_store = std::make_shared<MVCCStore>(race_db);
        auto registry = std::make_shared<MVCCSnapshotPinRegistry>();
        std::promise<void> start;
        auto gate = start.get_future().share();
        auto gc = std::async(std::launch::async, [&] {
            gate.wait();
            gc_store->gcVersionsBefore("no-versions", HLCTimestamp(5000));
        });
        start.set_value();
        bool attached = true;
        try {
            store->setSnapshotPinRegistry(registry);
        } catch (const std::logic_error&) {
            attached = false;
        }
        gc.get();
        EXPECT_EQ(store->snapshotPinRegistry(), attached ? registry : nullptr);
        EXPECT_EQ(gc_store->snapshotPinRegistry(), attached ? registry : nullptr);
        if (!attached) {
            EXPECT_THROW(store->setSnapshotPinRegistry(registry), std::logic_error);
        }
    }
}

TEST_F(MvccSnapshotStoreTest, RegistryIsSharedAcrossStoresOnSameWrapper) {
    auto other = std::make_shared<MVCCStore>(db_);
    EXPECT_EQ(other->snapshotPinRegistry(), pins_);
    EXPECT_NO_THROW(other->setSnapshotPinRegistry(pins_));
    auto replacement = std::make_shared<MVCCSnapshotPinRegistry>();
    EXPECT_THROW(other->setSnapshotPinRegistry(replacement), std::logic_error);
    EXPECT_THROW(other->setSnapshotPinRegistry(nullptr), std::logic_error);

    const std::string key = SnapshotSelector::keyPrefixFor("tenant-a", "docs") + "shared";
    store_->putWithTimestamp(key, bytes(sample("q", "old")), HLCTimestamp(1000));
    store_->putWithTimestamp(key, bytes(sample("q", "new")), HLCTimestamp(2000));
    const auto pin = pins_->acquire(HLCTimestamp(1500), "shared-test");
    ASSERT_TRUE(pin);
    EXPECT_EQ(other->gcVersionsBefore(key, HLCTimestamp(5000)), 0u);
    const auto version = other->getVersionAtTimestamp(key, HLCTimestamp(1500));
    ASSERT_TRUE(version);
    ASSERT_TRUE(version->has_value());
    EXPECT_EQ(version->value().timestamp.value, 1000u);
    EXPECT_TRUE(pins_->release(pin->lease_id));
}

TEST_F(MvccSnapshotStoreTest, ExpiredRegistryFailsClosedForOtherStores) {
    auto isolated = openDb(dir_ / "expired");
    ASSERT_TRUE(isolated);
    std::string lease;
    {
        auto first = std::make_shared<MVCCStore>(isolated);
        auto registry = std::make_shared<MVCCSnapshotPinRegistry>(isolated);
        first->setSnapshotPinRegistry(registry);
        auto pin = registry->acquire(HLCTimestamp(1500), "expired-test");
        ASSERT_TRUE(pin);
        lease = pin->lease_id;
    }
    auto other = std::make_shared<MVCCStore>(isolated);
    EXPECT_THROW(other->gcVersionsBefore("some-key", HLCTimestamp(5000)), std::logic_error);
    auto recovered = std::make_shared<MVCCSnapshotPinRegistry>(isolated);
    EXPECT_TRUE(recovered->find(lease));
    EXPECT_THROW(other->setSnapshotPinRegistry(recovered), std::logic_error);
    EXPECT_TRUE(recovered->release(lease));
}

TEST_F(MvccSnapshotStoreTest, ConcurrentPersistentRegistryConstructionHasOneWinner) {
    auto isolated = openDb(dir_ / "registry-construction");
    ASSERT_TRUE(isolated);
    std::promise<void> start;
    auto gate = start.get_future().share();
    std::vector<std::future<std::shared_ptr<MVCCSnapshotPinRegistry>>> attempts;
    for (int i = 0; i < 8; ++i) {
        attempts.push_back(std::async(std::launch::async, [isolated, gate] {
            gate.wait();
            try {
                return std::make_shared<MVCCSnapshotPinRegistry>(isolated);
            } catch (const std::logic_error&) {
                return std::shared_ptr<MVCCSnapshotPinRegistry>{};
            }
        }));
    }
    start.set_value();
    std::vector<std::shared_ptr<MVCCSnapshotPinRegistry>> winners;
    for (auto& attempt : attempts) {
        if (auto registry = attempt.get()) winners.push_back(std::move(registry));
    }
    ASSERT_EQ(winners.size(), 1u);
    winners.clear();
    EXPECT_NO_THROW(MVCCSnapshotPinRegistry recovered(isolated));
}

TEST_F(MvccSnapshotStoreTest, LastRegistryReleaseRacesRejectedBinding) {
    for (int i = 0; i < 8; ++i) {
        auto isolated = openDb(dir_ / ("last-release-" + std::to_string(i)));
        ASSERT_TRUE(isolated);
        auto first = std::make_shared<MVCCStore>(isolated);
        auto other = std::make_shared<MVCCStore>(isolated);
        auto registry = std::make_shared<MVCCSnapshotPinRegistry>(isolated);
        first->setSnapshotPinRegistry(registry);
        auto replacement = std::make_shared<MVCCSnapshotPinRegistry>();
        std::promise<void> start;
        auto gate = start.get_future().share();
        auto release = std::async(std::launch::async,
                                  [first = std::move(first), registry = std::move(registry), gate]() mutable {
            gate.wait();
            first.reset();
            registry.reset();
        });
        auto bind = std::async(std::launch::async, [other, replacement, gate] {
            gate.wait();
            try {
                other->setSnapshotPinRegistry(replacement);
                return false;
            } catch (const std::logic_error&) {
                return true;
            }
        });
        start.set_value();
        release.get();
        EXPECT_TRUE(bind.get());
        EXPECT_THROW(other->snapshotPinRegistry(), std::logic_error);
    }
}

TEST_F(MvccSnapshotStoreTest, FreshTimestampAndPinAreAtomicWithGc) {
    const std::string key = SnapshotSelector::keyPrefixFor("tenant-a", "docs") + "fresh";
    store_->putWithTimestamp(key, bytes(sample("q", "old")), HLCTimestamp(1000));
    store_->putWithTimestamp(key, bytes(sample("q", "new")), HLCTimestamp(2000));
    std::promise<void> entered;
    std::promise<void> resume;
    auto can_resume = resume.get_future().share();
    auto capture = std::async(std::launch::async, [&] {
        return pins_->acquireFresh([&] {
            entered.set_value();
            can_resume.wait();
            return HLCTimestamp(1500);
        }, "fresh-test");
    });
    entered.get_future().wait();
    std::promise<void> deleting;
    auto started = deleting.get_future();
    auto deletion = std::async(std::launch::async, [&] {
        deleting.set_value();
        return store_->deleteVersions(key, {HLCTimestamp(1000)});
    });
    started.wait();
    const auto state = deletion.wait_for(std::chrono::milliseconds(300));
    resume.set_value();
    const auto pin = capture.get();
    const auto deleted = deletion.get();
    EXPECT_EQ(state, std::future_status::timeout);
    ASSERT_TRUE(pin);
    EXPECT_EQ(pin->ts.value, 1500u);
    EXPECT_EQ(deleted, 0u);
    EXPECT_TRUE(pins_->release(pin->lease_id));
    EXPECT_THROW(pins_->acquireFresh({}, "invalid"), std::invalid_argument);
    EXPECT_THROW(pins_->acquireFresh([]() -> HLCTimestamp {
        throw std::runtime_error("clock failure");
    }, "invalid"), std::runtime_error);
    EXPECT_TRUE(pins_->list().empty());
}

TEST_F(MvccSnapshotStoreTest, PinsArePersistedAcrossRegistryInstances) {
    auto pin = pins_->acquire(HLCTimestamp(4242), "lora:adapter-x");
    ASSERT_TRUE(pin.has_value());
    EXPECT_THROW(MVCCSnapshotPinRegistry duplicate(db_), std::logic_error);
    store_.reset();
    pins_.reset();
    db_->close();
    db_.reset();
    db_ = openDb(dir_ / "db");
    ASSERT_TRUE(db_);
    {
        MVCCSnapshotPinRegistry reloaded(db_);
        auto found = reloaded.find(pin->lease_id);
        ASSERT_TRUE(found.has_value());
        EXPECT_EQ(found->ts.value, 4242u);
        EXPECT_EQ(found->owner, "lora:adapter-x");
        ASSERT_TRUE(reloaded.release(pin->lease_id));
    }
    MVCCSnapshotPinRegistry again(db_);
    EXPECT_FALSE(again.find(pin->lease_id).has_value());
}

TEST_F(MvccSnapshotStoreTest, ReaderPinsAreTenantScopedAndPersistAcrossRestart) {
    std::string a_id;
    std::string b_id;
    std::string legacy_id;
    {
        TrainingSnapshotReader a(store_, "a");
        TrainingSnapshotReader b(store_, "a:b");
        // A crafted owner suffix cannot move a pin into B's namespace.
        const auto cap_a = a.capture(SnapshotSelector{"a", "docs", 10}, 1, 0.1, "b:attacker");
        const auto cap_b = b.capture(SnapshotSelector{"a:b", "docs", 10}, 1, 0.1, "");
        ASSERT_TRUE(cap_a.ok) << cap_a.error;
        ASSERT_TRUE(cap_b.ok) << cap_b.error;
        ASSERT_TRUE(cap_a.lease_id);
        ASSERT_TRUE(cap_b.lease_id);
        a_id = *cap_a.lease_id;
        b_id = *cap_b.lease_id;
        const auto owner_a = pins_->find(a_id);
        const auto owner_b = pins_->find(b_id);
        ASSERT_TRUE(owner_a);
        ASSERT_TRUE(owner_b);
        EXPECT_EQ(owner_a->owner, "lora-training-snapshot:v1:61:b:attacker");
        EXPECT_EQ(owner_b->owner, "lora-training-snapshot:v1:613a62:");
        const auto legacy = pins_->acquire(HLCTimestamp(4242), "lora:adapter-x");
        ASSERT_TRUE(legacy);
        legacy_id = legacy->lease_id;
        EXPECT_FALSE(a.releasePin(b_id));
        EXPECT_FALSE(b.releasePin(a_id));
        const auto verified = a.verify(cap_a.fingerprint, true, "verify");
        ASSERT_TRUE(verified.ok) << verified.error;
        ASSERT_TRUE(verified.lease_id);
        EXPECT_FALSE(b.releasePin(*verified.lease_id));
        EXPECT_TRUE(a.releasePin(*verified.lease_id));
        const auto global = a.verify(cap_a.fingerprint, true, "global-release");
        ASSERT_TRUE(global.ok) << global.error;
        ASSERT_TRUE(global.lease_id);
        EXPECT_TRUE(pins_->release(*global.lease_id));
        EXPECT_FALSE(a.releasePin(legacy_id));
        EXPECT_FALSE(b.releasePin(legacy_id));
        EXPECT_FALSE(pins_->releaseIfOwnerStartsWith(a_id, ""));
        ASSERT_TRUE(pins_->find(a_id));
        ASSERT_TRUE(pins_->find(b_id));
        ASSERT_TRUE(pins_->find(legacy_id));
    }
    store_.reset();
    pins_.reset();
    db_->close();
    db_.reset();
    db_ = openDb(dir_ / "db");
    ASSERT_TRUE(db_);
    pins_ = std::make_shared<MVCCSnapshotPinRegistry>(db_);
    store_ = std::make_shared<MVCCStore>(db_);
    store_->setSnapshotPinRegistry(pins_);
    {
        TrainingSnapshotReader a(store_, "a");
        TrainingSnapshotReader another_a(store_, "a");
        TrainingSnapshotReader b(store_, "a:b");
        EXPECT_FALSE(a.releasePin(b_id));
        EXPECT_FALSE(b.releasePin(a_id));
        EXPECT_FALSE(a.releasePin(legacy_id));
        ASSERT_TRUE(another_a.releasePin(a_id));
        EXPECT_FALSE(a.releasePin(a_id));
        ASSERT_TRUE(b.releasePin(b_id));
        // The global API remains available for privileged legacy cleanup.
        ASSERT_TRUE(pins_->release(legacy_id));
    }
    store_.reset();
    pins_.reset();
    db_->close();
    db_.reset();
    db_ = openDb(dir_ / "db");
    ASSERT_TRUE(db_);
    pins_ = std::make_shared<MVCCSnapshotPinRegistry>(db_);
    EXPECT_FALSE(pins_->find(a_id));
    EXPECT_FALSE(pins_->find(b_id));
    EXPECT_FALSE(pins_->find(legacy_id));
}

TEST_F(MvccSnapshotStoreTest, FailedCaptureCleansOnlyItsOwnPin) {
    const SnapshotSelector a{"tenant-a", "docs", 10};
    const SnapshotSelector b{"tenant-b", "docs", 10};
    store_->put(a.keyPrefix() + "bad", bytes("invalid-json"));
    TrainingSnapshotReader reader_a(store_, "tenant-a");
    TrainingSnapshotReader reader_b(store_, "tenant-b");
    const auto other = reader_b.capture(b, 1, 0.1, "other");
    ASSERT_TRUE(other.ok) << other.error;
    ASSERT_TRUE(other.lease_id);
    const auto failed = reader_a.capture(a, 1, 0.1, "failed");
    EXPECT_FALSE(failed.ok);
    EXPECT_EQ(failed.code, SnapshotErrorCode::InvalidRecord);
    EXPECT_FALSE(failed.lease_id);
    ASSERT_EQ(pins_->list().size(), 1u);
    EXPECT_TRUE(pins_->find(*other.lease_id));
    EXPECT_TRUE(reader_b.releasePin(*other.lease_id));
}

TEST_F(MvccSnapshotStoreTest, RejectedJobCleansOnlyItsTenantPin) {
    const SnapshotSelector a{"tenant-a", "docs", 10};
    const SnapshotSelector b{"tenant-b", "docs", 10};
    store_->put(a.keyPrefix() + "one", bytes(sample("in", "out")));
    store_->put(a.keyPrefix() + "two", bytes(sample("in2", "out2")));
    TrainingSnapshotReader reader_b(store_, "tenant-b");
    const auto other = reader_b.capture(b, 1, 0.1, "other");
    ASSERT_TRUE(other.ok) << other.error;
    ASSERT_TRUE(other.lease_id);
    LoRAOrchestrator::Config config;
    config.use_multi_lora_manager = false;
    LoRAOrchestrator orchestrator(config);
    orchestrator.setTrainingSnapshotReader(std::make_shared<TrainingSnapshotReader>(store_, "tenant-a"));
    const auto job = orchestrator.getJob(orchestrator.createAdapterFromSnapshot("pin-test", "tenant-a", "docs", 10));
    ASSERT_TRUE(job);
    EXPECT_EQ(job->status, LoRAOrchestrator::JobStatus::Failed);
    EXPECT_NE(job->error_message.find("no training backend"), std::string::npos);
    EXPECT_FALSE(job->metadata.contains("snapshot_unreleased_lease_id"));
    ASSERT_EQ(pins_->list().size(), 1u);
    EXPECT_TRUE(pins_->find(*other.lease_id));
    EXPECT_TRUE(reader_b.releasePin(*other.lease_id));
}

TEST_F(MvccSnapshotStoreTest, DelayedTransactionCanCommitAfterSnapshotVerification) {
    const auto prefix = SnapshotSelector::keyPrefixFor("tenant-a", "docs");
    store_->put(prefix + "a", bytes(sample("first", "answer")));
    auto txn = db_->beginTransaction();
    ASSERT_TRUE(txn);
    ASSERT_TRUE(txn->isActive());
    const auto pending_ts = store_->putInTxn(*txn, prefix + "b", bytes(sample("late", "answer")));

    TrainingSnapshotReader reader(store_, "tenant-a");
    const auto captured = reader.capture(SnapshotSelector{"tenant-a", "docs", 10}, 1, 0.1, "delayed");
    ASSERT_TRUE(captured.ok) << captured.error;
    ASSERT_TRUE(captured.lease_id);
    EXPECT_LE(pending_ts.value, captured.fingerprint.hlc_ts);
    EXPECT_EQ(captured.fingerprint.record_count, 1u);
    EXPECT_TRUE(reader.verify(captured.fingerprint, false, {}).ok);

    ASSERT_TRUE(txn->commit());
    const auto after_commit = reader.verify(captured.fingerprint, false, {});
    EXPECT_FALSE(after_commit.ok);
    EXPECT_EQ(after_commit.code, SnapshotErrorCode::FingerprintMismatch);
    EXPECT_TRUE(reader.releasePin(*captured.lease_id));
}

// ─── Snapshot capture / regeneration verification ──────────────────────────

TEST_F(MvccSnapshotStoreTest, TrainingAndPinnedVerificationRejectMissingRegistry) {
    auto unpinned_db = openDb(dir_ / "unpinned");
    ASSERT_TRUE(unpinned_db);
    auto unpinned_store = std::make_shared<MVCCStore>(unpinned_db);
    const auto prefix = SnapshotSelector::keyPrefixFor("tenant-a", "docs");
    unpinned_store->put(prefix + "a", bytes(sample("qa", "aa")));
    unpinned_store->put(prefix + "b", bytes(sample("qb", "bb")));
    auto reader = std::make_shared<TrainingSnapshotReader>(unpinned_store, "tenant-a");
    const auto captured = reader->capture(SnapshotSelector{"tenant-a", "docs", 10}, 42, 0.1, "test");
    ASSERT_TRUE(captured.ok) << captured.error;
    EXPECT_FALSE(captured.lease_id);
    EXPECT_FALSE(captured.fingerprint.pinned);
    const auto verified = reader->verify(captured.fingerprint, true, "test");
    EXPECT_FALSE(verified.ok);
    EXPECT_EQ(verified.code, SnapshotErrorCode::PinFailed);
    EXPECT_FALSE(verified.lease_id);
    EXPECT_TRUE(reader->verify(captured.fingerprint, false, "test").ok);

    LoRAOrchestrator::Config config;
    config.use_multi_lora_manager = false;
    LoRAOrchestrator orchestrator(config);
    orchestrator.setTrainingSnapshotReader(reader);
    const auto id = orchestrator.createAdapterFromSnapshot("unpinned", "tenant-a", "docs", 10);
    const auto job = orchestrator.getJob(id);
    ASSERT_TRUE(job);
    EXPECT_EQ(job->status, LoRAOrchestrator::JobStatus::Failed);
    EXPECT_NE(job->error_message.find("requires a retention pin"), std::string::npos);
}

TEST_F(MvccSnapshotStoreTest, SnapshotTrainingRejectsInMemoryPinAndReleasesIt) {
    auto memory_db = openDb(dir_ / "memory-pin");
    ASSERT_TRUE(memory_db);
    auto memory_store = std::make_shared<MVCCStore>(memory_db);
    auto memory_pins = std::make_shared<MVCCSnapshotPinRegistry>();
    memory_store->setSnapshotPinRegistry(memory_pins);
    const auto prefix = SnapshotSelector::keyPrefixFor("tenant-a", "docs");
    memory_store->put(prefix + "a", bytes(sample("qa", "aa")));
    memory_store->put(prefix + "b", bytes(sample("qb", "bb")));
    auto reader = std::make_shared<TrainingSnapshotReader>(memory_store, "tenant-a");
    const auto snapshot = reader->capture(SnapshotSelector{"tenant-a", "docs", 10}, 42, 0.1, "test");
    ASSERT_TRUE(snapshot.ok) << snapshot.error;
    ASSERT_TRUE(snapshot.lease_id);
    EXPECT_FALSE(snapshot.lease_durable);
    EXPECT_TRUE(reader->releasePin(*snapshot.lease_id));
    const auto verified = reader->verify(snapshot.fingerprint, true, "regeneration-test");
    ASSERT_TRUE(verified.ok) << verified.error;
    ASSERT_TRUE(verified.lease_id);
    EXPECT_FALSE(verified.lease_durable);
    EXPECT_TRUE(reader->releasePin(*verified.lease_id));

    LoRAOrchestrator::Config config;
    config.use_multi_lora_manager = false;
    LoRAOrchestrator orchestrator(config);
    orchestrator.setTrainingSnapshotReader(reader);
    const auto id = orchestrator.createAdapterFromSnapshot("in-memory", "tenant-a", "docs", 10);
    const auto job = orchestrator.getJob(id);
    ASSERT_TRUE(job);
    EXPECT_EQ(job->status, LoRAOrchestrator::JobStatus::Failed);
    EXPECT_NE(job->error_message.find("requires a durable retention pin"), std::string::npos);
    EXPECT_TRUE(memory_pins->list().empty());
}

TEST_F(MvccSnapshotStoreTest, CaptureVerifyAndAbortOnModifiedRecord) {
    const std::string prefix = SnapshotSelector::keyPrefixFor("tenant-a", "docs");
    store_->put(prefix + "a", bytes(sample("qa", "aa")));
    store_->put(prefix + "b", bytes(sample("qb", "bb")));
    store_->put(prefix + "c", bytes(sample("qc", "cc")));

    TrainingSnapshotReader reader(store_, "tenant-a");
    auto cap = reader.capture(SnapshotSelector{"tenant-a", "docs", 100}, 42, 0.2, "lora:test");
    ASSERT_TRUE(cap.ok) << cap.error;
    ASSERT_TRUE(cap.lease_id.has_value());
    EXPECT_TRUE(cap.lease_durable);
    EXPECT_TRUE(cap.fingerprint.pinned);
    EXPECT_EQ(cap.fingerprint.record_count, 3u);
    EXPECT_EQ(cap.rows.size(), 3u);

    // Later writes do not change the snapshot at T.
    store_->put(prefix + "b", bytes(sample("qb", "CHANGED-after-T")));
    store_->put(prefix + "d", bytes(sample("qd", "dd")));
    auto again = reader.verify(cap.fingerprint, /*acquire_pin=*/false, "lora:regen");
    ASSERT_TRUE(again.ok) << again.error;
    EXPECT_TRUE(again.fingerprint.sameData(cap.fingerprint));

    // A record version that is visible at T is modified (simulated tamper:
    // rewrite the exact version key at its original timestamp).
    auto vb = store_->getVersionAtTimestamp(prefix + "b", HLCTimestamp(cap.fingerprint.hlc_ts));
    ASSERT_TRUE(vb);
    ASSERT_TRUE(vb->has_value());
    ASSERT_TRUE(db_->put(MVCCStore::encodeVersionedKey(prefix + "b", vb->value().timestamp),
                         bytes(sample("qb", "tampered"))));
    auto mismatch = reader.verify(cap.fingerprint, /*acquire_pin=*/true, "lora:regen");
    EXPECT_FALSE(mismatch.ok);
    EXPECT_EQ(mismatch.code, SnapshotErrorCode::FingerprintMismatch);
    EXPECT_FALSE(mismatch.lease_id.has_value());  // no lease leaked on failure

    EXPECT_TRUE(reader.releasePin(*cap.lease_id));
}

TEST_F(MvccSnapshotStoreTest, VerifyReportsUnavailableWhenSnapshotWasPruned) {
    const std::string prefix = SnapshotSelector::keyPrefixFor("tenant-a", "docs");
    store_->putWithTimestamp(prefix + "a", bytes(sample("qa", "aa")), HLCTimestamp(1000));
    store_->putWithTimestamp(prefix + "b", bytes(sample("qb", "bb")), HLCTimestamp(1100));

    TrainingSnapshotReader reader(store_, "tenant-a");
    auto at = reader.readAt(SnapshotSelector{"tenant-a", "docs", 10}, HLCTimestamp(1200), 1, 0.1, false);
    ASSERT_TRUE(at.ok) << at.error;
    EXPECT_EQ(at.fingerprint.record_count, 2u);

    // Without a pin, newer versions + GC prune the version visible at 1200.
    store_->putWithTimestamp(prefix + "a", bytes(sample("qa", "a2")), HLCTimestamp(2000));
    EXPECT_EQ(store_->gcVersionsBefore(prefix + "a", HLCTimestamp(3000)), 1u);

    auto v = reader.verify(at.fingerprint, /*acquire_pin=*/true, "lora:regen");
    EXPECT_FALSE(v.ok);
    EXPECT_EQ(v.code, SnapshotErrorCode::SnapshotUnavailable);
    EXPECT_TRUE(pins_->list().empty());
}

TEST_F(MvccSnapshotStoreTest, ClosedDatabaseIsStorageFailureNotEmptySnapshot) {
    TrainingSnapshotReader reader(store_, "tenant-a");
    db_->close();
    auto closed_pin_db = openDb(dir_ / "closed-pin-db");
    ASSERT_TRUE(closed_pin_db);
    closed_pin_db->close();
    EXPECT_THROW(MVCCSnapshotPinRegistry reloaded(closed_pin_db), std::runtime_error);
    const auto at = reader.readAt(SnapshotSelector{"tenant-a", "docs", 10}, HLCTimestamp(1200), 1, 0.1, false);
    EXPECT_FALSE(at.ok);
    EXPECT_EQ(at.code, SnapshotErrorCode::StorageFailure);
    EXPECT_TRUE(at.rows.empty());
    EXPECT_TRUE(at.fingerprint.merkle_root.empty());
    const auto version = store_->getVersionAtTimestamp("missing", HLCTimestamp(1200));
    EXPECT_FALSE(version);
}

TEST_F(MvccSnapshotStoreTest, FailedVersionWritesDoNotReportSuccess) {
    auto txn = db_->beginTransaction();
    ASSERT_TRUE(txn);
    ASSERT_TRUE(txn->isActive());
    ASSERT_TRUE(txn->put("staged", bytes("value")));
    EXPECT_THROW(store_->putInTxn(*txn, "graph:blocked", bytes("value")), std::runtime_error);
    EXPECT_THROW(store_->delInTxn(*txn, "graph:blocked"), std::runtime_error);
    txn->rollback();
    const auto staged = db_->get("staged");
    ASSERT_TRUE(staged);
    EXPECT_FALSE(staged->has_value());
    EXPECT_THROW(store_->putInTxn(*txn, "key", bytes("value")), std::runtime_error);
    EXPECT_THROW(store_->delInTxn(*txn, "key"), std::runtime_error);
    txn.reset();
    db_->close();
    EXPECT_THROW(store_->putWithTimestamp("key", bytes("value"), HLCTimestamp(10)),
                 std::runtime_error);
    EXPECT_THROW(store_->put("key", bytes("value")), std::runtime_error);
}

TEST_F(MvccSnapshotStoreTest, SelectionStillOrdersVisibleRecordsBeforeLimit) {
    const auto prefix = SnapshotSelector::keyPrefixFor("tenant-a", "docs");
    const auto absent = store_->getVersionAtTimestamp(prefix + "missing", HLCTimestamp(25));
    ASSERT_TRUE(absent);
    EXPECT_FALSE(absent->has_value());
    store_->putWithTimestamp(prefix + "a", bytes(sample("old", "a")), HLCTimestamp(10));
    store_->putWithTimestamp(prefix + "a", {}, HLCTimestamp(20));
    store_->putWithTimestamp(prefix + "b", bytes(sample("b", "b")), HLCTimestamp(10));
    store_->putWithTimestamp(prefix + "c", bytes(sample("c", "c")), HLCTimestamp(10));
    store_->putWithTimestamp(prefix + "d", bytes(sample("d", "d")), HLCTimestamp(30));
    size_t delivered = 0;
    const auto keys = store_->scanBaseKeysWithPrefix(prefix, [&](std::string_view) {
        ++delivered;
        return false;
    });
    ASSERT_TRUE(keys);
    EXPECT_EQ(delivered, 1u);
    TrainingSnapshotReader reader(store_, "tenant-a");
    auto result = reader.readAt(SnapshotSelector{"tenant-a", "docs", 1}, HLCTimestamp(25), 7, 0.1, false);
    ASSERT_TRUE(result.ok) << result.error;
    ASSERT_EQ(result.rows.size(), 1u);
    EXPECT_EQ(result.rows[0]["input"], "b");
    EXPECT_EQ(result.fingerprint.record_count, 1u);
    auto verified = reader.verify(result.fingerprint, false, "verify");
    ASSERT_TRUE(verified.ok) << verified.error;
    EXPECT_TRUE(verified.fingerprint.sameData(result.fingerprint));
}

TEST_F(MvccSnapshotStoreTest, PrefixSelectionUsesOneRocksDbSequence) {
    const auto prefix = SnapshotSelector::keyPrefixFor("tenant-a", "docs");
    store_->putWithTimestamp(prefix + "a", bytes(sample("old", "a")), HLCTimestamp(10));
    store_->putWithTimestamp(prefix + "b", bytes(sample("old", "b")), HLCTimestamp(10));
    auto snapshot = store_->beginSnapshot();
    ASSERT_TRUE(snapshot);

    store_->putWithTimestamp(prefix + "a", {}, HLCTimestamp(20));
    store_->putWithTimestamp(prefix + "b", bytes(sample("new", "b")), HLCTimestamp(20));
    store_->putWithTimestamp(prefix + "c", bytes(sample("new", "c")), HLCTimestamp(20));

    auto records = snapshot->selectVisiblePrefix(prefix, HLCTimestamp(25), 2);
    ASSERT_TRUE(records);
    ASSERT_EQ(records->size(), 2u);
    EXPECT_EQ((*records)[0].key, prefix + "a");
    EXPECT_EQ((*records)[1].key, prefix + "b");
    EXPECT_EQ((*records)[0].timestamp.value, 10u);
    EXPECT_EQ((*records)[1].timestamp.value, 10u);
    EXPECT_EQ((*records)[0].value, bytes(sample("old", "a")));
    EXPECT_EQ((*records)[1].value, bytes(sample("old", "b")));
    EXPECT_FALSE(snapshot->selectVisiblePrefix(prefix, HLCTimestamp(25), 0));
}

TEST_F(MvccSnapshotStoreTest, BinaryKeyExtensionDoesNotJoinAnotherVersionChain) {
    const auto prefix = SnapshotSelector::keyPrefixFor("tenant-a", "docs");
    const auto key = prefix + "a";
    const auto extended = key + std::string("\0x", 2);
    const auto old_value = bytes(sample("old", "a"));
    const auto extended_value = bytes(sample("other", "x"));
    store_->putWithTimestamp(key, old_value, HLCTimestamp(10));
    store_->putWithTimestamp(key, bytes(sample("middle", "a")), HLCTimestamp(20));
    store_->putWithTimestamp(key, bytes(sample("new", "a")), HLCTimestamp(30));
    store_->putWithTimestamp(extended, extended_value, HLCTimestamp(15));

    const auto pin = pins_->acquire(HLCTimestamp(15), "binary-key");
    ASSERT_TRUE(pin);
    const auto at = store_->getVersionAtTimestamp(key, HLCTimestamp(UINT64_MAX));
    ASSERT_TRUE(at);
    ASSERT_TRUE(at->has_value());
    EXPECT_EQ(at->value().timestamp.value, 30u);
    auto latest = store_->getAtTimestamp(
        key, HLCTimestamp(UINT64_MAX));
    ASSERT_TRUE(latest);
    EXPECT_EQ(latest.value(),
              std::optional<std::vector<uint8_t>>(bytes(sample("new", "a"))));
    std::vector<uint64_t> versions;
    store_->scanVersions(key, [&](const MVCCStore::VersionEntry& entry) {
        versions.push_back(entry.timestamp.value);
        return true;
    });
    EXPECT_EQ(versions, (std::vector<uint64_t>{10, 20, 30}));

    auto snapshot = store_->beginSnapshot();
    ASSERT_TRUE(snapshot);
    auto selected = snapshot->selectVisiblePrefix(prefix, HLCTimestamp(UINT64_MAX), 10);
    ASSERT_TRUE(selected);
    ASSERT_EQ(selected->size(), 2u);
    EXPECT_EQ((*selected)[0].key, key);
    EXPECT_EQ((*selected)[0].timestamp.value, 30u);
    EXPECT_EQ((*selected)[1].key, extended);
    EXPECT_EQ((*selected)[1].value, extended_value);

    EXPECT_EQ(store_->deleteVersions(key, {HLCTimestamp(10)}), 0u);
    EXPECT_EQ(store_->gcVersionsBefore(key, HLCTimestamp(UINT64_MAX)), 1u);
    const auto pinned = store_->getVersionAtTimestamp(key, HLCTimestamp(15));
    ASSERT_TRUE(pinned);
    ASSERT_TRUE(pinned->has_value());
    EXPECT_EQ(pinned->value().value, old_value);
    const auto other = store_->getVersionAtTimestamp(extended, HLCTimestamp(15));
    ASSERT_TRUE(other);
    ASSERT_TRUE(other->has_value());
    EXPECT_EQ(other->value().value, extended_value);
    EXPECT_TRUE(pins_->release(pin->lease_id));
}

TEST_F(MvccSnapshotStoreTest, VersionScanReportsRealSstErrorAfterProgress) {
    const auto key = SnapshotSelector::keyPrefixFor("tenant-a", "docs") + "many-versions";
    uint32_t rng = 0x12345678;
    for (uint64_t i = 1; i <= 256; ++i) {
        std::string payload(1024, ' ');
        for (auto& ch : payload) {
            rng ^= rng << 13;
            rng ^= rng >> 17;
            rng ^= rng << 5;
            ch = static_cast<char>('!' + rng % 90);
        }
        store_->putWithTimestamp(key, bytes(payload), HLCTimestamp(i));
    }
    db_->flush();
    db_->close();
    const auto file_path = largestSst(dir_ / "db");
    ASSERT_FALSE(file_path.empty());
    const auto size = fs::file_size(file_path);
    ASSERT_GT(size, 100000u);
    {
        std::fstream file(file_path, std::ios::in | std::ios::out | std::ios::binary);
        ASSERT_TRUE(file.is_open());
        const auto offset = static_cast<std::streamoff>(size / 2);
        file.seekg(offset);
        char byte = 0;
        file.read(&byte, 1);
        ASSERT_TRUE(file.good());
        byte ^= 0x7f;
        file.seekp(offset);
        file.write(&byte, 1);
        ASSERT_TRUE(file.good());
    }
    ASSERT_TRUE(db_->open());
    size_t visited = 0;
    auto scan = db_->scanPrefix(MVCCStore::encodeVersionPrefix(key),
                                       [&](std::string_view, std::string_view) {
        ++visited;
        return true;
    });
    ASSERT_FALSE(scan);
    ASSERT_GT(visited, 0u);
    auto result = store_->getVersionAtTimestamp(key, HLCTimestamp(300));
    EXPECT_FALSE(result);
}

TEST_F(MvccSnapshotStoreTest, CorruptSstFailsAfterPartialScanAndRejectsOrchestratedJob) {
    // Keep pin writes separate so dataset corruption cannot poison their backend.
    auto pin_db = openDb(dir_ / "pin-db");
    ASSERT_TRUE(pin_db);
    store_.reset();
    pins_.reset();
    db_ = openDb(dir_ / "corrupt-data");
    ASSERT_TRUE(db_);
    store_ = std::make_shared<MVCCStore>(db_);
    pins_ = std::make_shared<MVCCSnapshotPinRegistry>(pin_db);
    store_->setSnapshotPinRegistry(pins_);
    const auto prefix = SnapshotSelector::keyPrefixFor("tenant-a", "docs");
    uint32_t rng = 0x12345678;
    for (int i = 0; i < 256; ++i) {
        std::string payload(1024, ' ');
        for (auto& ch : payload) {
            rng ^= rng << 13;
            rng ^= rng >> 17;
            rng ^= rng << 5;
            ch = static_cast<char>('!' + rng % 90);
        }
        store_->put(prefix + "a" + std::to_string(1000 + i), bytes(sample(payload, "answer")));
    }
    TrainingSnapshotReader reader(store_, "tenant-a");
    auto expected = reader.capture(SnapshotSelector{"tenant-a", "docs", 300}, 42, 0.1, "initial");
    ASSERT_TRUE(expected.ok) << expected.error;
    ASSERT_TRUE(expected.lease_id);
    ASSERT_TRUE(reader.releasePin(*expected.lease_id));
    db_->flush();
    db_->close();
    const auto file_path = largestSst(dir_ / "corrupt-data");
    ASSERT_FALSE(file_path.empty());
    const auto size = fs::file_size(file_path);
    ASSERT_GT(size, 100000u);
    {
        std::fstream file(file_path, std::ios::in | std::ios::out | std::ios::binary);
        ASSERT_TRUE(file.is_open());
        const auto offset = static_cast<std::streamoff>(size / 2);
        file.seekg(offset);
        char byte = 0;
        file.read(&byte, 1);
        ASSERT_TRUE(file.good());
        byte ^= 0x7f;
        file.seekp(offset);
        file.write(&byte, 1);
        ASSERT_TRUE(file.good());
    }
    ASSERT_TRUE(db_->open());
    size_t visited = 0;
    auto raw_scan = db_->scanPrefix(prefix, [&](std::string_view, std::string_view) {
        ++visited;
        return true;
    });
    ASSERT_FALSE(raw_scan);
    ASSERT_GT(visited, 0u);

    size_t delivered = 0;
    auto key_scan = store_->scanBaseKeysWithPrefix(prefix, [&](std::string_view) {
        ++delivered;
        return true;
    });
    EXPECT_FALSE(key_scan);
    EXPECT_EQ(delivered, 0u);

    const auto cap = reader.capture(SnapshotSelector{"tenant-a", "docs", 300}, 42, 0.1, "capture");
    EXPECT_FALSE(cap.ok);
    EXPECT_EQ(cap.code, SnapshotErrorCode::StorageFailure);
    EXPECT_TRUE(cap.rows.empty());
    EXPECT_TRUE(cap.fingerprint.merkle_root.empty());
    EXPECT_FALSE(cap.lease_id);
    EXPECT_TRUE(pins_->list().empty());

    const auto verified = reader.verify(expected.fingerprint, true, "verify");
    EXPECT_FALSE(verified.ok);
    EXPECT_EQ(verified.code, SnapshotErrorCode::StorageFailure);
    EXPECT_TRUE(verified.rows.empty());
    EXPECT_TRUE(verified.fingerprint.merkle_root.empty());
    EXPECT_TRUE(pins_->list().empty());

    LoRAOrchestrator::Config config;
    config.use_multi_lora_manager = false;
    LoRAOrchestrator orchestrator(config);
    orchestrator.setTrainingSnapshotReader(std::make_shared<TrainingSnapshotReader>(store_, "tenant-a"));
    const auto id = orchestrator.createAdapterFromSnapshot("scan-test", "tenant-a", "docs", 300);
    const auto job = orchestrator.getJob(id);
    ASSERT_TRUE(job);
    EXPECT_EQ(job->status, LoRAOrchestrator::JobStatus::Failed);
    EXPECT_NE(job->error_message.find("training snapshot scan failed"), std::string::npos);
    EXPECT_FALSE(job->metadata.contains("snapshot"));
    EXPECT_TRUE(pins_->list().empty());
}

namespace {

// Inject a real WAL I/O error on the second pin-record write: acquisition
// succeeds, then the subsequent persisted release fails.
struct PinWalFault {
    std::atomic<int> pin_writes{0};
    std::atomic<bool> armed{false};
    std::atomic<bool> triggered{false};
    std::atomic<int> sync_calls{0};
    std::mutex mutex;
    std::condition_variable cv;
    bool block_acquire = false;
    bool entered = false;
    bool resume = false;
};

class PinWalFile final : public rocksdb::WritableFileWrapper {
public:
    PinWalFile(std::unique_ptr<rocksdb::WritableFile> file, PinWalFault& fault)
        : rocksdb::WritableFileWrapper(file.get()), file_(std::move(file)), fault_(fault) {}

    rocksdb::Status Append(const rocksdb::Slice& data) override {
        const std::string_view bytes(data.data(), data.size());
        if (bytes.find(MVCCSnapshotPinRegistry::kKeyPrefix) != std::string_view::npos) {
            {
                std::unique_lock<std::mutex> lock(fault_.mutex);
                if (fault_.block_acquire) {
                    fault_.entered = true;
                    fault_.cv.notify_all();
                    fault_.cv.wait(lock, [&] { return fault_.resume; });
                }
            }
            if (fault_.armed && ++fault_.pin_writes == 2) {
                fault_.triggered = true;
                return rocksdb::Status::IOError("injected snapshot pin WAL release failure");
            }
        }
        return rocksdb::WritableFileWrapper::Append(data);
    }

    rocksdb::Status Sync() override {
        ++fault_.sync_calls;
        return rocksdb::WritableFileWrapper::Sync();
    }

private:
    std::unique_ptr<rocksdb::WritableFile> file_;
    PinWalFault& fault_;
};

class PinWalEnv final : public rocksdb::EnvWrapper {
public:
    explicit PinWalEnv(PinWalFault& fault)
        : rocksdb::EnvWrapper(rocksdb::Env::Default()), fault_(fault) {}

    rocksdb::Status NewWritableFile(const std::string& filename,
                                    std::unique_ptr<rocksdb::WritableFile>* result,
                                    const rocksdb::EnvOptions& options) override {
        auto status = rocksdb::EnvWrapper::NewWritableFile(filename, result, options);
        if (status.ok() && filename.size() >= 4 &&
            filename.compare(filename.size() - 4, 4, ".log") == 0) {
            *result = std::make_unique<PinWalFile>(std::move(*result), fault_);
        }
        return status;
    }

private:
    PinWalFault& fault_;
};

class SnapshotPinWriteFailureTest : public ::testing::Test {
protected:
    void SetUp() override {
        dir_ = uniqueTempDir("pin_write_fault");
        db_ = openDb(dir_ / "data");
        ASSERT_TRUE(db_);
        RocksDBWrapper::Config config;
        config.db_path = (dir_ / "pins").string();
        config.env = &env_;
        config.enable_wal = true;
        config.enable_blobdb = false;
        pin_db_ = std::make_shared<RocksDBWrapper>(config);
        ASSERT_TRUE(pin_db_->open());
        pins_ = std::make_shared<MVCCSnapshotPinRegistry>(pin_db_);
        store_ = std::make_shared<MVCCStore>(db_);
        store_->setSnapshotPinRegistry(pins_);
    }

    void TearDown() override {
        store_.reset();
        pins_.reset();
        pin_db_.reset();
        db_.reset();
        std::error_code ec;
        fs::remove_all(dir_, ec);
    }

    void checkAndRecoverPin(const std::string& lease) {
        EXPECT_TRUE(fault_.triggered);
        EXPECT_TRUE(pins_->find(lease));
        const auto key = std::string(MVCCSnapshotPinRegistry::kKeyPrefix) + lease;
        const auto persisted = pin_db_->get(key);
        ASSERT_TRUE(persisted);
        EXPECT_TRUE(persisted->has_value());
        pin_db_->close();
        ASSERT_TRUE(pin_db_->open());
        const auto reopened = pin_db_->get(key);
        ASSERT_TRUE(reopened);
        EXPECT_TRUE(reopened->has_value());
        ASSERT_TRUE(pins_->release(lease));
        const auto removed = pin_db_->get(key);
        ASSERT_TRUE(removed);
        EXPECT_FALSE(removed->has_value());
    }

    fs::path dir_;
    PinWalFault fault_;
    PinWalEnv env_{fault_};
    std::shared_ptr<RocksDBWrapper> db_;
    std::shared_ptr<RocksDBWrapper> pin_db_;
    std::shared_ptr<MVCCStore> store_;
    std::shared_ptr<MVCCSnapshotPinRegistry> pins_;
};

class FailingSnapshotBackend final : public ILoRATrainingBackend {
public:
    std::function<void(const std::atomic<bool>&)> before_failure;
    std::string error = "backend failure";

    TrainingJobResult train(const TrainingJobRequest&, const ProgressCallback&,
                            const std::atomic<bool>& cancel) override {
        if (before_failure) before_failure(cancel);
        TrainingJobResult result;
        result.error = error;
        return result;
    }

    std::string name() const override { return "test-failure"; }
};

TEST_F(SnapshotPinWriteFailureTest, DirectDeletionWaitsForPinAcquisition) {
    const auto key = SnapshotSelector::keyPrefixFor("tenant-a", "docs") + "concurrent";
    store_->putWithTimestamp(key, bytes(sample("q", "old")), HLCTimestamp(1000));
    store_->putWithTimestamp(key, bytes(sample("q", "new")), HLCTimestamp(2000));
    {
        std::lock_guard<std::mutex> lock(fault_.mutex);
        fault_.block_acquire = true;
    }
    auto pin = std::async(std::launch::async, [&] {
        return pins_->acquire(HLCTimestamp(1500), "concurrent-test");
    });
    bool entered;
    {
        std::unique_lock<std::mutex> lock(fault_.mutex);
        entered = fault_.cv.wait_for(lock, std::chrono::seconds(30), [&] {
            return fault_.entered;
        });
        if (!entered) {
            fault_.resume = true;
            fault_.cv.notify_all();
        }
    }
    if (!entered) {
        pin.get();
        FAIL() << "pin write did not reach the WAL interlock";
    }
    std::promise<void> deleting;
    auto started = deleting.get_future();
    auto deletion = std::async(std::launch::async, [&] {
        deleting.set_value();
        return store_->deleteVersions(key, {HLCTimestamp(1000)});
    });
    started.wait();
    const auto state = deletion.wait_for(std::chrono::milliseconds(300));
    {
        std::lock_guard<std::mutex> lock(fault_.mutex);
        fault_.resume = true;
    }
    fault_.cv.notify_all();
    const auto acquired = pin.get();
    const auto deleted = deletion.get();
    EXPECT_EQ(state, std::future_status::timeout);
    ASSERT_TRUE(acquired);
    EXPECT_EQ(deleted, 0u);
    const auto version = store_->getVersionAtTimestamp(key, HLCTimestamp(1500));
    ASSERT_TRUE(version);
    ASSERT_TRUE(version->has_value());
    EXPECT_EQ(version->value().timestamp.value, 1000u);
    EXPECT_TRUE(pins_->release(acquired->lease_id));
}

TEST_F(SnapshotPinWriteFailureTest, PinAcquireAndReleaseSynchronizeWal) {
    const auto before = fault_.sync_calls.load();
    const auto pin = pins_->acquire(HLCTimestamp(1500), "durability-test");
    ASSERT_TRUE(pin);
    const auto after_acquire = fault_.sync_calls.load();
    EXPECT_GT(after_acquire, before);
    ASSERT_TRUE(pins_->release(pin->lease_id));
    EXPECT_GT(fault_.sync_calls.load(), after_acquire);
}

TEST_F(SnapshotPinWriteFailureTest, CaptureReturnsUnreleasedPersistedLease) {
    store_->put(SnapshotSelector::keyPrefixFor("tenant-a", "docs") + "bad", bytes("invalid-json"));
    fault_.armed = true;
    TrainingSnapshotReader reader(store_, "tenant-a");
    const auto result = reader.capture(SnapshotSelector{"tenant-a", "docs", 10}, 1, 0.1, "capture");
    ASSERT_FALSE(result.ok);
    EXPECT_EQ(result.code, SnapshotErrorCode::InvalidRecord);
    EXPECT_NE(result.error.find("pin release failed"), std::string::npos);
    ASSERT_TRUE(result.lease_id);
    EXPECT_TRUE(result.rows.empty());
    checkAndRecoverPin(*result.lease_id);
}

TEST_F(SnapshotPinWriteFailureTest, ReaderReleaseFailureRetainsPinForSameTenantRetry) {
    TrainingSnapshotReader a(store_, "tenant-a");
    TrainingSnapshotReader b(store_, "tenant-b");
    fault_.armed = true;
    const auto result = a.capture(SnapshotSelector{"tenant-a", "docs", 10}, 1, 0.1, "capture");
    ASSERT_TRUE(result.ok) << result.error;
    ASSERT_TRUE(result.lease_id);
    EXPECT_FALSE(b.releasePin(*result.lease_id));
    EXPECT_FALSE(fault_.triggered);
    EXPECT_FALSE(a.releasePin(*result.lease_id));
    EXPECT_TRUE(fault_.triggered);
    EXPECT_TRUE(pins_->find(*result.lease_id));
    pin_db_->close();
    ASSERT_TRUE(pin_db_->open());
    EXPECT_FALSE(b.releasePin(*result.lease_id));
    EXPECT_TRUE(a.releasePin(*result.lease_id));
    EXPECT_FALSE(pins_->find(*result.lease_id));
}

TEST_F(SnapshotPinWriteFailureTest, VerifyMismatchReturnsUnreleasedPersistedLease) {
    const auto key = SnapshotSelector::keyPrefixFor("tenant-a", "docs") + "a";
    store_->putWithTimestamp(key, bytes(sample("old", "a")), HLCTimestamp(10));
    TrainingSnapshotReader reader(store_, "tenant-a");
    const auto expected = reader.readAt(SnapshotSelector{"tenant-a", "docs", 10}, HLCTimestamp(20), 1, 0.1, false);
    ASSERT_TRUE(expected.ok) << expected.error;
    ASSERT_TRUE(db_->put(MVCCStore::encodeVersionedKey(key, HLCTimestamp(10)), bytes(sample("new", "a"))));
    fault_.armed = true;
    const auto result = reader.verify(expected.fingerprint, true, "verify");
    ASSERT_FALSE(result.ok);
    EXPECT_EQ(result.code, SnapshotErrorCode::FingerprintMismatch);
    EXPECT_NE(result.error.find("pin release failed"), std::string::npos);
    ASSERT_TRUE(result.lease_id);
    EXPECT_TRUE(result.rows.empty());
    checkAndRecoverPin(*result.lease_id);
}

TEST_F(SnapshotPinWriteFailureTest, OrchestratorExposesUnreleasedPersistedLease) {
    store_->put(SnapshotSelector::keyPrefixFor("tenant-a", "docs") + "bad", bytes("invalid-json"));
    fault_.armed = true;
    LoRAOrchestrator::Config config;
    config.use_multi_lora_manager = false;
    LoRAOrchestrator orchestrator(config);
    orchestrator.setTrainingSnapshotReader(std::make_shared<TrainingSnapshotReader>(store_, "tenant-a"));
    const auto id = orchestrator.createAdapterFromSnapshot("pin-test", "tenant-a", "docs", 10);
    const auto job = orchestrator.getJob(id);
    ASSERT_TRUE(job);
    EXPECT_EQ(job->status, LoRAOrchestrator::JobStatus::Failed);
    EXPECT_NE(job->error_message.find("pin release failed"), std::string::npos);
    ASSERT_TRUE(job->metadata.contains("snapshot_unreleased_lease_id"));
    EXPECT_FALSE(job->metadata.contains("snapshot"));
    checkAndRecoverPin(job->metadata["snapshot_unreleased_lease_id"].get<std::string>());
}

TEST_F(SnapshotPinWriteFailureTest, UnusableDatasetExposesUnreleasedLease) {
    store_->put(SnapshotSelector::keyPrefixFor("tenant-a", "docs") + "one", bytes(sample("in", "out")));
    fault_.armed = true;
    LoRAOrchestrator::Config config;
    config.use_multi_lora_manager = false;
    LoRAOrchestrator orchestrator(config);
    orchestrator.setTrainingSnapshotReader(std::make_shared<TrainingSnapshotReader>(store_, "tenant-a"));
    const auto job = orchestrator.getJob(orchestrator.createAdapterFromSnapshot("pin-test", "tenant-a", "docs", 10));
    ASSERT_TRUE(job);
    ASSERT_EQ(job->status, LoRAOrchestrator::JobStatus::Failed);
    ASSERT_TRUE(job->metadata.contains("snapshot_unreleased_lease_id"));
    checkAndRecoverPin(job->metadata["snapshot_unreleased_lease_id"].get<std::string>());
}

TEST_F(SnapshotPinWriteFailureTest, AdmissionRejectionExposesUnreleasedLease) {
    store_->put(SnapshotSelector::keyPrefixFor("tenant-a", "docs") + "one", bytes(sample("in", "out")));
    store_->put(SnapshotSelector::keyPrefixFor("tenant-a", "docs") + "two", bytes(sample("in2", "out2")));
    fault_.armed = true;
    LoRAOrchestrator::Config config;
    config.use_multi_lora_manager = false;
    LoRAOrchestrator orchestrator(config);
    orchestrator.setTrainingSnapshotReader(std::make_shared<TrainingSnapshotReader>(store_, "tenant-a"));
    const auto job = orchestrator.getJob(orchestrator.createAdapterFromSnapshot("pin-test", "tenant-a", "docs", 10));
    ASSERT_TRUE(job);
    ASSERT_EQ(job->status, LoRAOrchestrator::JobStatus::Failed);
    EXPECT_NE(job->error_message.find("no training backend"), std::string::npos);
    ASSERT_TRUE(job->metadata.contains("snapshot_unreleased_lease_id"));
    checkAndRecoverPin(job->metadata["snapshot_unreleased_lease_id"].get<std::string>());
}

TEST_F(SnapshotPinWriteFailureTest, FailedWorkerUsesCapturedReaderAndExposesLeaseBeforeTerminal) {
    store_->put(SnapshotSelector::keyPrefixFor("tenant-a", "docs") + "one", bytes(sample("in", "out")));
    store_->put(SnapshotSelector::keyPrefixFor("tenant-a", "docs") + "two", bytes(sample("in2", "out2")));
    fault_.armed = true;
    LoRAOrchestrator::Config config;
    config.use_multi_lora_manager = false;
    LoRAOrchestrator orchestrator(config);
    orchestrator.setTrainingSnapshotReader(std::make_shared<TrainingSnapshotReader>(store_, "tenant-a"));
    auto backend = std::make_shared<FailingSnapshotBackend>();
    backend->before_failure = [&](const std::atomic<bool>&) { orchestrator.setTrainingSnapshotReader(nullptr); };
    orchestrator.setTrainingBackend(backend);
    auto policy = orchestrator.getAdapterSignaturePolicy();
    policy.require_signed_training = false;
    orchestrator.setAdapterSignaturePolicy(policy);
    orchestrator.setAdapterConverter([](const std::string&, const json&, const std::string&) {
        return TrainingJobResult{};
    });
    const auto id = orchestrator.createAdapterFromSnapshot("pin-test", "tenant-a", "docs", 10, std::nullopt, true);
    const auto job = orchestrator.waitForJob(id, 10);
    ASSERT_EQ(job.status, LoRAOrchestrator::JobStatus::Failed);
    EXPECT_EQ(job.error_message, "backend failure");
    ASSERT_TRUE(job.metadata.contains("snapshot_unreleased_lease_id"));
    checkAndRecoverPin(job.metadata["snapshot_unreleased_lease_id"].get<std::string>());
}

TEST_F(SnapshotPinWriteFailureTest, WorkerReleasesThroughCapturedReaderAfterReplacement) {
    store_->put(SnapshotSelector::keyPrefixFor("tenant-a", "docs") + "one", bytes(sample("in", "out")));
    store_->put(SnapshotSelector::keyPrefixFor("tenant-a", "docs") + "two", bytes(sample("in2", "out2")));
    LoRAOrchestrator::Config config;
    config.use_multi_lora_manager = false;
    LoRAOrchestrator orchestrator(config);
    orchestrator.setTrainingSnapshotReader(std::make_shared<TrainingSnapshotReader>(store_, "tenant-a"));
    auto backend = std::make_shared<FailingSnapshotBackend>();
    backend->before_failure = [&](const std::atomic<bool>&) { orchestrator.setTrainingSnapshotReader(nullptr); };
    orchestrator.setTrainingBackend(backend);
    auto policy = orchestrator.getAdapterSignaturePolicy();
    policy.require_signed_training = false;
    orchestrator.setAdapterSignaturePolicy(policy);
    orchestrator.setAdapterConverter([](const std::string&, const json&, const std::string&) {
        return TrainingJobResult{};
    });
    const auto id = orchestrator.createAdapterFromSnapshot("pin-test", "tenant-a", "docs", 10, std::nullopt, true);
    const auto job = orchestrator.waitForJob(id, 10);
    ASSERT_EQ(job.status, LoRAOrchestrator::JobStatus::Failed);
    EXPECT_FALSE(job.metadata.contains("snapshot_unreleased_lease_id"));
    EXPECT_TRUE(pins_->list().empty());
}

TEST_F(SnapshotPinWriteFailureTest, CancellationWaitsForCleanupAndReportsUnreleasedLease) {
    store_->put(SnapshotSelector::keyPrefixFor("tenant-a", "docs") + "one", bytes(sample("in", "out")));
    store_->put(SnapshotSelector::keyPrefixFor("tenant-a", "docs") + "two", bytes(sample("in2", "out2")));
    fault_.armed = true;
    LoRAOrchestrator::Config config;
    config.use_multi_lora_manager = false;
    std::promise<void> started;
    auto started_future = started.get_future();
    LoRAOrchestrator orchestrator(config);
    orchestrator.setTrainingSnapshotReader(std::make_shared<TrainingSnapshotReader>(store_, "tenant-a"));
    auto backend = std::make_shared<FailingSnapshotBackend>();
    backend->error = "cancelled";
    backend->before_failure = [&](const std::atomic<bool>& cancel) {
        started.set_value();
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (!cancel.load() && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    };
    orchestrator.setTrainingBackend(backend);
    auto policy = orchestrator.getAdapterSignaturePolicy();
    policy.require_signed_training = false;
    orchestrator.setAdapterSignaturePolicy(policy);
    orchestrator.setAdapterConverter([](const std::string&, const json&, const std::string&) {
        return TrainingJobResult{};
    });
    const auto id = orchestrator.createAdapterFromSnapshot("pin-test", "tenant-a", "docs", 10, std::nullopt, true);
    ASSERT_EQ(started_future.wait_for(std::chrono::seconds(10)), std::future_status::ready);
    EXPECT_EQ(orchestrator.waitForJob(id, 1).status, LoRAOrchestrator::JobStatus::Running);
    EXPECT_THROW(orchestrator.waitForJob(id, -1), std::invalid_argument);
    ASSERT_TRUE(orchestrator.cancelJob(id));
    const auto job = orchestrator.waitForJob(id, 10);
    ASSERT_EQ(job.status, LoRAOrchestrator::JobStatus::Cancelled);
    EXPECT_FALSE(orchestrator.cancelJob(id));
    ASSERT_TRUE(job.metadata.contains("snapshot_unreleased_lease_id"));
    checkAndRecoverPin(job.metadata["snapshot_unreleased_lease_id"].get<std::string>());
}

TEST_F(SnapshotPinWriteFailureTest, PendingCancellationIsProcessedBeforeTraining) {
    store_->put(SnapshotSelector::keyPrefixFor("tenant-a", "docs") + "one", bytes(sample("in", "out")));
    store_->put(SnapshotSelector::keyPrefixFor("tenant-a", "docs") + "two", bytes(sample("in2", "out2")));
    LoRAOrchestrator::Config config;
    config.use_multi_lora_manager = false;
    config.max_concurrent_jobs = 1;
    std::promise<void> started;
    auto started_future = started.get_future();
    std::atomic<int> calls{0};
    LoRAOrchestrator orchestrator(config);
    orchestrator.setTrainingSnapshotReader(std::make_shared<TrainingSnapshotReader>(store_, "tenant-a"));
    auto backend = std::make_shared<FailingSnapshotBackend>();
    backend->error = "cancelled";
    backend->before_failure = [&](const std::atomic<bool>& cancel) {
        ++calls;
        started.set_value();
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (!cancel.load() && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    };
    orchestrator.setTrainingBackend(backend);
    auto policy = orchestrator.getAdapterSignaturePolicy();
    policy.require_signed_training = false;
    orchestrator.setAdapterSignaturePolicy(policy);
    orchestrator.setAdapterConverter([](const std::string&, const json&, const std::string&) {
        return TrainingJobResult{};
    });
    const auto first = orchestrator.createAdapterFromSnapshot("first", "tenant-a", "docs", 10, std::nullopt, true);
    ASSERT_EQ(started_future.wait_for(std::chrono::seconds(10)), std::future_status::ready);
    const auto second = orchestrator.createAdapterFromSnapshot("second", "tenant-a", "docs", 10, std::nullopt, true);
    ASSERT_TRUE(orchestrator.cancelJob(second));
    EXPECT_EQ(orchestrator.waitForJob(second, 1).status, LoRAOrchestrator::JobStatus::Pending);
    ASSERT_TRUE(orchestrator.cancelJob(first));
    EXPECT_EQ(orchestrator.waitForJob(first, 10).status, LoRAOrchestrator::JobStatus::Cancelled);
    EXPECT_EQ(orchestrator.waitForJob(second, 10).status, LoRAOrchestrator::JobStatus::Cancelled);
    EXPECT_EQ(calls.load(), 1);
    EXPECT_TRUE(pins_->list().empty());
}

TEST_F(SnapshotPinWriteFailureTest, WaitRejectsUnmanagedNonterminalJob) {
    LoRAOrchestrator::Config config;
    config.use_multi_lora_manager = false;
    LoRAOrchestrator orchestrator(config);
    const auto id = orchestrator.loadAdapter("unmanaged", true);
    EXPECT_TRUE(id.empty());
    const auto missing = orchestrator.waitForJob(id);
    EXPECT_EQ(missing.status, LoRAOrchestrator::JobStatus::Failed);
    EXPECT_EQ(missing.error_message, "Job not found");
    EXPECT_FALSE(orchestrator.cancelJob(id));
}

TEST_F(SnapshotPinWriteFailureTest, LoadAdapterRejectsMissingStoredGguf) {
    LoRAOrchestrator::Config config;
    config.use_multi_lora_manager = false;
    LoRAOrchestrator orchestrator(config);
    ASSERT_FALSE(orchestrator.createVersion("registered", "v1").empty());
    orchestrator.setAdapterRegistrar(
        [](const std::string&, const std::string&, const json&, std::string&) {
            return true;
        });

    const auto id = orchestrator.loadAdapter("registered", false);
    ASSERT_FALSE(id.empty());
    const auto job = orchestrator.waitForJob(id, 1);
    EXPECT_EQ(job.status, LoRAOrchestrator::JobStatus::Failed);
    EXPECT_FALSE(orchestrator.isLoaded("registered"));
}

TEST_F(SnapshotPinWriteFailureTest, LoadAdapterRegistersStoredGgufAndMarksLoaded) {
    const auto root = uniqueTempDir("load_registered");
    const auto gguf = root / "adapter.gguf";
    {
        std::ofstream out(gguf, std::ios::binary);
        out.write("GGUF", 4);
    }

    LoRAOrchestrator::Config config;
    config.use_multi_lora_manager = false;
    LoRAOrchestrator orchestrator(config);
    ASSERT_FALSE(orchestrator.createVersion("registered", "v1").empty());
    AdapterMetadata metadata;
    metadata.adapter_id = "registered";
    metadata.version = "v1";
    metadata.custom_metadata = {
        {"artifact", {{"gguf_path", gguf.string()}}}};
    ASSERT_TRUE(orchestrator.updateMetadata("registered", metadata));

    orchestrator.setAdapterRegistrar(
        [&gguf](const std::string& adapter_id, const std::string& path,
                const json&, std::string& error) {
            if (adapter_id != "registered" || path != gguf.string()) {
                error = "unexpected adapter registration";
                return false;
            }
            return true;
        });

    const auto id = orchestrator.loadAdapter("registered", false);
    ASSERT_FALSE(id.empty());
    EXPECT_EQ(orchestrator.waitForJob(id, 1).status,
              LoRAOrchestrator::JobStatus::Completed);
    EXPECT_TRUE(orchestrator.isLoaded("registered"));
}

TEST_F(SnapshotPinWriteFailureTest, RegistersOnlyDigestMatchedReplicatedAdapter) {
    const auto root = uniqueTempDir("register_replicated");
    const auto gguf = root / "replicated.gguf";
    {
        std::ofstream out(gguf, std::ios::binary);
        out << "GGUF-replicated-adapter";
    }
    const auto serving_sha =
        SafetensorsPackageValidator::sha256OfFile(gguf.string());
    const std::string base_sha(64, 'a');

    LoRAOrchestrator::Config config;
    config.use_multi_lora_manager = false;
    config.training.base_model_gguf = "models/default.gguf";
    config.training.base_model_gguf_sha256 = base_sha;
    LoRAOrchestrator orchestrator(config);
    bool registered = false;
    orchestrator.setAdapterRegistrar(
        [&](const std::string& adapter_id,
            const std::string& path,
            const json& metadata,
            std::string& error) {
            registered =
                adapter_id == "replicated" &&
                path == gguf.string() &&
                metadata.value("themis.adapter.version", "") == "v7";
            if (!registered) {
                error = "unexpected replicated metadata";
            }
            return registered;
        });

    json manifest = {
        {"adapter_id", "replicated"},
        {"tenant_id", "tenant-a"},
        {"method", "adalora"},
        {"base_model", {
            {"name", "default"},
            {"gguf_sha256", base_sha},
        }},
        {"domain", {{"name", "docs"}}},
        {"artifacts", json::array({
            {{"role", "serving"},
             {"format", "gguf"},
             {"sha256", serving_sha},
             {"size", std::filesystem::file_size(gguf)}},
        })},
    };

    std::string error;
    ASSERT_TRUE(orchestrator.registerReplicatedAdapter(
        "replicated", 7, manifest, gguf.string(), error)) << error;
    EXPECT_TRUE(registered);
    EXPECT_TRUE(orchestrator.isLoaded("replicated"));
    ASSERT_TRUE(orchestrator.getAdapter("replicated").has_value());
    EXPECT_EQ(orchestrator.getAdapter("replicated")->version, "v7");

    {
        std::ofstream out(gguf, std::ios::binary | std::ios::app);
        out << "-changed";
    }
    EXPECT_FALSE(orchestrator.registerReplicatedAdapter(
        "replicated", 8, manifest, gguf.string(), error));
    EXPECT_EQ(error, "replicated serving GGUF SHA-256 mismatch");
}

TEST_F(SnapshotPinWriteFailureTest, UnloadAdapterClearsRuntimeAndRegistryState) {
    const auto root = uniqueTempDir("unload_registered");
    const auto gguf = root / "adapter.gguf";
    {
        std::ofstream out(gguf, std::ios::binary);
        out.write("GGUF", 4);
    }

    LoRAOrchestrator::Config config;
    config.use_multi_lora_manager = false;
    LoRAOrchestrator orchestrator(config);
    ASSERT_FALSE(orchestrator.createVersion("registered", "v1").empty());
    AdapterMetadata metadata;
    metadata.adapter_id = "registered";
    metadata.version = "v1";
    metadata.custom_metadata = {
        {"artifact", {{"gguf_path", gguf.string()}}}};
    ASSERT_TRUE(orchestrator.updateMetadata("registered", metadata));
    orchestrator.setAdapterRegistrar(
        [](const std::string&, const std::string&, const json&, std::string&) {
            return true;
        });

    const auto id = orchestrator.loadAdapter("registered", false);
    ASSERT_FALSE(id.empty());
    EXPECT_EQ(orchestrator.waitForJob(id, 1).status,
              LoRAOrchestrator::JobStatus::Completed);
    EXPECT_TRUE(orchestrator.isLoaded("registered"));
    orchestrator.setMultiLoRAManager(
        std::make_shared<themis::llm::MultiLoRAManager>(
            themis::llm::MultiLoRAManager::Config{}));
    EXPECT_TRUE(orchestrator.unloadAdapter("registered", false));
    EXPECT_FALSE(orchestrator.isLoaded("registered"));
    EXPECT_FALSE(orchestrator.unloadAdapter("missing", false));
}

TEST_F(SnapshotPinWriteFailureTest, DeleteAdapterRemovesRegistryAndManagerLink) {
    LoRAOrchestrator::Config config;
    config.use_multi_lora_manager = false;
    LoRAOrchestrator orchestrator(config);
    ASSERT_FALSE(orchestrator.createVersion("registered", "v1").empty());
    orchestrator.setMultiLoRAManager(
        std::make_shared<themis::llm::MultiLoRAManager>(
            themis::llm::MultiLoRAManager::Config{}));

    EXPECT_TRUE(orchestrator.deleteAdapter("registered", true));
    EXPECT_FALSE(orchestrator.exists("registered"));
    EXPECT_FALSE(orchestrator.deleteAdapter("registered", true));
}

TEST_F(SnapshotPinWriteFailureTest, DeleteVersionRemovesOnlyRegisteredVersion) {
    LoRAOrchestrator::Config config;
    config.use_multi_lora_manager = false;
    LoRAOrchestrator orchestrator(config);
    ASSERT_FALSE(orchestrator.createVersion("registered", "v1").empty());
    ASSERT_FALSE(orchestrator.createVersion("registered", "v2").empty());

    EXPECT_TRUE(orchestrator.deleteVersion("registered", "v1"));
    EXPECT_FALSE(orchestrator.deleteVersion("registered", "missing"));
    EXPECT_EQ(orchestrator.getVersions("registered").size(), 1U);
    EXPECT_EQ(orchestrator.getVersions("registered").front(), "v2");
}

TEST_F(SnapshotPinWriteFailureTest, UpdateRejectsWarmStartAndRequiresRealBackend) {
    LoRAOrchestrator::Config config;
    config.use_multi_lora_manager = false;
    LoRAOrchestrator orchestrator(config);
    TrainingData data;
    data.samples = {{"in", "out", json::object()}, {"in2", "out2", json::object()}};
    const auto warm = orchestrator.getJob(orchestrator.updateAdapter("adapter", data, true));
    ASSERT_TRUE(warm);
    EXPECT_EQ(warm->status, LoRAOrchestrator::JobStatus::Failed);
    EXPECT_NE(warm->error_message.find("warm-start"), std::string::npos);
    EXPECT_FALSE(orchestrator.exists("adapter"));
    const auto full = orchestrator.getJob(orchestrator.updateAdapter("adapter", data, false));
    ASSERT_TRUE(full);
    EXPECT_EQ(full->status, LoRAOrchestrator::JobStatus::Failed);
    EXPECT_NE(full->error_message.find("no training backend"), std::string::npos);
    EXPECT_FALSE(orchestrator.exists("adapter"));
    std::atomic<int> calls{0};
    auto backend = std::make_shared<FailingSnapshotBackend>();
    backend->before_failure = [&](const std::atomic<bool>&) { ++calls; };
    orchestrator.setTrainingBackend(backend);
    auto policy = orchestrator.getAdapterSignaturePolicy();
    policy.require_signed_training = false;
    orchestrator.setAdapterSignaturePolicy(policy);
    const auto attempted = orchestrator.getJob(orchestrator.updateAdapter("adapter", data, false));
    ASSERT_TRUE(attempted);
    EXPECT_EQ(attempted->status, LoRAOrchestrator::JobStatus::Failed);
    EXPECT_EQ(attempted->error_message, "backend failure");
    EXPECT_EQ(calls.load(), 1);
    EXPECT_FALSE(orchestrator.exists("adapter"));
}

} // namespace

// ─── Adapter provenance signing / verification ─────────────────────────────

class AdapterProvenanceTest : public ::testing::Test {
protected:
    void SetUp() override {
        svc_ = std::make_shared<Ed25519SigningService>();
        signer_ = std::make_unique<AdapterProvenanceSigner>(svc_, Ed25519SigningService::kKeyId);
        verifier_ = std::make_unique<AdapterProvenanceVerifier>(
            svc_, std::set<std::string>{Ed25519SigningService::kKeyId});
        md_ = baseAdapterMetadata(sha256Hex(tensorData()));
        std::string err;
        ASSERT_TRUE(signer_->sign(md_, &err)) << err;
    }

    /// GGUF KV as the converter writes it (typed values, see THEMIS_KV_TYPES).
    json ggufKv() const {
        json kv = json::object();
        for (const auto& [k, v] : md_) {
            if (k.rfind("themis.", 0) != 0) continue;
            if (k == snapshot_keys::kRecordCount || k == "themis.adapter.rank") {
                kv[k] = static_cast<uint64_t>(std::stoull(v));
            } else if (k == snapshot_keys::kHoldoutFraction) {
                kv[k] = static_cast<double>(static_cast<float>(std::stod(v)));
            } else if (k == snapshot_keys::kPinned) {
                kv[k] = (v == "true");
            } else {
                kv[k] = v;
            }
        }
        kv["general.architecture"] = "llama";
        return kv;
    }

    /// Two little-endian F32 values (1.0f, 2.0f); contains NUL bytes.
    static std::string tensorData() { return adapterTensorData(); }
    std::shared_ptr<Ed25519SigningService> svc_;
    std::unique_ptr<AdapterProvenanceSigner> signer_;
    std::unique_ptr<AdapterProvenanceVerifier> verifier_;
    std::map<std::string, std::string> md_;
};

TEST_F(AdapterProvenanceTest, SignedMetadataVerifies) {
    auto v = verifier_->verifyMetadata(md_);
    EXPECT_EQ(v.status, ProvenanceVerification::Status::Verified) << v.error;
    EXPECT_EQ(v.key_id, Ed25519SigningService::kKeyId);
    EXPECT_EQ(md_.at(provenance_keys::kCanonicalSha256),
              sha256Hex(md_.at(provenance_keys::kCanonicalJson)));
    EXPECT_EQ(v.signed_fields.count("format"), 0u);  // non-themis keys are not signed
    EXPECT_EQ(v.signed_fields.at(snapshot_keys::kTenantId), "tenant-a");
}

TEST_F(AdapterProvenanceTest, TamperingAnySignedKeyFailsVerification) {
    for (const auto& [k, v] : md_) {
        if (k.rfind("themis.", 0) != 0 || k.rfind(provenance_keys::kPrefix, 0) == 0) continue;
        auto tampered = md_;
        tampered[k] = v + "x";
        EXPECT_EQ(verifier_->verifyMetadata(tampered).status, ProvenanceVerification::Status::Invalid)
            << "tampered key " << k;
    }
    auto added = md_;
    added["themis.adapter.extra"] = "injected";
    EXPECT_EQ(verifier_->verifyMetadata(added).status, ProvenanceVerification::Status::Invalid);

    auto removed = md_;
    removed.erase(snapshot_keys::kMerkleRoot);
    EXPECT_EQ(verifier_->verifyMetadata(removed).status, ProvenanceVerification::Status::Invalid);

    auto sig = md_;
    sig[provenance_keys::kSignature][0] = sig[provenance_keys::kSignature][0] == '0' ? '1' : '0';
    EXPECT_EQ(verifier_->verifyMetadata(sig).status, ProvenanceVerification::Status::Invalid);
}

TEST_F(AdapterProvenanceTest, UnsignedAndUntrustedKeyHandling) {
    auto unsigned_md = baseAdapterMetadata(sha256Hex(tensorData()));
    auto u = verifier_->verifyMetadata(unsigned_md);
    EXPECT_EQ(u.status, ProvenanceVerification::Status::Unsigned);
    EXPECT_FALSE(u.acceptable(/*require_signed=*/true));
    EXPECT_TRUE(u.acceptable(/*require_signed=*/false));

    AdapterProvenanceVerifier strict(svc_, {"some-other-key"});
    EXPECT_EQ(strict.verifyMetadata(md_).status, ProvenanceVerification::Status::Invalid);

    AdapterProvenanceVerifier other_key(std::make_shared<Ed25519SigningService>());
    EXPECT_EQ(other_key.verifyMetadata(md_).status, ProvenanceVerification::Status::Invalid);
}

TEST_F(AdapterProvenanceTest, GgufKvVerificationIsBoundToSignedPayload) {
    auto kv = ggufKv();
    auto ok = verifier_->verifyGgufKv(kv);
    EXPECT_EQ(ok.status, ProvenanceVerification::Status::Verified) << ok.error;

    for (auto it = kv.begin(); it != kv.end(); ++it) {
        const std::string& k = it.key();
        if (k.rfind("themis.", 0) != 0 || k.rfind(provenance_keys::kPrefix, 0) == 0) continue;
        json t = kv;
        if (t[k].is_string()) t[k] = t[k].get<std::string>() + "x";
        else if (t[k].is_boolean()) t[k] = !t[k].get<bool>();
        else if (t[k].is_number_unsigned()) t[k] = t[k].get<uint64_t>() + 1;
        else t[k] = t[k].get<double>() + 0.5;
        EXPECT_EQ(verifier_->verifyGgufKv(t).status, ProvenanceVerification::Status::Invalid)
            << "tampered GGUF key " << k;
    }
    json extra = kv;
    extra["themis.adapter.extra"] = "x";
    EXPECT_EQ(verifier_->verifyGgufKv(extra).status, ProvenanceVerification::Status::Invalid);
    json missing = kv;
    missing.erase(snapshot_keys::kMerkleRoot);
    EXPECT_EQ(verifier_->verifyGgufKv(missing).status, ProvenanceVerification::Status::Invalid);
    json payload = kv;
    payload[provenance_keys::kCanonicalJson] = kv[provenance_keys::kCanonicalJson].get<std::string>() + " ";
    EXPECT_EQ(verifier_->verifyGgufKv(payload).status, ProvenanceVerification::Status::Invalid);
}

TEST_F(AdapterProvenanceTest, ImportRejectsConverterSuccessWithTruncatedGguf) {
    const auto root = uniqueTempDir("gguf_truncated");
    const auto package = root / "package";
    writeAdapterPackage(package, md_);

    LoRAOrchestrator::Config config;
    config.use_multi_lora_manager = false;
    config.training.base_model = "llama-3-8b";
    config.training.artifact_root = (root / "artifacts").string();
    LoRAOrchestrator orchestrator(config);
    orchestrator.setAdapterProvenanceVerifier(
        std::make_shared<AdapterProvenanceVerifier>(svc_,
            std::set<std::string>{Ed25519SigningService::kKeyId}));
    orchestrator.setAdapterConverter([](const std::string&, const json&, const std::string& output) {
        std::ofstream out(output, std::ios::binary);
        out.write("GGUF", 4);
        TrainingJobResult result;
        result.success = static_cast<bool>(out);
        result.gguf_adapter_path = output;
        return result;
    });

    const auto result = orchestrator.importAdapterPackage("support-de", package.string());
    EXPECT_FALSE(result.success);
    EXPECT_NE(result.error.find("structurally valid LoRA adapter"), std::string::npos);
    EXPECT_FALSE(orchestrator.exists("support-de"));
}

TEST_F(AdapterProvenanceTest, ImportRejectsNonAdapterGguf) {
    const auto root = uniqueTempDir("gguf_non_adapter");
    const auto package = root / "package";
    writeAdapterPackage(package, md_);

    LoRAOrchestrator::Config config;
    config.use_multi_lora_manager = false;
    config.training.base_model = "llama-3-8b";
    config.training.artifact_root = (root / "artifacts").string();
    LoRAOrchestrator orchestrator(config);
    orchestrator.setAdapterProvenanceVerifier(
        std::make_shared<AdapterProvenanceVerifier>(svc_,
            std::set<std::string>{Ed25519SigningService::kKeyId}));
    orchestrator.setAdapterConverter([](const std::string&, const json& metadata,
                                        const std::string& output) {
        TrainingJobResult result;
        result.success = writeGgufAdapter(output, metadata, true, "model");
        result.gguf_adapter_path = output;
        result.error = result.success ? std::string{} : "cannot write test GGUF";
        return result;
    });

    const auto result = orchestrator.importAdapterPackage("support-de", package.string());
    EXPECT_FALSE(result.success);
    EXPECT_NE(result.error.find("structurally valid LoRA adapter"), std::string::npos);
    EXPECT_FALSE(orchestrator.exists("support-de"));
}

TEST_F(AdapterProvenanceTest, ImportRejectsGgufWithoutTensorDescriptors) {
    const auto root = uniqueTempDir("gguf_no_tensors");
    const auto package = root / "package";
    writeAdapterPackage(package, md_);

    LoRAOrchestrator::Config config;
    config.use_multi_lora_manager = false;
    config.training.base_model = "llama-3-8b";
    config.training.artifact_root = (root / "artifacts").string();
    LoRAOrchestrator orchestrator(config);
    orchestrator.setAdapterProvenanceVerifier(
        std::make_shared<AdapterProvenanceVerifier>(svc_,
            std::set<std::string>{Ed25519SigningService::kKeyId}));
    orchestrator.setAdapterConverter([](const std::string&, const json& metadata,
                                        const std::string& output) {
        TrainingJobResult result;
        result.success = writeGgufAdapter(output, metadata, false, "lora");
        result.gguf_adapter_path = output;
        result.error = result.success ? std::string{} : "cannot write test GGUF";
        return result;
    });

    const auto result = orchestrator.importAdapterPackage("support-de", package.string());
    EXPECT_FALSE(result.success);
    EXPECT_NE(result.error.find("structurally valid LoRA adapter"), std::string::npos);
    EXPECT_FALSE(orchestrator.exists("support-de"));
}

TEST_F(AdapterProvenanceTest, ImportRejectsGgufMetadataThatDiffersFromSignature) {
    const auto root = uniqueTempDir("gguf_tampered");
    const auto package = root / "package";
    writeAdapterPackage(package, md_);

    LoRAOrchestrator::Config config;
    config.use_multi_lora_manager = false;
    config.training.base_model = "llama-3-8b";
    config.training.artifact_root = (root / "artifacts").string();
    LoRAOrchestrator orchestrator(config);
    orchestrator.setAdapterProvenanceVerifier(
        std::make_shared<AdapterProvenanceVerifier>(svc_,
            std::set<std::string>{Ed25519SigningService::kKeyId}));
    orchestrator.setAdapterConverter([](const std::string&, const json& metadata,
                                        const std::string& output) {
        json tampered = metadata;
        tampered["themis.training.snapshot.merkle_root"] =
            tampered["themis.training.snapshot.merkle_root"].get<std::string>() + "x";
        TrainingJobResult result;
        result.success = writeGgufAdapter(output, tampered);
        result.gguf_adapter_path = output;
        result.error = result.success ? std::string{} : "cannot write test GGUF";
        return result;
    });

    const auto result = orchestrator.importAdapterPackage("support-de", package.string());
    EXPECT_FALSE(result.success);
    EXPECT_NE(result.error.find("GGUF provenance rejected"), std::string::npos);
    EXPECT_FALSE(orchestrator.exists("support-de"));
}

TEST_F(AdapterProvenanceTest, ImportAcceptsStructurallyValidSignedGgufAdapter) {
    const auto root = uniqueTempDir("gguf_valid");
    const auto package = root / "package";
    writeAdapterPackage(package, md_);

    LoRAOrchestrator::Config config;
    config.use_multi_lora_manager = false;
    config.training.base_model = "llama-3-8b";
    config.training.artifact_root = (root / "artifacts").string();
    LoRAOrchestrator orchestrator(config);
    orchestrator.setAdapterProvenanceVerifier(
        std::make_shared<AdapterProvenanceVerifier>(svc_,
            std::set<std::string>{Ed25519SigningService::kKeyId}));
    orchestrator.setAdapterConverter([](const std::string&, const json& metadata,
                                        const std::string& output) {
        TrainingJobResult result;
        result.success = writeGgufAdapter(output, metadata);
        result.gguf_adapter_path = output;
        result.error = result.success ? std::string{} : "cannot write test GGUF";
        return result;
    });

    const auto result = orchestrator.importAdapterPackage("support-de", package.string());
    ASSERT_TRUE(result.success) << result.error;
    EXPECT_FALSE(result.registered);
    EXPECT_TRUE(orchestrator.exists("support-de"));
}

TEST_F(AdapterProvenanceTest, SafetensorsRewriteRoundTripAndTensorTamper) {
    const auto dir = uniqueTempDir("st");
    const auto file = dir / "adapter_model.safetensors";
    writeSafetensors(file, {{"format", "pt"}}, tensorData());
    ASSERT_TRUE(SafetensorsPackageValidator::inspectFile(file).valid);

    std::string err;
    ASSERT_TRUE(rewriteSafetensorsMetadata(file, md_, &err)) << err;
    auto insp = SafetensorsPackageValidator::inspectFile(file);
    ASSERT_TRUE(insp.valid) << insp.error;
    EXPECT_EQ(insp.metadata, md_);
    auto ok = verifier_->verifySafetensorsFile(file);
    EXPECT_EQ(ok.status, ProvenanceVerification::Status::Verified) << ok.error;
    const auto tensor_hash = SafetensorsPackageValidator::sha256OfTensorData(file, insp);
    auto replacement_metadata = md_;
    replacement_metadata["format"] = "pt";
    ASSERT_TRUE(rewriteSafetensorsMetadata(file, replacement_metadata, &err)) << err;
    insp = SafetensorsPackageValidator::inspectFile(file);
    ASSERT_TRUE(insp.valid) << insp.error;
    EXPECT_EQ(insp.metadata, replacement_metadata);
    EXPECT_EQ(SafetensorsPackageValidator::sha256OfTensorData(file, insp), tensor_hash);
    EXPECT_EQ(verifier_->verifySafetensorsFile(file).status,
              ProvenanceVerification::Status::Verified);

    // Flip one tensor byte (last byte of the file).
    {
        std::fstream f(file, std::ios::in | std::ios::out | std::ios::binary);
        f.seekp(-1, std::ios::end);
        f.put('\x41');
    }
    EXPECT_EQ(verifier_->verifySafetensorsFile(file).status, ProvenanceVerification::Status::Invalid);

    std::error_code ec;
    fs::remove_all(dir, ec);
}
