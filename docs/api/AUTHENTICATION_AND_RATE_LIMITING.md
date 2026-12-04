---
Author: "ThemisDB Contributors"
Created: "2026-02-10"
Last Updated: "2026-12-04"
Status: "review"
AI_Used: true
AI_Models: "unknown"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Contributors"
Source_Level: "level4"
SOT_Domain: "api-contract"
Canonical_References:
  - "../../src/server/API.md"
  - "../../src/server/ARCHITECTURE.md"
  - "../../src/server/ROADMAP.md"
  - "../../include/server/http_server.h"
  - "../../include/server/rate_limiting_middleware.h"
  - "../../include/server/rate_limiter.h"
  - "../../include/server/rate_limiter_v2.h"
  - "../../src/server/http_server.cpp"
  - "../../src/server/rate_limiting_middleware.cpp"
  - "../../src/server/rate_limiter_v2.cpp"
  - "../../src/main_server.cpp"
  - "../../config/config.yaml"
  - "../../tests/test_rate_limiting_middleware.cpp"
  - "../../tests/CMakeLists.txt"
Related_Milestone: "DOC-MONTHLY-2026-12"
---

Exact model backend not verifiable from final document text alone.

# Authentication and Rate-Limiting Guide

## Overview

This guide describes how to configure and use authentication and rate-limiting in ThemisDB's REST/HTTP API. These features are essential for securing your database and preventing abuse.

## Authentication

### JWT-Based Authentication

ThemisDB uses JSON Web Tokens (JWT) for authentication. JWTs are cryptographically signed tokens that contain claims about the user and their permissions.

### Enabling Authentication

To enable authentication, set the following in your server configuration:

```cpp
HttpServer::Config config;
config.auth_enabled = true;
```

Or via configuration file:

```yaml
server:
  auth_enabled: true
```

### JWT Token Structure

A typical JWT token contains:

```json
{
  "header": {
    "alg": "HS256",
    "typ": "JWT"
  },
  "payload": {
    "sub": "user:123",
    "scopes": ["data:read", "data:write"],
    "groups": ["developers", "admins"],
    "iss": "themisdb",
    "aud": "themisdb-api",
    "exp": 1612345678,
    "iat": 1612342078
  },
  "signature": "..."
}
```

### Scopes and Permissions

#### Core Scopes

| Scope | Description | Use Cases |
|-------|-------------|-----------|
| `data:read` | Read data from entities, collections | GET /entities, /query |
| `data:write` | Create, update, delete data | PUT/POST/DELETE /entities |
| `content:read` | Read content and documents | GET /content, /contentfs |
| `content:write` | Upload and modify content | POST /content, /contentfs |
| `index:read` | View index information | GET /index/stats |
| `index:write` | Create and manage indexes | POST /index/create, /index/rebuild |

#### Advanced Scopes

| Scope | Description | Use Cases |
|-------|-------------|-----------|
| `vector:read` | Query vector embeddings | POST /vector/search |
| `vector:write` | Insert and update vectors | POST /vector/batch_insert |
| `graph:read` | Query graph relationships | POST /graph/traverse |
| `graph:write` | Create and delete edges | POST /graph/edge, DELETE /graph/edge |
| `timeseries:read` | Query time-series data | POST /timeseries/query |
| `timeseries:write` | Insert time-series data | POST /timeseries/insert |
| `cdc:read` | Subscribe to change streams | GET /changefeed/stream |
| `cache:read` | Query semantic cache | POST /cache/query |
| `llm:read` | Read prompt templates | GET /prompt |
| `llm:write` | Manage prompts | POST /prompt |

#### Administrative Scopes

| Scope | Description | Use Cases |
|-------|-------------|-----------|
| `admin` | Full administrative access | POST /admin/backup, /admin/restore |
| `config:read` | View server configuration | GET /config |
| `config:write` | Modify server configuration | POST /config |
| `audit:read` | Access audit logs | POST /api/audit/query |
| `pki:sign` | Sign documents | POST /api/pki/sign |
| `pki:verify` | Verify signatures | POST /api/pki/verify |
| `pii:read` | Access PII mappings | GET /pii |
| `pii:write` | Manage PII | POST /pii |

