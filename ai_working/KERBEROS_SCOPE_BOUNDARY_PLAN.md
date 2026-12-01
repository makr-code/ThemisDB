# Kerberos scope boundary

- After successful ticket validation and principal-to-role mapping, require
  an exact role or configured role-to-scope grant for every nonempty scope.
- Preserve the principal, empty tenant, and all mapped roles on success;
  count scope denials and successes once.
- Test the production post-authentication decision with empty and nonempty
  mappings, direct and mapped grants, wrong/empty roles and scopes, and
  identity propagation. Do not treat these tests as ticket-validation or
  tenant-isolation integration evidence.
- Build and run the focused tests in isolated output; document any missing
  real KDC/SSPI integration evidence.

## Trace and verification

`HttpServer::requireScope` and `requireAccess` extract a Bearer token and
call `authorize`; static tokens, dotted API keys, and enabled JWT take
precedence over Kerberos. Kerberos authenticates using GSSAPI/SSPI, then
maps the principal to roles (defaulting to `readonly` if none match).
`authorize` holds the mapping mutex. `validateToken` is a separate path and
does not validate Kerberos tickets.

On Windows, an isolated Ninja/MSVC Release build compiled the actual
`auth_middleware.cpp` object and `test_kerberos_scope_decision.cpp` against
the installed dependencies. `ctest --test-dir
_artifacts/kerberos-scope-boundary-20261201 --output-on-failure -V` passed
one CTest containing five GoogleTest cases. The temporary build and configure
harness were removed afterward. No isolated KDC, keytab, or real-ticket test
fixture was provisioned for this run; neither ticket validation, the
middleware dispatch/metrics, nor HTTP ingress was exercised by those tests.
