/**
 * @file scraper_config.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.11
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "scraper/scraper_config.h"
#include "scraper/scraper_api_contract.h"
#include <stdexcept>
#include <algorithm>
#include <cctype>
#include <string_view>
#include <boost/asio/ip/address.hpp>
#include <boost/system/error_code.hpp>

#ifdef THEMIS_ENABLE_YAML
#include <yaml-cpp/yaml.h>
#endif

namespace themis {
namespace scraper {

// ============================================================================
// ScraperConfig – loading
// ============================================================================

namespace {

[[nodiscard]] bool isRestrictedIpv4(
    const boost::asio::ip::address_v4& address) {
    const auto bytes = address.to_bytes();
    const unsigned first = bytes[0];
    const unsigned second = bytes[1];
    return first == 0 ||
        first == 10 ||
        first == 127 ||
        (first == 100 && second >= 64 && second <= 127) ||
        (first == 169 && second == 254) ||
        (first == 172 && second >= 16 && second <= 31) ||
        (first == 192 && second == 168) ||
        (first == 198 && (second == 18 || second == 19)) ||
        first >= 224;
}

[[nodiscard]] bool isRestrictedIpv6(
    const boost::asio::ip::address_v6& address) {
    const auto bytes = address.to_bytes();
    if (address.is_v4_mapped()) {
        const boost::asio::ip::address_v4::bytes_type mapped{
            bytes[12], bytes[13], bytes[14], bytes[15]};
        return isRestrictedIpv4(boost::asio::ip::address_v4(mapped));
    }
    return address.is_loopback() ||
        address.is_unspecified() ||
        address.is_multicast() ||
        address.is_link_local() ||
        (bytes[0] & 0xfeU) == 0xfcU;
}

[[nodiscard]] bool validateUrlAuthority(std::string_view authority) {
    if (authority.empty() ||
        authority.find_first_of(" \t\r\n") != std::string_view::npos) {
        return false;
    }

    const auto user_info = authority.rfind('@');
    if (user_info != std::string_view::npos) {
        authority.remove_prefix(user_info + 1);
    }
    if (authority.empty()) {
        return false;
    }

    std::string_view host;
    if (authority.front() == '[') {
        const auto close = authority.find(']');
        if (close == std::string_view::npos) {
            return false;
        }
        host = authority.substr(1, close - 1);
        const auto suffix = authority.substr(close + 1);
        if (!suffix.empty()) {
            if (suffix.front() != ':') {
                return false;
            }
            const auto port = suffix.substr(1);
            if (port.empty() ||
                !std::all_of(port.begin(), port.end(),
                    [](unsigned char ch) { return std::isdigit(ch) != 0; })) {
                return false;
            }
        }
    } else {
        const auto colon = authority.rfind(':');
        if (colon != std::string_view::npos) {
            if (authority.find(':') != colon) {
                return false;
            }
            host = authority.substr(0, colon);
            const auto port = authority.substr(colon + 1);
            if (port.empty() ||
                !std::all_of(port.begin(), port.end(),
                    [](unsigned char ch) { return std::isdigit(ch) != 0; })) {
                return false;
            }
        } else {
            host = authority;
        }
    }
    if (host.empty()) {
        return false;
    }

    std::string normalized_host(host);
    std::transform(
        normalized_host.begin(), normalized_host.end(), normalized_host.begin(),
        [](unsigned char ch) {
            return static_cast<char>(std::tolower(ch));
        });
    if (normalized_host == "localhost" ||
        normalized_host.ends_with(".localhost") ||
        normalized_host.ends_with(".local") ||
        normalized_host.ends_with(".internal")) {
        return false;
    }

    boost::system::error_code error;
    const auto address =
        boost::asio::ip::make_address(normalized_host, error);
    if (!error) {
        if (address.is_v4()) {
            return !isRestrictedIpv4(address.to_v4());
        }
        return !isRestrictedIpv6(address.to_v6());
    }
    const bool numeric_host =
        std::all_of(normalized_host.begin(), normalized_host.end(),
            [](unsigned char ch) {
                return std::isdigit(ch) != 0 || ch == '.';
            }) ||
        normalized_host.starts_with("0x");
    if (numeric_host) {
        return false;
    }
    return true;
}

#ifdef THEMIS_ENABLE_YAML

/**
 * @brief Parse Gap Context.
 * @param[in] n Input parameter.
 * @return Return value.
 * @details Calls: IsSequence(), push_back().
 */
