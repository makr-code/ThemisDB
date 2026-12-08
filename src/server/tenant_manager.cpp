/**
 * @file tenant_manager.cpp
 * @brief Canonical Doxygen file header for ThemisDB-generated maturity metadata.
 * @version 0.0.47
 * @note Maturity: 🟢 PRODUCTION-READY
 * @note Score: 85/100
 * @note Status: Production Ready
 * @note This block is auto-generated and will be overwritten.
 */


#include "server/tenant_manager.h"
#include "utils/logger.h"
#include <algorithm>
#include <cctype>
#include <sstream>
#include <iomanip>

namespace themis {

/**
 * @brief Instance.
 * @return Return value.
 * @details Implements instance without additional internal calls.
 */
TenantManager& TenantManager::instance() {
    static TenantManager instance;
    return instance;
}

TenantManager::TenantManager() {
    // Create default configuration - SECURE BY DEFAULT
    config_.default_tenant_id = "default";
    config_.allow_default_tenant = false;  // Changed to false for production-ready security
    config_.tenant_header = "X-Tenant-ID";
    config_.tenant_path_prefix = "/tenants/";
    config_.global_max_tenants = 1000;
    config_.enforce_quotas = true;
    
    // ensureDefaultTenant() checks allow_default_tenant flag internally
    // and only creates the default tenant if the flag is true
    ensureDefaultTenant();
}

/**
 * @brief Configure.
 * @param[in] config Input parameter.
 * @details Calls: lock(), ensureDefaultTenant(), rebuildDomainIndex(), THEMIS_INFO().
 */
void TenantManager::configure(const Config& config) {
    std::unique_lock<std::shared_mutex> directory_lock(tenant_directory_mutex_);
    std::lock_guard<std::mutex> lock(mutex_);
    config_ = config;
    ensureDefaultTenant();
    rebuildDomainIndex();
    advanceAllTenantGenerations();
    THEMIS_INFO("TenantManager configured: tenant_header='{}', default_tenant='{}'",
                config_.tenant_header, config_.default_tenant_id);
}

/**
 * @brief Ensure Default Tenant.
 * @details Calls: find(), end(), std::chrono::system_clock::now().
 */
void TenantManager::ensureDefaultTenant() {
    if (config_.allow_default_tenant && tenants_.find(config_.default_tenant_id) == tenants_.end()) {
        TenantConfig defaultTenant;
        defaultTenant.tenant_id = config_.default_tenant_id;
        defaultTenant.display_name = "Default Tenant";
        defaultTenant.enabled = true;
        defaultTenant.created_at = std::chrono::system_clock::now();
        defaultTenant.updated_at = defaultTenant.created_at;
        tenants_[config_.default_tenant_id] = defaultTenant;
        usage_[config_.default_tenant_id] = std::make_unique<TenantUsage>();
        usage_[config_.default_tenant_id]->tenant_id = config_.default_tenant_id;
        advanceTenantGeneration(config_.default_tenant_id);
    }
}

void TenantManager::advanceTenantGeneration(std::string_view tenant_id) {
    ++tenant_generation_sequence_;
    const std::string id(tenant_id);
    if (tenants_.find(id) != tenants_.end()) {
        tenant_generations_[id] = tenant_generation_sequence_;
    } else {
        tenant_generations_.erase(id);
    }
}

void TenantManager::advanceAllTenantGenerations() {
    for (const auto& [tenant_id, config] : tenants_) {
        (void)config;
        advanceTenantGeneration(tenant_id);
    }
}

/**
 * @brief static
 * @param[in] host Input parameter.
 * @return Return value.
 * @details Calls: result(), rfind(), size(), std::all_of(), begin(), end(), std::isdigit(), erase().
 */
std::string TenantManager::normaliseDomain(std::string_view host) {
    // Strip optional port suffix (":NNN")
    // A valid port is at most 5 digits (1-65535), so only strip when the
    // suffix after the last ':' is 1-5 all-digit characters.
    std::string result(host);
    const auto colon = result.rfind(':');
    if (colon != std::string::npos) {
        const std::size_t suffix_len = result.size() - colon - 1;
        if (suffix_len >= 1 && suffix_len <= 5) {
            const bool is_port = std::all_of(result.begin() + static_cast<std::ptrdiff_t>(colon) + 1,
                                             result.end(),
                                             [](unsigned char c){ return std::isdigit(c) != 0; });
            if (is_port) {
                result.erase(colon);
            }
        }
    }
    // Lower-case for case-insensitive comparison
    std::transform(result.begin(), result.end(), result.begin(),
                   [](unsigned char c){ return static_cast<char>(std::tolower(c)); });
    return result;
}

/**
 * @brief Rebuild Domain Index.
 * @details Calls: clear(), normaliseDomain(), empty().
 */
void TenantManager::rebuildDomainIndex() {
    domain_to_tenant_.clear();
    for (const auto& [tid, cfg] : tenants_) {
        for (const auto& domain : cfg.custom_domains) {
            const std::string key = normaliseDomain(domain);
            if (!key.empty()) {
                domain_to_tenant_[key] = tid;
            }
        }
    }
}

/**
 * @brief Create Tenant.
 * @param[in] config Input parameter.
 * @return Return value.
 * @details Calls: lock(), empty(), THEMIS_WARN(), find(), end(), size(), count(), at().
 */
TenantManager::CreateResult TenantManager::createTenant(const TenantConfig& config) {
    std::unique_lock<std::shared_mutex> directory_lock(tenant_directory_mutex_);
    std::lock_guard<std::mutex> lock(mutex_);
    
    // Validate tenant ID
    if (config.tenant_id.empty()) {
        THEMIS_WARN("TenantManager: Cannot create tenant with empty ID");
        return CreateResult::InvalidConfig;
    }
    
    // Check if already exists
    if (tenants_.find(config.tenant_id) != tenants_.end()) {
        THEMIS_WARN("TenantManager: Tenant '{}' already exists", config.tenant_id);
        return CreateResult::AlreadyExists;
    }
    
    // Check global tenant limit
    if (tenants_.size() >= config_.global_max_tenants) {
        THEMIS_WARN("TenantManager: Global tenant limit ({}) reached", config_.global_max_tenants);
        return CreateResult::QuotaExceeded;
    }

    // Validate custom domain uniqueness
    if (!config.custom_domain.empty()) {
        if (domain_to_tenant_.count(config.custom_domain)) {
            THEMIS_WARN("TenantManager: Custom domain '{}' is already registered to tenant '{}'",
                        config.custom_domain, domain_to_tenant_.at(config.custom_domain));
            return CreateResult::InvalidConfig;
        }
    }
    
    // Create tenant
    TenantConfig newConfig = config;
    newConfig.created_at = std::chrono::system_clock::now();
    newConfig.updated_at = newConfig.created_at;
    
    tenants_[config.tenant_id] = newConfig;
    usage_[config.tenant_id] = std::make_unique<TenantUsage>();
    usage_[config.tenant_id]->tenant_id = config.tenant_id;

    // Index custom domains
    for (const auto& domain : newConfig.custom_domains) {
        const std::string key = normaliseDomain(domain);
        if (!key.empty()) {
            domain_to_tenant_[key] = config.tenant_id;
            THEMIS_INFO("TenantManager: Registered custom domain '{}' for tenant '{}'",
                        key, config.tenant_id);
        }
    }

    advanceTenantGeneration(config.tenant_id);
    
    THEMIS_INFO("TenantManager: Created tenant '{}' ({})", config.tenant_id, config.display_name);
    return CreateResult::Success;
}

/**
 * @brief Update Tenant.
 * @param[in] config Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), find(), end(), THEMIS_WARN(), empty(), erase(), THEMIS_INFO(), std::chrono::system_clock::now().
 */
bool TenantManager::updateTenant(const TenantConfig& config) {
    std::unique_lock<std::shared_mutex> directory_lock(tenant_directory_mutex_);
    std::lock_guard<std::mutex> lock(mutex_);
    
    auto it = tenants_.find(config.tenant_id);
    if (it == tenants_.end()) {
        THEMIS_WARN("TenantManager: Cannot update non-existent tenant '{}'", config.tenant_id);
        return false;
    }

    // Validate custom domain uniqueness (allow same tenant to keep its own domain)
    if (!config.custom_domain.empty()) {
        auto domainIt = domain_to_tenant_.find(config.custom_domain);
        if (domainIt != domain_to_tenant_.end() && domainIt->second != config.tenant_id) {
            THEMIS_WARN("TenantManager: Custom domain '{}' is already registered to tenant '{}'",
                        config.custom_domain, domainIt->second);
            return false;
        }
    }

    // Remove old domain mapping if the domain changed
    const std::string& old_domain = it->second.custom_domain;
    if (!old_domain.empty() && old_domain != config.custom_domain) {
        domain_to_tenant_.erase(old_domain);
        THEMIS_INFO("TenantManager: Unregistered custom domain '{}' for tenant '{}'",
                    old_domain, config.tenant_id);
    }
    
    // Preserve created_at, update updated_at
    TenantConfig updated = config;
    updated.created_at = it->second.created_at;
    updated.updated_at = std::chrono::system_clock::now();
    
    it->second = updated;
    // Rebuild the full domain index to reflect any changes to custom_domains
    rebuildDomainIndex();

    // Register new domain mapping
    if (!updated.custom_domain.empty()) {
        domain_to_tenant_[updated.custom_domain] = updated.tenant_id;
        THEMIS_INFO("TenantManager: Registered custom domain '{}' for tenant '{}'",
                    updated.custom_domain, updated.tenant_id);
    }

    advanceTenantGeneration(config.tenant_id);
    THEMIS_INFO("TenantManager: Updated tenant '{}'", config.tenant_id);
    return true;
}

/**
 * @brief Delete Tenant.
 * @param[in] tenant_id Identifier of the tenant.
 * @return True when the operation succeeds.
 * @details Calls: lock(), tid(), THEMIS_WARN(), find(), end(), erase(), normaliseDomain(), empty().
 */
bool TenantManager::deleteTenant(std::string_view tenant_id) {
    std::unique_lock<std::shared_mutex> directory_lock(tenant_directory_mutex_);
    std::lock_guard<std::mutex> lock(mutex_);
    
    std::string tid(tenant_id);
    
    // Don't allow deleting default tenant
    if (tid == config_.default_tenant_id) {
        THEMIS_WARN("TenantManager: Cannot delete default tenant");
        return false;
    }
    
    auto it = tenants_.find(tid);
    if (it == tenants_.end()) {
        return false;
    }

    // Remove any custom domain mappings that belong to this tenant
    for (const auto& domain : it->second.custom_domains) {
        domain_to_tenant_.erase(normaliseDomain(domain));
    }

    // Unregister custom domain mapping
    if (!it->second.custom_domain.empty()) {
        domain_to_tenant_.erase(it->second.custom_domain);
        THEMIS_INFO("TenantManager: Unregistered custom domain '{}' for tenant '{}'",
                    it->second.custom_domain, tenant_id);
    }
    
    tenants_.erase(it);
    usage_.erase(tid);
    advanceTenantGeneration(tid);
    
    THEMIS_INFO("TenantManager: Deleted tenant '{}'", tenant_id);
    return true;
}

/**
 * @brief Set Tenant Enabled.
 * @param[in] tenant_id Identifier of the tenant.
 * @param[in] enabled Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), find(), std::string(), end(), std::chrono::system_clock::now(), THEMIS_INFO().
 */
bool TenantManager::setTenantEnabled(std::string_view tenant_id, bool enabled) {
    std::unique_lock<std::shared_mutex> directory_lock(tenant_directory_mutex_);
    std::lock_guard<std::mutex> lock(mutex_);
    
    auto it = tenants_.find(std::string(tenant_id));
    if (it == tenants_.end()) {
        return false;
    }
    
    it->second.enabled = enabled;
    it->second.updated_at = std::chrono::system_clock::now();
    advanceTenantGeneration(tenant_id);
    
    THEMIS_INFO("TenantManager: Tenant '{}' {}", tenant_id, enabled ? "enabled" : "disabled");
    return true;
}

std::optional<TenantDirectorySnapshot> TenantManager::getTenantSnapshot(
    std::string_view tenant_id) const {
    std::shared_lock<std::shared_mutex> directory_lock(tenant_directory_mutex_);
    std::lock_guard<std::mutex> lock(mutex_);

    const std::string id(tenant_id);
    const auto tenant_it = tenants_.find(id);
    const auto generation_it = tenant_generations_.find(id);
    if (tenant_it == tenants_.end() || generation_it == tenant_generations_.end()) {
        return std::nullopt;
    }
    return TenantDirectorySnapshot{tenant_it->second, generation_it->second};
}

std::optional<TenantDirectoryCommitFence>
TenantManager::acquireTenantDirectoryCommitFence(
    const TenantDirectorySnapshot& snapshot) const {
    const std::string& tenant_id = snapshot.config.tenant_id;
    if (tenant_id.empty()) {
        return std::nullopt;
    }

    std::shared_lock<std::shared_mutex> directory_lock(tenant_directory_mutex_);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto tenant_it = tenants_.find(tenant_id);
        const auto generation_it = tenant_generations_.find(tenant_id);
        if (tenant_it == tenants_.end() || !tenant_it->second.enabled ||
            generation_it == tenant_generations_.end() ||
            generation_it->second != snapshot.generation) {
            return std::nullopt;
        }
    }

