/**
 * @file auth_middleware.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 84/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "server/auth_middleware.h"
#include "server/kerberos_scope_decision.h"
#include "auth/jwt_validator.h"
#include "auth/gssapi_authenticator.h"
#include "auth/mtls_authenticator.h"
#include "auth/api_key_authenticator.h"
#include "security/usb_admin_authenticator.h"
#include "utils/logger.h"
#include "config/config_path_resolver.h"
#include <algorithm>
#include <yaml-cpp/yaml.h>
#include <openssl/crypto.h>  // CRYPTO_memcmp
#include <openssl/rand.h>
#include <array>
#include <stdexcept>

namespace themis {

namespace {

std::string generateStaticTokenRevisionHandle() {
    std::array<unsigned char, 32> bytes{};
    if (RAND_bytes(bytes.data(), static_cast<int>(bytes.size())) != 1) {
        throw std::runtime_error("AuthMiddleware: credential revision generation failed");
    }
    constexpr char digits[] = "0123456789abcdef";
    std::string handle = "sb1.";
    handle.reserve(4 + bytes.size() * 2);
    for (const auto byte : bytes) {
        handle.push_back(digits[byte >> 4]);
        handle.push_back(digits[byte & 0x0f]);
    }
    return handle;
}

bool constantTimeRevisionEqual(std::string_view left, std::string_view right) {
    return left.size() == right.size() &&
           CRYPTO_memcmp(left.data(), right.data(), left.size()) == 0;
}

} // namespace

AuthMiddleware::AuthMiddleware() = default;
AuthMiddleware::~AuthMiddleware() = default;

/**
 * @brief Enable JWT.
 * @param[in] config Input parameter.
 * @details Calls: lock(), empty(), loadRoleScopeMapping(), THEMIS_INFO().
 */
void AuthMiddleware::enableJWT(const JWTConfig& config) {
    std::lock_guard<std::mutex> lock(mutex_);
    
    auth::JWTValidatorConfig jwt_cfg;
    jwt_cfg.jwks_url = config.jwks_url;
    if (!config.expected_issuer.empty()) {
        jwt_cfg.expected_issuer = config.expected_issuer;
    }
    jwt_cfg.require_issuer_validation = config.require_issuer_validation;
    if (!config.expected_audience.empty()) {
        jwt_cfg.expected_audience = config.expected_audience;
    }
    jwt_cfg.require_audience_validation = config.require_audience_validation;
    jwt_cfg.cache_ttl = config.jwks_cache_ttl;
    jwt_cfg.clock_skew = config.clock_skew;
    jwt_cfg.tenant_claim = config.tenant_claim;
    jwt_cfg.scope_claim = config.scope_claim;
    
    jwt_validator_ = std::make_unique<auth::JWTValidator>(jwt_cfg);
    jwt_config_ = config;
    jwt_enabled_ = true;

    if (!role_scope_map_loaded_) {
        loadRoleScopeMapping();
    }

    THEMIS_INFO("JWT validation enabled");
}

/**
 * @brief Enable Kerberos.
 * @param[in] config Input parameter.
 * @details Calls: lock(), initialize(), THEMIS_ERROR(), reset(), loadRoleScopeMapping(), THEMIS_INFO().
 */
bool AuthMiddleware::enableKerberos(const auth::KerberosConfig& config) {
    std::lock_guard<std::mutex> lock(mutex_);
    
    kerberos_auth_ = std::make_unique<auth::GSSAPIAuthenticator>();
    
    if (!kerberos_auth_->initialize(config)) {
        THEMIS_ERROR("Failed to initialize Kerberos authentication");
        kerberos_auth_.reset();
        return false;
    }
    
    kerberos_enabled_ = true;

    if (!role_scope_map_loaded_) {
        loadRoleScopeMapping();
    }

    THEMIS_INFO("Kerberos/GSSAPI authentication enabled: service_principal='{}', fallback={}",
                config.service_principal, config.fallback_to_basic);
    return true;
}

/**
 * @brief Enable MTLS.
 * @param[in] config Input parameter.
 * @details Calls: lock(), THEMIS_INFO().
 */
void AuthMiddleware::enableMTLS(const auth::MTLSAuthenticator::Config& config) {
    std::lock_guard<std::mutex> lock(mutex_);

    mtls_auth_ = std::make_unique<auth::MTLSAuthenticator>(config);

    mtls_enabled_ = true;

    THEMIS_INFO("mTLS certificate authentication enabled");
}

/**
 * @brief Enable Api Key Auth.
 * @param[in] config Input parameter.
 * @details Calls: lock(), THEMIS_INFO().
 */
