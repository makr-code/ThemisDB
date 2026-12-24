/**
 * @file model_downloader.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */

// ModelDownloader implementation with progress tracking and checksum verification
// Supports Ollama API and direct HTTP/HTTPS downloads

#include "llm/model_downloader.h"
#include "utils/logger.h"
#include "utils/checksum_utils.h"
#include <filesystem>
#include <fstream>
#include <chrono>
#include <thread>
#include <algorithm>
#include <curl/curl.h>
#include <openssl/sha.h>
#include <yaml-cpp/yaml.h>
#include <cctype>
#include <charconv>
#include <limits>
#include <stdexcept>
#include <random>

namespace fs = std::filesystem;

namespace themis {
namespace llm {

namespace {

[[nodiscard]] bool isSha256Hex(std::string_view digest) {
    return digest.size() == 64 &&
        std::all_of(digest.begin(), digest.end(), [](unsigned char ch) {
            return std::isxdigit(ch) != 0;
        });
}

[[nodiscard]] std::string lowercase(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return value;
}

/**
 * @brief Validate and normalize a caller-supplied model output path.
 * @param[in] requested_path User-provided filesystem path.
 * @param[out] safe_path Absolute, normalized path accepted for file writes.
 * @param[out] error_out Human-readable rejection reason when validation fails.
 * @param[in] label Friendly argument label used in message text.
 * @return True when the path contains no traversal segments or embedded NUL
 *         bytes and can be resolved to an absolute canonical path; false otherwise.
 * @details Rejects empty values, NULs, and any `..` component before a disk
 *          write is attempted. Relative paths are resolved from the process
 *          working directory without allowing parent traversal.
 */
[[nodiscard]] bool validateAndNormalizeOutputPath(
    const std::string& requested_path,
    fs::path& safe_path,
    std::string& error_out,
    const std::string& label) {
    if (requested_path.empty()) {
        error_out = label + " must not be empty";
        return false;
    }
    // Reject NULs before any path processing because filesystem constructors may
    // truncate embedded null bytes and hide the malicious payload from later checks.
    if (requested_path.find('\0') != std::string::npos) {
        error_out = label + " must not contain null bytes";
        return false;
    }

    try {
        fs::path input_path(requested_path);
        for (const auto& component : input_path) {
            if (component == "..") {
                error_out = label + " must not contain parent-directory traversal segments";
                return false;
            }
        }

        // Resolve existing symlinks and normalize non-existing suffixes before
        // any filesystem write. This keeps ordinary platform paths such as a
        // symlinked /tmp usable while preventing ambiguous raw path spellings.
        if (input_path.is_relative()) {
            input_path = fs::current_path() / input_path;
        }
        safe_path = fs::weakly_canonical(input_path);
        return true;
    } catch (const fs::filesystem_error& e) {
        error_out = label + " could not be normalized: " + e.code().message();
        return false;
    }
}

struct VerifiedPublishResult {
    bool published = false;
    bool preserve_staging_directory = false;
    std::string error;
};

[[nodiscard]] VerifiedPublishResult publishVerifiedModel(
    const fs::path& staged_path,
    const fs::path& output_path,
    const fs::path& backup_path) {
    std::error_code publish_error;
    fs::rename(staged_path, output_path, publish_error);
    if (!publish_error) {
        return {.published = true};
    }

    if (!fs::exists(output_path)) {
        return {.error = "Failed to publish verified model: " + publish_error.message()};
    }

    std::error_code backup_error;
    fs::rename(output_path, backup_path, backup_error);
    if (backup_error) {
        return {.error = "Failed to preserve the existing model before replacement: " +
                         backup_error.message()};
    }

    publish_error.clear();
    fs::rename(staged_path, output_path, publish_error);
    if (!publish_error) {
        return {.published = true};
    }

    std::error_code restore_error;
    fs::rename(backup_path, output_path, restore_error);
    if (restore_error) {
        return {
            .preserve_staging_directory = true,
            .error = "Failed to publish verified model and restore the previous model; "
                     "the previous model is preserved at " + backup_path.string() +
                     ": " + restore_error.message()
        };
    }

    return {.error = "Failed to publish verified model: " + publish_error.message()};
}

/**
 * @brief CURL write callback for downloading files
 * @param[in,out] ptr Input/output parameter.
 * @param[in] size Input parameter.
 * @param[in] nmemb Input parameter.
 * @param[in,out] userdata Input/output parameter.
 * @return Return value.
 * @details Calls: good(), write().
 */
size_t write_callback(void* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* stream = static_cast<std::ofstream*>(userdata);
    size_t total_size = size * nmemb;
    
    // Check if stream is in good state before writing
    if (!stream->good()) {
        return 0;  // Signal error to abort download
    }
    
    stream->write(static_cast<char*>(ptr), total_size);
    
    // Check if write succeeded
    if (!stream->good()) {
        return 0;  // Signal error to abort download (e.g., disk full)
    }
    
    return total_size;
}

// CURL progress callback
/**
 * @brief Progress callback wrapper.
 * @param[in,out] clientp Input/output parameter.
 * @param[in] dltotal Input parameter.
 * @param[in] dlnow Input parameter.
 * @param[in] curl_off_t Input parameter.
 * @param[in] curl_off_t Input parameter.
 * @return Return value.
 * @details Implements progress_callback_wrapper without additional internal calls.
 */
int progress_callback_wrapper(void* clientp, curl_off_t dltotal, curl_off_t dlnow, curl_off_t /*ultotal*/, curl_off_t /*ulnow*/) {
    auto* callback = static_cast<DownloadProgressCallback*>(clientp);
    if (callback && *callback) {
        std::string status = "downloading";
        if (dlnow == dltotal && dltotal > 0) {
            status = "completed";
        }
        (*callback)(static_cast<size_t>(dlnow), static_cast<size_t>(dltotal), status);
    }
    return 0;
}

// ── Wave 2-C: insecure_model_url — Ollama URL validation ─────────────────────
// Purpose: Prevent SSRF and credential-injection attacks via the ollama_url
//          config value. Called by every outbound HTTP function before the URL
//          is passed to libcurl.
// Acceptance criteria (test_model_downloader_url_validation.cpp):
//   URL_VAL_01..03 — invalid schemes rejected
//   URL_VAL_04     — embedded credentials (@) rejected
//   URL_VAL_05     — http://non-localhost rejected by default
//   URL_VAL_06..07 — localhost-http and https urls accepted
//   URL_VAL_10     — http://non-localhost accepted only with explicit override
[[nodiscard]] static bool validateOllamaUrl(const std::string& url,
                                             bool allow_insecure_http = false) {
    if (url.empty()) {
        THEMIS_WARN("validateOllamaUrl: URL is empty — rejected");
        return false;
    }

    // Accept only http:// and https:// schemes.
    const bool is_http  = (url.rfind("http://",  0) == 0);
    const bool is_https = (url.rfind("https://", 0) == 0);
    if (!is_http && !is_https) {
        THEMIS_WARN("validateOllamaUrl: rejected URL with non-HTTP scheme: {}",
                    url.substr(0, std::min(url.size(), size_t{64})));
        return false;
    }

    for (const unsigned char ch : url) {
        if (std::isspace(ch) || std::iscntrl(ch)) {
            THEMIS_WARN("validateOllamaUrl: rejected URL containing whitespace or control bytes");
            return false;
        }
    }

    // Reject credential injection: "******host/..."
    // The '@' character in the authority component signals embedded credentials.
    const std::string_view url_view{url};
    const std::string_view authority_start = is_https ? url_view.substr(8) : url_view.substr(7);
    const auto slash_pos = authority_start.find('/');
    const auto at_pos    = authority_start.find('@');
    if (at_pos != std::string_view::npos &&
        (slash_pos == std::string_view::npos || at_pos < slash_pos)) {
        THEMIS_WARN("validateOllamaUrl: rejected URL containing embedded credentials");
        return false;
    }

    const auto authority_end = authority_start.find_first_of("/?#");
    std::string_view authority = authority_start.substr(0, authority_end);
    if (authority.empty() || authority.find('\\') != std::string_view::npos) {
        THEMIS_WARN("validateOllamaUrl: rejected URL with invalid authority");
        return false;
    }

    std::string_view host = authority;
    std::string_view port;
    bool has_port = false;
    if (authority.front() == '[') {
        const auto closing_bracket = authority.find(']');
        if (closing_bracket == std::string_view::npos) {
            THEMIS_WARN("validateOllamaUrl: rejected URL with unterminated IPv6 host");
            return false;
        }
        host = authority.substr(1, closing_bracket - 1);
        const auto suffix = authority.substr(closing_bracket + 1);
        if (!suffix.empty()) {
            if (suffix.front() != ':') {
                THEMIS_WARN("validateOllamaUrl: rejected URL with invalid IPv6 authority");
                return false;
            }
            has_port = true;
            port = suffix.substr(1);
        }
    } else {
        const auto colon = authority.rfind(':');
        if (colon != std::string_view::npos) {
            if (authority.substr(0, colon).find(':') != std::string_view::npos) {
                THEMIS_WARN("validateOllamaUrl: IPv6 hosts must use brackets");
                return false;
            }
            host = authority.substr(0, colon);
            has_port = true;
            port = authority.substr(colon + 1);
        }
    }
    if (host.empty() || (has_port && port.empty()) || (!port.empty() &&
                         std::find_if_not(port.begin(), port.end(),
                                          [](unsigned char ch) { return std::isdigit(ch); }) != port.end())) {
        THEMIS_WARN("validateOllamaUrl: rejected URL with empty host or invalid port");
        return false;
    }

    // [W3-SEC-01] Reject plain-HTTP connections to non-localhost targets unless
    // ModelDownloadConfig::allow_insecure_http is explicitly set to true.
    // Rationale: unencrypted model weight transfers are trivially MITM-attacked.
    if (is_http) {
        std::string lowercase_host(host);
        std::transform(lowercase_host.begin(), lowercase_host.end(), lowercase_host.begin(),
                       [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });

        auto is_loopback_ipv4 = [](std::string_view candidate) {
            int octets[4]{};
            std::size_t offset = 0;
            for (int index = 0; index < 4; ++index) {
                const auto dot = candidate.find('.', offset);
                const auto end = index == 3 ? candidate.size() : dot;
                if (end == std::string_view::npos || end == offset) {
                    return false;
                }
                const auto component = candidate.substr(offset, end - offset);
                int value = 0;
                const auto parsed = std::from_chars(
                    component.data(), component.data() + component.size(), value);
                if (parsed.ec != std::errc{} ||
                    parsed.ptr != component.data() + component.size() ||
                    value < 0 || value > std::numeric_limits<unsigned char>::max()) {
                    return false;
                }
                octets[index] = value;
                if (index < 3) {
                    offset = end + 1;
                }
            }
            return candidate.find('.', offset) == std::string_view::npos &&
                   octets[0] == 127;
        };

        const bool is_local = lowercase_host == "localhost" ||
                              lowercase_host == "::1" ||
                              is_loopback_ipv4(lowercase_host);
        if (!is_local) {
            if (!allow_insecure_http) {
                THEMIS_WARN("validateOllamaUrl: plain HTTP rejected for non-local endpoint '{}' "
                            "— use HTTPS or set allow_insecure_http=true", url);
                return false;
            }
            THEMIS_WARN("validateOllamaUrl: plain HTTP allowed for non-local endpoint '{}' "
                        "via allow_insecure_http override — not recommended in production", url);
        }
    }

    return true;
}

[[nodiscard]] static bool sanitizeModelName(const std::string& name,
                                             std::string& error_out) {
    if (name.empty()) {
        error_out = "model_name must not be empty";
        return false;
    }
    if (name.find("..") != std::string::npos) {
        error_out = "model_name must not contain '..' path traversal sequences";
        return false;
    }
    if (name.find('/') != std::string::npos || name.find('\\') != std::string::npos) {
        error_out = "model_name must not contain path separators ('/' or '\\')";
        return false;
    }
    if (name.find('\0') != std::string::npos) {
        error_out = "model_name must not contain null bytes";
        return false;
    }
    return true;
}

/**
 * @brief Warn Insecure Config If Set.
 * @param[in] cfg Input parameter.
 * @details Calls: std::getenv(), THEMIS_WARN().
 */
static void warnInsecureConfigIfSet(const ModelDownloadConfig& cfg) {
    if (!cfg.allow_insecure_http) {
        return;
    }
    const char* env_guard = std::getenv("THEMISDB_ALLOW_INSECURE_HTTP");
    const bool  env_set   = (env_guard != nullptr &&
                             std::string_view{env_guard} == "1");
    if (!env_set) {
        THEMIS_WARN(
            "[SECURITY] ModelDownloadConfig::allow_insecure_http=true is set "
            "but THEMISDB_ALLOW_INSECURE_HTTP=1 env-var is NOT present. "
            "This combination is unsafe in production — plain-HTTP model "
            "transfers can be intercepted. Set THEMISDB_ALLOW_INSECURE_HTTP=1 "
            "explicitly on startup to acknowledge the risk, or switch to HTTPS.");
    } else {
        THEMIS_WARN(
            "[SECURITY] allow_insecure_http=true acknowledged via "
            "THEMISDB_ALLOW_INSECURE_HTTP=1 — plain-HTTP transfers are active "
            "for ollama_url '{}'. Ensure this is intentional.",
            cfg.ollama_url);
    }
}

} // anonymous namespace

/**
 * @brief Download From Ollama.
 * @param[in] config Input parameter.
 * @return Return value.
 * @details Calls: std::chrono::steady_clock::now(), warnInsecureConfigIfSet(), sanitizeModelName(), THEMIS_WARN(), isModelAvailable(), THEMIS_INFO(), fs::file_size(), fs::exists().
 */
ModelDownloadResult ModelDownloader::downloadFromOllama(const ModelDownloadConfig& config) {
    ModelDownloadResult result;
    auto start_time = std::chrono::steady_clock::now();

    // [W3-SEC-01] Warn at call-site if insecure-HTTP opt-in is active.
    warnInsecureConfigIfSet(config);

    if (!validateOllamaUrl(config.ollama_url, config.allow_insecure_http)) {
        result.error_message =
            "Invalid ollama_url: must be http:// or https:// without embedded credentials";
        THEMIS_WARN("downloadFromOllama: rejected config.ollama_url before filesystem access");
        return result;
    }

    // [W3-SEC-02] Validate model_name and the output directory before embedding
    // them into any filesystem path. This closes the remaining traversal gap when
    // a caller passes a path that escapes the intended model root via `..`.
    fs::path safe_download_dir;
    std::string download_dir_error;
    {
        std::string name_error = {};
        if (!sanitizeModelName(config.model_name, name_error)) {
            result.success = false;
            result.error_message = "Invalid model_name: " + name_error;
            THEMIS_WARN("downloadFromOllama: rejected config.model_name — {}", name_error);
            return result;
        }

        if (!validateAndNormalizeOutputPath(config.download_dir, safe_download_dir,
                                            download_dir_error, "download_dir")) {
            result.success = false;
            result.error_message = "Invalid download_dir: " + download_dir_error;
            THEMIS_WARN("downloadFromOllama: rejected config.download_dir — {}", download_dir_error);
            return result;
        }
    }

    if (!isSha256Hex(config.expected_sha256)) {
        result.error_message =
            "A trusted SHA-256 digest is required for Ollama downloads and cache reuse";
        return result;
    }

    try {
        // Check if model already exists
        const fs::path expected_path = safe_download_dir / (config.model_name + ".gguf");
        if (config.use_cache &&
            isModelAvailable(expected_path.string(), config.expected_sha256)) {
            THEMIS_INFO("Model already available: {}", expected_path.string());
            result.success = true;
            result.model_path = expected_path.string();
            result.file_size_bytes = fs::file_size(expected_path);
            return result;
        }
        
        // Create download directory if needed
        if (!fs::exists(safe_download_dir)) {
            fs::create_directories(safe_download_dir);
        }
        
        // Pull model from Ollama
        result = pullFromOllama(config);
        
        auto end_time = std::chrono::steady_clock::now();
        result.download_time_seconds = std::chrono::duration<double>(end_time - start_time).count();
        
        return result;
        
    } catch (const std::exception& e) {
        result.success = false;
        result.error_message = std::string("Download failed: ") + e.what();
        THEMIS_ERROR("Model download failed: {}", e.what());
        return result;
    }
}

/**
 * @brief Pull From Ollama.
 * @param[in] config Input parameter.
 * @return Return value.
 * @details Calls: warnInsecureConfigIfSet(), validateOllamaUrl(), sanitizeModelName(), THEMIS_WARN(), curl_easy_init(), dump(), curl_easy_setopt(), c_str().
 */
ModelDownloadResult ModelDownloader::pullFromOllama(const ModelDownloadConfig& config) {
    ModelDownloadResult result;

    // [W3-SEC-01] Warn at call-site if insecure-HTTP opt-in is active.
    // pullFromOllama may be called independently of downloadFromOllama, so the
    // guard runs here as well to ensure no silent insecure path.
    warnInsecureConfigIfSet(config);

    // Wave 2-C: validate ollama_url before any outbound HTTP request.
    // [W3-SEC-01] Pass allow_insecure_http flag from config to reject non-local HTTP by default.
    if (!validateOllamaUrl(config.ollama_url, config.allow_insecure_http)) {
        result.success = false;
        result.error_message = "Invalid ollama_url: must be http:// or https:// without embedded credentials";
        return result;
    }

    // [W3-SEC-02] Re-validate model_name and the output directory here since
    // pullFromOllama is part of the public-facing protected API and may be called
    // independently of downloadFromOllama.
    fs::path safe_download_dir;
    std::string download_dir_error;
    {
        std::string name_error = {};
        if (!sanitizeModelName(config.model_name, name_error)) {
            result.success = false;
            result.error_message = "Invalid model_name: " + name_error;
            THEMIS_WARN("pullFromOllama: rejected config.model_name — {}", name_error);
            return result;
        }

        if (!validateAndNormalizeOutputPath(config.download_dir, safe_download_dir,
                                            download_dir_error, "download_dir")) {
            result.success = false;
            result.error_message = "Invalid download_dir: " + download_dir_error;
            THEMIS_WARN("pullFromOllama: rejected config.download_dir — {}", download_dir_error);
            return result;
        }
    }

    if (!isSha256Hex(config.expected_sha256)) {
        result.error_message =
            "A trusted SHA-256 digest is required for Ollama downloads and cache reuse";
        return result;
    }

    // Initialize CURL
    CURL* curl = curl_easy_init();
    if (!curl) {
        result.success = false;
        result.error_message = "Failed to initialize CURL";
        return result;
    }
    
    // Prepare Ollama pull request
    std::string pull_url = config.ollama_url + "/api/pull";
    json pull_request = {
        {"name", config.model_name},
        {"stream", false}
    };
    std::string request_body = pull_request.dump();
    
    // Set CURL options
    curl_easy_setopt(curl, CURLOPT_URL, pull_url.c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, request_body.c_str());
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, config.timeout_seconds);
    