    return TenantDirectoryCommitFence(std::move(directory_lock));
}

std::optional<TenantConfig> TenantManager::getTenant(std::string_view tenant_id) const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    
    auto it = tenants_.find(std::string(tenant_id));
    if (it != tenants_.end()) {
        return it->second;
    }
    return std::nullopt;
}

std::vector<TenantConfig> TenantManager::listTenants() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    
    std::vector<TenantConfig> result = {};

    result.reserve(tenants_.size());
    for (const auto& [id, config] : tenants_) {
        result.push_back(config);
    }
    return result;
}

bool TenantManager::tenantExists(std::string_view tenant_id) const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    return tenants_.find(std::string(tenant_id)) != tenants_.end();
}

size_t TenantManager::getTenantCount() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    return tenants_.size();
}

std::optional<std::string> TenantManager::extractTenantId(
    const std::unordered_map<std::string, std::string>& headers,
    std::string_view path
) const {
    // 1. Explicit tenant header takes highest priority
    // Try explicit tenant header first (highest priority)
    auto it = headers.find(config_.tenant_header);
    if (it != headers.end() && !it->second.empty()) {
        return it->second;
    }

    // 2. Custom domain routing via Host (or configured host header)
    // Try configured custom domain host header first, fallback to standard Host
    std::string hostHeaderName = !config_.custom_domain_host_header.empty() 
        ? config_.custom_domain_host_header 
        : "Host";
    auto hostIt = headers.find("Host");
    if (hostIt == headers.end()) {
        // Case-insensitive fallback: check lowercase "host"
        hostIt = headers.find("host");
    }
    if (hostIt != headers.end() && !hostIt->second.empty()) {
        const std::string key = normaliseDomain(hostIt->second);
        auto domIt = domain_to_tenant_.find(key);
        if (domIt != domain_to_tenant_.end()) {
            return domIt->second;
        }
    }
    
    /**
     * @brief 3.
     * @param[in] path Input parameter.
     * @return Return value.
     * @details Path-based tenant routing
     */
    std::string pathStr(path);
    if (pathStr.find(config_.tenant_path_prefix) == 0) {
        size_t start = config_.tenant_path_prefix.length();
        size_t end = pathStr.find('/', start);
        if (end == std::string::npos) {
            end = pathStr.length();
        }
        if (end > start) {
            return pathStr.substr(start, end - start);
        }
    }
    
    // 4. Return default tenant if allowed
    if (config_.allow_default_tenant) {
        return config_.default_tenant_id;
    }
    
    return std::nullopt;
}

