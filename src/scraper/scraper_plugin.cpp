/**
 * @file scraper_plugin.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.11
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "scraper/scraper_plugin.h"
#include <sstream>
#include <stdexcept>
#include <chrono>
#include <thread>
#include <algorithm>
#include <cctype>
#include <cmath>

#ifdef THEMIS_ENABLE_CURL
#include <curl/curl.h>
#endif

#ifdef THEMIS_ENABLE_PUGIXML
#include <pugixml.hpp>
#endif

namespace themis {
namespace scraper {

// ============================================================================
// Construction
// ============================================================================

ScraperPlugin::ScraperPlugin()
    : evaluator_(std::make_shared<ScraperLLMEvaluator>())
    , writer_(std::make_shared<InMemoryScraperMetadataWriter>())
    , search_engine_(std::make_shared<HtmlSearchEngine>())
    , js_renderer_(nullptr)
    , api_client_(std::make_shared<HttpScraperApiClient>())
    , diagnostic_sink_(std::make_shared<NullScraperDiagnosticSink>()) {}

ScraperPlugin::ScraperPlugin(
    std::shared_ptr<IScraperLLMEvaluator>   evaluator,
    std::shared_ptr<IScraperMetadataWriter> writer,
    std::shared_ptr<IScraperSearchEngine>   search_engine,
    std::shared_ptr<IScraperJSRenderer>     js_renderer,
    std::shared_ptr<IScraperApiClient>      api_client)
    : evaluator_(std::move(evaluator))
    , writer_(std::move(writer))
    , search_engine_(std::move(search_engine))
    , js_renderer_(std::move(js_renderer))
    , api_client_(std::move(api_client))
    , diagnostic_sink_(std::make_shared<NullScraperDiagnosticSink>()) {}

// ============================================================================
// Dependency injection
// ============================================================================

/**
 * @brief Set Evaluator.
 * @param[in] e Input parameter.
 * @details Calls: std::move().
 */
void ScraperPlugin::setEvaluator(std::shared_ptr<IScraperLLMEvaluator> e) {
    std::lock_guard<std::mutex> lk(mutex_);
    evaluator_ = std::move(e);
}
/**
 * @brief Set Writer.
 * @param[in] w Input parameter.
 * @details Calls: std::move().
 */
void ScraperPlugin::setWriter(std::shared_ptr<IScraperMetadataWriter> w) {
    std::lock_guard<std::mutex> lk(mutex_);
    writer_ = std::move(w);
}
/**
 * @brief Set Search Engine.
 * @param[in] s Input parameter.
 * @details Calls: std::move().
 */
void ScraperPlugin::setSearchEngine(std::shared_ptr<IScraperSearchEngine> s) {
    std::lock_guard<std::mutex> lk(mutex_);
    search_engine_ = std::move(s);
}
/**
 * @brief Set Js Renderer.
 * @param[in] r Input parameter.
 * @details Calls: std::move().
 */
void ScraperPlugin::setJsRenderer(std::shared_ptr<IScraperJSRenderer> r) {
    std::lock_guard<std::mutex> lk(mutex_);
    js_renderer_ = std::move(r);
}
/**
 * @brief Set Api Client.
 * @param[in] c Input parameter.
 * @details Calls: std::move().
 */
void ScraperPlugin::setApiClient(std::shared_ptr<IScraperApiClient> c) {
    std::lock_guard<std::mutex> lk(mutex_);
    api_client_ = std::move(c);
}
/**
 * @brief Set Http Fetch.
 * @param[in] fn Input parameter.
 * @details Calls: std::move().
 */
void ScraperPlugin::setHttpFetch(HttpFn fn) {
    std::lock_guard<std::mutex> lk(mutex_);
    http_fn_ = std::move(fn);
}
/**
 * @brief Set Burst Controller.
 * @param[in] bc Input parameter.
 * @details Calls: std::move().
 */
void ScraperPlugin::setBurstController(std::shared_ptr<BurstCrawlController> bc) {
    std::lock_guard<std::mutex> lk(mutex_);
    burst_controller_ = std::move(bc);
}

void ScraperPlugin::setDiagnosticSink(
    std::shared_ptr<IScraperDiagnosticSink> sink) {
    std::lock_guard<std::mutex> lk(mutex_);
    diagnostic_sink_ = sink
        ? std::move(sink)
        : std::make_shared<NullScraperDiagnosticSink>();
}

// ============================================================================
// initialize()
// ============================================================================

/**
 * @brief Initialize.
 * @param[in] config Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lk(), clear(), empty(), get(), loadFromFile().
 */