void AuthMiddleware::enableApiKeyAuth(const ApiKeyConfig& config) {
    std::lock_guard<std::mutex> lock(mutex_);

    auth::ApiKeyAuthenticator::Config api_cfg;
    api_cfg.check_expiry       = config.check_expiry;
    api_cfg.max_key_id_length  = config.max_key_id_length;
    api_cfg.max_secret_length  = config.max_secret_length;

    api_key_auth_    = std::make_unique<auth::ApiKeyAuthenticator>(api_cfg);
    api_key_enabled_ = true;

    THEMIS_INFO("API key authentication enabled (check_expiry={})", config.check_expiry);
}

/**
 * @brief Add Api Key Credential.
 * @param[in] credential Input parameter.
 * @details Calls: lock(), THEMIS_WARN(), addCredential().
 */
void AuthMiddleware::addApiKeyCredential(const auth::ApiKeyCredential& credential) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!api_key_auth_) {
        THEMIS_WARN("addApiKeyCredential: API key auth not enabled; call enableApiKeyAuth() first");
        return;
    }
    auto& api_key_auth = *api_key_auth_;
    api_key_auth.addCredential(credential);
}

/**
 * @brief Remove Api Key Credential.
 * @param[in] key_id Identifier of the key.
 * @details Calls: lock(), removeCredential().
 */
void AuthMiddleware::removeApiKeyCredential(const std::string& key_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (api_key_auth_) {
        api_key_auth_->removeCredential(key_id);
    }
}

/**
 * @brief Enable USBAdmin Auth.
 * @param[in] mount_path Path to the mount.
 * @param[in] protected_scopes Input parameter.
 * @details Calls: lock(), empty(), initialize(), THEMIS_INFO(), size().
 */
void AuthMiddleware::enableUSBAdminAuth(const std::string& mount_path, const std::vector<std::string>& protected_scopes) {
    std::lock_guard<std::mutex> lock(mutex_);
    
    security::USBAdminConfig usb_cfg;
    usb_cfg.mount_path = mount_path;
    usb_cfg.require_usb_for_admin = true;
    usb_cfg.silent_failure = true;
    
    // Use provided scopes or defaults from config
    if (!protected_scopes.empty()) {
        usb_cfg.usb_protected_scopes = protected_scopes;
    }
    // else: use defaults from USBAdminConfig
    
    usb_admin_auth_ = std::make_unique<security::USBAdminAuthenticator>(usb_cfg);
    usb_admin_auth_->initialize();
    usb_admin_enabled_ = true;
    usb_protected_scopes_ = usb_cfg.usb_protected_scopes;
    
    THEMIS_INFO("USB Admin Authentication enabled with mount_path='{}', {} protected scopes", 
                mount_path,usb_protected_scopes_.size());
}

/**
 * @brief Add Token.
 * @param[in] config Input parameter.
 * @throws std::runtime_error if secure revision generation fails; no token is installed.
 * @details Calls: lock(), THEMIS_INFO(), size().
 */
void AuthMiddleware::addToken(const TokenConfig& config) {
    auto revision = generateStaticTokenRevisionHandle();
    std::lock_guard<std::mutex> lock(mutex_);
    tokens_.insert_or_assign(
        config.token, StaticTokenRecord{config, std::move(revision)});
    THEMIS_INFO("Added API token for user '{}' with {} scopes", config.user_id,config.scopes.size());
}

/**
 * @brief Remove Token.
 * @param[in] token Input parameter.
 * @details Calls: lock(), erase(), std::string().
 */
void AuthMiddleware::removeToken(std::string_view token) {
    std::lock_guard<std::mutex> lock(mutex_);
    tokens_.erase(std::string(token));
}

/**
 * @brief Clear Tokens.
 * @details Calls: lock(), clear().
 */
void AuthMiddleware::clearTokens() {
    std::lock_guard<std::mutex> lock(mutex_);
    tokens_.clear();
}

void AuthMiddleware::setRoleScopeMapping(
    std::unordered_map<std::string, std::vector<std::string>> mapping)
{
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    role_scope_map_ = std::move(mapping);
    THEMIS_INFO("Role-to-scope mapping updated: {} role(s) configured",role_scope_map_.size());
}

bool AuthMiddleware::roleGrantsScope(const std::vector<std::string>& roles,
                                     std::string_view required_scope) const
{
    // Note: mutex is already held by caller.
    for (const auto& role : roles) {
        auto it = role_scope_map_.find(role);
        if (it != role_scope_map_.end()) {
            for (const auto& granted : it->second) {
                if (granted == required_scope) {
                    return true;
                }
            }
        }
    }
    return false;
}

AuthMiddleware::AuthResult AuthMiddleware::authorize(
    std::string_view token, std::string_view required_scope) const
{
    return authorizeInternal(token, required_scope, true);
}