std::string TenantManager::stripTenantPath(std::string_view path) const {
    /**
     * @brief Path Str.
     * @param[in] path Input parameter.
     * @return Return value.
     */
    const std::string pathStr(path);
    if (pathStr.rfind(config_.tenant_path_prefix, 0) != 0) {
        return pathStr;  // Not a tenant-prefixed path
    }
    const size_t id_start = config_.tenant_path_prefix.size();
    const size_t slash_pos = pathStr.find('/', id_start);
    if (slash_pos != std::string::npos) {
        return pathStr.substr(slash_pos);
    }
    // Path has tenant ID but no trailing slash (e.g., "/tenants/acme-corp")
    return "/";
}

TenantManager::PathRewriteResult TenantManager::rewriteTenantPath(
    std::string_view path) const {
    /**
     * @brief Path Str.
     * @param[in] path Input parameter.
     * @return Return value.
     */
    const std::string pathStr(path);
    if (pathStr.rfind(config_.tenant_path_prefix, 0) != 0) {
        return {pathStr, "", false};  // Not a tenant-prefixed path
    }
    const size_t id_start = config_.tenant_path_prefix.size();
    const size_t slash_pos = pathStr.find('/', id_start);
    const size_t id_end = (slash_pos != std::string::npos)
                          ? slash_pos : pathStr.size();
    if (id_end <= id_start) {
        return {pathStr, "", false};  // No tenant ID segment found
    }
    const std::string tenant_id = pathStr.substr(id_start, id_end - id_start);
    const std::string effective_path = (slash_pos != std::string::npos)
                                       ? pathStr.substr(slash_pos) : "/";
    return {effective_path, tenant_id, true};
}

