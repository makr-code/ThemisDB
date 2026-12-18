Selected roadmap item: P0 “Make transaction SAGA compensation outcome-aware and exception-safe”.

Plan:
1. Make compensation retryable after partial failure and exception-safe in callbacks/destructors.
2. Prevent compensation after an indeterminate commit and make operation compensations fail on unsuccessful storage/index effects.
3. Add focused Saga and transaction-finalization assertions.
4. Update the transaction module roadmap/architecture/README with the in-memory, rollback-only contract.
5. Build and run the focused Saga and transaction finalization tests.
