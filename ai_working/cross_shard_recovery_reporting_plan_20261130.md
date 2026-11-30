# CrossShard recovery reporting — focused plan

- Verify the facade-only ACTIVE gap and canonical completed-record handling.
- Build an isolated Linux test environment before changing production code.
- Report non-final facade 2PC records without inventing decisions; deduplicate
  canonical records and document the non-atomic snapshot boundary.
- Exercise the real CrossShard focused tests with persistent WAL configuration,
  including no canonical entry and canonical overlap, and report exact results.
- Do not change recovery/lifecycle execution or parallel-owned files.