std::optional<std::string> TenantManager::resolveTenantByDomain(std::string_view host) const {
    /**
     * @brief Strip port suffix if present
     * @param[in] host Input parameter.
     * @return Return value.
     */
    std::string h(host);
    const auto colon = h.find(':');
    if (colon != std::string::npos) {
        h.resize(colon);
    }

    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = domain_to_tenant_.find(h);
    if (it != domain_to_tenant_.end()) {
        return it->second;
    }
    return std::nullopt;
}

std::optional<TenantContext> TenantManager::resolveContext(
    const std::unordered_map<std::string, std::string>& headers,
    std::string_view path,
    std::string_view user_id,
    const std::vector<std::string>& roles
) const {
    auto tenantId = extractTenantId(headers, path);
    if (!tenantId) {
        return std::nullopt;
    }
    
    auto config = getTenant(*tenantId);
    if (!config || !config->enabled) {
        return std::nullopt;
    }
    
    return TenantContext::fromConfig(*config, user_id, roles);
}

TenantManager::QuotaCheckResult TenantManager::checkQuota(
    std::string_view tenant_id,
    std::string_view resource_type,
    uint64_t requested_amount
) const {
    if (!config_.enforce_quotas) {
        return {true, ""};
    }
    
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    
    auto configIt = tenants_.find(std::string(tenant_id));
    if (configIt == tenants_.end()) {
        return {false, "Tenant not found"};
    }
    
    const auto& config = configIt->second;
    auto usageIt = usage_.find(std::string(tenant_id));
    if (usageIt == usage_.end()) {
        return {false, "Usage tracking not initialized"};
    }
    
    const auto& usage = *usageIt->second;
    
    if (resource_type == "storage") {
        if (config.max_storage_bytes > 0) {
            uint64_t current = usage.storage_bytes_used.load();
            if (current + requested_amount > config.max_storage_bytes) {
                return {false, "Storage quota exceeded"};
            }
        }
    } else if (resource_type == "documents") {
        if (config.max_documents > 0) {
            uint64_t current = usage.document_count.load();
            if (current + requested_amount > config.max_documents) {
                return {false, "Document quota exceeded"};
            }
        }
    } else if (resource_type == "collections") {
        if (config.max_collections > 0) {
            uint64_t current = usage.collection_count.load();
            if (current + requested_amount > config.max_collections) {
                return {false, "Collection quota exceeded"};
            }
        }
    } else if (resource_type == "connections") {
        uint32_t current = usage.active_connections.load();
        if (current >= config.max_connections) {
            return {false, "Connection limit exceeded"};
        }
    } else if (resource_type == "queries") {
        uint32_t current = usage.active_queries.load();
        if (current >= config.max_concurrent_queries) {
            return {false, "Concurrent query limit exceeded"};
        }
    }
    
    return {true, ""};
}

