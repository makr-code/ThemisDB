/**
 * @file scraper_api_client.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.11
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "scraper/scraper_api_client.h"
#include "scraper/scraper_api_contract.h"
#include <stdexcept>
#include <sstream>
#include <iomanip>
#include <algorithm>
#include <set>

#ifdef THEMIS_ENABLE_CURL
#include <curl/curl.h>
#endif

#include <nlohmann/json.hpp>

namespace themis {
namespace scraper {

using json = nlohmann::json;

// ============================================================================
// Construction
// ============================================================================

HttpScraperApiClient::HttpScraperApiClient(HttpFetchFn fetch_fn)
    : fetch_fn_(std::move(fetch_fn)) {
    if (!fetch_fn_) {
        fetch_fn_ = &HttpScraperApiClient::curlFetch;
    }
}

// ============================================================================
// URL / body helpers
// ============================================================================

namespace {
std::string apiOrigin(const std::string& url) {
    const std::size_t scheme = url.find("://");
    if (scheme == std::string::npos) {
        throw std::runtime_error("API URL must be absolute");
    }
    const std::size_t authority_begin = scheme + 3;
    const std::size_t authority_end =
        url.find_first_of("/?#", authority_begin);
    std::string origin = url.substr(
        0, authority_end == std::string::npos ? std::string::npos
                                              : authority_end);
    if (origin.size() == authority_begin) {
        throw std::runtime_error("API URL authority is empty");
    }
    std::transform(origin.begin(), origin.end(), origin.begin(),
                   [](unsigned char c) {
                       return static_cast<char>(std::tolower(c));
                   });
    return origin;
}

/**
 * @brief Url Encode Component.
 * @param[in] s Input parameter.
 * @return Return value.
 * @details Calls: std::isalnum(), std::setw(), std::setfill(), str().
 */
std::string urlEncodeComponent(const std::string& s) {
    std::ostringstream out = {};
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out << c;
        } else {
            out << '%'
                << std::hex << std::uppercase
                << std::setw(2) << std::setfill('0')
                << static_cast<int>(c);
        }
    }
    return out.str();
}

/**
 * @brief Apply Template.
 * @param[in] tmpl Input parameter.
 * @param[in] query Input parameter.
 * @param[in] page Input parameter.
 * @param[in] cursor Input parameter.
 * @return Return value.
 * @details Calls: find(), replace(), size(), std::to_string().
 */
std::string applyTemplate(const std::string& tmpl,
                           const std::string& query,
                           int page,
                           const std::string& cursor) {
    std::string out = tmpl;
    auto replace = [&](const std::string& key, const std::string& val) {
        std::size_t pos = 0;
        while ((pos = out.find(key, pos)) != std::string::npos) {
            out.replace(pos,key.size(), val);
            pos += val.size();
        }
    };
    replace("{{QUERY}}",  query);
    replace("{{PAGE}}",   std::to_string(page));
    replace("{{CURSOR}}", cursor);
    return out;
}
} // anonymous namespace

std::string HttpScraperApiClient::buildGetUrl(
        const ApiEndpointConfig& cfg,
        const std::string& query,
        int page, int offset,
        const std::string& cursor) const {
    std::ostringstream url = {};
    url << cfg.url;
    bool first = (cfg.url.find('?') == std::string::npos);
    auto app = [&](const std::string& k, const std::string& v) {
        url << (first ? "?" : "&") << urlEncodeComponent(k)
            << "=" << urlEncodeComponent(v);
        first = false;
    };
    if (!cfg.search_param.empty() && !query.empty())
        app(cfg.search_param, query);
    if (cfg.pagination_mode == "page" && page > 1)
        app(cfg.page_param, std::to_string(page));
    if (cfg.pagination_mode == "offset" && offset > 0)
        app("offset", std::to_string(offset));
    if (cfg.pagination_mode == "cursor" && !cursor.empty())
        app(cfg.page_param, cursor);
    if (cfg.page_size > 0)
        app(cfg.page_size_param, std::to_string(cfg.page_size));
    return url.str();
}

std::string HttpScraperApiClient::buildBody(
        const ApiEndpointConfig& cfg,
        const std::string& query,
        int page,
        const std::string& cursor) const {
    if (!cfg.body_template.empty())
        return applyTemplate(cfg.body_template, query, page, cursor);
    // Default: JSON body with query
    json body = {};
    if (!query.empty()) {
      body["query"] = query;
    }
    if (page > 1) {
      body["page"]  = page;
    }
    if (!cursor.empty()) {
      body["cursor"] = cursor;
    }
    return body.dump();
}

// ============================================================================
// JSON parsing
// ============================================================================

