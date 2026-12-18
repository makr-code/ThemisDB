/**
 * @file llm_wiki_plugin_impl.cpp
 * @brief Full implementation of LLMWikiPluginImpl.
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

namespace {

static constexpr std::size_t kMaxIngestFiles = 10'000;
static constexpr std::uintmax_t kMaxIngestFileBytes = 16ULL * 1024ULL * 1024ULL;
static constexpr std::uintmax_t kDefaultMaxCorpusBytes = 64ULL * 1024ULL * 1024ULL;
static constexpr std::uintmax_t kHardMaxCorpusBytes = 256ULL * 1024ULL * 1024ULL;
static constexpr uint64_t kFnvPrime = 0x00000100000001B3ULL;
static constexpr uint64_t kFnvOffsetBasis = 0xcbf29ce484222325ULL;

uint64_t fnv1a64(std::string_view data) noexcept {
    uint64_t hash = kFnvOffsetBasis;
    for (unsigned char c : data) {
        hash ^= static_cast<uint64_t>(c);
        hash *= kFnvPrime;
    }
    return hash;
}

/**
 * @brief Hash Embed.
 * @param[in] text Input parameter.
 * @param[in] dim Input parameter.
 * @return Return value.
 * @details Calls: vec(), tok_re(), std::sregex_iterator(), begin(), end(), str(), std::transform(), std::tolower().
 */