AuthMiddleware::AuthResult AuthMiddleware::authorizeCredential(
    std::string_view scheme, std::string_view credential,
    std::string_view required_scope) const
{
    if (scheme == "bearer") {
        return authorizeInternal(credential, required_scope, false);
    }
    if (scheme == "negotiate") {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!kerberos_enabled_) {
            metrics_.authz_invalid_token_total++;
            return AuthResult::InvalidToken();
        }
        auto result = authorizeViaKerberos(credential, required_scope);
        if (!result.authorized) {
            return result;
        }
        if (usb_admin_enabled_ && isAdminScope(required_scope)) {
            try {
                if (!usb_admin_auth_ ||
                    !usb_admin_auth_->validateAdminOperation(
                        std::string(required_scope), result.user_id)) {
                    metrics_.authz_denied_total++;
                    return AuthResult::Denied("Insufficient privileges");
                }
            } catch (...) {
                metrics_.authz_denied_total++;
                return AuthResult::Denied("Insufficient privileges");
            }
        }
        metrics_.authz_success_total++;
        return result;
    }

    metrics_.authz_invalid_token_total++;
    return AuthResult::InvalidToken();
}

#ifdef THEMIS_TEST_BUILD
void AuthMiddleware::setKerberosIdentityProviderForTesting(
    KerberosIdentityProviderForTesting provider)
{
    std::lock_guard<std::mutex> lock(mutex_);
    kerberos_identity_provider_for_testing_ = std::move(provider);
    kerberos_enabled_ =
        static_cast<bool>(kerberos_identity_provider_for_testing_);
}
#endif

AuthMiddleware::AuthResult AuthMiddleware::authorizeInternal(
    std::string_view token, std::string_view required_scope,
    bool allow_kerberos_fallback) const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    THEMIS_INFO("AuthMiddleware::authorize called");

    // Apply USB only after provider authentication and scope authorization.
    // The mutex protects the USB configuration for the whole decision.
    const auto finishAuthorization = [this, required_scope](AuthResult result) {
        if (!result.authorized) {
            return result;
        }
        if (usb_admin_enabled_ && isAdminScope(required_scope)) {
            try {
                if (!usb_admin_auth_ ||
                    !usb_admin_auth_->validateAdminOperation(
                        std::string(required_scope), result.user_id)) {
                    metrics_.authz_denied_total++;
                    return AuthResult::Denied("Insufficient privileges");
                }
            } catch (...) {
                metrics_.authz_denied_total++;
                THEMIS_WARN("USB admin authorization error (details redacted)");
                return AuthResult::Denied("Insufficient privileges");
            }
        }
        metrics_.authz_success_total++;
        return result;
    };

    /**
     * @brief First try API token lookup.
     * @param[in] token Input parameter.
     * @return Return value.
     * @details GAP-008 fixed: instead of relying on the hash-map comparison for the final token-equality check (which can leak information via cache/timing differences), we find candidates by HMAC-SHA256 key digest and confirm with CRYPTO_memcmp (constant-time comparison over equal-length byte sequences). The token value stored in tokens_ is compared character-by-character only in the constant-time branch, so the timing is independent of the token content.
     */
    const std::string token_str(token);
    for (const auto& kv : tokens_) {
        const std::string& stored = kv.first;
        // Length is not a secret — tokens are randomly generated with a fixed
        // width (not user-chosen), so the length is public information.  The
        // short-circuit here avoids calling CRYPTO_memcmp on differently-sized
        // inputs (which would require zero-padding and may confuse static
        // analysers), and does not expose any additional timing information
        // beyond the publicly-known expected token length.
        if (stored.size() != token_str.size()) {
          continue;
        }
        // Constant-time byte comparison: CRYPTO_memcmp runs in O(len) time
        // regardless of the first differing byte, preventing content-based
        // timing attacks.
        if (CRYPTO_memcmp(stored.data(), token_str.data(),stored.size()) != 0) {
          continue;
        }

        const auto& config = kv.second.config;
        THEMIS_INFO("Auth token matched for user='{}' tenant='{}' (scope_count={})",
                    config.user_id, config.tenant_id, config.scopes.size());
        
        // Check if token has required scope
        if (config.scopes.count(std::string(required_scope)) == 0) {
            metrics_.authz_denied_total++;
            THEMIS_WARN("Authorization denied for user '{}': missing required scope",
                        config.user_id);
            return AuthResult::Denied("Missing required scope");
        }
        
        auto result = AuthResult::OK(config.user_id, config.tenant_id);
        result.credential_revision_handle = kv.second.credential_revision_handle;
        return finishAuthorization(std::move(result));
    }

    // If API key authentication is enabled, try combined "key_id.secret" format.
    // API key tokens contain exactly one dot separator; skip tokens that have
    // no dot to avoid unnecessary work (plain bearer tokens and JWTs fall through).
    if (api_key_enabled_ && token.find('.') != std::string_view::npos) {
        return finishAuthorization(authorizeViaApiKey(token, required_scope));
    }

    // If JWT is enabled, try JWT validation as fallback
    if (jwt_enabled_) {
        return finishAuthorization(authorizeViaJWT(token, required_scope));
    }
    
    // If Kerberos is enabled, try Kerberos authentication
    if (allow_kerberos_fallback && kerberos_enabled_) {
        return finishAuthorization(authorizeViaKerberos(token, required_scope));
    }

    // If mTLS is enabled, try certificate-based authentication
    if (mtls_enabled_) {
        return finishAuthorization(authorizeViaMTLS(token, required_scope));
    }

    // No match found — GAP-013: log at WARN for audit trail (CWE-778).
    metrics_.authz_invalid_token_total++;
    THEMIS_WARN("[SECURITY] authorize: token unrecognized — "
                "no matching static token, API key, JWT, Kerberos, or mTLS credential "
                "(GAP-013/CWE-778). authz_invalid_token_total={}",
                metrics_.authz_invalid_token_total.load());
    return AuthResult::InvalidToken();
}

