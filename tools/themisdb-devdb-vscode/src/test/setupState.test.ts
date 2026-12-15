import assert from "node:assert/strict";
import { test } from "node:test";
import type { CompatibilityCheck } from "../devdbClient";
import {
  beginSetupReview, evidenceFromCompatibility, invalidateSetupState,
  notInstalledState, parseSetupState, persistSetupState, readSetupState,
  sanitizeSetupState, SETUP_STATE_KEY, setupHealthyEvidenceMatches,
  transitionSetupState, withdrawMcpState
} from "../setupState";

const NOW = new Date("2026-12-15T08:00:00.000Z");
const ORIGIN = "http://127.0.0.1:28092";
const COMPATIBILITY: CompatibilityCheck = {
  status: "compatible",
  contract_version: 1,
  read_tools_version: 1,
  provider_name: "ThemisDB DevDB",
  database_schema_version: 1,
  embedding_generation: "not-used-for-read-only-snapshot-tools",
  server_version: { version: "2.4.0" },
  capabilities: {}
};

test("setup phases persist each prior phase and never imply a later phase", () => {
  const initial = notInstalledState(NOW);
  assert.equal(initial.phase, "NOT_INSTALLED");
  assert.equal(initial.previous_phase, null);
  assert.throws(() => transitionSetupState(initial, "INSTALLED"), /Invalid setup transition/);

  const reviewed = beginSetupReview(initial, { origin: ORIGIN, installation: null }, NOW);
  assert.equal(reviewed.phase, "REVIEWED");
  assert.equal(reviewed.previous_phase, "NOT_INSTALLED");
  assert.throws(() => transitionSetupState(reviewed, "HEALTHY"), /Invalid setup transition/);

  const installed = transitionSetupState(reviewed, "INSTALLED");
  assert.equal(installed.previous_phase, "REVIEWED");
  assert.throws(() => transitionSetupState(installed, "MCP_ENABLED"), /Invalid setup transition/);

  const healthy = transitionSetupState(installed, "HEALTHY", {
    ...installed.evidence,
    compatibility: evidenceFromCompatibility(COMPATIBILITY)
  });
  assert.equal(healthy.previous_phase, "INSTALLED");
  const enabled = transitionSetupState(healthy, "MCP_ENABLED");
  assert.equal(enabled.previous_phase, "HEALTHY");
  assert.equal(withdrawMcpState(enabled).phase, "HEALTHY");
  assert.equal(invalidateSetupState(enabled).phase, "NOT_INSTALLED");
  assert.equal(invalidateSetupState(enabled).previous_phase, "MCP_ENABLED");
});

test("healthy setup evidence matches only the exact origin and live compatibility manifest", () => {
  const healthy = transitionSetupState(
    transitionSetupState(
      beginSetupReview(notInstalledState(NOW), { origin: ORIGIN, installation: null }, NOW),
      "INSTALLED"
    ),
    "HEALTHY",
    {
      origin: ORIGIN,
      installation: null,
      compatibility: evidenceFromCompatibility(COMPATIBILITY)
    }
  );
  assert.equal(setupHealthyEvidenceMatches(healthy, ORIGIN, COMPATIBILITY), true);
  assert.equal(setupHealthyEvidenceMatches(healthy, "http://127.0.0.1:28093", COMPATIBILITY), false);
  assert.equal(setupHealthyEvidenceMatches(healthy, ORIGIN, {
    ...COMPATIBILITY,
    provider_name: "Other provider"
  }), false);
  assert.equal(setupHealthyEvidenceMatches(healthy, ORIGIN, {
    ...COMPATIBILITY,
    server_version: { version: "2.5.0" }
  }), false);
});

test("persisted setup state is sanitized and malformed state fails closed", async () => {
  const values = new Map<string, unknown>();
  const storage = {
    get<T>(key: string) { return values.get(key) as T | undefined; },
    async update(key: string, value: unknown) { values.set(key, value); }
  };
  const reviewed = beginSetupReview(notInstalledState(NOW), { origin: ORIGIN, installation: null }, NOW);
  await persistSetupState(storage, {
    ...reviewed,
    evidence: { ...reviewed.evidence, secret: "never-copy" } as typeof reviewed.evidence
  });
  assert.deepEqual(JSON.parse(JSON.stringify(readSetupState(storage))), JSON.parse(JSON.stringify(reviewed)));
  assert.equal(JSON.stringify(values.get(SETUP_STATE_KEY)).includes("never-copy"), false);
  assert.equal(parseSetupState({ ...reviewed, phase: "BROKEN" }).phase, "NOT_INSTALLED");
  assert.equal(sanitizeSetupState(readSetupState(storage)).phase, "REVIEWED");
});