static GapContext parseGapContext(const YAML::Node& n) {
    GapContext g = {};
    if (n["gap_id"]) {
      g.gap_id      = n["gap_id"].as<std::string>();
    }
    if (n["description"]) {
      g.description = n["description"].as<std::string>();
    }
    if (n["keywords"] && n["keywords"].IsSequence()) {
        for (const auto& kw : n["keywords"])
            g.keywords.push_back(kw.as<std::string>());
    }
    return g;
}

/**
 * @brief Parse Crawl Options.
 * @param[in] n Input parameter.
 * @return Return value.
 * @details Implements parseCrawlOptions without additional internal calls.
 */
static CrawlOptions parseCrawlOptions(const YAML::Node& n) {
    CrawlOptions o = {};
    if (n["max_depth"]) {
      o.max_depth        = n["max_depth"].as<int>();
    }
    if (n["max_pages"]) {
      o.max_pages        = n["max_pages"].as<int>();
    }
    if (n["user_agent"]) {
      o.user_agent       = n["user_agent"].as<std::string>();
    }
    if (n["respect_robots"]) {
      o.respect_robots   = n["respect_robots"].as<bool>();
    }
    if (n["same_domain_only"]) {
      o.same_domain_only = n["same_domain_only"].as<bool>();
    }
    if (n["request_delay_ms"]) {
      o.request_delay_ms = n["request_delay_ms"].as<int>();
    }
    if (n["js_renderer_cmd"]) {
      o.js_renderer_cmd  = n["js_renderer_cmd"].as<std::string>();
    }
    if (n["js_timeout_ms"]) {
      o.js_timeout_ms    = n["js_timeout_ms"].as<int>();
    }
    if (n["render_mode"]) {
        const std::string rm = n["render_mode"].as<std::string>();
        if      (rm == "js_rendered") {
          o.render_mode = ScraperRenderMode::JS_RENDERED;
        }
        else if (rm == "api_json")     o.render_mode = ScraperRenderMode::API_JSON;
        else if (rm == "api_graphql")  o.render_mode = ScraperRenderMode::API_GRAPHQL;
        else                           o.render_mode = ScraperRenderMode::STATIC;
    }
    return o;
}

/**
 * @brief Parse Search Options.
 * @param[in] n Input parameter.
 * @return Return value.
 * @details Calls: IsSequence(), push_back().
 */
static SearchOptions parseSearchOptions(const YAML::Node& n) {
    SearchOptions o = {};
    if (n["enabled"]) {
      o.enabled              = n["enabled"].as<bool>();
    }
    if (n["max_result_pages"]) {
      o.max_result_pages     = n["max_result_pages"].as<int>();
    }
    if (n["results_per_page"]) {
      o.results_per_page     = n["results_per_page"].as<int>();
    }
    if (n["result_list_selector"]) {
      o.result_list_selector = n["result_list_selector"].as<std::string>();
    }
    if (n["queries"] && n["queries"].IsSequence()) {
        for (const auto& q : n["queries"])
            o.queries.push_back(q.as<std::string>());
    }
    return o;
}

/**
 * @brief Parse Api Options.
 * @param[in] n Input parameter.
 * @return Return value.
 * @details Calls: IsMap().
 */
static ApiOptions parseApiOptions(const YAML::Node& n) {
    ApiOptions o = {};
    if (n["pagination_mode"]) {
      o.pagination_mode = n["pagination_mode"].as<std::string>();
    }
    if (n["page_param"]) {
      o.page_param      = n["page_param"].as<std::string>();
    }
    if (n["cursor_field"]) {
      o.cursor_field    = n["cursor_field"].as<std::string>();
    }
    if (n["results_field"]) {
      o.results_field   = n["results_field"].as<std::string>();
    }
    if (n["max_pages"]) {
      o.max_pages       = n["max_pages"].as<int>();
    }
    if (n["body_template"]) {
      o.body_template   = n["body_template"].as<std::string>();
    }
    if (n["headers"] && n["headers"].IsMap()) {
        for (const auto& kv : n["headers"])
            o.headers[kv.first.as<std::string>()] = kv.second.as<std::string>();
    }
    return o;
}