/**
 * @brief Get Usage.
 * @param[in] tenant_id Identifier of the tenant.
 * @return Pointer to the result.
 * @details Calls: lock(), find(), std::string(), end(), get().
 */
TenantUsage* TenantManager::getUsage(std::string_view tenant_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = usage_.find(std::string(tenant_id));
    return it != usage_.end() ? it->second.get() : nullptr;
}

const TenantUsage* TenantManager::getUsage(std::string_view tenant_id) const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = usage_.find(std::string(tenant_id));
    return it != usage_.end() ? it->second.get() : nullptr;
}

/**
 * @brief Increment Storage.
 * @param[in] tenant_id Identifier of the tenant.
 * @param[in] bytes Input parameter.
 * @details Calls: getUsage(), fetch_add(), fetch_sub().
 */
void TenantManager::incrementStorage(std::string_view tenant_id, int64_t bytes) {
    if (auto* u = getUsage(tenant_id)) {
        if (bytes >= 0) {
            u->storage_bytes_used.fetch_add(static_cast<uint64_t>(bytes));
        } else {
            u->storage_bytes_used.fetch_sub(static_cast<uint64_t>(-bytes));
        }
    }
}

/**
 * @brief Increment Documents.
 * @param[in] tenant_id Identifier of the tenant.
 * @param[in] count Input parameter.
 * @details Calls: getUsage(), fetch_add(), fetch_sub().
 */