/*static*/ std::string HttpScraperApiClient::flattenJson(const std::string& json_text) {
    try {
        const json j = json::parse(json_text);
        std::ostringstream out = {};
        std::function<void(const json&)> walk = [&](const json& v) {
            if (v.is_string()) { out << v.get<std::string>() << ' '; }
            else if (v.is_number()) { out << v.dump() << ' '; }
            else if (v.is_array()) { for (const auto& e : v) walk(e); }
            else if (v.is_object()) { for (const auto& [k, val] : v.items()) { (void)k; walk(val); } }
        };
        walk(j);
        return out.str();
    } catch (...) {
        return json_text; // return raw on parse error
    }
}

/*static*/ std::vector<ApiResult> HttpScraperApiClient::parseResultsArray(
        const std::string& json_text,
        const std::string& results_field,
        const std::string& source_url) {
    std::vector<ApiResult> out;
    try {
        const json root = json::parse(json_text);
        const json* arr = nullptr;
        if (!results_field.empty() && root.contains(results_field))
            arr = &root[results_field];
        else if (root.is_array())
            arr = &root;

        if (!arr || !arr->is_array()) {
          return out;
        }
        for (const auto& item : *arr) {
            if (!item.is_object()) {
                continue;
            }
            ApiResult r;
            r.url        = source_url;
            r.raw_json   = item.dump();
            r.extracted_text = flattenJson(r.raw_json);
            if (r.extracted_text.find_first_not_of(" \t\r\n") == std::string::npos) {
                continue;
            }
            // Common field extraction
            for (const auto& key : {"url","link","href","uri"}) {
                if (item.contains(key) && item[key].is_string()) {
                    r.url = item[key].get<std::string>(); break;
                }
            }
            for (const auto& key : {"title","name","label","heading"}) {
                if (item.contains(key) && item[key].is_string()) {
                    r.title = item[key].get<std::string>(); break;
                }
            }
            for (const auto& key : {"date","created_at","published","datum"}) {
                if (item.contains(key) && item[key].is_string()) {
                    r.date = item[key].get<std::string>(); break;
                }
            }
            // Collect all string fields
            if (item.is_object()) {
                for (const auto& [k, v] : item.items()) {
                    if (v.is_string()) {
                      r.fields[k] = v.get<std::string>();
                    }
                }
            }
            out.push_back(std::move(r));
        }
    } catch (...) {}
    return out;
}

// ============================================================================
// Main fetch loop
// ============================================================================

/**
 * @brief Fetch All.
 * @param[in] cfg Input parameter.
 * @param[in] query Input parameter.
 * @return Return value.
 * @details Calls: buildGetUrl(), buildBody(), fetch_fn_(), empty(), parseResultsArray(), insert(), end(), begin().
 */