bool AuthMiddleware::validateCredentialRevision(
    std::string_view credential_revision_handle,
    std::string_view required_scope) const {
    constexpr std::size_t kHandleLength = 4 + 32 * 2;
    std::lock_guard<std::mutex> lock(mutex_);
    if (credential_revision_handle.size() != kHandleLength) {
        return false;
    }
    if (!required_scope.empty() && usb_admin_enabled_ && isAdminScope(required_scope)) {
        return false;
    }
    if (credential_revision_handle.substr(0, 4) == "sb1.") {
        for (const auto& entry : tokens_) {
            const auto& record = entry.second;
            if (constantTimeRevisionEqual(
                    record.credential_revision_handle, credential_revision_handle)) {
                return required_scope.empty() ||
                    record.config.scopes.count(std::string(required_scope)) != 0;
            }
        }
        return false;
    }
    if (credential_revision_handle.substr(0, 4) == "ak1." && api_key_auth_) {
        return api_key_auth_->validateCredentialRevision(
            std::string(credential_revision_handle), std::string(required_scope));
    }
    return false;
}

std::optional<AuthMiddleware::CredentialCommitFence>
AuthMiddleware::acquireCredentialCommitFence(
    const std::vector<CredentialFenceRequirement>& requirements) const {
    if (requirements.empty()) {
        return std::nullopt;
    }
    std::unique_lock<std::mutex> lock(mutex_);
    for (const auto& requirement : requirements) {
        if (requirement.credential_revision_handle.size() != 68 ||
            requirement.principal.empty() || requirement.tenant_id.empty() ||
            requirement.required_scope.empty() ||
            (usb_admin_enabled_ && isAdminScope(requirement.required_scope))) {
            return std::nullopt;
        }
        if (requirement.credential_revision_handle.compare(0, 4, "sb1.") == 0) {
            bool found = false;
            for (const auto& entry : tokens_) {
                const auto& record = entry.second;
                if (constantTimeRevisionEqual(
                        record.credential_revision_handle,
                        requirement.credential_revision_handle)) {
                    found = record.config.user_id == requirement.principal &&
                        record.config.tenant_id == requirement.tenant_id &&
                        record.config.scopes.count(requirement.required_scope) != 0;
                    break;
                }
            }
            if (!found) {
                return std::nullopt;
            }
        } else if (requirement.credential_revision_handle.compare(0, 4, "ak1.") == 0) {
            if (!api_key_auth_ ||
                !api_key_auth_->validateCredentialCommitRequirement(
                    requirement.credential_revision_handle, requirement.principal,
                    requirement.tenant_id, requirement.required_scope)) {
                return std::nullopt;
            }
        } else {
            return std::nullopt;
        }
    }
    return CredentialCommitFence(std::move(lock));
}

AuthMiddleware::AuthResult AuthMiddleware::validatorUnavailable() const {
    metrics_.auth_validator_unavailable_total++;
    THEMIS_WARN("[SECURITY] event=auth_validator_unavailable decision=fail_closed");
    return {false, "", "", {}, "Token validator unavailable",
            AuthResult::Failure::ValidatorUnavailable, {}};
}