bool ScraperPlugin::initialize(const ScraperConfig& config) {
    std::lock_guard<std::mutex> lk(mutex_);
    initialized_ = false;
    results_.clear();
    stats_ = ScraperRunStats{};
    pages_attempted_ = 0;

    UrlPolicy policy(config);
    const bool invalid_limits =
        config.crawl_options.max_depth <= 0 ||
        config.crawl_options.max_pages <= 0 ||
        config.crawl_options.request_delay_ms < 0 ||
        config.crawl_options.js_timeout_ms <= 0 ||
        config.crawl_options.js_timeout_ms >
            static_cast<int>(kMaxRenderTimeout.count()) ||
        config.search_options.max_result_pages < 0 ||
        config.api_options.max_pages <= 0 ||
        (config.api_options.pagination_mode != "page" &&
         config.api_options.pagination_mode != "cursor" &&
         config.api_options.pagination_mode != "offset" &&
         config.api_options.pagination_mode != "none") ||
        !std::isfinite(config.llm_options.quality_threshold) ||
        config.llm_options.quality_threshold < 0.0 ||
        config.llm_options.quality_threshold > 1.0;
    if (invalid_limits) {
        reportDiagnostic(ScraperError::kInternalError,
                         ScraperFaultSeverity::kFatal, "",
                         "Invalid scraper limits or quality threshold");
        return false;
    }
    const bool has_sources =
        !config.seed_urls.empty() ||
        !config.gov_sources.source_ids.empty() ||
        config.gov_sources.bund_enabled ||
        config.gov_sources.bundeslaender_enabled ||
        config.gov_sources.eu_enabled;
    if (!has_sources) {
        reportDiagnostic(ScraperError::kSourceNotFound,
                         ScraperFaultSeverity::kFatal, "",
                         "Scraper configuration contains no enabled source");
        return false;
    }
    if (!evaluator_ || !writer_) {
        reportDiagnostic(ScraperError::kInternalError,
                         ScraperFaultSeverity::kFatal, "",
                         "Required evaluator or metadata writer is unavailable");
        return false;
    }
    if (config.search_options.enabled && !search_engine_ &&
        config.crawl_options.render_mode != ScraperRenderMode::API_JSON &&
        config.crawl_options.render_mode != ScraperRenderMode::API_GRAPHQL) {
        reportDiagnostic(ScraperError::kInternalError,
                         ScraperFaultSeverity::kFatal, "",
                         "Search is enabled but no search engine is available");
        return false;
    }
    if ((config.crawl_options.render_mode == ScraperRenderMode::API_JSON ||
         config.crawl_options.render_mode == ScraperRenderMode::API_GRAPHQL) &&
        !api_client_) {
        reportDiagnostic(ScraperError::kInternalError,
                         ScraperFaultSeverity::kFatal, "",
                         "API render mode requires an API client");
        return false;
    }
    for (const auto& url : config.seed_urls) {
        if (url.empty() || !policy.isAllowed(url)) {
            reportDiagnostic(ScraperError::kSourceNotFound,
                             ScraperFaultSeverity::kFatal, url,
                             "Configured seed URL is empty or denied by URL policy");
            return false;
        }
    }

    config_ = config;

    // Set up JS renderer if configured
    if (config_.crawl_options.render_mode == ScraperRenderMode::JS_RENDERED &&
        !config_.crawl_options.js_renderer_cmd.empty()) {
        if (!js_renderer_ ||
            dynamic_cast<InMemoryJSRenderer*>(js_renderer_.get()) == nullptr) {
            js_renderer_ = std::make_shared<SubprocessJSRenderer>(
                config_.crawl_options.js_renderer_cmd);
        }
    }
    if (config_.crawl_options.render_mode == ScraperRenderMode::JS_RENDERED &&
        (!js_renderer_ || !js_renderer_->isAvailable())) {
        reportDiagnostic(ScraperError::kRenderTimeout,
                         ScraperFaultSeverity::kFatal, "",
                         "JS render mode requested without an available renderer");
        return false;
    }

    // Load gov catalog overrides
    gov_catalog_ = GovSourceCatalog{};
    if (!config_.gov_sources.custom_catalog_path.empty()) {
#ifndef THEMIS_ENABLE_YAML
        reportDiagnostic(ScraperError::kSourceNotFound,
                         ScraperFaultSeverity::kFatal, "",
                         "Configured source catalog requires yaml-cpp support");
        return false;
#else
        try {
            gov_catalog_.loadFromFile(config_.gov_sources.custom_catalog_path);
        } catch (const std::exception& e) {
            reportDiagnostic(ScraperError::kSourceNotFound,
                             ScraperFaultSeverity::kFatal, "",
                             std::string("Configured source catalog failed to load: ") +
                                 e.what());
            return false;
        }
#endif
    }

    std::vector<const GovDataSource*> selected_sources;
    if (!config_.gov_sources.source_ids.empty()) {
        for (const auto& id : config_.gov_sources.source_ids) {
            const auto* source = gov_catalog_.findById(id);
            if (!source) {
                reportDiagnostic(ScraperError::kSourceNotFound,
                                 ScraperFaultSeverity::kFatal, "",
                                 "Configured source id is unknown: " + id);
                return false;
            }
            selected_sources.push_back(source);
        }
    } else {
        const auto append_type = [&](GovSourceType type) {
            const auto sources = gov_catalog_.byType(type);
            selected_sources.insert(
                selected_sources.end(), sources.begin(), sources.end());
        };
        if (config_.gov_sources.bund_enabled) {
            append_type(GovSourceType::BUND);
        }
        if (config_.gov_sources.bundeslaender_enabled) {
            append_type(GovSourceType::BUNDESLAND);
        }
        if (config_.gov_sources.eu_enabled) {
            append_type(GovSourceType::EU);
        }
    }
    for (const auto* source : selected_sources) {
        if (!source->enabled) {
            continue;
        }
        const std::string url = source->search_url.empty()
            ? source->base_url
            : source->search_url;
        if (url.empty() || !policy.isAllowed(url)) {
            reportDiagnostic(ScraperError::kSourceNotFound,
                             ScraperFaultSeverity::kFatal, url,
                             "Configured catalog source URL is invalid or denied: " +
                                 source->id);
            return false;
        }
        if (source->search_style == GovSearchStyle::REST_JSON &&
            !source->api_endpoint.empty() &&
            source->api_endpoint != url) {
            if (!policy.isAllowed(source->api_endpoint)) {
                reportDiagnostic(
                    ScraperError::kSourceNotFound,
                    ScraperFaultSeverity::kFatal, source->api_endpoint,
                    "Configured catalog API endpoint is invalid or denied: " +
                        source->id);
                return false;
            }
        }
        if (!api_client_ &&
            source->search_style == GovSearchStyle::REST_JSON) {
            reportDiagnostic(
                ScraperError::kInternalError,
                ScraperFaultSeverity::kFatal, url,
                "Catalog source requires an unavailable API client: " +
                    source->id);
            return false;
        }
    }

    initialized_ = true;
    return true;
}

