/**
 * @file auth_middleware.h
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 86/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#pragma once

#include "auth/mtls_authenticator.h"

#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <vector>
#include <unordered_set>
#include <unordered_map>
#include <optional>
#include <functional>
#include <atomic>
#include <mutex>
#include <memory>
#include <chrono>
#include <utility>

namespace themis {
namespace auth {
    class JWTValidator;
    class GSSAPIAuthenticator;
    struct KerberosConfig;
    class ApiKeyAuthenticator;
    struct ApiKeyCredential;
}
namespace security {
    class USBAdminAuthenticator;
}

class AuthMiddleware {
public:
    struct AuthContext {
        std::string user_id;
        std::string tenant_id;  // Tenant from JWT or token config
        std::vector<std::string> groups;
    };
    /**
     * @brief Provider-verified identity suitable for trusted protocol adapters.
     * @note `credential_id` is an opaque, non-secret identifier. Raw bearer or
     *       API-key material is never copied into this value.
     */
    struct VerifiedIdentity {
        bool valid = false;
        std::string subject;
        std::string tenant_id;
        std::vector<std::string> roles;
        std::vector<std::string> scopes;
        std::string credential_id;
        std::chrono::system_clock::time_point expires_at{};
        std::string reason;
    };
    struct AuthResult {
        /** @brief Transport-independent failure classification; never inferred from reason text. */
        enum class Failure { None, InvalidCredentials, PermissionDenied, ValidatorUnavailable };
        bool authorized = false;
        std::string user_id;
        std::string tenant_id;  // Tenant from JWT claim or token config
        std::vector<std::string> groups;  // JWT groups claim for encryption contexts
        /**
         * @brief Sanitized authorization outcome for diagnostics and audit.
         * @details Built-in authorization failures omit credential values,
         * scope values, and provider exception details. Callers should preserve
         * this redaction when recording the result.
         */
        std::string reason;
        Failure failure = Failure::None;
        /**
         * @brief Opaque credential revision for supported providers.
         * @note Empty on denial and for unsupported providers. Do not log or persist.
         */
        std::string credential_revision_handle;
        static AuthResult OK(std::string_view uid, std::string_view tid = "", std::vector<std::string> grps = {}) { 
            return {true, std::string(uid), std::string(tid), std::move(grps), "", Failure::None, {}};
        }
        /**
         * @brief Denied.
         * @param[in] msg Input parameter.
         * @return Return value.
         * @details Calls: std::move().
         */
        static AuthResult Denied(std::string msg) {
            return {false, "", "", {}, std::move(msg), Failure::PermissionDenied, {}};
        }
        /**
         * @brief Reject invalid credentials without exposing validator details.
         * @return Denied decision classified as InvalidCredentials (HTTP 401).
         */
        static AuthResult InvalidToken() {
            return {false, "", "", {}, "Invalid token", Failure::InvalidCredentials, {}};
        }
        /**
         * @brief HTTP status for the decision, including retryable fail-closed outages.
         * @return 200 on success, 401 for invalid credentials, 403 for denied scope,
         *         or 503 when validation could not be completed.
         */
        [[nodiscard]] unsigned httpStatus() const noexcept {
            if (authorized) return 200;
            if (failure == Failure::ValidatorUnavailable) return 503;
            if (failure == Failure::InvalidCredentials) return 401;
            return 403;
        }
    };

    struct TokenConfig {
        std::string token;
        std::string user_id;
        std::string tenant_id;  // Optional: if not set, extracted from request headers
        std::unordered_set<std::string> scopes;
    };

    struct JWTConfig {
        std::string jwks_url;           // URL to fetch JWKS (JSON Web Key Set)
        std::string expected_issuer;     // Expected "iss" claim
        std::string expected_audience;   // Expected "aud" claim
        std::chrono::seconds jwks_cache_ttl{3600}; // Default 1 hour
        std::chrono::seconds clock_skew{60};       // Default 60 seconds tolerance
        bool require_issuer_validation = true;   // Require expected_issuer to be configured
        bool require_audience_validation = true; // Require expected_audience to be configured
        
        /**
         * @brief Optional additional JWT claim interpreted as direct scopes.
         * @note Empty by default. Standard scope/scp claims and server-side
         *       role-to-scope mappings remain independent. Explicitly choosing
         *       "roles" treats role values as direct scopes.
         */
        std::string scope_claim;
        std::string tenant_claim = "tenant_id";  // Which JWT claim contains tenant ID
    };

    struct ApiKeyConfig {
        bool check_expiry{true};        ///< Reject keys whose expiry has passed
        size_t max_key_id_length{128};  ///< Maximum allowed key_id length
        size_t max_secret_length{512};  ///< Maximum allowed secret length
        /**
         * @brief Defaults.
         * @return Return value.
         * @details Implements defaults without additional internal calls.
         */
        static ApiKeyConfig defaults() { return {}; }
    };

    AuthMiddleware();
    
    ~AuthMiddleware();
    
    /**
     * @brief Enable JWT.
     * @param[in] config Input parameter.
     */
    void enableJWT(const JWTConfig& config);
    
    /**
     * @brief Enable Kerberos.
     * @param[in] config Input parameter.
     * @return True when the provider initialized successfully.
     */
    bool enableKerberos(const auth::KerberosConfig& config);

    /**
     * @brief Enable MTLS.
     * @param[in] config Input parameter.
     */
    void enableMTLS(const auth::MTLSAuthenticator::Config& config);

    void enableApiKeyAuth(const ApiKeyConfig& config = ApiKeyConfig::defaults());

    /**
     * @brief Add Api Key Credential.
     * @param[in] credential Input parameter.
     */
    void addApiKeyCredential(const auth::ApiKeyCredential& credential);

    /**
     * @brief Remove Api Key Credential.
     * @param[in] key_id Identifier of the key.
     */
    void removeApiKeyCredential(const std::string& key_id);

    void enableUSBAdminAuth(
        const std::string& mount_path = "/mnt/themis-admin",
        const std::vector<std::string>& protected_scopes = {}
    );

    /**
     * @brief Add Token.
     * @param[in] config Input parameter.
     * @throws std::runtime_error if secure revision generation fails; an existing
     *         token is unchanged.
     */
    void addToken(const TokenConfig& config);
    /**
     * @brief Remove Token.
     * @param[in] token Input parameter.
     */
    void removeToken(std::string_view token);
    /**
     * @brief Clear Tokens.
     */
    void clearTokens();

    void setRoleScopeMapping(
        std::unordered_map<std::string, std::vector<std::string>> mapping);

    /**
     * @brief Authorize an access control context.
     * @param[in] token Input parameter.
     * @param[in] required_scope Server-selected scope; empty is authentication only.
     * @return Provider decision, additionally gated by USB for protected scopes.
     * @note mTLS denies nonempty scopes until trusted scope grants are available.
     *       USB validation failures are denied without exposing provider details.
     */
    AuthResult authorize(std::string_view token, std::string_view required_scope) const;

    /**
     * @brief Revalidate an opaque static bearer or API-key revision.
     * @param credential_revision_handle Revision issued by this middleware.
     * @param required_scope Scope to recheck; empty checks activity only.
     * @return True only for a live matching revision and scope. USB-protected
     *         nonempty scopes and unsupported providers fail closed.
     * @note This point-in-time check does not protect a subsequent commit.
     */
    [[nodiscard]] bool validateCredentialRevision(
        std::string_view credential_revision_handle,
        std::string_view required_scope) const;

    /** @brief Trusted credential identity and nonempty scope required at commit. */
    struct CredentialFenceRequirement {
        std::string credential_revision_handle;
        std::string principal;
        std::string tenant_id;
        std::string required_scope;
    };

    /**
     * @brief Move-only lease serializing credential changes through commit.
     * @note Destroy on the acquiring thread before destroying the middleware.
     *       Do not call this middleware while its lease is held.
     */
    class CredentialCommitFence {
    public:
        CredentialCommitFence(CredentialCommitFence&&) noexcept = default;
        CredentialCommitFence& operator=(CredentialCommitFence&&) noexcept = default;
        CredentialCommitFence(const CredentialCommitFence&) = delete;
        CredentialCommitFence& operator=(const CredentialCommitFence&) = delete;
    private:
        friend class AuthMiddleware;
        explicit CredentialCommitFence(std::unique_lock<std::mutex>&& lock)
            : lock_(std::move(lock)) {}
        std::unique_lock<std::mutex> lock_;
    };

    /**
     * @brief Revalidate all identities and retain their credential-state lease.
     * @param requirements Nonempty trusted principal, tenant, revision and scope tuples.
     * @return A lease, or nullopt for any invalid, stale, unsupported, expiring,
     *         mismatched or USB-protected credential.
     * @throws std::system_error on lock failure; allocation may also throw.
     * @note Waits without timeout. Acquire the policy fence before this lease;
     *       keep it through synchronous commit or abort. Only changes through
     *       this middleware instance are serialized; tenant and external policy
     *       state require separate fences. API keys with any expiry, JWT,
     *       Kerberos and mTLS are unsupported.
     */
    [[nodiscard]] std::optional<CredentialCommitFence> acquireCredentialCommitFence(
        const std::vector<CredentialFenceRequirement>& requirements) const;

    /**
     * @brief Validate Token.
     * @param[in] token Input parameter.
     * @return Return value.
     */
    AuthResult validateToken(std::string_view token) const;

    /**
     * @brief Verify a scheme-specific credential and retain policy metadata.
     * @param scheme Supported values are `bearer` and `api_key`.
     * @param credential Opaque provider credential; never stored or returned.
     * @return Verified identity, or an invalid result with a sanitized reason.
     * @note Provider exceptions and unsupported schemes fail closed.
     */
    [[nodiscard]] VerifiedIdentity authenticateCredential(
        std::string_view scheme, std::string_view credential) const;

    /**
     * @brief Extract Context.
     * @param[in] token Input parameter.
     * @return Return value.
     */
    std::optional<AuthContext> extractContext(std::string_view token) const;

    /**
     * @brief Extract Bearer Token.
     * @param[in] auth_header Input parameter.
     * @return Return value.
     */
    static std::optional<std::string> extractBearerToken(std::string_view auth_header);

    struct AuthorizationCredential {
        std::string scheme;
        std::string value;
    };

    /**
     * @brief Parse a supported HTTP authorization scheme without trying fallback schemes.
     * @note `bearer` and `negotiate` are accepted. Unsupported schemes, including
     *       Basic, fail closed at the ingress boundary.
     */
    static std::optional<AuthorizationCredential> extractAuthorizationCredential(
        std::string_view auth_header);

    /**
     * @brief Authorize a scheme-specific ingress credential.
     * @note Negotiate is handled only by the Kerberos provider. A successful
     *       Kerberos ticket whose scope decision is denied cannot fall through
     *       to bearer, API-key, JWT, or Basic authentication.
     */
    AuthResult authorizeCredential(
        std::string_view scheme, std::string_view credential,
        std::string_view required_scope) const;

