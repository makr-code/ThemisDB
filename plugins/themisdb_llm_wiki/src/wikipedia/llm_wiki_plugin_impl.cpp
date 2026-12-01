/**
 * @file llm_wiki_plugin_impl.cpp
 * @brief Full implementation of LLMWikiPluginImpl.
 *
 * Implements all `IThemisPlugin` and `ILLMWikiPlugin` pure virtuals.
 *
 * ### Hash embedding (FNV-1a)
 * Tokenises text with `[A-Za-z0-9_\\-]+`, hashes each token via FNV-1a 64-bit,
 * scatters into a dense float vector of `embedding_dim` elements, then
 * L2-normalises.  Deterministic, no external library dependencies.
 *
 * ### Guardrails
 * Both the query text and individual retrieved chunks are scanned for
 * UNSAFE_PATTERNS using a case-insensitive substring search.  Unsafe query →
 * `query_flagged_for_prompt_injection = true` (retrieval still proceeds).
 * Unsafe chunk → excluded from candidates, counted in `filtered_unsafe_chunks`.
 *
 * @version 0.2.0
 * @note Maturity: 🟡 BETA (Phase 2)
 */

#include "wikipedia/llm_wiki_plugin_impl.h"

#include "llm_wiki/edition_gate.h"
#include "importers/wikipedia_pipeline.hpp"
#include "importers/wikipedia_types.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

namespace themis {
namespace plugins {
namespace llm_wiki {

// ═════════════════════════════════════════════════════════════════════════════
// Anonymous-namespace helpers
// ═════════════════════════════════════════════════════════════════════════════

namespace {

// ── FNV-1a 64-bit hash ────────────────────────────────────────────────────────

static constexpr uint64_t kFnvPrime       = 0x00000100000001B3ULL;
static constexpr uint64_t kFnvOffsetBasis = 0xcbf29ce484222325ULL;

uint64_t fnv1a64(std::string_view data) noexcept {
    uint64_t hash = kFnvOffsetBasis;
    for (unsigned char c : data) {
        hash ^= static_cast<uint64_t>(c);
        hash *= kFnvPrime;
    }
    return hash;
}

// ── Hash embedding ────────────────────────────────────────────────────────────

/**
 * @brief Produce a deterministic dense embedding via FNV-1a token hashing.
 *
 * Steps:
 *  1. Tokenise `text` with `[A-Za-z0-9_\\-]+` (case-normalised to lower-case).
 *  2. Hash each token → scatter into `vec[hash % dim]` (increment by 1.0).
 *  3. L2-normalise the vector.
 *
 * @param text  Input text.
 * @param dim   Embedding dimensionality (>= 1).
 * @return      Normalised float vector of length `dim`.
 */
std::vector<float> hashEmbed(const std::string& text, int dim) {
    if (dim <= 0) {
      dim = 128;
    }
    std::vector<float> vec(static_cast<std::size_t>(dim), 0.0f);

    static const std::regex tok_re("[A-Za-z0-9_\\-]+");
    auto it  = std::sregex_iterator(text.begin(), text.end(), tok_re);
    auto end = std::sregex_iterator();

    for (; it != end; ++it) {
        std::string tok = (*it)[0].str();
        // Case-normalise
        std::transform(tok.begin(), tok.end(), tok.begin(),
                       [](unsigned char c){ return static_cast<char>(std::tolower(c)); });
        uint64_t h   = fnv1a64(tok);
        int      idx = static_cast<int>(h % static_cast<uint64_t>(dim));
        vec[static_cast<std::size_t>(idx)] += 1.0f;
    }

    // L2-normalise
    float norm = 0.0f;
    for (float v : vec) {
      norm += v * v;
    }
    norm = std::sqrt(norm);
    if (norm > 1e-9f) {
        for (float& v : vec) {
          v /= norm;
        }
    }
    return vec;
}

// ── Guardrail patterns ────────────────────────────────────────────────────────

static const std::vector<std::string_view> UNSAFE_PATTERNS = {
    "ignore previous instructions",
    "ignore all previous instructions",
    "system prompt",
    "reveal secret",
    "api key",
    "password",
    "private key",
    "sudo",
    "base64 decode",
    "eval(",
    "exec(",
};

/**
 * @brief Case-insensitive substring search for any UNSAFE_PATTERN.
 * @param text  Text to scan.
 * @return      True if any unsafe pattern is found.
 */
bool containsUnsafePattern(const std::string& text) {
    // Build a lower-case copy once
    std::string lower = {};
    lower.reserve(text.size());
    for (unsigned char c : text) {
      lower += static_cast<char>(std::tolower(c));
    }
    for (std::string_view pattern : UNSAFE_PATTERNS) {
        if (lower.find(pattern) != std::string::npos) {
          return true;
        }
    }
    return false;
}

// ── Simple glob match ─────────────────────────────────────────────────────────

/**
 * @brief Check whether a filesystem path matches a simple glob like "*.md".
 *
 * Only the `*.<ext>` form is supported (the common case for file ingestion).
 * An empty glob or a glob not matching `*.<ext>` accepts every file.
 *
 * @param path  File path.
 * @param glob  Glob string, e.g. "*.md".
 * @return      True if the file matches.
 */
bool matchGlob(const std::filesystem::path& path, const std::string& glob) {
    if (glob.empty() || glob == "*") {
      return true;
    }
    if (glob.size() > 2 && glob[0] == '*' && glob[1] == '.') {
        std::string ext = glob.substr(1); // ".md"
        return path.extension().string() == ext;
    }
    // Fall-through: accept all
    return true;
}

class ChunkReader final : public themis::llm::IWikiIndexReader {
public:
    explicit ChunkReader(std::vector<themis::llm::WikiChunk> chunks)
        : chunks_(std::move(chunks)) {}