bool ScraperPlugin::isInitialized() const {
    std::lock_guard<std::mutex> lk(mutex_);
    return initialized_;
}

// ============================================================================
// reset()
// ============================================================================

/**
 * @brief Reset the modification detection flag.
 * @details Calls: lk(), clear().
 */
void ScraperPlugin::reset() {
    std::lock_guard<std::mutex> lk(mutex_);
    results_.clear();
    stats_ = ScraperRunStats{};
    initialized_ = false;
    pages_attempted_ = 0;
}

const std::vector<ScrapedDocument>& ScraperPlugin::getResults() const {
    return results_;
}

// ============================================================================
// collectSeeds()
// ============================================================================

std::vector<std::pair<std::string, std::string>> ScraperPlugin::collectSeeds() {
    std::vector<std::pair<std::string, std::string>> seeds;
    /**
     * @brief Policy.
     * @param[in] config_ Input parameter.
     * @return Return value.
     */
    UrlPolicy policy(config_);

    // Explicit seed_urls from config
    for (const auto& url : config_.seed_urls) {
        if (policy.isAllowed(url))
            seeds.emplace_back(url, "");
    }

    // Gov catalog sources
    const auto& gs = config_.gov_sources;
    std::vector<const GovDataSource*> gov_sources;

    if (!gs.source_ids.empty()) {
        gov_sources = gov_catalog_.byIds(gs.source_ids);
    } else {
        if (gs.bund_enabled) {
            for (const auto* s : gov_catalog_.byType(GovSourceType::BUND))
                if (s->enabled) {
                  gov_sources.push_back(s);
                }
        }
        if (gs.bundeslaender_enabled) {
            for (const auto* s : gov_catalog_.byType(GovSourceType::BUNDESLAND))
                if (s->enabled) {
                  gov_sources.push_back(s);
                }
        }
        if (gs.eu_enabled) {
            for (const auto* s : gov_catalog_.byType(GovSourceType::EU))
                if (s->enabled) {
                  gov_sources.push_back(s);
                }
        }
    }

    for (const auto* src : gov_sources) {
        const std::string& url = src->search_url.empty()
                               ? src->base_url : src->search_url;
        if (!url.empty() && policy.isAllowed(url)) {
          seeds.emplace_back(url, src->id);
        } else {
            reportDiagnostic(ScraperError::kSourceNotFound,
                             ScraperFaultSeverity::kWarning, url,
                             "Catalog source skipped by URL policy: " + src->id);
        }
    }

    return seeds;
}

// ============================================================================
// fetchPage()
// ============================================================================

namespace {
#ifdef THEMIS_ENABLE_CURL
struct CurlBuf {
    std::string data = {};
    /**
     * @brief Write.
     * @param[in,out] p Input/output parameter.
     * @param[in] sz Input parameter.
     * @param[in] nmemb Input parameter.
     * @param[in,out] ud Input/output parameter.
     * @return Return value.
     * @details Calls: append().
     */
    static std::size_t write(char* p, std::size_t sz, std::size_t nmemb, void* ud) {
        auto* buffer = static_cast<CurlBuf*>(ud);
        const std::size_t bytes = sz * nmemb;
        if (bytes > kMaxPageContentBytes - buffer->data.size()) {
            return 0;
        }
        buffer->data.append(p, bytes);
        return bytes;
    }
};
#endif
} // anonymous namespace

void ScraperPlugin::reportDiagnostic(
        ScraperError error,
        ScraperFaultSeverity severity,
        const std::string& url,
        const std::string& message) const {
    ++stats_.degraded_operations;
    auto event = makeDiagnosticEvent(error, url, message);
    event.severity = severity;
    diagnostic_sink_->emit(event);
}

bool ScraperPlugin::tryAcquirePageBudget(const std::string& url) const {
    if (pages_attempted_ >=
        static_cast<std::size_t>(config_.crawl_options.max_pages)) {
        reportDiagnostic(ScraperError::kPaginationLimit,
                         ScraperFaultSeverity::kWarning, url,
                         "Crawl-wide max_pages budget exhausted");
        return false;
    }
    ++pages_attempted_;
    return true;
}