#ifdef THEMIS_TEST_BUILD
    using KerberosIdentityProviderForTesting =
        std::function<VerifiedIdentity(std::string_view)>;

    /**
     * @brief Install a deterministic Kerberos identity provider in test builds.
     * @note This hook does not exist in production builds and does not change
     *       provider selection or scope/tenant enforcement.
     */
    void setKerberosIdentityProviderForTesting(
        KerberosIdentityProviderForTesting provider);
#endif

    struct Metrics {
        std::atomic<uint64_t> authz_success_total{0};
        std::atomic<uint64_t> authz_denied_total{0};
        std::atomic<uint64_t> authz_invalid_token_total{0};
        std::atomic<uint64_t> jwt_validation_success_total{0};
        std::atomic<uint64_t> jwt_validation_failed_total{0};
        std::atomic<uint64_t> auth_validator_unavailable_total{0};
    };

    const Metrics& getMetrics() const { return metrics_; }

    /**
     * @brief Is Enabled.
     * @return True when the operation succeeds.
     */
    bool isEnabled() const;
    
    /**
     * @brief Is USBAdmin Ready.
     * @return True when the operation succeeds.
     */
    bool isUSBAdminReady() const;

    /**
     * @brief Set JWKSFor Testing.
     * @param[in] jwks Input parameter.
     */
    void setJWKSForTesting(const nlohmann::json& jwks);

