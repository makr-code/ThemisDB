# WAL-U1 local mTLS retry integration plan

## Affected files

- `tests/wal/test_wal_http_transport.cpp`
- `tests/wal/CMakeLists.txt`
- `include/sharding/wal_shipper.h`
- `src/sharding/wal_shipper.cpp`
- WAL architecture and roadmap status text

## Acceptance criteria

- Generate a self-signed test identity in C++ with OpenSSL and hold it only
  under the test temporary directory.
- Run a Windows-compatible Boost.Asio TLS server that requires a client
  certificate and routes WAL POST requests through the production
  `WALApiHandler`, `WALApplier`, and RocksDB apply callback.
- Fail the second entry once, observe a 500 after the first entry and its
  marker/cursor are durable, then let the real `WALShipper` loop retry the
  identical batch and receive the exact 200 ACK.
- Verify exactly two requests, complete receiver state, no duplicate user
  mutation, one confirmed sender batch, and matching durable/in-memory sender
  ACK cursors.
- Describe the result as local single-process mTLS coverage only; do not claim
  multi-process, topology, crash-recovery, or entity/index equivalence.

## Verification scope

1. Configure/build only
   `F:\CopilotSessionBuilds\ThemisDB\wal-u1-worktree\build`.
2. Build `module_wal_test_wal_http_transport_focused`.
3. Run the exact new GoogleTest case directly.
4. Run the focused WAL CTest registration, then the appropriate WAL module
   CTest set.