### Making Authenticated Requests

Include the JWT token in the `Authorization` header:

```http
GET /entities/user:123
Authorization: Bearer eyJhbGciOiJIUzI1NiIsInR5cCI6IkpXVCJ9...
```

Example with curl:

```bash
curl -H "Authorization: Bearer $TOKEN" \
     http://localhost:8080/entities/user:123
```

Example with Python:

```python
import requests

headers = {
    'Authorization': f'Bearer {token}',
    'Content-Type': 'application/json'
}

response = requests.get(
    'http://localhost:8080/entities/user:123',
    headers=headers
)
```

### Generating JWT Tokens

#### Using a JWT Library

**Python example:**

```python
import jwt
import datetime

def generate_token(user_id, scopes, secret_key):
    payload = {
        'sub': user_id,
        'scopes': scopes,
        'groups': [],
        'iss': 'themisdb',
        'aud': 'themisdb-api',
        'exp': datetime.datetime.utcnow() + datetime.timedelta(hours=1),
        'iat': datetime.datetime.utcnow()
    }
    
    token = jwt.encode(payload, secret_key, algorithm='HS256')
    return token

# Generate a token with data read/write access
token = generate_token(
    user_id='user:123',
    scopes=['data:read', 'data:write'],
    secret_key='your-secret-key'
)
```

**Node.js example:**

```javascript
const jwt = require('jsonwebtoken');

function generateToken(userId, scopes, secretKey) {
    const payload = {
        sub: userId,
        scopes: scopes,
        groups: [],
        iss: 'themisdb',
        aud: 'themisdb-api',
        exp: Math.floor(Date.now() / 1000) + (60 * 60), // 1 hour
        iat: Math.floor(Date.now() / 1000)
    };
    
    return jwt.sign(payload, secretKey, { algorithm: 'HS256' });
}

const token = generateToken(
    'user:123',
    ['data:read', 'data:write'],
    'your-secret-key'
);
```

### Authentication Errors

#### 401 Unauthorized

Returned when no valid JWT token is provided:

```json
{
  "error": "Unauthorized: Missing or invalid token",
  "code": "UNAUTHORIZED",
  "status": 401
}
```

#### 403 Forbidden

Returned when the token is valid but lacks required scopes:

```json
{
  "error": "Forbidden: Insufficient permissions. Required scope: data:write",
  "code": "FORBIDDEN",
  "status": 403
}
```

### Best Practices

1. **Use Short-Lived Tokens**: Set token expiration to 1 hour or less
2. **Implement Token Refresh**: Use refresh tokens to obtain new access tokens
3. **Rotate Secrets**: Regularly rotate JWT signing keys
4. **Use HTTPS**: Always use TLS/SSL in production to protect tokens
5. **Minimum Scopes**: Only grant the minimum required scopes
6. **Audit Token Usage**: Log authentication events for security monitoring

## Rate Limiting

### Overview

