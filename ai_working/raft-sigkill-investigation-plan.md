# Raft SIGKILL investigation

- Preserve the shared worktree and existing Raft changes; use an isolated,
  persistent Linux-home build and retain its logs.
- Reproduce the named test without increasing timeouts or weakening assertions.
  Capture term, role, durable vote, read-only state, heartbeat activity and
  marker status on failure, distinguishing election from marker/IPC races.
- Change code only for an evidenced cause; build and run focused regressions.
  Report exact commands, results, limitations and any unresolved failure.
