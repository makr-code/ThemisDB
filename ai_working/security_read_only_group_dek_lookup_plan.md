# Read-only Group DEK Lookup Plan

- Item: `src/security/ROADMAP.md` P0 “Provide a read-only group-DEK lookup for decryption”.
- Production change: add a public existing-key lookup that returns `nullopt` only for confirmed absence, throws for storage/record/cryptographic failures, and never writes; use it in server read/decrypt paths.
- Test scope: existing key, confirmed absence, closed-backend read failure, malformed encrypted record, write-free behavior, and reopen readability in the focused PKI provider target.
- Documentation scope: synchronize module ROADMAP, ARCHITECTURE, README, API, and OPERATIONS.
- Acceptance: focused target builds and its CTest passes without changing generated root aggregates or unrelated worktree edits.