    struct curl_slist* headers = nullptr;
    headers = curl_slist_append(headers, "Content-Type: application/json");
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    
    // Response buffer
    std::string response_buffer = {};
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, +[](void* ptr, size_t size, size_t nmemb, void* userdata) -> size_t {
        auto* buffer = static_cast<std::string*>(userdata);
        size_t total_size = size * nmemb;
        buffer->append(static_cast<char*>(ptr), total_size);
        return total_size;
    });
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response_buffer);
    
    // Execute request
    THEMIS_INFO("Pulling model from Ollama: {}", config.model_name);
    CURLcode res = curl_easy_perform(curl);
    
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    
    if (res != CURLE_OK) {
        result.success = false;
        result.error_message = std::string("CURL error: ") + curl_easy_strerror(res);
        return result;
    }
    
    const fs::path output_path = safe_download_dir / (config.model_name + ".gguf");
    fs::path staging_directory;
    try {
        fs::create_directories(safe_download_dir);
        std::random_device random;
        bool staging_directory_created = false;
        for (int attempt = 0; attempt < 16 && !staging_directory_created; ++attempt) {
            const auto nonce =
                (static_cast<std::uint64_t>(random()) << 32) ^ random() ^
                static_cast<std::uint64_t>(
                    std::chrono::steady_clock::now().time_since_epoch().count());
            staging_directory = safe_download_dir /
                (output_path.filename().string() + ".themis-export-" + std::to_string(nonce));
            staging_directory_created = fs::create_directory(staging_directory);
        }
        if (!staging_directory_created) {
            result.error_message = "Failed to create a private Ollama export directory";
            return result;
        }
        fs::permissions(staging_directory, fs::perms::owner_all,
                        fs::perm_options::replace);

        const fs::path staged_model = staging_directory / output_path.filename();
        if (!exportOllamaModel(
                config.ollama_url, config.model_name, staged_model.string(),
                config.allow_insecure_http)) {
            fs::remove_all(staging_directory);
            result.error_message = "Ollama model pull succeeded but export to GGUF failed. "
                                  "Ensure the Ollama service and local model blobs are available.";
            return result;
        }

        if (!isModelAvailable(staged_model.string(), config.expected_sha256)) {
            fs::remove_all(staging_directory);
            result.error_message =
                "Exported Ollama model SHA-256 does not match the configured digest";
            return result;
        }

        const auto publish = publishVerifiedModel(
            staged_model, output_path, staging_directory / "previous-model");
        if (!publish.published) {
            if (!publish.preserve_staging_directory) {
                fs::remove_all(staging_directory);
            }
            result.error_message = publish.error;
            return result;
        }

        fs::remove_all(staging_directory);
        result.success = true;
        result.model_path = output_path.string();
        result.file_size_bytes = fs::file_size(output_path);
        THEMIS_INFO("Model successfully downloaded: {} ({} MB)", result.model_path,
                    result.file_size_bytes / (1024 * 1024));
        return result;
    } catch (const std::exception& e) {
        if (!staging_directory.empty() && fs::exists(staging_directory)) {
            fs::remove_all(staging_directory);
        }
        result.error_message = std::string("Failed to publish verified Ollama model: ") + e.what();
        return result;
    }
}