private:
    /** @brief Record a sanitized outage event and return a fail-closed decision. */
    [[nodiscard]] AuthResult validatorUnavailable() const;
    mutable std::mutex mutex_;
    struct StaticTokenRecord {
        TokenConfig config;
        std::string credential_revision_handle;
    };
    std::unordered_map<std::string, StaticTokenRecord> tokens_;
    mutable Metrics metrics_;
    
    // JWT validation
    std::unique_ptr<auth::JWTValidator> jwt_validator_;
    JWTConfig jwt_config_;
    bool jwt_enabled_ = false;
    
    // Kerberos/GSSAPI authentication
    std::unique_ptr<auth::GSSAPIAuthenticator> kerberos_auth_;
    bool kerberos_enabled_ = false;
#ifdef THEMIS_TEST_BUILD
    KerberosIdentityProviderForTesting kerberos_identity_provider_for_testing_;
#endif
    
    // mTLS certificate authentication
    std::unique_ptr<auth::MTLSAuthenticator> mtls_auth_;
    bool mtls_enabled_ = false;

    // USB Admin Authentication
    std::unique_ptr<security::USBAdminAuthenticator> usb_admin_auth_;
    bool usb_admin_enabled_ = false;
    std::vector<std::string> usb_protected_scopes_;

    // API key authentication
    std::unique_ptr<auth::ApiKeyAuthenticator> api_key_auth_;
    bool api_key_enabled_ = false;

    // Role-to-scope mapping: role name → list of scopes that role grants.
    // Used as fallback in JWT and Kerberos authorization when direct scope
    // claims don't contain the required_scope.
    std::unordered_map<std::string, std::vector<std::string>> role_scope_map_;
    bool role_scope_map_loaded_ = false;  // true once a load attempt has been made

    /**
     * @brief Is Admin Scope.
     * @param[in] scope Input parameter.
     * @return True when the operation succeeds.
     */
    bool isAdminScope(std::string_view scope) const;

    /**
     * @brief Role Grants Scope.
     * @param[in] roles Input parameter.
     * @param[in] required_scope Input parameter.
     * @return True when the operation succeeds.
     */
    bool roleGrantsScope(const std::vector<std::string>& roles,
                         std::string_view required_scope) const;

    /**
     * @brief Authorize Via JWT.
     * @param[in] token Input parameter.
     * @param[in] required_scope Input parameter.
     * @return Return value.
     */
    AuthResult authorizeViaJWT(std::string_view token, std::string_view required_scope) const;
    
    /**
     * @brief Authorize Via Kerberos.
     * @param[in] token Input parameter.
     * @param[in] required_scope Input parameter.
     * @return Return value.
     */
    AuthResult authorizeViaKerberos(std::string_view token, std::string_view required_scope) const;

    AuthResult authorizeInternal(
        std::string_view token, std::string_view required_scope,
        bool allow_kerberos_fallback) const;

    /**
     * @brief Authorize Via MTLS.
     * @param[in] cert_pem Input parameter.
     * @param[in] required_scope Input parameter.
     * @return Return value.
     */
    AuthResult authorizeViaMTLS(std::string_view cert_pem, std::string_view required_scope) const;

    /**
     * @brief Authorize Via Api Key.
     * @param[in] combined_token Input parameter.
     * @param[in] required_scope Input parameter.
     * @return Return value.
     */
    AuthResult authorizeViaApiKey(std::string_view combined_token, std::string_view required_scope) const;

    /**
     * @brief Load Role Scope Mapping.
     */
    void loadRoleScopeMapping();
};

} // namespace themis