std::vector<ApiResult> HttpScraperApiClient::fetchAll(
        const ApiEndpointConfig& cfg,
        const std::string& query) {
    last_request_count_ = 0;
    std::vector<ApiResult> all;
    int  page   = 1;
    int  offset = 0;
    std::string cursor = {};
    std::string request_url;
    std::set<std::string> seen_cursors;
    std::set<std::string> seen_page_urls;
    const int max_pages = cfg.max_pages > 0 ? cfg.max_pages : 20;
    const std::string initial_origin = apiOrigin(cfg.url);

    for (int pg = 0; pg < max_pages; ++pg) {
        // Build request
        const std::string url = !request_url.empty()
            ? request_url
            : ((cfg.method == "POST")
                ? cfg.url
                : buildGetUrl(cfg, query, page, offset, cursor));
        const std::string body = (cfg.method == "POST")
            ? buildBody(cfg, query, page, cursor)
            : std::string{};
        if (!seen_page_urls.insert(cfg.method + "\n" + url + "\n" + body).second) {
            throw std::runtime_error("API pagination repeated a request");
        }

        std::string response = {};
        try {
            ++last_request_count_;
            response = fetch_fn_(url, cfg.method, cfg.headers, body);
        } catch (const std::exception& e) {
            throw std::runtime_error(
                std::string("API pagination fetch failed: ") + e.what());
        }
        if (response.empty()) {
            throw std::runtime_error("API pagination returned an empty response");
        }
        if (response.size() > kMaxPageContentBytes) {
            throw std::runtime_error("API response exceeded maximum page size");
        }

        json root;
        try {
            root = json::parse(response);
        } catch (const json::parse_error& e) {
            throw std::runtime_error(std::string("API response is invalid JSON: ") +
                                     e.what());
        }
        const bool has_results_array = cfg.results_field.empty()
            ? root.is_array()
            : (root.is_object() && root.contains(cfg.results_field) &&
               root[cfg.results_field].is_array());
        if (!has_results_array) {
            throw std::runtime_error("API response does not contain a results array");
        }
        const json& result_array = cfg.results_field.empty()
            ? root
            : root[cfg.results_field];
        for (const auto& item : result_array) {
            if (!item.is_object() ||
                flattenJson(item.dump()).find_first_not_of(" \t\r\n") ==
                    std::string::npos) {
                throw std::runtime_error(
                    "API results array contains a non-object or empty item");
            }
        }

        auto batch = parseResultsArray(response, cfg.results_field, url);
        if (batch.empty()) {
          break;
        }
        all.insert(all.end(), batch.begin(), batch.end());

        // Advance pagination
        if (cfg.pagination_mode == "page") {
            ++page;
        } else if (cfg.pagination_mode == "offset") {
            offset += batch.size();
        } else if (cfg.pagination_mode == "cursor") {
            if (!cfg.cursor_field.empty() &&
                root.is_object() && root.contains(cfg.cursor_field)) {
                const auto& cv = root[cfg.cursor_field];
                cursor = cv.is_string() ? cv.get<std::string>() : cv.dump();
            } else if (!cfg.next_url_field.empty() &&
                       root.is_object() && root.contains(cfg.next_url_field)) {
                const auto& nv = root[cfg.next_url_field];
                const std::string next =
                    nv.is_string() ? nv.get<std::string>() : std::string{};
                if (next.empty()) {
                    throw std::runtime_error("API next URL is invalid");
                }
                if (apiOrigin(next) != initial_origin) {
                    throw std::runtime_error(
                        "API next URL crosses the configured origin");
                }
                request_url = next;
                continue;
            } else {
                break; // no continuation token/URL returned
            }
            if (cursor.empty()) {
                throw std::runtime_error("API cursor is empty");
            }
            if (!seen_cursors.insert(cursor).second) {
                throw std::runtime_error("API pagination repeated a cursor");
            }
        } else {
            break; // "none"
        }

        // Check total: stop when we have everything
        try {
            const json root = json::parse(response);
            if (!cfg.total_field.empty() && root.contains(cfg.total_field)) {
                const int total = root[cfg.total_field].get<int>();
                if (all.size() >= total) {
                  break;
                }
            }
        } catch (...) {}
    }

    return all;
}

// ============================================================================
// libcurl HTTP backend
// ============================================================================

#ifdef THEMIS_ENABLE_CURL
namespace {
struct CurlWriteBuffer {
    std::string data = {};
    /**
     * @brief Write.
     * @param[in,out] ptr Input/output parameter.
     * @param[in] size Input parameter.
     * @param[in] nmemb Input parameter.
     * @param[in,out] userdata Input/output parameter.
     * @return Return value.
     * @details Calls: append().
     */
    static std::size_t write(char* ptr, std::size_t size,
                             std::size_t nmemb, void* userdata) {
        auto* buf = static_cast<CurlWriteBuffer*>(userdata);
        const std::size_t bytes = size * nmemb;
        if (bytes > kMaxPageContentBytes - buf->data.size()) {
            return 0;
        }
        buf->data.append(ptr, bytes);
        return bytes;
    }
};
} // anonymous namespace
#endif

/*static*/ std::string HttpScraperApiClient::curlFetch(
        const std::string& url,
        const std::string& method,
        const std::map<std::string, std::string>& headers,
        const std::string& body) {
#ifdef THEMIS_ENABLE_CURL
    CURL* curl = curl_easy_init();
    if (!curl) {
      throw std::runtime_error("curl_easy_init failed");
    }

    CurlWriteBuffer buf;
    curl_easy_setopt(curl, CURLOPT_URL,            url.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION,  CurlWriteBuffer::write);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA,      &buf);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT,        30L);

    curl_slist* hlist = nullptr;
    for (const auto& kv : headers)
        hlist = curl_slist_append(hlist, (kv.first + ": " + kv.second).c_str());
    if (hlist) {
      curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hlist);
    }

    if (method == "POST") {
        curl_easy_setopt(curl, CURLOPT_POST,       1L);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.c_str());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE,
                         static_cast<long>(body.size()));
    }

    const CURLcode rc = curl_easy_perform(curl);
    long status_code = 0;
    if (rc == CURLE_OK) {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status_code);
    }
    if (hlist) {
      curl_slist_free_all(hlist);
    }
    curl_easy_cleanup(curl);

    if (rc != CURLE_OK)
        throw std::runtime_error(std::string("curl error: ") + curl_easy_strerror(rc));
    if (status_code >= 300)
        throw std::runtime_error("HTTP status " + std::to_string(status_code));
    return buf.data;
#else
    (void)url; (void)method; (void)headers; (void)body;
    return {}; // curl not enabled
#endif
}

} // namespace scraper
} // namespace themis