/**
 * @brief Export Ollama Model.
 * @param[in] ollama_url Input parameter.
 * @param[in] model_name Name of the model.
 * @param[in] output_path Path to the output.
 * @param[in] allow_insecure_http Whether an explicitly configured non-local
 *            HTTP endpoint may be used for the manifest request.
 * @return True when the operation succeeds.
 * @details Calls: validateOllamaUrl(), THEMIS_WARN(), curl_easy_init(), dump(), curl_slist_append(), curl_easy_setopt(), c_str(), append().
 */
bool ModelDownloader::exportOllamaModel(
    const std::string& ollama_url,
    const std::string& model_name,
    const std::string& output_path,
    bool allow_insecure_http
) {
    if (!validateOllamaUrl(ollama_url, allow_insecure_http)) {
        THEMIS_WARN("exportOllamaModel: invalid ollama_url — rejected");
        return false;
    }
    // Query Ollama's /api/show endpoint to get the model manifest, which
    // contains the SHA-256 digest of the underlying GGUF blob.
    // The blob file lives at ~/.ollama/models/blobs/sha256-<digest>.
    CURL* curl = curl_easy_init();
    if (!curl) {
        THEMIS_WARN("exportOllamaModel: failed to init CURL");
        return false;
    }

    const std::string show_url = ollama_url + "/api/show";
    const std::string req_body = json{{"name", model_name}}.dump();
    std::string resp_buf;

    struct curl_slist* headers = nullptr;
    headers = curl_slist_append(headers, "Content-Type: application/json");
    curl_easy_setopt(curl, CURLOPT_URL, show_url.c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, req_body.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION,
        +[](void* ptr, size_t size, size_t nmemb, void* ud) -> size_t {
            auto* buf = static_cast<std::string*>(ud);
            buf->append(static_cast<char*>(ptr), size * nmemb);
            return size * nmemb;
        });
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &resp_buf);

    const CURLcode res = curl_easy_perform(curl);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);

    if (res != CURLE_OK) {
        THEMIS_WARN("exportOllamaModel: /api/show request failed: {}",
                    curl_easy_strerror(res));
        return false;
    }

    // Parse response: look for the blob SHA256 digest.
    // Ollama returns {"details": {...}, "modelinfo": {"general.file_type": ...}}
    // and a "digest" top-level field like "sha256:<hex>".
    try {
        auto j = json::parse(resp_buf);
        std::string digest = {};
        if (j.contains("digest") && j["digest"].is_string()) {
            digest = j["digest"].get<std::string>();
        } else if (j.contains("details") && j["details"].contains("digest")) {
            digest = j["details"]["digest"].get<std::string>();
        }

        if (digest.empty()) {
            THEMIS_WARN("exportOllamaModel: no digest in /api/show response");
            return false;
        }

        // Convert "sha256:<hex>" → file name "sha256-<hex>"
        constexpr std::string_view kDigestPrefix = "sha256:";
        constexpr std::size_t kSha256HexLength = 64;
        if (digest.rfind(kDigestPrefix, 0) != 0 ||
            digest.size() != kDigestPrefix.size() + kSha256HexLength ||
            std::find_if_not(digest.begin() + kDigestPrefix.size(), digest.end(),
                             [](unsigned char ch) { return std::isxdigit(ch); }) != digest.end()) {
            THEMIS_WARN("exportOllamaModel: rejected malformed or traversal-bearing digest");
            return false;
        }
        std::string filename = "sha256-" + digest.substr(kDigestPrefix.size());

        // Resolve blob path: ~/.ollama/models/blobs/<filename>
        const char* home = std::getenv("HOME");
        if (!home) {
            THEMIS_WARN("exportOllamaModel: $HOME not set");
            return false;
        }
        fs::path blob_path = fs::path(home) / ".ollama" / "models" / "blobs" / filename;

        if (!fs::exists(blob_path)) {
            THEMIS_WARN("exportOllamaModel: blob not found at {}", blob_path.string());
            return false;
        }
        std::error_code blob_status_error;
        const auto blob_status = fs::symlink_status(blob_path, blob_status_error);
        if (blob_status_error || blob_status.type() != fs::file_type::regular) {
            THEMIS_WARN("exportOllamaModel: blob is not a regular non-symlink file");
            return false;
        }
        if (lowercase(utils::calculateSHA256(blob_path.string())) !=
            lowercase(digest.substr(kDigestPrefix.size()))) {
            THEMIS_WARN("exportOllamaModel: local Ollama blob failed SHA-256 verification");
            return false;
        }

        // Create parent directory for output
        fs::path out;
        std::string output_error;
        if (!validateAndNormalizeOutputPath(output_path, out, output_error, "output_path")) {
            THEMIS_WARN("exportOllamaModel: rejected output_path — {}", output_error);
            return false;
        }
        if (out.has_parent_path()) {
            fs::create_directories(out.parent_path());
        }

        // Prefer a hard-link (same filesystem, zero copy); fall back to copy.
        std::error_code ec = {};
        fs::create_hard_link(blob_path, out, ec);
        if (ec) {
            fs::copy_file(blob_path, out,
                          fs::copy_options::overwrite_existing, ec);
            if (ec) {
                THEMIS_WARN("exportOllamaModel: copy failed: {}", ec.message());
                return false;
            }
        }

        THEMIS_INFO("exportOllamaModel: exported {} → {}", blob_path.string(), output_path);
        return true;

    } catch (const json::exception& ex) {
        THEMIS_WARN("exportOllamaModel: JSON parse error: {}", ex.what());
        return false;
    }
}