std::string ScraperPlugin::fetchPage(const std::string& url) const {
    if (!tryAcquirePageBudget(url)) {
        return {};
    }

    // Injected function takes priority (tests)
    if (http_fn_) {
        try {
            const auto result = http_fn_(url, config_.crawl_options.user_agent);
            if (result.size() > kMaxPageContentBytes) {
                reportDiagnostic(ScraperError::kFetchFailed,
                                 ScraperFaultSeverity::kError, url,
                                 "HTTP response exceeded maximum page size");
                return {};
            }
            return result;
        } catch (const std::exception& e) {
            reportDiagnostic(ScraperError::kFetchFailed,
                             ScraperFaultSeverity::kError, url,
                             std::string("HTTP fetch threw: ") + e.what());
            return {};
        } catch (...) {
            reportDiagnostic(ScraperError::kFetchFailed,
                             ScraperFaultSeverity::kError, url,
                             "HTTP fetch threw an unknown exception");
            return {};
        }
    }

#ifdef THEMIS_ENABLE_CURL
    CURL* curl = curl_easy_init();
    if (!curl) {
        reportDiagnostic(ScraperError::kFetchFailed,
                         ScraperFaultSeverity::kError, url,
                         "curl_easy_init failed");
        return {};
    }
    CurlBuf buf;
    curl_easy_setopt(curl, CURLOPT_URL,            url.c_str());
    curl_easy_setopt(curl, CURLOPT_USERAGENT,      config_.crawl_options.user_agent.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION,  CurlBuf::write);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA,      &buf);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT,        20L);
    const auto curl_result = curl_easy_perform(curl);
    long status_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status_code);
    curl_easy_cleanup(curl);
    if (curl_result != CURLE_OK || status_code >= 400) {
        reportDiagnostic(ScraperError::kFetchFailed,
                         ScraperFaultSeverity::kError, url,
                         "HTTP fetch failed with curl/status error");
        return {};
    }
    if (buf.data.size() > kMaxPageContentBytes) {
        reportDiagnostic(ScraperError::kFetchFailed,
                         ScraperFaultSeverity::kError, url,
                         "HTTP response exceeded maximum page size");
        return {};
    }
    return buf.data;
#else
    reportDiagnostic(ScraperError::kFetchFailed,
                     ScraperFaultSeverity::kWarning, url,
                     "libcurl capability is unavailable; static fetch degraded to empty");
    return {};
#endif
}

// ============================================================================
// extractText()
// ============================================================================

/*static*/ std::string ScraperPlugin::extractText(const std::string& html) {
#ifdef THEMIS_ENABLE_PUGIXML
    pugi::xml_document doc;
    // HTML is not necessarily well-formed XML; retain pugi's recoverable tree
    // and let the text-length/data-quality gate reject unusable extraction.
    doc.load_string(html.c_str(), pugi::parse_default | pugi::parse_fragment);
    std::ostringstream out = {};
    std::function<void(const pugi::xml_node&)> walk = [&](const pugi::xml_node& n) {
        for (const auto& child : n.children()) {
            if (child.type() == pugi::node_pcdata ||
                child.type() == pugi::node_cdata) {
                const char* v = child.value();
                if (v && *v) { out << v << ' '; }
            } else {
                // Skip script/style content
                const std::string name = child.name();
                if (name != "script" && name != "style") {
                  walk(child);
                }
            }
        }
    };
    walk(doc);
    return out.str();
#else
    // Minimal tag stripper
    std::string out = {};
    bool in_tag = false;
    bool in_script = false;
    for (std::size_t i = 0; i < html.size(); ++i) {
        if (html[i] == '<') {
            in_tag = true;
            // Detect <script or <style
            if (i + 6 < html.size()) {
                std::string tag8 = html.substr(i + 1, 8);
                std::transform(tag8.begin(), tag8.end(), tag8.begin(),
                               [](unsigned char c){ return static_cast<char>(std::tolower(c)); });
                if (tag8.compare(0, 6, "script") == 0 ||
                    tag8.compare(0, 5, "style") == 0) in_script = true;
                if (tag8.compare(0, 7, "/script") == 0 ||
                    tag8.compare(0, 6, "/style") == 0) in_script = false;
            }
            continue;
        }
        if (html[i] == '>') { in_tag = false; out += ' '; continue; }
        if (!in_tag && !in_script) {
          out += html[i];
        }
    }
    return out;
#endif
}

// ============================================================================
// govSourceToApiConfig()
// ============================================================================

/*static*/ ApiEndpointConfig ScraperPlugin::govSourceToApiConfig(
        const GovDataSource& src) {
    ApiEndpointConfig cfg;
    cfg.url          = src.api_endpoint.empty() ? src.search_url : src.api_endpoint;
    cfg.method       = (src.form_method == "POST") ? "POST" : "GET";
    cfg.search_param = src.search_param;
    cfg.page_param   = src.page_param;
    cfg.results_field = src.api_results_field;
    cfg.cursor_field  = src.api_cursor_field;
    cfg.pagination_mode = src.api_cursor_field.empty() ? "page" : "cursor";
    cfg.page_size    = src.results_per_page;
    if (!src.api_key_env.empty()) {
        const char* key = std::getenv(src.api_key_env.c_str());
        if (key) {
          cfg.headers["Authorization"] = std::string("Bearer ") + key;
        }
    }
    for (const auto& kv : src.extra_params)
        cfg.headers[kv.first] = kv.second;
    return cfg;
}

// ============================================================================
// processDocument()
// ============================================================================