void TenantManager::incrementDocuments(std::string_view tenant_id, int64_t count) {
    if (auto* u = getUsage(tenant_id)) {
        if (count >= 0) {
            u->document_count.fetch_add(static_cast<uint64_t>(count));
        } else {
            u->document_count.fetch_sub(static_cast<uint64_t>(-count));
        }
    }
}

/**
 * @brief Increment Collections.
 * @param[in] tenant_id Identifier of the tenant.
 * @param[in] count Input parameter.
 * @details Calls: getUsage(), fetch_add(), fetch_sub().
 */
void TenantManager::incrementCollections(std::string_view tenant_id, int64_t count) {
    if (auto* u = getUsage(tenant_id)) {
        if (count >= 0) {
            u->collection_count.fetch_add(static_cast<uint64_t>(count));
        } else {
            u->collection_count.fetch_sub(static_cast<uint64_t>(-count));
        }
    }
}

/**
 * @brief Record Request.
 * @param[in] tenant_id Identifier of the tenant.
 * @details Calls: getUsage(), fetch_add(), store(), std::chrono::system_clock::now(), time_since_epoch(), count().
 */
void TenantManager::recordRequest(std::string_view tenant_id) {
    if (auto* u = getUsage(tenant_id)) {
        u->total_requests.fetch_add(1);
        u->last_activity_epoch.store(
            std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::system_clock::now().time_since_epoch()
            ).count()
        );
    }
}

/**
 * @brief Record Query.
 * @param[in] tenant_id Identifier of the tenant.
 * @details Calls: getUsage(), fetch_add().
 */
void TenantManager::recordQuery(std::string_view tenant_id) {
    if (auto* u = getUsage(tenant_id)) {
        u->total_queries.fetch_add(1);
    }
}

/**
 * @brief Record Bytes Read.
 * @param[in] tenant_id Identifier of the tenant.
 * @param[in] bytes Input parameter.
 * @details Calls: getUsage(), fetch_add().
 */
void TenantManager::recordBytesRead(std::string_view tenant_id, uint64_t bytes) {
    if (auto* u = getUsage(tenant_id)) {
        u->total_bytes_read.fetch_add(bytes);
    }
}

/**
 * @brief Record Bytes Written.
 * @param[in] tenant_id Identifier of the tenant.
 * @param[in] bytes Input parameter.
 * @details Calls: getUsage(), fetch_add().
 */
void TenantManager::recordBytesWritten(std::string_view tenant_id, uint64_t bytes) {
    if (auto* u = getUsage(tenant_id)) {
        u->total_bytes_written.fetch_add(bytes);
    }
}

/**
 * @brief Record Rate Limited.
 * @param[in] tenant_id Identifier of the tenant.
 * @details Calls: getUsage(), fetch_add().
 */
