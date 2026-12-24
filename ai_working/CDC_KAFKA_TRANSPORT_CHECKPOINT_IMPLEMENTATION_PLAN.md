# CDC Kafka transport/checkpoint implementation plan

Scope: ROADMAP P1 `Wire Kafka transport and define delivery/restart checkpoint`.

1. Replace the production header callback/no-op split with one owned producer
   lifecycle and an explicit unavailable state when librdkafka is absent.
2. Add a durable RocksDB-backed consumer checkpoint. Advance it only after a
   successful delivery callback and synchronous durable checkpoint write.
3. Bound the automatic in-flight window, queue, and retry attempts; fail closed
   on broker absence, checkpoint corruption, and retention-expired progress.
4. Wire `HttpServer` configuration, construction, start, readiness, and stop to
   the Kafka producer. Enabling Kafka in a build without the library must be an
   explicit configuration/build failure.
5. Add focused tests using an injected test backend under `tests/` for callback,
   retry, checkpoint, restart, and lifecycle behavior.
6. Build only the CDC Kafka/server targets selected for the changed scope in
   `F:\CopilotSessionBuilds\ThemisDB`; record evidence and any broker blocker in
   `src/cdc/ROADMAP.md`.