/**
 * @brief Process Document.
 * @param[in] url Input parameter.
 * @param[in] html Input parameter.
 * @param[in] source_name Name of the source.
 * @param[in] gov_source_id Identifier of the gov source.
 * @param[in] document_type Input parameter.
 * @param[in] date_issued Input parameter.
 * @param[in] title_hint Input parameter.
 * @details Calls: extractText(), size(), evaluate(), empty(), ss(), std::getline(), find_first_not_of(), substr().
 */
void ScraperPlugin::processDocument(
        const std::string& url,
        const std::string& html,
        const std::string& source_name,
        const std::string& gov_source_id,
        const std::string& document_type,
        const std::string& date_issued,
        const std::string& title_hint) {
    const std::string text = extractText(html);
    if (text.size() < 50) {
        ++stats_.parse_errors;
        reportDiagnostic(ScraperError::kParseError,
                         ScraperFaultSeverity::kError, url,
                         "Extracted content is too short for quality evaluation");
        return;
    }

    // LLM evaluation
    EvaluationResult eval;
    try {
        eval = evaluator_->evaluate(
            text, url, config_.gap_context, config_.llm_options.quality_threshold);
    } catch (const std::exception& e) {
        eval.evaluation_failed = true;
        eval.discard_reason = std::string("Evaluator threw: ") + e.what();
    } catch (...) {
        eval.evaluation_failed = true;
        eval.discard_reason = "Evaluator threw an unknown exception";
    }
    if (!eval.evaluation_failed && !eval.hasValidScores()) {
        eval.evaluation_failed = true;
        eval.discard_reason = "Evaluator returned invalid score values";
    }
    if (!eval.evaluation_failed &&
        eval.quality_score < config_.llm_options.quality_threshold) {
        eval.below_threshold = true;
        if (eval.discard_reason.empty()) {
            eval.discard_reason = "Quality score below configured threshold";
        }
    }
    if (eval.used_fallback) {
        ++stats_.degraded_operations;
        auto event = makeDiagnosticEvent(
            ScraperError::kEvaluationFailed, url,
            eval.fallback_reason.empty()
                ? "Evaluator used heuristic fallback"
                : eval.fallback_reason);
        event.fault_class = ScraperFaultClass::kEvaluatorPath;
        event.severity = ScraperFaultSeverity::kWarning;
        diagnostic_sink_->emit(event);
    }
    if (eval.evaluation_failed) {
        ++stats_.evaluation_errors;
        reportDiagnostic(ScraperError::kEvaluationFailed,
                         ScraperFaultSeverity::kError, url,
                         eval.discard_reason);
    }

    // Simple title extraction: first non-empty line of text or hint
    std::string title = title_hint;
    if (title.empty()) {
        std::istringstream ss(text);
        std::string line = {};
        while (std::getline(ss, line)) {
            // Trim
            const auto begin = line.find_first_not_of(" \t\r\n");
            if (begin != std::string::npos && (line.size() - begin) > 5) {
                title = line.substr(begin, 120);
                break;
            }
        }
    }

    ScrapedDocument doc;
    doc.url           = url;
    doc.title         = title;
    doc.raw_html      = html;
    doc.extracted_text = text;
    doc.source_name   = source_name;
    doc.document_type = document_type;
    doc.date_issued   = date_issued;
    doc.quality_score = eval.quality_score;
    doc.gap_relevance = eval.gap_relevance;
    doc.discarded     = eval.shouldDiscard();
    doc.discard_reason = eval.discard_reason;

    if (!eval.shouldDiscard()) {
        const auto rel   = ScraperRecordBuilder::buildRelational(
            url, title, text, source_name, gov_source_id, eval, config_.gap_context);
        doc.doc_id = rel.doc_id;
        const auto node  = ScraperRecordBuilder::buildNode(rel);
        const auto edges = ScraperRecordBuilder::buildEdges(rel, eval);
        const auto vec   = ScraperRecordBuilder::buildVector(rel);

        WriteResult wr;
        try {
            wr = writer_->write(rel, node, edges, vec);
        } catch (const std::exception& e) {
            wr.error = std::string("Writer threw: ") + e.what();
        } catch (...) {
            wr.error = "Writer threw an unknown exception";
        }
        if (wr.success) {
            ++stats_.docs_written;
        } else {
            ++stats_.write_errors;
            reportDiagnostic(ScraperError::kMetadataWriteFailed,
                             ScraperFaultSeverity::kError, url,
                             wr.error.empty()
                                 ? "Metadata writer reported a partial/failed write"
                                 : wr.error);
        }
        ++stats_.docs_accepted;
    } else {
        ++stats_.docs_discarded;
    }

    ++stats_.docs_scraped;
    results_.push_back(std::move(doc));
}

// ============================================================================
// runSearchLoop()
// ============================================================================

/**
 * @brief Run Search Loop.
 * @param[in] seed_url Input parameter.
 * @param[in] page_html Input parameter.
 * @param[in] source_name Name of the source.
 * @param[in] gov_source_id Identifier of the gov source.
 * @details Calls: discoverForms(), empty(), front(), effectiveSearchQueries(), policy(), buildSearchUrl(), isAllowed(), std::this_thread::sleep_for().
 */