void TenantManager::recordRateLimited(std::string_view tenant_id) {
    if (auto* u = getUsage(tenant_id)) {
        u->rate_limited_requests.fetch_add(1);
    }
}

/**
 * @brief Acquire Connection.
 * @param[in] tenant_id Identifier of the tenant.
 * @return True when the operation succeeds.
 * @details Calls: checkQuota(), getUsage(), fetch_add().
 */
bool TenantManager::acquireConnection(std::string_view tenant_id) {
    auto check = checkQuota(tenant_id, "connections", 1);
    if (!check.allowed) {
        return false;
    }
    
    if (auto* u = getUsage(tenant_id)) {
        u->active_connections.fetch_add(1);
        return true;
    }
    return false;
}

/**
 * @brief Release Connection.
 * @param[in] tenant_id Identifier of the tenant.
 * @details Calls: getUsage(), fetch_sub().
 */
void TenantManager::releaseConnection(std::string_view tenant_id) {
    if (auto* u = getUsage(tenant_id)) {
        u->active_connections.fetch_sub(1);
    }
}

/**
 * @brief Acquire Query Slot.
 * @param[in] tenant_id Identifier of the tenant.
 * @return True when the operation succeeds.
 * @details Calls: checkQuota(), getUsage(), fetch_add().
 */
bool TenantManager::acquireQuerySlot(std::string_view tenant_id) {
    auto check = checkQuota(tenant_id, "queries", 1);
    if (!check.allowed) {
        return false;
    }
    
    if (auto* u = getUsage(tenant_id)) {
        u->active_queries.fetch_add(1);
        return true;
    }
    return false;
}

/**
 * @brief Release Query Slot.
 * @param[in] tenant_id Identifier of the tenant.
 * @details Calls: getUsage(), fetch_sub().
 */
void TenantManager::releaseQuerySlot(std::string_view tenant_id) {
    if (auto* u = getUsage(tenant_id)) {
        u->active_queries.fetch_sub(1);
    }
}

std::string TenantManager::getTenantKeyId(std::string_view tenant_id) const {
    auto config = getTenant(tenant_id);
    if (config && !config->encryption_key_id.empty()) {
        return config->encryption_key_id;
    }
    return "tenant:" + std::string(tenant_id) + ":master";
}

/**
 * @brief Register Custom Domain.
 * @param[in] tenant_id Identifier of the tenant.
 * @param[in] domain Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), tid(), find(), end(), THEMIS_WARN(), normaliseDomain(), empty(), rawDomain().
 */
bool TenantManager::registerCustomDomain(std::string_view tenant_id, std::string_view domain) {
    std::unique_lock<std::shared_mutex> directory_lock(tenant_directory_mutex_);
    std::lock_guard<std::mutex> lock(mutex_);

    const std::string tid(tenant_id);
    if (tenants_.find(tid) == tenants_.end()) {
        THEMIS_WARN("TenantManager: Cannot register domain '{}' for non-existent tenant '{}'",
                    domain, tenant_id);
        return false;
    }

    const std::string key = normaliseDomain(domain);
    if (key.empty()) {
        return false;
    }

    // Reject if already mapped to a different tenant
    const auto it = domain_to_tenant_.find(key);
    if (it != domain_to_tenant_.end() && it->second != tid) {
        THEMIS_WARN("TenantManager: Domain '{}' is already registered to tenant '{}'",
                    domain, it->second);
        return false;
    }

    domain_to_tenant_[key] = tid;

    // Keep TenantConfig in sync
    auto& cfg = tenants_[tid];
    const std::string rawDomain(domain);
    if (std::find(cfg.custom_domains.begin(), cfg.custom_domains.end(), rawDomain)
            == cfg.custom_domains.end()) {
        cfg.custom_domains.push_back(rawDomain);
        cfg.updated_at = std::chrono::system_clock::now();
    }
    advanceTenantGeneration(tid);

    THEMIS_INFO("TenantManager: Registered custom domain '{}' for tenant '{}'", domain, tenant_id);
    return true;
}