/**
 * @brief Download From URL.
 * @param[in] url Input parameter.
 * @param[in] output_path Path to the output.
 * @param[in] progress_callback Input parameter.
 * @return Return value.
 * @details Calls: std::chrono::steady_clock::now(), path(), has_parent_path(), fs::create_directories(), parent_path(), curl_easy_init(), output_file(), is_open().
 */
ModelDownloadResult ModelDownloader::downloadFromURL(
    const std::string& url,
    const std::string& output_path,
    const std::string& expected_sha256,
    DownloadProgressCallback progress_callback
) {
    ModelDownloadResult result;
    auto start_time = std::chrono::steady_clock::now();

    if (!isSha256Hex(expected_sha256)) {
        result.success = false;
        result.error_message = "A trusted 64-digit SHA-256 digest is required";
        return result;
    }

    if (!validateOllamaUrl(url)) {
        result.success = false;
        result.error_message =
            "Invalid download URL: use localhost HTTP or HTTPS without embedded credentials";
        return result;
    }

    fs::path safe_path;
    std::string output_error;
    if (!validateAndNormalizeOutputPath(output_path, safe_path, output_error, "output_path")) {
        result.success = false;
        result.error_message = "Invalid output_path: " + output_error;
        THEMIS_WARN("downloadFromURL: rejected output_path — {}", output_error);
        return result;
    }
    
    fs::path temporary_directory;
    fs::path temporary_path;
    try {
        // Create parent directory if needed
        const fs::path& path = safe_path;
        if (path.has_parent_path()) {
            fs::create_directories(path.parent_path());
        }

        std::random_device random;
        bool temporary_directory_created = false;
        for (int attempt = 0; attempt < 16 && !temporary_directory_created; ++attempt) {
            const auto nonce =
                (static_cast<std::uint64_t>(random()) << 32) ^ random() ^
                static_cast<std::uint64_t>(
                    std::chrono::steady_clock::now().time_since_epoch().count());
            temporary_directory = path.parent_path() /
                (path.filename().string() + ".themis-download-" + std::to_string(nonce));
            temporary_directory_created = fs::create_directory(temporary_directory);
        }
        if (!temporary_directory_created) {
            result.error_message = "Failed to create a private temporary download directory";
            return result;
        }
        fs::permissions(temporary_directory, fs::perms::owner_all,
                        fs::perm_options::replace);
        temporary_path = temporary_directory / "download";
        
        // Initialize CURL
        CURL* curl = curl_easy_init();
        if (!curl) {
            result.success = false;
            result.error_message = "Failed to initialize CURL";
            fs::remove_all(temporary_directory);
            return result;
        }
        
        // Open output file
        std::ofstream output_file(temporary_path, std::ios::binary);
        if (!output_file.is_open()) {
            curl_easy_cleanup(curl);
            result.success = false;
            result.error_message = "Failed to open temporary model output file";
            fs::remove_all(temporary_directory);
            return result;
        }
        
        // Set CURL options
        curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(curl, CURLOPT_PROTOCOLS, CURLPROTO_HTTP | CURLPROTO_HTTPS);
        curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, CURLPROTO_HTTPS);
        curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_callback);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &output_file);
        
        // Enable progress tracking if callback provided
        if (progress_callback) {
            curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, progress_callback_wrapper);
            curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &progress_callback);
            curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        }
        
        // Execute download
        THEMIS_INFO("Downloading model from: {}", url);
        CURLcode res = curl_easy_perform(curl);
        
        output_file.close();
        
        if (res != CURLE_OK) {
            curl_easy_cleanup(curl);
            fs::remove_all(temporary_directory);
            result.success = false;
            result.error_message = std::string("Download failed: ") + curl_easy_strerror(res);
            return result;
        }
        
        // Check HTTP response code
        long response_code = 0;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &response_code);
        curl_easy_cleanup(curl);
        
        if (response_code != 200) {
            fs::remove_all(temporary_directory);
            result.success = false;
            result.error_message = "HTTP error: " + std::to_string(response_code);
            return result;
        }

        const auto actual_sha256 = utils::calculateSHA256(temporary_path.string());
        if (actual_sha256.empty() ||
            lowercase(actual_sha256) != lowercase(expected_sha256)) {
            fs::remove_all(temporary_directory);
            result.success = false;
            result.error_message = "Downloaded model SHA-256 does not match the configured digest";
            return result;
        }

        const auto publish = publishVerifiedModel(
            temporary_path, safe_path, temporary_directory / "previous-model");
        if (!publish.published) {
            if (!publish.preserve_staging_directory) {
                fs::remove_all(temporary_directory);
            }
            result.success = false;
            result.error_message = publish.error;
            return result;
        }
        fs::remove_all(temporary_directory);
        
        // Success
        result.success = true;
        result.model_path = safe_path.string();
        result.file_size_bytes = fs::file_size(safe_path);
        
        auto end_time = std::chrono::steady_clock::now();
        result.download_time_seconds = std::chrono::duration<double>(end_time - start_time).count();
        
        THEMIS_INFO("Download completed: {} ({} MB, {:.1f}s)",
            result.model_path,
            result.file_size_bytes / (1024 * 1024),
            result.download_time_seconds);
        
        return result;
        
    } catch (const std::exception& e) {
        result.success = false;
        result.error_message = std::string("Exception: ") + e.what();
        THEMIS_ERROR("Download failed: {}", e.what());
        
        // Clean up partial download
        if (!temporary_directory.empty() && fs::exists(temporary_directory)) {
            fs::remove_all(temporary_directory);
        }
        
        return result;
    }
}