void ScraperPlugin::runSearchLoop(
        const std::string& seed_url,
        const std::string& page_html,
        const std::string& source_name,
        const std::string& gov_source_id) {
    if (!config_.search_options.enabled) {
      return;
    }
    if (!search_engine_) {
      return;
    }

    const auto forms = search_engine_->discoverForms(page_html, seed_url);
    if (forms.empty()) {
      return;
    }

    const auto& form = forms.front(); // use first discovered form
    const auto queries = config_.effectiveSearchQueries();
    const int max_pages = config_.search_options.max_result_pages;
    UrlPolicy policy(config_);

    for (const auto& query : queries) {
        for (int pg = 1; pg <= max_pages; ++pg) {
            const std::string search_url = search_engine_->buildSearchUrl(form, query, pg);
            if (!policy.isAllowed(search_url)) {
              break;
            }

            // Polite delay
            if (pg > 1 && config_.crawl_options.request_delay_ms > 0) {
                std::this_thread::sleep_for(
                    std::chrono::milliseconds(config_.crawl_options.request_delay_ms));
            }

            std::string result_html = {};
            if (form.method == "POST") {
                const std::string body = search_engine_->buildSearchBody(form, query, pg);
                // For POST: use api_client with form body
                ApiEndpointConfig api_cfg;
                api_cfg.url          = form.action_url;
                api_cfg.method       = "POST";
                api_cfg.body_template = body;
                api_cfg.pagination_mode = "none";
                // Fetch raw HTML via curl (not JSON), treat as single page
                result_html = fetchPage(search_url);
            } else {
                result_html = fetchPage(search_url);
            }

            if (result_html.empty()) {
                ++stats_.fetch_errors;
                break;
            }
            ++stats_.result_pages_parsed;

            const SearchResultPage result_page =
                search_engine_->parseResults(
                    result_html, search_url,
                    config_.search_options.result_list_selector);

            // Process each result item
            for (const auto& item : result_page.items) {
                if (item.url.empty() || !policy.isAllowed(item.url)) {
                  continue;
                }
                if (config_.crawl_options.request_delay_ms > 0) {
                    std::this_thread::sleep_for(
                        std::chrono::milliseconds(config_.crawl_options.request_delay_ms));
                }

                std::string doc_html = {};
                if (config_.crawl_options.render_mode == ScraperRenderMode::JS_RENDERED
                    && js_renderer_ && js_renderer_->isAvailable()) {
                    if (!tryAcquirePageBudget(item.url)) {
                        break;
                    }
                    JsRenderRequest jreq;
                    jreq.url        = item.url;
                    jreq.timeout_ms = config_.crawl_options.js_timeout_ms;
                    JsRenderResult jres;
                    try {
                        jres = js_renderer_->render(jreq);
                    } catch (const std::exception& e) {
                        jres.error = std::string("Renderer threw: ") + e.what();
                    } catch (...) {
                        jres.error = "Renderer threw an unknown exception";
                    }
                    if (jres.success) {
                      doc_html = jres.html;
                    } else {
                        reportDiagnostic(
                            ScraperError::kRenderTimeout,
                            ScraperFaultSeverity::kError, item.url,
                            jres.error.empty() ? "JS renderer failed" : jres.error);
                    }
                } else {
                    doc_html = fetchPage(item.url);
                }

                if (!doc_html.empty()) {
                    ++stats_.urls_visited;
                    processDocument(item.url, doc_html, source_name, gov_source_id,
                                    item.document_type, item.date, item.title);
                } else {
                    ++stats_.fetch_errors;
                }
            }

            ++stats_.forms_submitted;
            if (!result_page.has_more || result_page.next_page_url.empty()) {
              break;
            }
        }
    }
}

// ============================================================================
// runApiLoop()
// ============================================================================

/**
 * @brief Run Api Loop.
 * @param[in] endpoint_url Input parameter.
 * @param[in] source_name Name of the source.
 * @param[in] gov_source_id Identifier of the gov source.
 * @details Calls: findById(), govSourceToApiConfig(), effectiveSearchQueries(), policy(), fetchAll(), size(), isAllowed(), evaluate().
 */