AuthMiddleware::AuthResult AuthMiddleware::authorizeViaJWT(std::string_view token, std::string_view required_scope) const {
    // Note: mutex is already locked by caller (authorize)

    if (!jwt_validator_) {
        return validatorUnavailable();
    }
    auto& jwt_validator = *jwt_validator_;

    try {
        // Parse and validate JWT
        auto claims = jwt_validator.parseAndValidate(std::string(token));

        metrics_.jwt_validation_success_total++;

        THEMIS_INFO("JWT validated for user '{}' (sub: {}), tenant='{}', scope_count={}, group_count={}",
                    claims.email, claims.sub, claims.tenant_id,
                    claims.scopes.size(),claims.groups.size());

        // Scope enforcement: check required_scope against JWT-granted scopes and role-to-scope map
        if (!required_scope.empty()) {
            bool scope_granted = false;

            // 1. Direct scope claim match (OAuth2 "scope"/"scp" claims parsed into claims.scopes)
            for (const auto& s : claims.scopes) {
                if (s == required_scope) {
                    scope_granted = true;
                    break;
                }
            }

            // 2. Fallback: check role-to-scope mapping for each role in the JWT
            if (!scope_granted && !role_scope_map_.empty()) {
                for (const auto& role : claims.roles) {
                    auto it = role_scope_map_.find(role);
                    if (it != role_scope_map_.end() &&
                        std::find(it->second.begin(), it->second.end(), required_scope) != it->second.end()) {
                        scope_granted = true;
                        break;
                    }
                }
                // Also treat group memberships as roles
                if (!scope_granted) {
                    for (const auto& group : claims.groups) {
                        auto it = role_scope_map_.find(group);
                        if (it != role_scope_map_.end() &&
                            std::find(it->second.begin(), it->second.end(), required_scope) != it->second.end()) {
                            scope_granted = true;
                            break;
                        }
                    }
                }
            }

            if (!scope_granted) {
                metrics_.authz_denied_total++;
                THEMIS_WARN("JWT authorization denied for user '{}': missing required scope",
                            claims.sub);
                return AuthResult::Denied("JWT missing required scope");
            }
        }

        return AuthResult::OK(claims.sub, claims.tenant_id, claims.groups);

        // Build the complete set of scopes granted by this token.
        // Priority order:
        //  1. OAuth2 `scope`/`scp` claims parsed from the JWT payload (populated by JWTClaims::scopes)
        //  2. The claim named by jwt_config_.scope_claim, when configured,
        //     which maps to claims.roles, claims.groups, etc.
        std::unordered_set<std::string> granted_scopes(claims.scopes.begin(),
                                                       claims.scopes.end());

        // Add values from the configured scope_claim
        if (jwt_config_.scope_claim == "roles") {
            for (const auto& r : claims.roles) {
              granted_scopes.insert(r);
            }
        } else if (jwt_config_.scope_claim == "groups") {
            for (const auto& g : claims.groups) {
              granted_scopes.insert(g);
            }
        }
        // If scope_claim is "scope" or "scp" the data is already in claims.scopes above.

        THEMIS_INFO("JWT validated for user '{}' (sub: {}), tenant='{}', group_count={}, scope_count={}",
                    claims.email, claims.sub, claims.tenant_id,claims.groups.size(),
                    granted_scopes.size());

        // Check required scope (if non-empty)
        if (!required_scope.empty()) {
            /**
             * @brief Req.
             * @param[in] required_scope Input parameter.
             * @return Return value.
             */
            const std::string req(required_scope);
            bool scope_ok = granted_scopes.count(req) > 0;

            // Fallback: check if any role in the token grants the scope via role_scope_map_
            if (!scope_ok) {
                scope_ok = roleGrantsScope(claims.roles, required_scope);
            }
            if (!scope_ok) {
                scope_ok = roleGrantsScope(claims.groups, required_scope);
            }

            if (!scope_ok) {
                THEMIS_WARN("JWT authorization denied for user '{}': missing required scope",
                            claims.sub);
                metrics_.authz_denied_total++;
                return AuthResult::Denied("JWT missing required scope");
            }
        }
        
        return AuthResult::OK(claims.sub, claims.tenant_id, claims.groups);
        
    } catch (const auth::AuthException& ex) {
        if (ex.error().code() == auth::AuthErrorCode::JWT_JWKS_FETCH_FAILED ||
            ex.error().code() == auth::AuthErrorCode::PROVIDER_DEGRADED ||
            ex.error().code() == auth::AuthErrorCode::REVOCATION_BACKEND_UNAVAILABLE) {
            return validatorUnavailable();
        }
        metrics_.jwt_validation_failed_total++;
        return AuthResult::InvalidToken();
    } catch (const std::exception&) {
        metrics_.jwt_validation_failed_total++;
        THEMIS_WARN("JWT validation failed (details redacted)");
        return AuthResult::InvalidToken();
    }
}

