# CrossShard focused-suite baseline fixes

Scope: DIS-05/DIS-06 canonical 2PC facade, separate from GlobalTransactionManager.

- Replace invalid unauthenticated endpoints in registration tests with explicit
  in-process test endpoints; retain a negative test for network mTLS.
- Publish only canonical phase-two acknowledgements to facade participant
  status, including partial failure; never infer an acknowledgement.
- Block canonical readiness on incomplete adapter phase-two delivery or
  completion, matching the existing direct-coordinator contract. Recovery
  remains an externally serialized startup operation.
- Correct the canonical WAL path assertion and documentation.
- Build and run the complete registered focused suite and reporting regressions
  in the isolated Linux build; investigate and baseline-compare any remaining
  failures. No production transport authentication changes.

## Validation notes

- The normal isolated CMake target build was stopped after reconfiguration
  scheduled 1,058 steps. The changed translation units were compiled with the
  previously recorded target flags and linked against the existing isolated
  libraries; this is not a clean, complete dependency rebuild. Some shared
  libraries were rebuilt before stopping, so both comparison binaries used
  those same current shared libraries.
- The complete registered CTest first timed out at its configured 30 seconds;
  a nonparallel retry passed in 29.19 seconds. Direct execution passed all
  40 cases in 34.50 seconds. The old 36-case baseline took 28.92 seconds and
  reproduced its seven failures; the timing budget remains fragile.
- With the current test object and previous production objects, all six
  ACK/readiness cases failed; all pass with the patched objects. Reporting,
  partial-ACK, recovery and mTLS focused execution passed 10/10.
- The exact emitted compile/link commands are in the tool output for the
  `focused-repair` object build; the prior target commands used as input are
  under the agent tool-output temporary directory. No online recovery,
  mixed-version or remote-gRPC timestamp agreement is established.

## CTest runtime follow-up

Measure individual cases and fixture setup, coordinator creation and teardown
before choosing a narrowly scoped registration change. Preserve all cases and
assertions and leave RPC/election deadlines unchanged. Verify the generated
CTest properties and run every resulting registered suite at least three times.

An instrumented test binary, compiled from a temporary in-memory copy of the
test source and linked to the same coordinator objects, measured all 40 cases
three times. Fixture setup was at most 2.30 ms and teardown at most 0.76 ms;
the WAL history-gap case took 5.57, 1.20 and 1.62 s. A prior uninstrumented
partial-abort case took 13.19 s, with the delay between transaction begin and
the abort result; the same case took 0.12, 0.25 and 0.12 s in profiling. The
underlying latency cause is not established.

Splitting the existing registration would make its documented exact-name
selector run only part of the suite. Instead, the suite-only CTest budget is
180 s; RPC/election deadlines and assertions are unchanged. The intermediate
90-s registration passed in 70.42, 44.08 and 74.34 s, leaving little margin.
The final generated registration reports `TIMEOUT=180`; strict-evidence CTest
repetitions passed 40/40 three times in 11.19, 9.46 and 11.09 s. This validates
the timeout property and the tested environment, not a universal runtime bound.