/**
 * @brief Unregister Custom Domain.
 * @param[in] domain Input parameter.
 * @return True when the operation succeeds.
 * @details Calls: lock(), normaliseDomain(), find(), end(), erase(), rawDomain(), std::remove(), begin().
 */
bool TenantManager::unregisterCustomDomain(std::string_view domain) {
    std::unique_lock<std::shared_mutex> directory_lock(tenant_directory_mutex_);
    std::lock_guard<std::mutex> lock(mutex_);

    const std::string key = normaliseDomain(domain);
    const auto it = domain_to_tenant_.find(key);
    if (it == domain_to_tenant_.end()) {
        return false;
    }

    const std::string tid = it->second;
    domain_to_tenant_.erase(it);

    // Remove from TenantConfig.custom_domains as well
    auto tenantIt = tenants_.find(tid);
    if (tenantIt != tenants_.end()) {
        const std::string rawDomain(domain);
        auto& domains = tenantIt->second.custom_domains;
        domains.erase(std::remove(domains.begin(), domains.end(), rawDomain), domains.end());
        tenantIt->second.updated_at = std::chrono::system_clock::now();
        advanceTenantGeneration(tid);
    }

    THEMIS_INFO("TenantManager: Unregistered custom domain '{}' (was tenant '{}')", domain, tid);
    return true;
}

std::optional<std::string> TenantManager::lookupTenantByDomain(std::string_view host) const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);

    const std::string key = normaliseDomain(host);
    const auto it = domain_to_tenant_.find(key);
    if (it != domain_to_tenant_.end()) {
        return it->second;
    }
    return std::nullopt;
}

std::string TenantManager::getMetrics() const {
    /**
     * @brief Lock.
     * @param[in] mutex_ Input parameter.
     * @return Return value.
     */
    std::lock_guard<std::mutex> lock(mutex_);
    std::ostringstream oss = {};
    
    oss << "# HELP themis_tenant_count Total number of tenants\n";
    oss << "# TYPE themis_tenant_count gauge\n";
    oss << "themis_tenant_count " <<tenants_.size() << "\n\n";
    
    for (const auto& [id, usage] : usage_) {
        // Escape label value safely using a new string
        std::string tid = {};
        tid.reserve(id.size() + 4);  // Reserve some extra space for escapes
        for (char c : id) {
            if (c == '"' || c == '\\') {
                tid += '\\';
            }
            tid += c;
        }
        
        oss << "# HELP themis_tenant_storage_bytes Storage used by tenant\n";
        oss << "# TYPE themis_tenant_storage_bytes gauge\n";
        oss << "themis_tenant_storage_bytes{tenant=\"" << tid << "\"} " 
            << usage->storage_bytes_used.load() << "\n";
        
        oss << "# HELP themis_tenant_documents Document count for tenant\n";
        oss << "# TYPE themis_tenant_documents gauge\n";
        oss << "themis_tenant_documents{tenant=\"" << tid << "\"} " 
            << usage->document_count.load() << "\n";
        
        oss << "# HELP themis_tenant_connections Active connections for tenant\n";
        oss << "# TYPE themis_tenant_connections gauge\n";
        oss << "themis_tenant_connections{tenant=\"" << tid << "\"} " 
            << usage->active_connections.load() << "\n";
        
        oss << "# HELP themis_tenant_queries_active Active queries for tenant\n";
        oss << "# TYPE themis_tenant_queries_active gauge\n";
        oss << "themis_tenant_queries_active{tenant=\"" << tid << "\"} " 
            << usage->active_queries.load() << "\n";
        
        oss << "# HELP themis_tenant_requests_total Total requests for tenant\n";
        oss << "# TYPE themis_tenant_requests_total counter\n";
        oss << "themis_tenant_requests_total{tenant=\"" << tid << "\"} " 
            << usage->total_requests.load() << "\n";
        
        oss << "# HELP themis_tenant_rate_limited_total Rate limited requests for tenant\n";
        oss << "# TYPE themis_tenant_rate_limited_total counter\n";
        oss << "themis_tenant_rate_limited_total{tenant=\"" << tid << "\"} " 
            << usage->rate_limited_requests.load() << "\n\n";
    }
    
    return oss.str();
}

} // namespace themis