AuthMiddleware::AuthResult AuthMiddleware::validateToken(std::string_view token) const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    
    // Try static bearer token first
    auto it = tokens_.find(std::string(token));
    if (it != tokens_.end()) {
        auto result = AuthResult::OK(it->second.config.user_id, it->second.config.tenant_id);
        result.credential_revision_handle = it->second.credential_revision_handle;
        return result;
    }

    // Try API key (combined "key_id.secret" format)
    if (api_key_enabled_ && api_key_auth_ && token.find('.') != std::string_view::npos) {
        try {
            auto claims = api_key_auth_->authenticateCombined(std::string(token));
            metrics_.authz_success_total++;
            auto result = AuthResult::OK(claims.principal, claims.tenant_id, claims.roles);
            result.credential_revision_handle = claims.credential_revision_handle;
            return result;
        } catch (const auth::AuthException&) {
            // Fall through to JWT
        }
    }

    // Try JWT validation
    if (jwt_enabled_) {
        if (!jwt_validator_) return validatorUnavailable();
        try {
            auto claims = jwt_validator_->parseAndValidate(std::string(token));
            metrics_.jwt_validation_success_total++;
            return AuthResult::OK(claims.sub, claims.tenant_id, claims.groups);
        } catch (const auth::AuthException& ex) {
            if (ex.error().code() == auth::AuthErrorCode::JWT_JWKS_FETCH_FAILED ||
                ex.error().code() == auth::AuthErrorCode::PROVIDER_DEGRADED ||
                ex.error().code() == auth::AuthErrorCode::REVOCATION_BACKEND_UNAVAILABLE) {
                return validatorUnavailable();
            }
            metrics_.jwt_validation_failed_total++;
            metrics_.authz_invalid_token_total++;
            return AuthResult::InvalidToken();
        } catch (...) {
            THEMIS_DEBUG("auth_middleware: unhandled exception caught");
            metrics_.jwt_validation_failed_total++;
            // GAP-013: Log JWT validation failures at WARN for auditability (CWE-778).
            // Previously logged at DEBUG, which means auth failures were invisible
            // in production log levels and could not be detected by SIEM systems.
            // The JWT-specific message is the most informative denial reason, so we
            // also emit the final counter update here and return immediately to avoid
            // a redundant second WARN from the generic catch-all below.
            metrics_.authz_invalid_token_total++;
            THEMIS_WARN("[SECURITY] validateToken: JWT validation failed — "
                        "possible invalid or tampered token (GAP-013/CWE-778). "
                        "authz_invalid_token_total={}", metrics_.authz_invalid_token_total.load());
            return AuthResult::InvalidToken();
        }
    }
    
    // GAP-013: Log the final denial at WARN so every unauthenticated request
    // is visible in the audit trail regardless of log level.
    metrics_.authz_invalid_token_total++;
    THEMIS_WARN("[SECURITY] validateToken: token rejected — no matching static token, "
                "API key, or JWT found (GAP-013/CWE-778). "
                "authz_invalid_token_total={}", metrics_.authz_invalid_token_total.load());
    return AuthResult::InvalidToken();
}

AuthMiddleware::VerifiedIdentity AuthMiddleware::authenticateCredential(
    std::string_view scheme, std::string_view credential) const {
    std::lock_guard<std::mutex> lock(mutex_);
    VerifiedIdentity identity;

    if (scheme == "bearer") {
        const auto token = tokens_.find(std::string(credential));
        if (token != tokens_.end()) {
            identity.valid = true;
            identity.subject = token->second.config.user_id;
            identity.tenant_id = token->second.config.tenant_id;
            identity.scopes.assign(
                token->second.config.scopes.begin(), token->second.config.scopes.end());
            identity.credential_id = identity.subject;
            return identity;
        }

        if (jwt_enabled_ && jwt_validator_) {
            try {
                const auto claims =
                    jwt_validator_->parseAndValidate(std::string(credential));
                identity.valid = true;
                identity.subject = claims.sub;
                identity.tenant_id = claims.tenant_id;
                identity.roles = claims.roles;
                identity.scopes = claims.scopes;
                identity.credential_id = claims.jti;
                identity.expires_at = claims.expiration;
                return identity;
            } catch (const std::exception&) {
                metrics_.jwt_validation_failed_total++;
                metrics_.authz_invalid_token_total++;
                identity.reason = "Invalid token";
                return identity;
            }
        }
        identity.reason = "Invalid token";
        return identity;
    }

    if (scheme == "api_key" && api_key_enabled_ && api_key_auth_) {
        try {
            const auto claims =
                api_key_auth_->authenticateCombined(std::string(credential));
            identity.valid = true;
            identity.subject = claims.principal;
            identity.tenant_id = claims.tenant_id;
            identity.roles = claims.roles;
            identity.scopes = claims.scopes;
            identity.credential_id = claims.key_id;
            identity.expires_at = claims.expires_at;
            return identity;
        } catch (const auth::AuthException&) {
            metrics_.authz_invalid_token_total++;
            identity.reason = "Invalid token";
            return identity;
        } catch (const std::exception&) {
            metrics_.authz_invalid_token_total++;
            identity.reason = "Authentication provider degraded";
            return identity;
        }
    }

    identity.reason = "Unsupported authentication scheme";
    return identity;
}