The HTTP server's active `RateLimitingMiddleware` uses per-key token buckets.
This describes source behavior, not deployed configuration or measured
throughput. See the [server API contract](../../src/server/API.md#http-request-rate-limit-contract)
for the source-level contract and the
[server roadmap](../../src/server/ROADMAP.md#in-progress) for open work.

### Current settings

The HTTP server constructs the middleware during initialization; the shown
`HttpServer::Config` does not provide `rate_limiting_enabled`,
`global_rate_limit_per_minute`, or `global_rate_limit_burst` fields. The
general limiter reads `THEMIS_RATE_LIMIT_PER_MINUTE` and
`THEMIS_RATE_LIMIT_WHITELIST` (comma-separated exact key strings). No CIDR
matching or per-user custom-limit YAML control is exposed by this path.
`THEMIS_AUDIT_RATE_LIMIT` controls a separate audit-route limiter;
`HttpServer::Config::audit_rate_limit_per_minute` is its configuration field.
Although the sample `config/config.yaml` contains `rate_limiting.*` settings,
`main_server.cpp` does not load that block into `HttpServer`.

The active default bucket capacity is 100 and its configured refill rate is
100/60 tokens per second. The middleware converts fractional rates to integer
tokens per second with truncation and a minimum of one, so the effective
default is 1 token/second (about 60/minute), not 100/minute. The `/v2/documents`
and `/api/bulk` overrides use capacity 50 and likewise become 1 token/second;
`/index` uses capacity 10,000 and 166 tokens/second (about 9,960/minute).
These are configured bucket parameters, not measured throughput or deployment
evidence. The middleware check is serialized by a server-level mutex; no
performance benchmark was run.

The bucket key is the extracted JWT user ID when available, otherwise the
extracted client IP. This is one selected key, not combined per-user and
per-IP enforcement. The whitelist matches the final key by exact string, so
an IP entry does not exempt a request whose selected key is a user ID. Client
IP selection inherits the trusted-proxy caveat in
[server API documentation](../../src/server/API.md).

### Admission scope and response

For generic HTTP requests the rate check runs after the complete request body
has been read and body-size/path checks and version redirect have completed,
but before authentication, route-scope checks and handler JSON parsing. It
does not protect ingress bandwidth or body-read cost. Generic HTTP/1 requests
and generic HTTP/2/3 requests use the common route hook. WebSocket upgrades
are handled before that hook; HTTP/2 CDC subscription dispatch has a direct
path around it. Native MCP dispatch is direct, whereas HTTP `POST /mcp` uses
the regular HTTP route path. These are source coverage boundaries, not claims
about deployed exposure.

An active middleware rejection returns 429 with `Retry-After`,
`X-RateLimit-Limit`, `X-RateLimit-Remaining`, and a JSON retry-seconds field.
Successful responses do not include the middleware's generated quota headers.
The retry value is estimated from configured refill rate; it is not an exact
token-refill schedule.

Audit endpoints use a separate fixed-window limiter with its own limit,
bucket-key logic, and `Retry-After: 60`. Exceptions in that check fail open.
Do not treat its behavior as the general middleware contract.

### Handling Rate Limits

Clients should treat 429 as a retryable admission response and respect its
`Retry-After` value. The value is an estimate rather than a guarantee of
precise token availability.

### Best Practices

1. Respect 429 responses and use bounded backoff.
2. Do not rely on success-response quota headers.
3. Treat IP-based limits and whitelist behavior as dependent on trusted client-IP provenance; see the linked server API contract.
4. Do not infer cross-node shared state from the per-process middleware; the separate cluster-wide state task remains open in the server roadmap.

## Advanced Configuration

### Per-Endpoint Configuration

Create a custom configuration for specific endpoints:

```cpp
#include "server/api_auth_config.h"

// Create secure defaults
auto auth_config = ApiAuthConfig::createSecureDefaults();

// Override specific endpoint
EndpointAuthConfig custom_endpoint;
custom_endpoint.endpoint_pattern = "/api/custom/*";
custom_endpoint.required_scope = "custom:access";
custom_endpoint.action = "custom";
custom_endpoint.auth_required = true;

auth_config.endpoint_configs.push_back(custom_endpoint);
```

`ApiAuthConfig` endpoint authorization settings do not configure the active
`HttpServer` rate limiter.

### Development vs Production

Use different configurations for development and production:

```cpp
#ifdef PRODUCTION
    auto auth_config = ApiAuthConfig::createSecureDefaults();
    auth_config.auth_enabled = true;
#else
    auto auth_config = ApiAuthConfig::createDevDefaults();
    auth_config.auth_enabled = false;  // Disabled for dev
#endif
```

### Policy Engine Integration

ThemisDB can integrate with Apache Ranger or other policy engines for fine-grained authorization:

```cpp
// Policy engine checks are performed in requireAccess()
if (auto resp = requireAccess(req, "data:read", "read", "/entities/user:123")) {
    // User lacks permission based on policy engine
    return *resp;
}
```

### Metrics and Monitoring

This source trace does not establish the example `themisdb_rate_limit_*`
metrics as an HTTP-server exporter contract. Do not rely on those metric names
or per-endpoint labels without verifying the deployed metrics implementation.

## Troubleshooting

### Common Issues

#### "Unauthorized: Missing or invalid token"

**Cause**: No `Authorization` header or malformed token

**Solution**: Ensure the Authorization header is present and correctly formatted:
```http
Authorization: Bearer <token>
```

#### "Forbidden: Insufficient permissions"

**Cause**: Token lacks required scope

**Solution**: Check the required scope for the endpoint and ensure your token includes it.

#### "Rate limit exceeded"

**Cause**: Too many requests in time window

**Solution**: Implement exponential backoff and respect `Retry-After` header.

### Debug Mode

Enable debug logging for authentication:

```cpp
// In server configuration
themis::utils::Logger::setLevel(themis::utils::LogLevel::DEBUG);
```

Debug logs will show:
- Token validation results
- Scope checks
- Policy engine decisions

### Testing Authentication

Test authentication with curl:

```bash
# Generate a test token (requires JWT library)
TOKEN=$(python3 -c "import jwt; print(jwt.encode({'sub':'test','scopes':['data:read'],'exp':9999999999}, 'secret', algorithm='HS256'))")

# Test authenticated request
curl -H "Authorization: Bearer $TOKEN" \
     http://localhost:8080/entities/test:123

# Test without authentication (should fail)
curl http://localhost:8080/entities/test:123
```

## Security Considerations

### JWT Secret Management

1. **Never Hardcode**: Don't hardcode JWT secrets in source code
2. **Environment Variables**: Store secrets in environment variables
3. **Secret Rotation**: Implement secret rotation procedures
4. **Key Length**: Use at least 256-bit secrets

### HTTPS/TLS

1. **Always Use HTTPS**: Never transmit JWT tokens over HTTP
2. **Certificate Management**: Use valid TLS certificates
3. **HSTS**: Enable HTTP Strict Transport Security
4. **TLS 1.3**: Use TLS 1.3 or TLS 1.2 minimum

### Token Security

1. **Short Expiration**: Limit token lifetime to 1 hour or less
2. **Refresh Tokens**: Implement refresh token mechanism
3. **Token Revocation**: Implement token revocation/blacklisting
4. **Secure Storage**: Store tokens securely (httpOnly cookies, secure storage)

### Cluster state and client-address boundary

The current host middleware uses local in-process buckets; this does not
establish shared state across server nodes. Client-IP-based keys inherit the
trusted-proxy provenance caveat described in the server API contract. Cluster
state and the middleware consolidation/coverage work remain separate roadmap
items; no deployment exposure is inferred here.

## Migration Guide

### Enabling Authentication in Existing Deployments

1. **Phase 1**: Enable authentication but use lenient defaults
   ```cpp
   auto config = ApiAuthConfig::createSecureDefaults();
   config.auth_enabled = true;
   // Initially set high rate limits for all endpoints
   for (auto &endpoint : config.endpoint_configs) {
       endpoint.rate_limit_per_minute *= 10;  // 10x normal limits
   }
   ```

2. **Phase 2**: Issue tokens to all clients and monitor usage

3. **Phase 3**: Enable enforcement gradually per endpoint
   ```cpp
   config.auth_enabled = true;
   // Disable auth for specific endpoints during migration
   for (auto &endpoint : config.endpoint_configs) {
       if (endpoint.endpoint_pattern == "/entities/*") {
           endpoint.auth_required = false;  // Still allow unauthenticated
       } else {
           endpoint.auth_required = true;
       }
   }
   ```

4. **Phase 4**: Full enforcement
   ```cpp
   // Use secure defaults - all endpoints require authentication
   auto config = ApiAuthConfig::createSecureDefaults();
   ```

### Adding Rate Limiting

Use the current startup environment settings documented above and validate
their effect in the target deployment. The sample YAML block and legacy
`HttpServer::Config` examples in older material do not configure this active
HTTP limiter. Test registration and execution for
`tests/test_rate_limiting_middleware.cpp` remain open; see
[`SVR-RATE-LIMIT-01`](../../src/server/ROADMAP.md#in-progress).

## References

- [JWT Specification (RFC 7519)](https://tools.ietf.org/html/rfc7519)
- [OAuth 2.0 Scopes](https://tools.ietf.org/html/rfc6749#section-3.3)
- [Rate Limiting Best Practices](https://cloud.google.com/architecture/rate-limiting-strategies-techniques)
- [REST API Security](https://restfulapi.net/security-essentials/)