/**
 * @brief Is Model Available.
 * @param[in] model_path Path to the model.
 * @return True when the operation succeeds.
 * @details Calls: fs::exists(), fs::file_size(), THEMIS_WARN().
 */
bool ModelDownloader::isModelAvailable(
    const std::string& model_path,
    const std::string& expected_sha256) {
    if (!isSha256Hex(expected_sha256)) {
        return false;
    }
    
    try {
        const fs::path path(model_path);
        if (fs::symlink_status(path).type() != fs::file_type::regular ||
            fs::file_size(path) <= 1024 * 1024) {
            return false;
        }
        const auto actual_sha256 = utils::calculateSHA256(model_path);
        return !actual_sha256.empty() &&
            lowercase(actual_sha256) == lowercase(expected_sha256);
    } catch (...) {
        THEMIS_WARN("model_downloader: unhandled exception caught");
        return false;
    }
}

/**
 * @brief Get Ollama Manifest.
 * @param[in] ollama_url Input parameter.
 * @param[in] model_name Name of the model.
 * @return Return value.
 * @details Calls: validateOllamaUrl(), curl_easy_init(), dump(), curl_easy_setopt(), c_str(), curl_slist_append(), append(), curl_easy_perform().
 */
std::optional<json> ModelDownloader::getOllamaManifest(
    const std::string& ollama_url,
    const std::string& model_name
) {
    if (!validateOllamaUrl(ollama_url)) {
        return std::nullopt;
    }
    try {
        CURL* curl = curl_easy_init();
        if (!curl) {
            return std::nullopt;
        }
        
        std::string show_url = ollama_url + "/api/show";
        json show_request = {{"name", model_name}};
        std::string request_body = show_request.dump();
        
        curl_easy_setopt(curl, CURLOPT_URL, show_url.c_str());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, request_body.c_str());
        
        struct curl_slist* headers = nullptr;
        headers = curl_slist_append(headers, "Content-Type: application/json");
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
        
        std::string response_buffer = {};
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, +[](void* ptr, size_t size, size_t nmemb, void* userdata) -> size_t {
            auto* buffer = static_cast<std::string*>(userdata);
            size_t total_size = size * nmemb;
            buffer->append(static_cast<char*>(ptr), total_size);
            return total_size;
        });
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response_buffer);
        
        CURLcode res = curl_easy_perform(curl);
        curl_slist_free_all(headers);
        curl_easy_cleanup(curl);
        
        if (res == CURLE_OK && !response_buffer.empty()) {
            return json::parse(response_buffer);
        }
        
        return std::nullopt;
        
    } catch (const std::exception& e) {
        THEMIS_ERROR("Failed to get Ollama manifest: {}", e.what());
        return std::nullopt;
    }
}