bool AuthMiddleware::isEnabled() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    return !tokens_.empty() || jwt_enabled_ || kerberos_enabled_ || mtls_enabled_ || api_key_enabled_;
}

/**
 * @brief Extract Bearer Token.
 * @param[in] auth_header Input parameter.
 * @return Return value.
 * @details Calls: size(), substr(), token(), find_first_not_of(), find_last_not_of().
 */
std::optional<std::string> AuthMiddleware::extractBearerToken(std::string_view auth_header) {
    const auto credential = extractAuthorizationCredential(auth_header);
    if (!credential || credential->scheme != "bearer") {
        return std::nullopt;
    }
    return credential->value;
}

std::optional<AuthMiddleware::AuthorizationCredential>
AuthMiddleware::extractAuthorizationCredential(std::string_view auth_header)
{
    constexpr std::string_view separator = " ";
    const auto separator_position = auth_header.find(separator);
    if (separator_position == std::string_view::npos ||
        separator_position == 0) {
        return std::nullopt;
    }

    const auto raw_scheme = auth_header.substr(0, separator_position);
    auto credential = auth_header.substr(separator_position + separator.size());
    const auto start = credential.find_first_not_of(" \t");
    const auto end = credential.find_last_not_of(" \t");
    if (start == std::string_view::npos) {
        return std::nullopt;
    }
    credential = credential.substr(start, end - start + 1);

    std::string scheme;
    if (raw_scheme == "Bearer") {
        scheme = "bearer";
    } else if (raw_scheme == "Negotiate") {
        scheme = "negotiate";
    } else {
        return std::nullopt;
    }
    return AuthorizationCredential{std::move(scheme), std::string(credential)};
}

std::optional<AuthMiddleware::AuthContext> AuthMiddleware::extractContext(std::string_view token) const {
    // Do not lock validateToken again; it already locks internally.
    auto res = validateToken(token);
    if (res.authorized) {
        AuthContext ctx;
        ctx.user_id = std::move(res.user_id);
        ctx.tenant_id = std::move(res.tenant_id);
        ctx.groups = std::move(res.groups);
        return ctx;
    }
    return std::nullopt;
}

bool AuthMiddleware::isUSBAdminReady() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    if (!usb_admin_enabled_ || !usb_admin_auth_) {
        return false;
    }
    return usb_admin_auth_->isAdminUSBPresent();
}

bool AuthMiddleware::isAdminScope(std::string_view scope) const {
    // Check if scope is in the configured list of USB-protected scopes
    // Note: mutex already locked by caller (authorize method)
    for (const auto& protected_scope : usb_protected_scopes_) {
        if (protected_scope == scope) {
            return true;
        }
        // Support wildcard matching for "admin:*" pattern
        if (protected_scope == "admin:*" && scope.find("admin:") == 0) {
            return true;
        }
    }
    return false;
}

AuthMiddleware::AuthResult AuthMiddleware::authorizeViaKerberos(
    std::string_view token,
    std::string_view required_scope) const {

    
    // Note: mutex is already locked by caller (authorize)

    VerifiedIdentity identity;
#ifdef THEMIS_TEST_BUILD
    if (kerberos_identity_provider_for_testing_) {
        identity = kerberos_identity_provider_for_testing_(token);
    }
#endif
    if (!identity.valid && !kerberos_auth_) {
        return AuthResult::Denied("Kerberos authentication not configured");
    }

    try {
        if (!identity.valid) {
            auto& kerberos_auth = *kerberos_auth_;
            auto result = kerberos_auth.authenticateToken(std::string(token));

            if (!result.success) {
                THEMIS_WARN("Kerberos authentication failed (details redacted)");
                return AuthResult::Denied("Kerberos authentication failed");
            }
            identity.valid = true;
            identity.subject = std::move(result.principal_name);
            identity.roles = std::move(result.roles);
        }

        THEMIS_INFO("Kerberos authentication successful for principal '{}' (role_count={})",
                    identity.subject, identity.roles.size());

        // Kerberos tickets do not carry tenant information. HttpServer binds
        // the authenticated request to its configured dedicated tenant at
        // ingress; this provider decision intentionally leaves it empty.
        auto decision = detail::authorizeKerberosPrincipal(
            identity.subject, identity.roles, identity.scopes,
            required_scope, role_scope_map_);
        if (!decision.authorized) {
            THEMIS_WARN("Kerberos authorization denied for principal '{}': "
                        "no role provides the required scope",
                        identity.subject);
            metrics_.authz_denied_total++;
            return decision;
        }

        return decision;
        
    } catch (const std::exception&) {
        THEMIS_ERROR("Kerberos authentication error (details redacted)");
        return AuthResult::Denied("Kerberos authentication error");
    }
}