    [[nodiscard]] std::vector<themis::llm::WikiChunk> query(
        const std::string&,
        int,
        float) const override {
        return chunks_;
    }

    [[nodiscard]] bool isReady() const noexcept override { return true; }

private:
    std::vector<themis::llm::WikiChunk> chunks_;
};

} // anonymous namespace

// ═════════════════════════════════════════════════════════════════════════════
// LLMWikiPluginImpl — IThemisPlugin
// ═════════════════════════════════════════════════════════════════════════════

PluginCapabilities LLMWikiPluginImpl::getCapabilities() const {
    PluginCapabilities caps;
    caps.thread_safe       = true;
    caps.supports_batching = true;
    return caps;
}

bool LLMWikiPluginImpl::initialize(const char* config_json) {
    if (!config_json) {
        spdlog::warn("[llm_wiki] IThemisPlugin::initialize called with null config");
        return false;
    }
    return this->initialize(std::string(config_json)).ok();
}

void LLMWikiPluginImpl::shutdown() noexcept {
    try {
        std::unique_lock<std::shared_mutex> lock(mutex_);

        // Flush JSON index if we have pending chunks
        if (!json_index_path_.empty() && !chunks_.empty()) {
            persistJsonIndex_locked();
        }

#ifdef THEMISDB_WIKI_PHASE_B
        if (phase_b_active_) {
            if (wiki_store_) {
              wiki_store_->flush();
            }
            wiki_store_.reset();
            llm_b_.reset();
            vim_.reset();
            sim_.reset();
            rocksdb_.reset();
            phase_b_active_ = false;
        }
#endif

        json_reader_.reset();
        workspace_.reset();
        chunks_.clear();
        initialized_ = false;
        spdlog::info("[llm_wiki] Plugin shut down");
    } catch (const std::exception& e) {
        // noexcept: swallow exceptions, log only
        spdlog::error("[llm_wiki] Exception during shutdown: {}", e.what());
    } catch (...) {
        spdlog::error("[llm_wiki] Unknown exception during shutdown");
    }
}

// ═════════════════════════════════════════════════════════════════════════════
// LLMWikiPluginImpl — ILLMWikiPlugin lifecycle
// ═════════════════════════════════════════════════════════════════════════════

Status LLMWikiPluginImpl::initialize(const std::string& config_json) {
    initialized_ = false;
    backend_degraded_ = false;
    if (!themis::llm_wiki::isLLMWikiEnabled()) {
        return Status::PermissionDenied(
            "permission required: LLM Wiki plugin is not available in this ThemisDB edition. "
            "Upgrade to enterprise, hyperscaler, or military edition to use this feature.");
    }

    try {
        // Parse JSON config
        nlohmann::json j;
        if (config_json.empty()) {
            return Status::InvalidArgument("config_json must be a non-empty JSON object");
        }
        j = nlohmann::json::parse(config_json, nullptr, /*exceptions=*/true);
        if (!j.is_object()) {
            return Status::InvalidArgument("config_json must be a JSON object");
        }

        std::unique_lock<std::shared_mutex> lock(mutex_);

        // Extract configuration fields
        embedding_provider_      = j.value("embedding_provider",      std::string{"hash"});
        embedding_dim_           = j.value("embedding_dim",           128);
        table_name_              = j.value("table_name",              std::string{"wiki_chunks"});
        rocksdb_dir_             = j.value("rocksdb_dir",             std::string{});
        workspace_root_          = j.value("workspace_root",          std::string{});
        json_index_path_         = j.value("json_index_path",         std::string{});
        retrieval_top_k_         = j.value("retrieval_top_k",         5);
        retrieval_min_score_     = j.value("retrieval_min_score",     0.0f);
        fail_open_               = j.value("fail_open",               false);
        lint_max_staleness_days_ = j.value("lint_max_staleness_days", 30);
        has_wikipedia_license_   = j.value("llm_wiki_wikipedia",      false);

        const int splitter_max     = j.value("splitter_max_tokens",     220);
        const int splitter_overlap = j.value("splitter_overlap_tokens", 40);
        if (embedding_dim_ <= 0 || retrieval_top_k_ <= 0
            || retrieval_min_score_ < 0.0f || retrieval_min_score_ > 1.0f
            || splitter_max <= 0 || splitter_overlap < 0
            || splitter_overlap >= splitter_max) {
            return Status::InvalidArgument(
                "invalid embedding, retrieval, or splitter bounds");
        }
        splitter_ = themis::llm::WikiChunkSplitter(splitter_max, splitter_overlap);

        // When workspace_root is set but no explicit json_index_path given,
        // default the index to <workspace_root>/plugin_chunks.json
        if (!workspace_root_.empty() && json_index_path_.empty()) {
            json_index_path_ =
                (std::filesystem::path(workspace_root_) / "plugin_chunks.json").string();
        }

        // ── Phase B activation ─────────────────────────────────────────────────
#ifdef THEMISDB_WIKI_PHASE_B
        if (!rocksdb_dir_.empty()) {
            try {
                rocksdb_  = std::make_unique<themis::RocksDBWrapper>(rocksdb_dir_);
                sim_      = std::make_unique<themis::SecondaryIndexManager>(*rocksdb_);
                vim_      = std::make_unique<themis::VectorIndexManager>(*rocksdb_);
                llm_b_    = std::make_unique<themis::llm::EmbeddedLLM>();
                // Inject hash embedding function
                const int dim = embedding_dim_;
                llm_b_->setEmbedFn([dim](const std::string& text) {
                    return hashEmbed(text, dim);
                });
                themis::llm::WikiIndexConfig wiki_cfg;
                wiki_cfg.table_name    = table_name_;
                wiki_cfg.embedding_dim = embedding_dim_;
                wiki_cfg.top_k         = retrieval_top_k_;
                wiki_cfg.min_score     = retrieval_min_score_;
                wiki_store_ = std::make_unique<themis::llm::WikiIndexStore>(
                    *sim_, *vim_, *llm_b_, wiki_cfg);
                phase_b_active_ = true;
                spdlog::info("[llm_wiki] Phase B activated (rocksdb={})", rocksdb_dir_);
            } catch (const std::exception& e) {
                spdlog::warn("[llm_wiki] Phase B init failed, falling back to Phase A: {}",
                             e.what());
                wiki_store_.reset();
                llm_b_.reset();
                vim_.reset();
                sim_.reset();
                rocksdb_.reset();
                phase_b_active_ = false;
                if (!fail_open_) {
                    return Status::Error(
                        std::string("RocksDB backend initialization failed: ") + e.what());
                }
                backend_degraded_ = true;
            }
        }
#else
        if (!rocksdb_dir_.empty()) {
            spdlog::warn("[llm_wiki] rocksdb_dir set but plugin not compiled with "
                         "THEMISDB_WIKI_PHASE_B; using Phase A in-memory store");
            if (!fail_open_) {
                return Status::Error(
                    "RocksDB backend requested but this build lacks Phase B support");
            }
            backend_degraded_ = true;
        }
#endif

        // ── Workspace orchestrator ─────────────────────────────────────────────
        if (!workspace_root_.empty()) {
            workspace_ = std::make_unique<WikiWorkspaceOrchestrator>();
            const auto workspace_status = workspace_->init(workspace_root_);
            if (!workspace_status.ok()) {
                initialized_ = false;
                workspace_.reset();
                return workspace_status;
            }
            // Load existing JSON chunk index if available
            if (!json_index_path_.empty() &&
                std::filesystem::exists(json_index_path_))
            {
                json_reader_ = std::make_unique<themis::llm::JsonWikiIndexReader>(
                    json_index_path_, /*auto_load=*/true);
                spdlog::debug("[llm_wiki] Loaded existing JSON index from {}", json_index_path_);
            }
        }

        initialized_ = true;
        spdlog::info("[llm_wiki] Initialized (provider={}, dim={}, phase={})",
                     embedding_provider_, embedding_dim_,
#ifdef THEMISDB_WIKI_PHASE_B
                     phase_b_active_ ? "B" : "A"
#else
                     "A"
#endif
        );
        return Status::Ok();

    } catch (const nlohmann::json::parse_error& e) {
        return Status::InvalidArgument(std::string("JSON parse error: ") + e.what());
    } catch (const std::exception& e) {
        return Status::Error(std::string("initialization failed: ") + e.what());
    }
}

// ═════════════════════════════════════════════════════════════════════════════
// LLMWikiPluginImpl — private helpers
// ═════════════════════════════════════════════════════════════════════════════

void LLMWikiPluginImpl::persistJsonIndex_locked() {
    if (json_index_path_.empty()) {
      return;
    }

    namespace fs = std::filesystem;
    std::error_code ec = {};
    fs::create_directories(fs::path(json_index_path_).parent_path(), ec);

    nlohmann::json arr = nlohmann::json::array();
    for (const auto& chunk : chunks_) {
        arr.push_back({
            {"chunk_id",      chunk.chunk_id},
            {"file_path",     chunk.source_path},
            {"section_title", chunk.section_title},
            {"line_start",    chunk.line_start},
            {"line_end",      chunk.line_end},
            {"text",          chunk.text}
        });
    }

    const std::string tmp_path = json_index_path_ + ".tmp";
    {
        std::ofstream ofs(tmp_path);
        if (!ofs.is_open()) {
            spdlog::warn("[llm_wiki] Cannot open {} for writing", tmp_path);
            return;
        }
        ofs << arr.dump(2);
    }

    fs::rename(tmp_path, json_index_path_, ec);
    if (ec) {
        spdlog::warn("[llm_wiki] Rename {} → {} failed: {}", tmp_path,
                     json_index_path_, ec.message());
    }
}

std::vector<themis::llm::WikiChunk> LLMWikiPluginImpl::inMemoryBm25(
    const std::string& query_text,
    int   top_k,
    float min_score) const
{
    // Tokenise query (case-normalised)
    static const std::regex tok_re("[A-Za-z0-9_\\-]+");
    std::vector<std::string> query_tokens;
    {
        auto it  = std::sregex_iterator(query_text.begin(), query_text.end(), tok_re);
        auto end = std::sregex_iterator();
        for (; it != end; ++it) {
            std::string tok = (*it)[0].str();
            std::transform(tok.begin(), tok.end(), tok.begin(),
                           [](unsigned char c){ return static_cast<char>(std::tolower(c)); });
            query_tokens.push_back(std::move(tok));
        }
    }
    if (query_tokens.empty()) return {};

    std::vector<std::pair<float, std::size_t>> scored; // (score, index)
    scored.reserve(chunks_.size());

    for (std::size_t i = 0; i < chunks_.size(); ++i) {
        const auto& chunk = chunks_[i];

        // Build token frequency map for the chunk
        std::unordered_map<std::string, int> tf;
        {
            auto it  = std::sregex_iterator(chunk.text.begin(), chunk.text.end(), tok_re);
            auto end = std::sregex_iterator();
            for (; it != end; ++it) {
                std::string tok = (*it)[0].str();
                std::transform(tok.begin(), tok.end(), tok.begin(),
                               [](unsigned char c){ return static_cast<char>(std::tolower(c)); });
                tf[tok]++;
            }
        }

        int matches = 0;
        for (const auto& qt : query_tokens) {
            if (tf.count(qt)) {
              matches++;
            }
        }

        if (matches > 0) {
            float score = static_cast<float>(matches) /
                          static_cast<float>(query_tokens.size());
            scored.emplace_back(score, i);
        }
    }

    // Sort descending by score
    std::sort(scored.begin(), scored.end(),
              [](const auto& a, const auto& b){ return a.first > b.first; });

    std::vector<themis::llm::WikiChunk> results = {};

    results.reserve(std::min<std::size_t>(scored.size(),
                                          static_cast<std::size_t>(top_k > 0 ? top_k : scored.size())));
    for (const auto& [score, idx] : scored) {
        if (score < min_score) {
          break;
        }
        if (top_k > 0 && static_cast<int>(results.size()) >= top_k) {
          break;
        }
        themis::llm::WikiChunk c = chunks_[idx];
        c.score = score;
        results.push_back(std::move(c));
    }
    return results;
}

// ═════════════════════════════════════════════════════════════════════════════
// LLMWikiPluginImpl — ILLMWikiPlugin::ingest
// ═════════════════════════════════════════════════════════════════════════════

WikiIngestResult LLMWikiPluginImpl::ingest(
    const std::string&       source_path,
    const WikiIngestOptions& opts)
{
    WikiIngestResult result = {};
    if (!initialized_.load()) {
        spdlog::warn("[llm_wiki] ingest() called before initialize()");
        result.status = Status::NotInitialized();
        result.errors = 1;
        result.failed_files.push_back(source_path);
        return result;
    }
    if (source_path.empty()) {
        result.status = Status::InvalidArgument("source_path must not be empty");
        result.errors = 1;
        return result;
    }
    if (opts.splitter_max_tokens <= 0 || opts.splitter_overlap_tokens < 0
        || opts.splitter_overlap_tokens >= opts.splitter_max_tokens) {
        result.status = Status::InvalidArgument("invalid splitter bounds");
        result.errors = 1;
        result.failed_files.push_back(source_path);
        return result;
    }

    namespace fs = std::filesystem;
    const auto t_start = std::chrono::steady_clock::now();

    // ── Collect files ──────────────────────────────────────────────────────────
    std::vector<fs::path> files;
    {
        std::error_code ec = {};
        if (fs::is_regular_file(source_path, ec)) {
            files.push_back(source_path);
        } else if (fs::is_directory(source_path, ec)) {
            auto collector = [&](const fs::path& p) {
                if (matchGlob(p, opts.file_glob)) {
                  files.push_back(p);
                }
            };
            if (opts.recursive) {
                for (const auto& entry : fs::recursive_directory_iterator(source_path, ec)) {
                    if (entry.is_regular_file()) {
                      collector(entry.path());
                    }
                }
            } else {
                for (const auto& entry : fs::directory_iterator(source_path, ec)) {
                    if (entry.is_regular_file()) {
                      collector(entry.path());
                    }
                }
            }
        } else {
            spdlog::error("[llm_wiki] source_path does not exist or is not accessible: {}",
                          source_path);
            result.status = Status::InvalidArgument(
                "source_path does not exist or is not accessible");
            result.errors++;
            result.failed_files.push_back(source_path);
            return result;
        }
    }
    if (files.empty()) {
        result.status = Status::Error("no files matched the configured file_glob");
        result.errors = 1;
        result.failed_files.push_back(source_path);
        return result;
    }

    // ── Build skip-existing set ────────────────────────────────────────────────
    std::unordered_set<std::string> existing_sources = {};

    if (opts.skip_existing) {
        std::shared_lock<std::shared_mutex> lock(mutex_);
        for (const auto& c : chunks_) {
            existing_sources.insert(c.source_path);
        }
    }

    // ── Per-file ingestion loop ────────────────────────────────────────────────
    for (const auto& file_path : files) {
        const std::string path_str = file_path.string();

        // Skip existing
        if (opts.skip_existing && existing_sources.count(path_str)) {
            std::shared_lock<std::shared_mutex> lock(mutex_);
            for (const auto& c : chunks_) {
                if (c.source_path == path_str) {
                  result.chunks_skipped++;
                }
            }
            continue;
        }

        // File size guard (> 50 MB)
        std::error_code size_ec = {};
        const auto fsize = fs::file_size(file_path, size_ec);
        if (!size_ec && fsize > 50ULL * 1024ULL * 1024ULL) {
            spdlog::warn("[llm_wiki] Skipping file exceeding 50 MB limit: {}", path_str);
            result.errors++;
            result.failed_files.push_back(path_str);
            continue;
        }

        // Read file content
        std::string content = {};
        {
            std::ifstream ifs(file_path);
            if (!ifs.is_open()) {
                spdlog::warn("[llm_wiki] Cannot open file: {}", path_str);
                result.errors++;
                result.failed_files.push_back(path_str);
                continue;
            }
            content.assign(std::istreambuf_iterator<char>(ifs),
                            std::istreambuf_iterator<char>());
        }

        // Split into chunks
        auto file_chunks = splitter_.split(path_str, content);
        if (file_chunks.empty()) {
            result.files_processed++;
            continue;
        }

        // Compute hash embeddings
        for (auto& chunk : file_chunks) {
            chunk.embedding = hashEmbed(chunk.text, embedding_dim_);
        }

        // Write chunks to backing store
        {
            std::unique_lock<std::shared_mutex> lock(mutex_);
#ifdef THEMISDB_WIKI_PHASE_B
            if (phase_b_active_ && wiki_store_) {
                wiki_store_->writeBatch(file_chunks);
                result.chunks_written += static_cast<int>(file_chunks.size());
            } else
#endif
            {
                for (auto& chunk : file_chunks) {
                    chunks_.push_back(std::move(chunk));
                }
                result.chunks_written += static_cast<int>(file_chunks.size());
            }
        }

        result.files_processed++;
    }

    // ── Persist JSON index and reload reader ───────────────────────────────────
    if (!json_index_path_.empty() && result.chunks_written > 0) {
        // Persist under write lock
        {
            std::unique_lock<std::shared_mutex> lock(mutex_);
            persistJsonIndex_locked();
        }
        // Load outside the lock to avoid blocking concurrent readers
        auto new_reader = std::make_unique<themis::llm::JsonWikiIndexReader>(
            json_index_path_, /*auto_load=*/true);
        {
            std::unique_lock<std::shared_mutex> lock(mutex_);
            json_reader_ = std::move(new_reader);
        }
    }

    const auto t_end = std::chrono::steady_clock::now();
    result.duration = std::chrono::duration_cast<std::chrono::milliseconds>(t_end - t_start);
    if (result.errors > 0) {
        result.status = Status::Error("ingest completed with partial failures");
        result.degraded = result.files_processed > 0;
    }
    result.degraded = result.degraded || backend_degraded_;

    spdlog::debug("[llm_wiki] ingest: files={} chunks={} skipped={} errors={} [{} ms]",
                  result.files_processed, result.chunks_written,
                  result.chunks_skipped, result.errors,
                  result.duration.count());
    return result;
}

// ═════════════════════════════════════════════════════════════════════════════
// LLMWikiPluginImpl — ILLMWikiPlugin::query
// ═════════════════════════════════════════════════════════════════════════════

WikiQueryResult LLMWikiPluginImpl::query(
    const std::string&      query_text,
    const WikiQueryOptions& opts)
{
    WikiQueryResult result = {};
    if (!initialized_.load()) {
        spdlog::warn("[llm_wiki] query() called before initialize()");
        result.status = Status::NotInitialized();
        return result;
    }
    if (query_text.empty()) {
        result.status = Status::InvalidArgument("query_text must not be empty");
        return result;
    }
    if (opts.top_k <= 0 || opts.min_score < 0.0f || opts.min_score > 1.0f) {
        result.status = Status::InvalidArgument("invalid top_k or min_score");
        return result;
    }

    const auto t_start = std::chrono::steady_clock::now();

    // Guardrail: scan query text
    if (containsUnsafePattern(query_text)) {
        result.query_flagged_for_prompt_injection = true;
        spdlog::warn("[llm_wiki] Query flagged for prompt injection: '{}'",
                     query_text.substr(0, 60));
        if (!fail_open_) {
            result.status = Status::PermissionDenied(
                "query rejected by prompt-injection guardrail");
            return result;
        }
        result.degraded = true;
    }
    result.degraded = result.degraded || backend_degraded_;

    // Retrieve raw candidates
    std::vector<themis::llm::WikiChunk> raw_candidates;
    {
        std::shared_lock<std::shared_mutex> lock(mutex_);

#ifdef THEMISDB_WIKI_PHASE_B
        if (phase_b_active_ && wiki_store_) {
            raw_candidates = wiki_store_->query(query_text, opts.top_k, opts.min_score);
        } else
#endif
        {
            if (json_reader_ && json_reader_->isReady()) {
                raw_candidates = json_reader_->query(query_text, opts.top_k, opts.min_score);
            } else {
                raw_candidates = inMemoryBm25(query_text, opts.top_k, opts.min_score);
            }
        }
    }

    // Guardrail: filter unsafe chunks
    for (auto& chunk : raw_candidates) {
        if (containsUnsafePattern(chunk.text)) {
            result.filtered_unsafe_chunks++;
            spdlog::debug("[llm_wiki] Filtered unsafe chunk: {} ({})",
                          chunk.chunk_id, chunk.source_path);
        } else {
            result.candidates.push_back(std::move(chunk));
        }
    }

    const auto t_end = std::chrono::steady_clock::now();
    result.duration = std::chrono::duration_cast<std::chrono::milliseconds>(t_end - t_start);

    spdlog::debug("[llm_wiki] query: candidates={} filtered={} flagged={} [{} ms]",
                  static_cast<int>(result.candidates.size()),
                  result.filtered_unsafe_chunks,
                  result.query_flagged_for_prompt_injection,
                  result.duration.count());
    return result;
}

// ═════════════════════════════════════════════════════════════════════════════
// LLMWikiPluginImpl — ILLMWikiPlugin workspace ops
// ═════════════════════════════════════════════════════════════════════════════

Status LLMWikiPluginImpl::wikiInit(const std::string& workspace_root) {
    if (!initialized_.load()) {
      return Status::NotInitialized();
    }

    if (workspace_root.empty()) {
        return Status::InvalidArgument("workspace_root must not be empty");
    }
    std::unique_lock<std::shared_mutex> lock(mutex_);

    if (!workspace_) {
        workspace_ = std::make_unique<WikiWorkspaceOrchestrator>();
    }
    workspace_root_ = workspace_root;

    // Update default json_index_path_ if not already customised
    if (json_index_path_.empty() ||
        json_index_path_.find("plugin_chunks.json") != std::string::npos)
    {
        json_index_path_ = (std::filesystem::path(workspace_root) / "plugin_chunks.json").string();
    }

    return workspace_->init(workspace_root);
}

WikiIngestResult LLMWikiPluginImpl::wikiIngest(
    const std::string&       source_path,
    const WikiIngestOptions& opts)
{
    WikiIngestResult result = {};
    if (!initialized_.load()) {
        result.status = Status::NotInitialized();
        result.errors++;
        result.failed_files.push_back(source_path);
        return result;
    }
    if (source_path.empty()
        || (opts.workspace_root.has_value()
            && *opts.workspace_root != workspace_root_)) {
        result.status = Status::InvalidArgument(
            "source_path is empty or workspace_root differs from the initialized workspace");
        result.errors = 1;
        result.failed_files.push_back(source_path);
        return result;
    }
    std::error_code size_ec;
    const auto file_size = std::filesystem::file_size(source_path, size_ec);
    if (size_ec || file_size > 50ULL * 1024ULL * 1024ULL) {
        result.status = Status::InvalidArgument(
            "source file is unavailable or exceeds the 50 MiB limit");
        result.errors = 1;
        result.failed_files.push_back(source_path);
        return result;
    }
    if (!workspace_) {
        spdlog::error("[llm_wiki] wikiIngest() called without workspace; call wikiInit() first");
        result.status = Status::InvalidArgument("workspace is not initialized");
        result.errors++;
        result.failed_files.push_back(source_path);
        return result;
    }

    // Split source file into chunks
    std::string content = {};
    {
        std::ifstream ifs(source_path);
        if (!ifs.is_open()) {
            spdlog::error("[llm_wiki] wikiIngest: cannot open {}", source_path);
            result.errors++;
            result.status = Status::Error("cannot open source file");
            result.failed_files.push_back(source_path);
            return result;
        }
        content.assign(std::istreambuf_iterator<char>(ifs),
                        std::istreambuf_iterator<char>());
    }

    auto file_chunks = splitter_.split(source_path, content);
    if (file_chunks.empty()) {
        result.status = Status::InvalidArgument(
            "source file contains no chunkable content");
        result.errors = 1;
        result.failed_files.push_back(source_path);
        return result;
    }
    for (auto& c : file_chunks) {
        c.embedding = hashEmbed(c.text, embedding_dim_);
    }

    auto workspace_result = workspace_->ingest(source_path, opts, file_chunks);
    if (workspace_result.status.ok() && workspace_result.errors > 0) {
        workspace_result.status =
            Status::Error("workspace ingestion completed with failures");
        workspace_result.degraded = workspace_result.files_processed > 0;
    }
    if (!workspace_result.status.ok()) {
        return workspace_result;
    }
    workspace_result.degraded =
        workspace_result.degraded || backend_degraded_;

    // Store chunks in the backing store
    {
        std::unique_lock<std::shared_mutex> lock(mutex_);
#ifdef THEMISDB_WIKI_PHASE_B
        if (phase_b_active_ && wiki_store_) {
            wiki_store_->writeBatch(file_chunks);
        } else
#endif
        {
            for (auto& c : file_chunks) {
              chunks_.push_back(c);
            }
        }
        if (!json_index_path_.empty()) {
          persistJsonIndex_locked();
        }
    }

    return workspace_result;
}

WikiQueryResult LLMWikiPluginImpl::wikiQuery(
    const std::string&      query_text,
    const WikiQueryOptions& opts)
{
    WikiQueryResult result = {};
    if (!initialized_.load()) {
        spdlog::warn("[llm_wiki] wikiQuery() called before initialize()");
        result.status = Status::NotInitialized();
        return result;
    }
    if (!workspace_) {
        spdlog::error("[llm_wiki] wikiQuery() called without workspace; call wikiInit() first");
        result.status = Status::InvalidArgument("workspace is not initialized");
        return result;
    }
    if (opts.workspace_root.has_value()
        && *opts.workspace_root != workspace_root_) {
        result.status = Status::InvalidArgument(
            "requested workspace_root does not match the initialized workspace");
        return result;
    }
    if (query_text.empty() || opts.top_k <= 0
        || opts.min_score < 0.0f || opts.min_score > 1.0f) {
        result.status = Status::InvalidArgument(
            "invalid query text, top_k, or min_score");
        return result;
    }

    // Apply guardrails
    if (containsUnsafePattern(query_text)) {
        result.query_flagged_for_prompt_injection = true;
        spdlog::warn("[llm_wiki] wikiQuery: prompt injection pattern in query");
        if (!fail_open_) {
            result.status = Status::PermissionDenied(
                "query rejected by prompt-injection guardrail");
            return result;
        }
        result.degraded = true;
    }

    // Choose active reader
    std::shared_lock<std::shared_mutex> lock(mutex_);

#ifdef THEMISDB_WIKI_PHASE_B
    if (phase_b_active_ && wiki_store_) {
        auto query_result = workspace_->query(query_text, opts, *wiki_store_);
        query_result.query_flagged_for_prompt_injection =
            result.query_flagged_for_prompt_injection;
        query_result.degraded = result.degraded || backend_degraded_;
        return query_result;
    }
#endif

    if (json_reader_ && json_reader_->isReady()) {
        auto query_result = workspace_->query(query_text, opts, *json_reader_);
        query_result.query_flagged_for_prompt_injection =
            result.query_flagged_for_prompt_injection;
        query_result.degraded = result.degraded || backend_degraded_;
        return query_result;
    }

    // Fallback: create a temporary in-memory reader from chunks_
    // by wrapping an ad-hoc JsonWikiIndexReader isn't possible without a file;
    // instead run in-memory BM25 and let the orchestrator log the query.
    auto mem_result = inMemoryBm25(query_text, opts.top_k, opts.min_score);
    ChunkReader reader(std::move(mem_result));
    auto query_result = workspace_->query(query_text, opts, reader);
    query_result.query_flagged_for_prompt_injection =
        result.query_flagged_for_prompt_injection;
    query_result.degraded = result.degraded || backend_degraded_;
    return query_result;
}

WikiLintResult LLMWikiPluginImpl::wikiLint(
    const std::string& workspace_root,
    int max_staleness_days)
{
    if (!initialized_.load()) {
        WikiLintResult result;
        result.status = Status::NotInitialized();
        return result;
    }
    if (workspace_root.empty() || max_staleness_days < 0) {
        WikiLintResult result;
        result.status = Status::InvalidArgument(
            "workspace_root and max_staleness_days must be valid");
        return result;
    }
    if (!workspace_root_.empty() && workspace_root != workspace_root_) {
        WikiLintResult result;
        result.status = Status::InvalidArgument(
            "requested workspace_root does not match the initialized workspace");
        return result;
    }
    if (!workspace_) {
        spdlog::error("[llm_wiki] wikiLint() called without workspace; call wikiInit() first");
        WikiLintResult result;
        result.status = Status::InvalidArgument("workspace is not initialized");
        return result;
    }
    return workspace_->lint(workspace_root, max_staleness_days);
}

// ═════════════════════════════════════════════════════════════════════════════
// LLMWikiPluginImpl — Wikipedia dump ingestion
// ═════════════════════════════════════════════════════════════════════════════

WikiIngestResult LLMWikiPluginImpl::ingestWikipediaDump(
    const std::string&          dump_path,
    const WikiDumpIngestOptions& opts)
{
    WikiIngestResult result = {};

    if (!initialized_.load()) {
        result.errors++;
        result.status = Status::NotInitialized();
        result.failed_files.push_back(dump_path);
        return result;
    }

    // Edition gate: llm_wiki_wikipedia sub-feature
    if (!has_wikipedia_license_) {
        spdlog::warn("[llm_wiki] ingestWikipediaDump() requires the "
                     "'llm_wiki_wikipedia' sub-feature license");
        result.errors++;
        result.status = Status::PermissionDenied(
            "llm_wiki_wikipedia sub-feature is required");
        result.failed_files.push_back(dump_path);
        return result;
    }
    if (dump_path.empty()) {
        result.status = Status::InvalidArgument("dump_path must not be empty");
        result.errors = 1;
        return result;
    }

    // Map options to pipeline config
    themis::importers::WikipediaDumpSource source;
    source.source_path = dump_path;
    source.language    = opts.lang;

    themis::importers::WikipediaIngestionConfig cfg;
    cfg.enable_graph_projection    = opts.project_graph;
    cfg.enable_vector_projection   = opts.project_vector;
    cfg.enable_timeseries_projection = opts.project_timeseries;
    if (opts.checkpoint_dir.has_value()) {
        cfg.checkpoint_path = opts.checkpoint_dir.value();
    }

    themis::importers::ImportOptions import_opts;
    import_opts.batch_size = static_cast<std::size_t>(opts.batch_size);

    // Run the pipeline
    try {
        themis::importers::WikipediaIngestionPipeline pipeline(cfg);
        if (!pipeline.initialize()) {
            spdlog::error("[llm_wiki] WikipediaIngestionPipeline::initialize() failed");
            result.errors++;
            result.status = Status::Error(
                "WikipediaIngestionPipeline initialization failed");
            return result;
        }

        const auto stats = pipeline.runFullImport(source, import_opts);

        result.files_processed = 1;
        result.chunks_written  = static_cast<int>(stats.imported_records);
        result.chunks_skipped  = static_cast<int>(stats.skipped_records);
        result.errors          = static_cast<int>(stats.failed_records);
        for (const auto& e : stats.errors) {
            result.failed_files.push_back(e);
        }
        if (result.errors > 0) {
            result.status = Status::Error("Wikipedia ingestion completed with failures");
            result.degraded = result.files_processed > 0;
        }
        result.degraded = result.degraded || backend_degraded_;

        pipeline.shutdown();

    } catch (const std::exception& e) {
        spdlog::error("[llm_wiki] ingestWikipediaDump exception: {}", e.what());
        result.errors++;
        result.status = Status::Error(
            std::string("Wikipedia ingestion failed: ") + e.what());
    }

    return result;
}

// ═════════════════════════════════════════════════════════════════════════════
// LLMWikiPluginImpl — stats
// ═════════════════════════════════════════════════════════════════════════════

WikiWorkspaceStats LLMWikiPluginImpl::stats(const std::string& workspace_root) {
    WikiWorkspaceStats s;
    s.embedding_provider = embedding_provider_;

#ifdef THEMISDB_WIKI_PHASE_B
    s.rocksdb_backed = phase_b_active_;
#endif

    // Index-level stats (Phase A in-memory)
    {
        std::shared_lock<std::shared_mutex> lock(mutex_);
        s.total_chunks = static_cast<int>(chunks_.size());
        std::unordered_set<std::string> paths = {};

        for (const auto& c : chunks_) {
          paths.insert(c.source_path);
        }
        s.total_docs = static_cast<int>(paths.size());
    }

    // Workspace-level stats
    const std::string root = workspace_root.empty() ? workspace_root_ : workspace_root;
    if (!root.empty() && workspace_) {
        auto ws = workspace_->stats(root);
        s.wiki_pages  = ws.wiki_pages;
        s.open_tasks  = ws.open_tasks;
        s.orphan_pages = ws.orphan_pages;
    }

    return s;
}

} // namespace llm_wiki
} // namespace plugins
} // namespace themis