/**
 * @brief List Ollama Models.
 * @param[in] ollama_url Input parameter.
 * @return Return value.
 * @details Calls: validateOllamaUrl(), curl_easy_init(), curl_easy_setopt(), c_str(), append(), curl_easy_perform(), curl_easy_cleanup(), empty().
 */
std::vector<std::string> ModelDownloader::listOllamaModels(const std::string& ollama_url) {
    std::vector<std::string> models;

    if (!validateOllamaUrl(ollama_url)) {
        return models;
    }

    try {
        CURL* curl = curl_easy_init();
        if (!curl) {
            return models;
        }
        
        std::string list_url = ollama_url + "/api/tags";
        curl_easy_setopt(curl, CURLOPT_URL, list_url.c_str());
        
        std::string response_buffer = {};
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, +[](void* ptr, size_t size, size_t nmemb, void* userdata) -> size_t {
            auto* buffer = static_cast<std::string*>(userdata);
            size_t total_size = size * nmemb;
            buffer->append(static_cast<char*>(ptr), total_size);
            return total_size;
        });
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response_buffer);
        
        CURLcode res = curl_easy_perform(curl);
        curl_easy_cleanup(curl);
        
        if (res == CURLE_OK && !response_buffer.empty()) {
            json response = json::parse(response_buffer);
            if (response.contains("models")) {
                for (const auto& model : response["models"]) {
                    if (model.contains("name")) {
                        models.push_back(model["name"]);
                    }
                }
            }
        }
        
    } catch (const std::exception& e) {
        THEMIS_ERROR("Failed to list Ollama models: {}", e.what());
    }
    
    return models;
}