/**
 * @brief Parse Llm Options.
 * @param[in] n Input parameter.
 * @return Return value.
 * @details Implements parseLlmOptions without additional internal calls.
 */
static LlmOptions parseLlmOptions(const YAML::Node& n) {
    LlmOptions o = {};
    if (n["quality_threshold"]) {
      o.quality_threshold = n["quality_threshold"].as<double>();
    }
    if (n["model_path"]) {
      o.model_path        = n["model_path"].as<std::string>();
    }
    if (n["temperature"]) {
      o.temperature       = n["temperature"].as<double>();
    }
    return o;
}

/**
 * @brief Parse Gov Sources.
 * @param[in] n Input parameter.
 * @return Return value.
 * @details Calls: IsSequence(), push_back().
 */
static GovSourcesOptions parseGovSources(const YAML::Node& n) {
    GovSourcesOptions o = {};
    if (n["bund_enabled"]) {
      o.bund_enabled          = n["bund_enabled"].as<bool>();
    }
    if (n["bundeslaender_enabled"]) {
      o.bundeslaender_enabled = n["bundeslaender_enabled"].as<bool>();
    }
    if (n["eu_enabled"]) {
      o.eu_enabled            = n["eu_enabled"].as<bool>();
    }
    if (n["custom_catalog_path"]) {
      o.custom_catalog_path   = n["custom_catalog_path"].as<std::string>();
    }
    if (n["source_ids"] && n["source_ids"].IsSequence()) {
        for (const auto& s : n["source_ids"])
            o.source_ids.push_back(s.as<std::string>());
    }
    return o;
}

/**
 * @brief Parse Node.
 * @param[in] root Input parameter.
 * @return Return value.
 * @details Calls: parseGapContext(), parseCrawlOptions(), parseSearchOptions(), parseApiOptions(), parseLlmOptions(), parseGovSources(), IsSequence(), push_back().
 */
static ScraperConfig parseNode(const YAML::Node& root) {
    ScraperConfig cfg = {};
    if (root["gap_context"]) {
      cfg.gap_context    = parseGapContext(root["gap_context"]);
    }
    if (root["crawl_options"]) {
      cfg.crawl_options  = parseCrawlOptions(root["crawl_options"]);
    }
    if (root["search_options"]) {
      cfg.search_options = parseSearchOptions(root["search_options"]);
    }
    if (root["api_options"]) {
      cfg.api_options    = parseApiOptions(root["api_options"]);
    }
    if (root["llm_options"]) {
      cfg.llm_options    = parseLlmOptions(root["llm_options"]);
    }
    if (root["gov_sources"]) {
      cfg.gov_sources    = parseGovSources(root["gov_sources"]);
    }

    if (root["seed_urls"] && root["seed_urls"].IsSequence()) {
        for (const auto& u : root["seed_urls"])
            cfg.seed_urls.push_back(u.as<std::string>());
    }
    if (root["whitelist"] && root["whitelist"].IsSequence()) {
        for (const auto& u : root["whitelist"])
            cfg.whitelist.push_back(u.as<std::string>());
    }
    if (root["blacklist"] && root["blacklist"].IsSequence()) {
        for (const auto& u : root["blacklist"])
            cfg.blacklist.push_back(u.as<std::string>());
    }
    return cfg;
}

#endif // THEMIS_ENABLE_YAML

} // anonymous namespace

/**
 * @brief Load From File.
 * @param[in] path Input parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: YAML::LoadFile(), parseNode(), what(), else().
 */