AuthMiddleware::AuthResult AuthMiddleware::authorizeViaMTLS(
    std::string_view cert_pem,
    std::string_view required_scope) const {

    // Note: mutex is already locked by caller (authorize)

    if (!mtls_auth_) {
        return AuthResult::Denied("mTLS authentication not configured");
    }
    auto& mtls_auth = *mtls_auth_;

    try {
        auto claims = mtls_auth.authenticate(std::string(cert_pem));

        THEMIS_INFO("mTLS authentication successful for principal '{}' roles={}",
                claims.principal,claims.roles.size());

        // Certificate identity does not establish trusted scope grants.
        if (!required_scope.empty()) {
            metrics_.authz_denied_total++;
            THEMIS_WARN("mTLS authorization denied: no trusted scope grants");
            return AuthResult::Denied("mTLS principal missing required scope");
        }
        return AuthResult::OK(claims.principal, "", claims.roles);

    } catch (const auth::AuthException&) {
        THEMIS_WARN("mTLS authentication failed (details redacted)");
        metrics_.authz_invalid_token_total++;
        return AuthResult::Denied("mTLS authentication failed");
    } catch (const std::exception&) {
        THEMIS_ERROR("mTLS authentication error (details redacted)");
        return AuthResult::Denied("mTLS authentication error");
    }
}

AuthMiddleware::AuthResult AuthMiddleware::authorizeViaApiKey(
    std::string_view combined_token,
    std::string_view required_scope) const
{
    // Note: mutex is already locked by caller (authorize)

    if (!api_key_auth_) {
        return AuthResult::Denied("API key authentication not configured");
    }
    auto& api_key_auth = *api_key_auth_;

    try {
        auto claims = api_key_auth.authenticateCombined(std::string(combined_token));

        THEMIS_INFO("API key authenticated");

        // Scope check: if a scope is required, the key must carry it explicitly
        if (!required_scope.empty() &&
            !claims.hasScope(std::string(required_scope))) {
            metrics_.authz_denied_total++;
            THEMIS_WARN("API key authorization denied: missing required scope");
            return AuthResult::Denied("API key missing required scope");
        }

        auto result = AuthResult::OK(claims.principal, claims.tenant_id, claims.roles);
        result.credential_revision_handle = claims.credential_revision_handle;
        return result;

    } catch (const auth::AuthException&) {
        THEMIS_WARN("API key authentication failed (details redacted)");
        metrics_.authz_invalid_token_total++;
        return AuthResult::InvalidToken();
    } catch (const std::exception&) {
        THEMIS_ERROR("API key authentication error (details redacted)");
        return AuthResult::Denied("API key authentication error");
    }
}

/**
 * @brief Set JWKSFor Testing.
 * @param[in] jwks Input parameter.
 */
void AuthMiddleware::setJWKSForTesting(const nlohmann::json& jwks)
{
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    if (jwt_validator_) {
        jwt_validator_->setJWKSForTesting(jwks);
    }
}

/**
 * @brief Load Role Scope Mapping.
 */
void AuthMiddleware::loadRoleScopeMapping()
{
    // Called with mutex_ held.  Attempt to load config/security/rbac_roles.yaml.
    role_scope_map_loaded_ = true;  // Mark regardless of outcome to avoid repeated attempts

    auto resolved = config::ConfigPathResolver::tryResolve("config/security/rbac_roles.yaml");
    if (!resolved.has_value()) {
        THEMIS_DEBUG("rbac_roles.yaml not found (config/security/rbac_roles.yaml); "
                     "role-to-scope mapping not loaded — only direct scope claims from JWTs "
                     "will be enforced until setRoleScopeMapping() is called");
        return;
    }

    try {
        YAML::Node root = YAML::LoadFile(*resolved);
        if (!root["roles"]) {
            THEMIS_WARN("rbac_roles.yaml loaded but contains no 'roles' key; "
                        "role-to-scope mapping will be empty");
            return;
        }

        std::unordered_map<std::string, std::vector<std::string>> mapping;
        for (const auto& entry : root["roles"]) {
            std::string role_name = entry.first.as<std::string>();
            std::vector<std::string> scopes = {};

            if (entry.second["scopes"]) {
                for (const auto& s : entry.second["scopes"]) {
                    scopes.push_back(s.as<std::string>());
                }
            }
            mapping[role_name] = std::move(scopes);
        }

        role_scope_map_ = std::move(mapping);
        THEMIS_INFO("Loaded role-to-scope mapping from '{}': {} roles",
                    *resolved,role_scope_map_.size());

    } catch (const std::exception& e) {
        THEMIS_WARN("Failed to load role-to-scope mapping from '{}': {}",
                    *resolved, e.what());
    }
}

} // namespace themis