void ScraperPlugin::runApiLoop(
        const std::string& endpoint_url,
        const std::string& source_name,
        const std::string& gov_source_id) {
    if (!api_client_) {
      return;
    }

    ApiEndpointConfig cfg;
    cfg.url = endpoint_url;

    // Check if there is a GovDataSource for this endpoint
    const GovDataSource* src = gov_catalog_.findById(gov_source_id);
    if (src && src->search_style == GovSearchStyle::REST_JSON) {
        cfg = govSourceToApiConfig(*src);
    } else {
        cfg.pagination_mode = config_.api_options.pagination_mode;
        cfg.page_param = config_.api_options.page_param;
        cfg.cursor_field = config_.api_options.cursor_field;
        cfg.results_field = config_.api_options.results_field;
        cfg.headers = config_.api_options.headers;
        cfg.body_template = config_.api_options.body_template;
        cfg.max_pages = config_.api_options.max_pages;
    }
    const int endpoint_page_limit = std::min(
        cfg.max_pages > 0 ? cfg.max_pages : config_.crawl_options.max_pages,
        config_.crawl_options.max_pages);

    auto queries = config_.effectiveSearchQueries();
    if (queries.empty()) {
        queries.emplace_back();
    }
    if (queries.size() >
        static_cast<std::size_t>(config_.crawl_options.max_pages)) {
        queries.resize(static_cast<std::size_t>(config_.crawl_options.max_pages));
    }
    UrlPolicy policy(config_);
    if (!policy.isAllowed(cfg.url)) {
        reportDiagnostic(
            ScraperError::kSourceNotFound,
            ScraperFaultSeverity::kError, cfg.url,
            "API endpoint is denied by URL policy");
        ++stats_.fetch_errors;
        return;
    }

    for (std::size_t query_index = 0; query_index < queries.size(); ++query_index) {
        if (pages_attempted_ >=
            static_cast<std::size_t>(config_.crawl_options.max_pages)) {
            reportDiagnostic(
                ScraperError::kPaginationLimit,
                ScraperFaultSeverity::kWarning, cfg.url,
                "Crawl-wide max_pages budget exhausted before API fetch");
            break;
        }
        const auto remaining_budget =
            static_cast<std::size_t>(config_.crawl_options.max_pages) -
            pages_attempted_;
        cfg.max_pages = static_cast<int>(std::min<std::size_t>(
            endpoint_page_limit, remaining_budget));
        const auto account_requests = [&]() {
            const int reported = api_client_->lastRequestCount();
            const auto attempted = static_cast<std::size_t>(
                reported > 0 ? reported : cfg.max_pages);
            pages_attempted_ += std::min(
                attempted, static_cast<std::size_t>(config_.crawl_options.max_pages) -
                               pages_attempted_);
        };
        std::vector<ApiResult> results;
        try {
            results = api_client_->fetchAll(cfg, queries[query_index]);
        } catch (const std::exception& e) {
            account_requests();
            reportDiagnostic(ScraperError::kFetchFailed,
                             ScraperFaultSeverity::kError, endpoint_url,
                             std::string("API fetch threw: ") + e.what());
            ++stats_.fetch_errors;
            continue;
        } catch (...) {
            account_requests();
            reportDiagnostic(ScraperError::kFetchFailed,
                             ScraperFaultSeverity::kError, endpoint_url,
                             "API fetch threw an unknown exception");
            ++stats_.fetch_errors;
            continue;
        }
        account_requests();
        stats_.api_pages_fetched += results.size();
        for (const auto& r : results) {
            if (!policy.isAllowed(r.url) && r.url != endpoint_url) {
              continue;
            }
            if (r.extracted_text.size() < 50) {
                ++stats_.parse_errors;
                reportDiagnostic(ScraperError::kParseError,
                                 ScraperFaultSeverity::kError, r.url,
                                 "API item text is too short for quality evaluation");
                continue;
            }
            ++stats_.docs_scraped;
            ++stats_.urls_visited;
            EvaluationResult eval;
            try {
                eval = evaluator_->evaluate(
                    r.extracted_text, r.url,
                    config_.gap_context, config_.llm_options.quality_threshold);
            } catch (const std::exception& e) {
                eval.evaluation_failed = true;
                eval.discard_reason = std::string("Evaluator threw: ") + e.what();
            } catch (...) {
                eval.evaluation_failed = true;
                eval.discard_reason = "Evaluator threw an unknown exception";
            }
            if (!eval.evaluation_failed && !eval.hasValidScores()) {
                eval.evaluation_failed = true;
                eval.discard_reason = "Evaluator returned invalid score values";
            }
            if (!eval.evaluation_failed &&
                eval.quality_score < config_.llm_options.quality_threshold) {
                eval.below_threshold = true;
                if (eval.discard_reason.empty()) {
                    eval.discard_reason = "Quality score below configured threshold";
                }
            }
            if (eval.used_fallback) {
                ++stats_.degraded_operations;
                auto event = makeDiagnosticEvent(
                    ScraperError::kEvaluationFailed, r.url,
                    eval.fallback_reason.empty()
                        ? "Evaluator used heuristic fallback"
                        : eval.fallback_reason);
                event.severity = ScraperFaultSeverity::kWarning;
                diagnostic_sink_->emit(event);
            }
            if (eval.evaluation_failed) {
                ++stats_.evaluation_errors;
                reportDiagnostic(ScraperError::kEvaluationFailed,
                                 ScraperFaultSeverity::kError, r.url,
                                 eval.discard_reason);
            }
            if (!eval.shouldDiscard()) {
                const auto rel = ScraperRecordBuilder::buildRelational(
                    r.url, r.title, r.extracted_text,
                    source_name, gov_source_id, eval, config_.gap_context);
                ScrapedDocument doc;
                doc.url                     = r.url;
                doc.title                   = r.title;
                doc.extracted_text          = r.extracted_text;
                doc.source_name             = source_name;
                doc.document_type           = "API";
                doc.date_issued             = r.date;
                doc.quality_score           = eval.quality_score;
                doc.gap_relevance           = eval.gap_relevance;
                doc.doc_id                  = rel.doc_id;
                doc.discarded               = false;
                doc.is_scraper_ingested     = true;
                doc.ingestion_source_type   = rel.ingestion_source_type;
                doc.ingestion_plugin_version = rel.ingestion_plugin_version;
                results_.push_back(doc);

                const auto node  = ScraperRecordBuilder::buildNode(rel);
                const auto edges = ScraperRecordBuilder::buildEdges(rel, eval);
                const auto vec   = ScraperRecordBuilder::buildVector(rel);
                WriteResult wr;
                try {
                    wr = writer_->write(rel, node, edges, vec);
                } catch (const std::exception& e) {
                    wr.error = std::string("Writer threw: ") + e.what();
                } catch (...) {
                    wr.error = "Writer threw an unknown exception";
                }
                if (wr.success) {
                  ++stats_.docs_written;
                }
                else {
                    ++stats_.write_errors;
                    reportDiagnostic(
                        ScraperError::kMetadataWriteFailed,
                        ScraperFaultSeverity::kError, r.url,
                        wr.error.empty()
                            ? "Metadata writer reported a partial/failed write"
                            : wr.error);
                }
                ++stats_.docs_accepted;
            } else {
                ++stats_.docs_discarded;
                ScrapedDocument doc;
                doc.url                     = r.url;
                doc.discarded               = true;
                doc.discard_reason          = eval.discard_reason;
                doc.is_scraper_ingested     = true;
                doc.ingestion_source_type   = "SCRAPER";
                doc.ingestion_plugin_version = ScraperRecordBuilder::kPluginVersion;
                results_.push_back(doc);
            }
        }
    }
}