ScraperConfig ScraperConfig::loadFromFile(const std::string& path) {
#ifdef THEMIS_ENABLE_YAML
    try {
        YAML::Node root = YAML::LoadFile(path);
        return parseNode(root);
    } catch (const YAML::Exception& e) {
        throw std::runtime_error(
            "ScraperConfig::loadFromFile: YAML error in '" + path + "': " + e.what());
    }
#else
    (void)path;
    throw std::runtime_error("ScraperConfig::loadFromFile: yaml-cpp not enabled");
#endif
}

/**
 * @brief Load From Yaml.
 * @param[in] yaml_content Input parameter.
 * @return Return value.
 * @throws std::runtime_error if an error occurs.
 * @details Calls: YAML::Load(), parseNode(), std::string(), what(), else().
 */
ScraperConfig ScraperConfig::loadFromYaml(const std::string& yaml_content) {
#ifdef THEMIS_ENABLE_YAML
    try {
        YAML::Node root = YAML::Load(yaml_content);
        return parseNode(root);
    } catch (const YAML::Exception& e) {
        throw std::runtime_error(
            std::string("ScraperConfig::loadFromYaml: YAML error: ") + e.what());
    }
#else
    (void)yaml_content;
    throw std::runtime_error("ScraperConfig::loadFromYaml: yaml-cpp not enabled");
#endif
}

std::vector<std::string> ScraperConfig::effectiveSearchQueries() const {
    if (!search_options.queries.empty())
        return search_options.queries;
    return gap_context.keywords;
}

// ============================================================================
// UrlPolicy
// ============================================================================

UrlPolicy::UrlPolicy(const ScraperConfig& config)
    : whitelist_(config.whitelist), blacklist_(config.blacklist) {}

UrlPolicy::UrlPolicy(const std::vector<std::string>& whitelist,
                     const std::vector<std::string>& blacklist)
    : whitelist_(whitelist), blacklist_(blacklist) {}

// Simple glob: only '*' wildcard at prefix or suffix is supported.
/*static*/ bool UrlPolicy::matchesPattern(const std::string& url,
                                          const std::string& pattern) {
    if (pattern.empty()) {
      return false;
    }

    // Glob suffix: "*.pdf" matches any URL ending in ".pdf"
    if (pattern.front() == '*') {
        const std::string suffix = pattern.substr(1);
      if (url.size() >= suffix.size() &&
        url.compare(url.size() - suffix.size(), suffix.size(), suffix) == 0) {
        return true;
      }
        return false;
    }
    // Glob prefix: "https://example.com/*" treated as prefix match without '*'
    if (pattern.back() == '*') {
      const std::string prefix = pattern.substr(0, pattern.size() - 1);
      return url.compare(0, prefix.size(), prefix) == 0;
    }
    // Plain path/origin prefix match. Require a URI boundary so an allowlist
    // entry for example.com cannot authorize example.com.attacker.invalid.
    if (url.compare(0, pattern.size(), pattern) != 0) {
        return false;
    }
    return pattern.back() == '/' ||
        url.size() == pattern.size() ||
        url[pattern.size()] == '/' ||
        url[pattern.size()] == '?' ||
        url[pattern.size()] == '#';
}

bool UrlPolicy::isAllowed(const std::string& url) const {
    if (url.size() > kMaxUrlBytes) {
        return false;
    }

    // SSRF guard: only http/https
    std::size_t authority_begin = 0;
    if (url.compare(0, 7, "http://") == 0) {
        authority_begin = 7;
    } else if (url.compare(0, 8, "https://") == 0) {
        authority_begin = 8;
    } else {
        return false;
    }
    const std::size_t authority_end = url.find_first_of("/?#", authority_begin);
    const std::string authority = url.substr(
        authority_begin, authority_end == std::string::npos
            ? std::string::npos
            : authority_end - authority_begin);
    if (!validateUrlAuthority(authority)) {
        return false;
    }

    // Blacklist check (highest priority)
    for (const auto& pat : blacklist_) {
        if (matchesPattern(url, pat)) {
          return false;
        }
    }

    // Whitelist check (empty whitelist = allow all)
    if (whitelist_.empty()) {
      return true;
    }
    for (const auto& pat : whitelist_) {
        if (matchesPattern(url, pat)) {
          return true;
        }
    }
    return false;
}

} // namespace scraper
} // namespace themis