std::vector<float> hashEmbed(const std::string& text, int dim) {
    if (dim <= 0) {
      dim = 128;
    }
    std::vector<float> vec(static_cast<std::size_t>(dim), 0.0f);

    static const std::regex tok_re("[A-Za-z0-9_\\-]+");
    auto it = std::sregex_iterator(text.begin(), text.end(), tok_re);
    auto end = std::sregex_iterator();

    for (; it != end; ++it) {
        std::string tok = (*it)[0].str();
        std::transform(tok.begin(), tok.end(), tok.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        uint64_t h = fnv1a64(tok);
        int idx = static_cast<int>(h % static_cast<uint64_t>(dim));
        vec[static_cast<std::size_t>(idx)] += 1.0f;
    }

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
 * @brief Contains Unsafe Pattern.
 * @param[in] text Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: reserve(), size(), std::tolower(), find().
 */
bool containsUnsafePattern(const std::string& text) {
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

/**
 * @brief Match Glob.
 * @param[in] path Input parameter.
 * @param[in] glob Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: empty(), size(), substr(), extension(), string().
 */
bool matchGlob(const std::filesystem::path& path, const std::string& glob) {
    if (glob.empty() || glob == "*") {
      return true;
    }
    if (glob.size() > 2 && glob[0] == '*' && glob[1] == '.') {
        std::string ext = glob.substr(1);
        return path.extension().string() == ext;
    }
    return true;
}

class CandidateReader final : public themis::llm::IWikiIndexReader {
public:
    explicit CandidateReader(std::vector<themis::llm::WikiChunk> candidates)
        : candidates_(std::move(candidates)) {}

    [[nodiscard]] std::vector<themis::llm::WikiChunk> query(
        const std::string&,
        int,
        float) const override {
        return candidates_;
    }

    [[nodiscard]] bool isReady() const noexcept override { return true; }

private:
    std::vector<themis::llm::WikiChunk> candidates_;
};

} // anonymous namespace

PluginCapabilities LLMWikiPluginImpl::getCapabilities() const {
    PluginCapabilities caps;
    caps.thread_safe = true;
    caps.supports_batching = true;
    return caps;
}

/**
 * @brief Initialize.
 * @param[in] config_json Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: spdlog::warn(), std::string(), ok().
 */
bool LLMWikiPluginImpl::initialize(const char* config_json) {
    if (!config_json) {
        spdlog::warn("[llm_wiki] IThemisPlugin::initialize called with null config");
        return false;
    }
    return this->initialize(std::string(config_json)).ok();
}

void LLMWikiPluginImpl::shutdown() noexcept {
    try {
        /**
         * @brief Lock.
         * @param[in] mutex_ Input parameter.
         * @return Return value.
         */
        std::unique_lock<std::shared_mutex> lock(mutex_);

        if (!json_index_path_.empty() && !chunks_.empty()) {
            // persistence hook for in-memory index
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
        chunk_text_bytes_ = 0;
        initialized_ = false;
        spdlog::info("[llm_wiki] Plugin shut down");
    } catch (const std::exception& e) {
        spdlog::error("[llm_wiki] Exception during shutdown: {}", e.what());
    } catch (...) {
        spdlog::error("[llm_wiki] Unknown exception during shutdown");
    }
}

/**
 * @brief Initialize.
 * @param[in] config_json Input parameter.
 * @return Return value.
 * @details Calls: lock(), empty(), Status::Ok(), nlohmann::json::parse(), contains(), loadProcessPolicy_locked(), ok(), Status::Error().
 */
Status LLMWikiPluginImpl::initialize(const std::string& config_json) {
    std::unique_lock<std::shared_mutex> lock(mutex_);
    initialized_ = false;
    embedding_provider_ = "hash";
    embedding_dim_ = 128;
    splitter_max_tokens_ = 220;
    splitter_overlap_tokens_ = 40;
    max_corpus_bytes_ = kDefaultMaxCorpusBytes;
    workspace_root_.clear();
    fail_open_ = false;
    has_wikipedia_license_ = false;
    json_index_path_.clear();
    process_policy_path_.clear();
    process_policy_hot_reload_ = false;
    process_policy_.reset();
    process_policy_mtime_.reset();

    if (!themis::llm_wiki::isLLMWikiEnabled()) {
        return Status::PermissionDenied(
            "permission required: LLM Wiki plugin is not available in this ThemisDB edition. "
            "Upgrade to enterprise, hyperscaler, or military edition to use this feature.");
    }

    if (config_json.empty()) {
        return Status::InvalidArgument("initialize requires a non-empty JSON object");
    }

    try {
        const auto j = nlohmann::json::parse(config_json);
        if (!j.is_object()) {
            return Status::InvalidArgument("initialize configuration must be a JSON object");
        }
        if (j.contains("embedding_provider")) {
          embedding_provider_ = j["embedding_provider"].get<std::string>();
        }
        if (j.contains("embedding_dim")) {
          embedding_dim_ = j["embedding_dim"].get<int>();
        }
        if (j.contains("splitter_max_tokens")) {
          splitter_max_tokens_ = j["splitter_max_tokens"].get<int>();
        }
        if (j.contains("splitter_overlap_tokens")) {
          splitter_overlap_tokens_ = j["splitter_overlap_tokens"].get<int>();
        }
        if (j.contains("max_corpus_bytes")) {
            const auto configured_limit = j["max_corpus_bytes"].get<std::int64_t>();
            if (configured_limit <= 0
                || static_cast<std::uintmax_t>(configured_limit) > kHardMaxCorpusBytes) {
                return Status::InvalidArgument(
                    "max_corpus_bytes must be positive and no greater than 268435456");
            }
            max_corpus_bytes_ = static_cast<std::uintmax_t>(configured_limit);
        }
        if (j.contains("workspace_root")) {
          workspace_root_ = j["workspace_root"].get<std::string>();
        }
        if (j.contains("fail_open")) {
          fail_open_ = j["fail_open"].get<bool>();
        }
        if (j.contains("llm_wiki_wikipedia")) {
          has_wikipedia_license_ = j["llm_wiki_wikipedia"].get<bool>();
        }
        if (j.contains("json_index_path")) {
          json_index_path_ = j["json_index_path"].get<std::string>();
        }
        if (j.contains("process_policy_path")) {
          process_policy_path_ = j["process_policy_path"].get<std::string>();
        }
        if (j.contains("process_policy_hot_reload")) {
          process_policy_hot_reload_ = j["process_policy_hot_reload"].get<bool>();
        }

        if (embedding_dim_ <= 0) {
            return Status::InvalidArgument("embedding_dim must be greater than zero");
        }
        if (splitter_max_tokens_ <= 0) {
            return Status::InvalidArgument("splitter_max_tokens must be greater than zero");
        }
        if (splitter_overlap_tokens_ < 0
            || splitter_overlap_tokens_ >= splitter_max_tokens_) {
            return Status::InvalidArgument(
                "splitter_overlap_tokens must be non-negative and less than splitter_max_tokens");
        }
        if (chunk_text_bytes_ > max_corpus_bytes_) {
            return Status::InvalidArgument(
                "max_corpus_bytes cannot be below the accepted in-memory corpus size");
        }

        const auto policy_status = loadProcessPolicy_locked("initialize");
        if (!policy_status.ok()) {
            return policy_status;
        }

        initialized_ = true;
        return Status::Ok();
    } catch (const nlohmann::json::exception& e) {
        return Status::InvalidArgument(std::string("invalid initialize configuration: ") + e.what());
    } catch (const std::exception& e) {
        return Status::Error(std::string("initialize failed: ") + e.what());
    }
}

/**
 * @brief Ingest.
 * @param[in] source_path Path to the source.
 * @param[in] opts Input parameter.
 * @return Return value.
 */
WikiIngestResult LLMWikiPluginImpl::ingest(
    const std::string& source_path,
    const WikiIngestOptions& opts)
{
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::unique_lock<std::shared_mutex> lock(mutex_);
    WikiIngestResult result = {};
    const auto started = std::chrono::steady_clock::now();

    if (!initialized_) {
        result.status = Status::NotInitialized();
        result.errors = 1;
        result.failed_files.push_back(source_path);
        return result;
    }
    if (const auto policy_status = maybeReloadProcessPolicy_locked();
        !policy_status.ok()) {
        result.status = policy_status;
        result.errors = 1;
        result.failed_files.push_back(source_path);
        return result;
    }

    if (source_path.empty()) {
        result.status = Status::InvalidArgument("source_path must not be empty");
        result.errors = 1;
        return result;
    }
    if (opts.splitter_max_tokens <= 0
        || opts.splitter_overlap_tokens < 0
        || opts.splitter_overlap_tokens >= opts.splitter_max_tokens) {
        result.status = Status::InvalidArgument(
            "splitter limits must be positive and overlap must be less than max tokens");
        result.errors = 1;
        result.failed_files.push_back(source_path);
        return result;
    }

    std::error_code ec;
    namespace fs = std::filesystem;
    const fs::path source(source_path);
    std::vector<fs::path> files;
    if (fs::is_regular_file(source, ec)) {
        if (matchGlob(source, opts.file_glob)) {
            files.push_back(source);
        }
    } else if (fs::is_directory(source, ec)) {
        auto options = fs::directory_options::skip_permission_denied;
        const auto add_file = [&](const fs::directory_entry& entry) {
            std::error_code entry_ec;
            if (entry.is_regular_file(entry_ec) && !entry_ec
                && matchGlob(entry.path(), opts.file_glob)) {
                files.push_back(entry.path());
            }
        };
        if (opts.recursive) {
            for (const auto& entry : fs::recursive_directory_iterator(source, options, ec)) {
                add_file(entry);
            }
        } else {
            for (const auto& entry : fs::directory_iterator(source, options, ec)) {
                add_file(entry);
            }
        }
    } else {
        result.status = Status::InvalidArgument("source_path does not name a file or directory");
        result.errors = 1;
        result.failed_files.push_back(source_path);
        return result;
    }
    if (ec) {
        result.status = Status::Error("failed to enumerate source_path: " + ec.message());
        result.errors = 1;
        result.failed_files.push_back(source_path);
        return result;
    }
    std::sort(files.begin(), files.end());
    if (files.size() > kMaxIngestFiles) {
        result.status = Status::InvalidArgument(
            "source_path exceeds the 10000-file ingest limit");
        result.errors = 1;
        result.failed_files.push_back(source_path);
        return result;
    }

    const std::string requested_workspace =
        opts.workspace_root.value_or(workspace_root_);
    if (!requested_workspace.empty() && !workspace_root_.empty()
        && requested_workspace != workspace_root_) {
        result.status = Status::InvalidArgument(
            "requested workspace_root does not match the initialized workspace");
        result.errors = 1;
        result.failed_files.push_back(source_path);
        return result;
    }
    if (!requested_workspace.empty() && !workspace_) {
        workspace_ = std::make_unique<WikiWorkspaceOrchestrator>();
        workspace_root_ = requested_workspace;
        const auto init_status = workspace_->init(workspace_root_);
        if (!init_status.ok()) {
            result.status = init_status;
            result.errors = 1;
            result.failed_files.push_back(source_path);
            return result;
        }
    }

    std::unordered_set<std::string> known_documents;
    for (const auto& chunk : chunks_) {
        known_documents.insert(chunk.doc_id);
    }

    const themis::llm::WikiChunkSplitter splitter(
        opts.splitter_max_tokens, opts.splitter_overlap_tokens);
    for (const auto& file : files) {
        const std::string path = file.string();
        if (opts.skip_existing && known_documents.contains(path)) {
            result.chunks_skipped += 1;
            continue;
        }

        std::error_code size_ec;
        const auto file_size = fs::file_size(file, size_ec);
        if (size_ec || file_size > kMaxIngestFileBytes) {
            result.errors += 1;
            result.failed_files.push_back(path);
            continue;
        }

        std::ifstream input(file, std::ios::binary);
        if (!input) {
            result.errors += 1;
            result.failed_files.push_back(path);
            continue;
        }
        std::ostringstream buffer;
        buffer << input.rdbuf();
        if (input.bad()) {
            result.errors += 1;
            result.failed_files.push_back(path);
            continue;
        }

        auto file_chunks = splitter.split(path, buffer.str());
        if (file_chunks.empty()) {
            result.errors += 1;
            result.failed_files.push_back(path);
            continue;
        }

        std::uintmax_t file_chunk_bytes = 0;
        for (const auto& chunk : file_chunks) {
            if (chunk.text.size() > max_corpus_bytes_ - file_chunk_bytes) {
                file_chunk_bytes = max_corpus_bytes_ + 1;
                break;
            }
            file_chunk_bytes += static_cast<std::uintmax_t>(chunk.text.size());
        }
        if (file_chunk_bytes > max_corpus_bytes_
            || file_chunk_bytes > max_corpus_bytes_ - chunk_text_bytes_) {
            result.errors += 1;
            result.failed_files.push_back(path);
            continue;
        }

        if (workspace_) {
            const auto workspace_result = workspace_->ingest(path, opts, file_chunks);
            if (workspace_result.errors > 0) {
                result.errors += workspace_result.errors;
                result.failed_files.insert(result.failed_files.end(),
                    workspace_result.failed_files.begin(), workspace_result.failed_files.end());
                continue;
            }
        }

        chunks_.insert(chunks_.end(), file_chunks.begin(), file_chunks.end());
        chunk_text_bytes_ += file_chunk_bytes;
        known_documents.insert(path);
        result.files_processed += 1;
        result.chunks_written += static_cast<int>(file_chunks.size());
    }

    if (files.empty()) {
        result.status = Status::Error("no files matched the configured file_glob");
        result.errors = 1;
        result.failed_files.push_back(source_path);
    } else if (result.errors > 0) {
        result.status = Status::Error("ingest completed with partial failures");
        result.degraded = result.files_processed > 0;
    }
    result.duration = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - started);
    return result;
}

WikiQueryResult LLMWikiPluginImpl::query(
    const std::string& query_text,
    [[maybe_unused]] const WikiQueryOptions& opts)
{
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::unique_lock<std::shared_mutex> lock(mutex_);
    WikiQueryResult result;
    const auto started = std::chrono::steady_clock::now();

    if (!initialized_) {
        result.status = Status::NotInitialized();
        return result;
    }
    if (const auto policy_status = maybeReloadProcessPolicy_locked();
        !policy_status.ok()) {
        result.status = policy_status;
        return result;
    }
    if (query_text.empty()) {
        result.status = Status::InvalidArgument("query_text must not be empty");
        return result;
    }
    if (opts.top_k <= 0 || opts.min_score < 0.0f || opts.min_score > 1.0f) {
        result.status = Status::InvalidArgument(
            "top_k must be positive and min_score must be in [0, 1]");
        return result;
    }

    result.query_flagged_for_prompt_injection = containsUnsafePattern(query_text);
    if (result.query_flagged_for_prompt_injection) {
        if (!fail_open_) {
            result.status = Status::PermissionDenied("query rejected by prompt-injection guardrail");
            return result;
        }
        result.degraded = true;
    }

    std::vector<themis::llm::WikiChunk> chunks = {};
    const auto retrieved = inMemoryBm25(query_text, opts.top_k, opts.min_score);
    for (const auto& chunk : retrieved) {
        if (!containsUnsafePattern(chunk.text)) {
            chunks.push_back(chunk);
        } else {
            result.filtered_unsafe_chunks++;
        }
    }
    result.candidates = std::move(chunks);
    if (opts.save_as_page) {
        const std::string save_root = opts.workspace_root.value_or(workspace_root_);
        if (save_root.empty() || !workspace_) {
            result.candidates.clear();
            result.status = Status::InvalidArgument(
                "save_as_page requires an initialized workspace");
            return result;
        }
        if (save_root != workspace_root_) {
            result.candidates.clear();
            result.status = Status::InvalidArgument(
                "requested workspace_root does not match the initialized workspace");
            return result;
        }
        CandidateReader reader(result.candidates);
        const bool was_flagged = result.query_flagged_for_prompt_injection;
        const int filtered_count = result.filtered_unsafe_chunks;
        const bool was_degraded = result.degraded;
        auto persisted = workspace_->query(query_text, opts, reader);
        persisted.query_flagged_for_prompt_injection = was_flagged;
        persisted.filtered_unsafe_chunks = filtered_count;
        persisted.degraded = was_degraded;
        result = std::move(persisted);
    }
    result.duration = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - started);
    return result;
}

std::vector<themis::llm::WikiChunk> LLMWikiPluginImpl::inMemoryBm25(
    const std::string& query_text,
    int top_k,
    float min_score) const
{

    const auto tokenize = [](const std::string& text) {
        static const std::regex token_re("[A-Za-z0-9_\\-]+");
        std::unordered_set<std::string> tokens;
        for (std::sregex_iterator it(text.begin(), text.end(), token_re), end;
             it != end; ++it) {
            std::string token = (*it)[0].str();
            std::transform(token.begin(), token.end(), token.begin(),
                [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            tokens.insert(std::move(token));
        }
        return tokens;
    };

    const auto query_tokens = tokenize(query_text);
    std::vector<themis::llm::WikiChunk> results;
    results.reserve(chunks_.size());
    if (query_tokens.empty()) {
        return results;
    }

    for (auto chunk : chunks_) {
        const auto chunk_tokens = tokenize(chunk.text);
        std::size_t overlap = 0;
        for (const auto& token : query_tokens) {
            overlap += chunk_tokens.contains(token) ? 1U : 0U;
        }
        chunk.score = static_cast<float>(overlap)
                    / static_cast<float>(query_tokens.size());
        if (chunk.score >= min_score && overlap > 0) {
            results.push_back(std::move(chunk));
        }
    }
    std::stable_sort(results.begin(), results.end(),
        [](const auto& lhs, const auto& rhs) { return lhs.score > rhs.score; });
    if (top_k > 0 && results.size() > static_cast<std::size_t>(top_k)) {
        results.resize(static_cast<std::size_t>(top_k));
    }
    return results;
}

/**
 * @brief Load Process Policy locked.
 * @param[in] context_label Input parameter.
 * @return Return value.
 * @details Calls: empty(), reset(), Status::Ok(), themis::llm_wiki::ProcessPolicyManager::loadFromYaml(), ok(), Status::Error(), std::string(), std::filesystem::last_write_time().
 */
Status LLMWikiPluginImpl::loadProcessPolicy_locked(const char* context_label) {
    if (process_policy_path_.empty()) {
        process_policy_.reset();
        process_policy_mtime_.reset();
        return Status::Ok();
    }

    themis::llm_wiki::LLMWikiProcessPolicy candidate;
    const auto status = themis::llm_wiki::ProcessPolicyManager::loadFromYaml(
        process_policy_path_, candidate);
    if (!status.ok()) {
        return Status::Error(std::string("[llm_wiki] process policy ")
                             + (context_label ? context_label : "load")
                             + " failed: " + status.message);
    }

    std::error_code ec;
    const auto mtime = std::filesystem::last_write_time(process_policy_path_, ec);
    if (!ec) {
        process_policy_mtime_ = mtime;
    }

    process_policy_ = std::move(candidate);
    return Status::Ok();
}

/**
 * @brief Maybe Reload Process Policy locked.
 * @return Return value.
 * @details Calls: empty(), Status::Ok(), std::filesystem::last_write_time(), Status::Error(), has_value(), loadProcessPolicy_locked(), ok().
 */
Status LLMWikiPluginImpl::maybeReloadProcessPolicy_locked() {
    if (!process_policy_hot_reload_ || process_policy_path_.empty()) {
        return Status::Ok();
    }

    std::error_code ec;
    const auto current_mtime = std::filesystem::last_write_time(process_policy_path_, ec);
    if (ec) {
        return Status::Error("[llm_wiki] process policy hot-reload failed: cannot stat policy file");
    }
    if (process_policy_mtime_.has_value() && current_mtime <= *process_policy_mtime_) {
        return Status::Ok();
    }

    const auto previous_policy = process_policy_;
    const auto previous_mtime = process_policy_mtime_;
    const auto reload_status = loadProcessPolicy_locked("hot_reload");
    if (!reload_status.ok()) {
        process_policy_ = previous_policy;
        process_policy_mtime_ = previous_mtime;
        return reload_status;
    }
    return Status::Ok();
}

/**
 * @brief Wiki Init.
 * @param[in] workspace_root Input parameter.
 * @return Return value.
 * @details Calls: lock(), init().
 */
Status LLMWikiPluginImpl::wikiInit(const std::string& workspace_root) {
    std::unique_lock<std::shared_mutex> lock(mutex_);
    if (!initialized_) {
        return Status::NotInitialized();
    }
    if (workspace_root.empty()) {
        return Status::InvalidArgument("workspace_root must not be empty");
    }
    workspace_root_ = workspace_root;
    if (!workspace_) {
      workspace_ = std::make_unique<WikiWorkspaceOrchestrator>();
    }
    return workspace_->init(workspace_root_);
}

/**
 * @brief Wiki Ingest.
 * @param[in] source_path Path to the source.
 * @param[in] opts Input parameter.
 * @return Return value.
 */
WikiIngestResult LLMWikiPluginImpl::wikiIngest(
    const std::string& source_path,
    const WikiIngestOptions& opts)
{
    return ingest(source_path, opts);
}

/**
 * @brief Wiki Query.
 * @param[in] query_text Input parameter.
 * @param[in] opts Input parameter.
 * @return Return value.
 */
WikiQueryResult LLMWikiPluginImpl::wikiQuery(
    const std::string& query_text,
    const WikiQueryOptions& opts)
{
    return query(query_text, opts);
}

/**
 * @brief Wiki Lint.
 * @param[in] workspace_root Input parameter.
 * @param[in] max_staleness_days Input parameter.
 * @return Return value.
 */
WikiLintResult LLMWikiPluginImpl::wikiLint(
    const std::string& workspace_root,
    int max_staleness_days)
{
    std::unique_lock<std::shared_mutex> lock(mutex_);
    if (!initialized_) {
        WikiLintResult result;
        result.status = Status::NotInitialized();
        return result;
    }
    if (!workspace_root_.empty() && workspace_root != workspace_root_) {
        WikiLintResult result;
        result.status = Status::InvalidArgument(
            "requested workspace_root does not match the initialized workspace");
        return result;
    }
    if (workspace_root.empty()) {
        WikiLintResult result;
        result.status = Status::InvalidArgument("workspace_root must not be empty");
        return result;
    }
    if (max_staleness_days < 0) {
        WikiLintResult result;
        result.status = Status::InvalidArgument(
            "max_staleness_days must be non-negative");
        return result;
    }
    if (!workspace_) {
      workspace_ = std::make_unique<WikiWorkspaceOrchestrator>();
    }
    WikiLintResult result = workspace_->lint(workspace_root, max_staleness_days);
    return result;
}

/**
 * @brief Ingest Wikipedia Dump.
 * @param[in] dump_path Path to the dump.
 * @param[in] opts Input parameter.
 * @return Return value.
 */
WikiIngestResult LLMWikiPluginImpl::ingestWikipediaDump(
    const std::string& dump_path,
    const WikiDumpIngestOptions& opts)
{
    WikiIngestResult result;
    std::unique_lock<std::shared_mutex> lock(mutex_);
    if (!initialized_) {
        result.status = Status::NotInitialized();
        result.errors = 1;
        result.failed_files.push_back(dump_path);
        return result;
    }
    const auto gate = themis::llm_wiki::enforceFeatureGate("llm_wiki_wikipedia");
    if (!gate.ok()) {
        result.status = gate;
        result.errors = 1;
        result.failed_files.push_back(dump_path);
        return result;
    }
    if (!has_wikipedia_license_ || dump_path.empty()) {
        result.status = Status::InvalidArgument(
            "Wikipedia dump ingestion requires llm_wiki_wikipedia=true and a non-empty dump_path");
        result.errors = 1;
        result.failed_files.push_back(dump_path);
        return result;
    }
    result.status = Status::Error("Wikipedia dump ingestion is not implemented by this build");
    result.errors = 1;
    result.failed_files.push_back(dump_path);
    (void)opts;
    return result;
}

/**
 * @brief Stats.
 * @param[in] workspace_root Input parameter.
 * @return Return value.
 * @details Calls: empty().
 */
WikiWorkspaceStats LLMWikiPluginImpl::stats(const std::string& workspace_root) {
    std::unique_lock<std::shared_mutex> lock(mutex_);
    WikiWorkspaceStats result;
    if (!initialized_) {
        return result;
    }
    std::unordered_set<std::string> docs;
    for (const auto& chunk : chunks_) {
        if (!chunk.doc_id.empty()) {
            docs.insert(chunk.doc_id);
        }
    }
    result.total_chunks = static_cast<int>(chunks_.size());
    result.total_docs = static_cast<int>(docs.size());
    result.embedding_provider = embedding_provider_;
    result.rocksdb_backed = false;
    if (workspace_) {
        auto workspace_stats =
            workspace_->stats(workspace_root.empty() ? workspace_root_ : workspace_root);
        result.wiki_pages = workspace_stats.wiki_pages;
        result.open_tasks = workspace_stats.open_tasks;
        result.orphan_pages = workspace_stats.orphan_pages;
        result.provenance_records = workspace_stats.provenance_records;
        result.llm_iterations = workspace_stats.llm_iterations;
        result.reanchor_required_pages = workspace_stats.reanchor_required_pages;
        result.average_synthetic_chain_length = workspace_stats.average_synthetic_chain_length;
        result.max_synthetic_chain_length = workspace_stats.max_synthetic_chain_length;
        result.average_provenance_confidence = workspace_stats.average_provenance_confidence;
    }
    return result;
}

} // namespace llm_wiki
} // namespace plugins
} // namespace themis