// ============================================================================
// scrape() – main agentic loop
// ============================================================================

/**
 * @brief Scrape.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: lk(), std::chrono::steady_clock::now(), collectSeeds(), policy(), tryAcquire(), empty(), findById(), find().
 */
ScraperRunStats ScraperPlugin::scrape() {
    std::lock_guard<std::mutex> lk(mutex_);
    if (!initialized_) {
        throw std::runtime_error("ScraperPlugin not initialized");
    }
    results_.clear();
    stats_ = ScraperRunStats{};
    pages_attempted_ = 0;
    const auto t0 = std::chrono::steady_clock::now();

    const auto seeds = collectSeeds();

    for (const auto& [seed_url, gov_id] : seeds) {
        // Burst-rate guard: skip this seed when the token bucket is exhausted.
        if (burst_controller_ && !burst_controller_->tryAcquire()) {
            ++stats_.urls_skipped;
            continue;
        }

        const GovDataSource* gov_src = gov_id.empty()
                                     ? nullptr
                                     : gov_catalog_.findById(gov_id);

        const std::string source_name = gov_src
            ? gov_src->name
            : ([&]() {
                    // Extract hostname as source name
                    const std::size_t p = seed_url.find("://");
                    if (p == std::string::npos) {
                      return seed_url;
                    }
                    const std::size_t e = seed_url.find('/', p + 3);
                    return e != std::string::npos
                        ? seed_url.substr(p + 3, e - p - 3)
                        : seed_url.substr(p + 3);
                }());

        // REST API sources → API loop
        if (gov_src && gov_src->search_style == GovSearchStyle::REST_JSON) {
            runApiLoop(seed_url, source_name, gov_id);
            continue;
        }
        if (config_.crawl_options.render_mode == ScraperRenderMode::API_JSON ||
            config_.crawl_options.render_mode == ScraperRenderMode::API_GRAPHQL) {
            runApiLoop(seed_url, source_name, gov_id);
            continue;
        }

        // HTML / JS_RENDERED path
        std::string page_html = {};
        if (config_.crawl_options.render_mode == ScraperRenderMode::JS_RENDERED &&
            js_renderer_ && js_renderer_->isAvailable()) {
            if (!tryAcquirePageBudget(seed_url)) {
                break;
            }
            JsRenderRequest jreq;
            jreq.url        = seed_url;
            jreq.timeout_ms = config_.crawl_options.js_timeout_ms;
            JsRenderResult jres;
            try {
                jres = js_renderer_->render(jreq);
            } catch (const std::exception& e) {
                jres.error = std::string("Renderer threw: ") + e.what();
            } catch (...) {
                jres.error = "Renderer threw an unknown exception";
            }
            if (jres.success) {
              page_html = jres.html;
            } else {
                reportDiagnostic(
                    ScraperError::kRenderTimeout,
                    ScraperFaultSeverity::kError, seed_url,
                    jres.error.empty() ? "JS renderer failed" : jres.error);
            }
        } else {
            page_html = fetchPage(seed_url);
        }

        if (page_html.empty()) {
            ++stats_.fetch_errors;
            if (config_.crawl_options.render_mode != ScraperRenderMode::JS_RENDERED) {
                reportDiagnostic(ScraperError::kFetchFailed,
                                 ScraperFaultSeverity::kError, seed_url,
                                 "Fetch completed without page content");
            }
            continue;
        }
        ++stats_.urls_visited;

        // Search loop
        if (config_.search_options.enabled) {
            runSearchLoop(seed_url, page_html, source_name, gov_id);
        } else {
            // Direct scrape of the seed page itself
            processDocument(seed_url, page_html, source_name, gov_id, "", "");
        }
    }

    bool flushed = false;
    std::string flush_error;
    try {
        flushed = writer_->flush();
    } catch (const std::exception& e) {
        flush_error = std::string("Metadata writer flush threw: ") + e.what();
    } catch (...) {
        flush_error = "Metadata writer flush threw an unknown exception";
    }
    if (!flushed) {
        ++stats_.flush_errors;
        reportDiagnostic(ScraperError::kMetadataWriteFailed,
                         ScraperFaultSeverity::kError, "",
                         flush_error.empty()
                             ? "Metadata writer flush failed"
                             : flush_error);
    }

    const auto t1 = std::chrono::steady_clock::now();
    stats_.elapsed_ms = static_cast<long>(
        std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count());

    return stats_;
}

} // namespace scraper
} // namespace themis
