# Group-Protected Server Read Authorization Plan

- Item: close the entity and query result decryption authorization gap before
  group DEK lookup.
- Production change:
  - require a verified principal group claim to exactly match both the
    persisted `<field>_group` and schema `allowed_groups`;
  - preflight every protected field in the response before any group key read;
  - fail with 403 for membership/schema denial and 404 for missing or malformed
    persisted group context or confirmed missing key state;
  - preserve successful authorized decryption and never fall back to the user
    DEK for group mode.
- Test scope: one entity and one query test family covering allowed, missing
  group, wrong group, and schema-disallowed group cases, plus no unauthorized
  group-key access.
- Documentation scope: synchronize only `src/server/{ROADMAP,ARCHITECTURE,API,
  README}.md` and `src/security/{ROADMAP,ARCHITECTURE,API,README,OPERATIONS}.md`.
- Acceptance: focused target builds and CTest passes; generated root aggregate
  documentation remains untouched.
