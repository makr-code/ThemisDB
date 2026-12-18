# Storage backup option fail-closed plan

Item: `P0: Honor backup protection and remote-delivery options`.

- Scope: reject unsupported full-backup encryption/compression before mutation;
  propagate compression, upload, and retention failures; make codec fallback
  fail closed.
- Tests: real-RocksDB focused tests for unsupported encryption/codec and remote
  upload failure.
- Docs: synchronize `src/storage/{ROADMAP,ARCHITECTURE,README,API}.md` plus the
  public API Doxygen contract.
- Acceptance: a requested protection or transport operation cannot return
  success unless it was actually completed.