/**
 * @brief Load Model Config From YAML.
 * @param[in] config_path Path to the retention policy configuration file.
 * @param[in] model_name Name of the model.
 * @return Return value.
 * @details Calls: YAML::LoadFile(), THEMIS_ERROR(), IsMap(), IsSequence(), apply_model_node(), THEMIS_WARN(), what().
 */
std::optional<ModelDownloadConfig> loadModelConfigFromYAML(
    const std::string& config_path,
    const std::string& model_name
) {
    try {
        YAML::Node config = YAML::LoadFile(config_path);
        ModelDownloadConfig dl_config;
        dl_config.model_name = model_name;
        if (config["sha256"]) {
            dl_config.expected_sha256 = config["sha256"].as<std::string>();
        }
        dl_config.ollama_url = config["ollama_url"]
            ? config["ollama_url"].as<std::string>()
            : "http://localhost:11434";
        dl_config.download_dir = config["download_dir"]
            ? config["download_dir"].as<std::string>()
            : "";
        dl_config.allow_insecure_http = config["allow_insecure_http"]
            ? config["allow_insecure_http"].as<bool>()
            : false;
        
        if (!config["models"]) {
            THEMIS_ERROR("No 'models' section in config: {}", config_path);
            return std::nullopt;
        }

        auto apply_model_node = [&](const YAML::Node& model) -> std::optional<ModelDownloadConfig> {
            if (!model || !model.IsMap()) {
                return std::nullopt;
            }

            ModelDownloadConfig resolved = dl_config;

            if (model["ollama_url"]) {
                resolved.ollama_url = model["ollama_url"].as<std::string>();
            }
            if (model["download_dir"]) {
                resolved.download_dir = model["download_dir"].as<std::string>();
            }
            if (model["use_cache"]) {
                resolved.use_cache = model["use_cache"].as<bool>();
            }
            if (model["timeout_seconds"]) {
                resolved.timeout_seconds = model["timeout_seconds"].as<int>();
            }
            if (model["sha256"]) {
                resolved.expected_sha256 = model["sha256"].as<std::string>();
            }
            if (model["allow_insecure_http"]) {
                resolved.allow_insecure_http =
                    model["allow_insecure_http"].as<bool>();
            }

            if (model["sources"] && model["sources"].IsMap() && model["sources"]["ollama"]) {
                resolved.model_name = model["sources"]["ollama"].as<std::string>();
            }

            return resolved;
        };
        
        // Supported layouts:
        // 1. Sequence: models: [ { name: ..., ... } ]
        // 2. Legacy map: models: { model_name: { ... } }
        YAML::Node models = config["models"];
        if (models.IsSequence()) {
            for (const auto& model : models) {
                if (model.IsMap() && model["name"] && model["name"].as<std::string>() == model_name) {
                    return apply_model_node(model);
                }
            }
        } else if (models.IsMap()) {
            if (models[model_name]) {
                auto resolved = apply_model_node(models[model_name]);
                if (resolved) {
                    return resolved;
                }
            }

            for (const auto& entry : models) {
                if (entry.second.IsMap() && entry.second["name"] &&
                    entry.second["name"].as<std::string>() == model_name) {
                    return apply_model_node(entry.second);
                }
            }
        }
        
        THEMIS_WARN("Model not found in config: {}", model_name);
        return std::nullopt;
        
    } catch (const std::exception& e) {
        THEMIS_ERROR("Failed to load model config from YAML: {}", e.what());
        return std::nullopt;
    }
}

} // namespace llm
} // namespace themis
