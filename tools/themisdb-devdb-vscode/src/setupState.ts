import { isDeepStrictEqual } from "node:util";
import type { CompatibilityCheck } from "./devdbClient";
import type { BootstrapEvidence } from "./devdbBootstrap";

export const SETUP_STATE_KEY = "themisdbDevdb.setupState";
export const SETUP_PHASES = [
  "NOT_INSTALLED",
  "REVIEWED",
  "INSTALLED",
  "HEALTHY",
  "READY",
  "MCP_ENABLED"
] as const;

export type SetupPhase = typeof SETUP_PHASES[number];

export interface SetupInstallationEvidence {
  package: string;
  release: string;
  source: string;
  sha256: string;
  executable_sha256: string | null;
  config_sha256: string | null;
}

export interface SetupCompatibilityEvidence {
  server_version: unknown;
  contract_version: number;
  read_tools_version: number;
  provider_name: string;
  database_schema_version: number;
  embedding_generation: string;
}

export interface SetupEvidence {
  origin: string | null;
  installation: SetupInstallationEvidence | null;
  compatibility: SetupCompatibilityEvidence | null;
  bootstrap: BootstrapEvidence | null;
}

export interface SetupState {
  state_version: 1;
  phase: SetupPhase;
  previous_phase: SetupPhase | null;
  updated_at: string;
  evidence: SetupEvidence;
}

export interface SetupStateStorage {
  get<T>(key: string): T | undefined;
  update(key: string, value: unknown): Thenable<void>;
}

export function notInstalledState(now = new Date()): SetupState {
  return {
    state_version: 1,
    phase: "NOT_INSTALLED",
    previous_phase: null,
    updated_at: now.toISOString(),
    evidence: { origin: null, installation: null, compatibility: null, bootstrap: null }
  };
}

export function invalidateSetupState(
  state: SetupState,
  now = new Date()
): SetupState {
  return {
    ...notInstalledState(now),
    previous_phase: state.phase
  };
}

export function withdrawMcpState(
  state: SetupState,
  now = new Date()
): SetupState {
  if (state.phase !== "MCP_ENABLED") {
    throw new Error(`Cannot withdraw MCP from ${state.phase}.`);
  }
  return {
    ...state,
    phase: "READY",
    previous_phase: "MCP_ENABLED",
    updated_at: now.toISOString()
  };
}

export function beginSetupReview(
  state: SetupState,
  evidence: Pick<SetupEvidence, "origin" | "installation">,
  now = new Date()
): SetupState {
  return transitionSetupState(
    state.phase === "NOT_INSTALLED" ? state : invalidateSetupState(state, now),
    "REVIEWED",
    { origin: evidence.origin, installation: evidence.installation, compatibility: null, bootstrap: null },
    now
  );
}

export function transitionSetupState(
  state: SetupState,
  phase: SetupPhase,
  evidence: SetupEvidence = state.evidence,
  now = new Date()
): SetupState {
  const currentIndex = SETUP_PHASES.indexOf(state.phase);
  if (phase === "NOT_INSTALLED" || SETUP_PHASES[currentIndex + 1] !== phase) {
    throw new Error(`Invalid setup transition: ${state.phase} -> ${phase}.`);
  }
  if (!isSetupEvidence(evidence, phase)) {
    throw new Error(`Setup evidence is incomplete for ${phase}.`);
  }
  return {
    state_version: 1,
    phase,
    previous_phase: state.phase,
    updated_at: now.toISOString(),
    evidence: cloneEvidence(evidence)
  };
}

export function parseSetupState(value: unknown): SetupState {
  const normalizedValue = isRecord(value) && isRecord(value.evidence)
    ? { ...value, evidence: { ...value.evidence, bootstrap: value.evidence.bootstrap ?? null } }
    : value;
  if (!isRecord(normalizedValue) || normalizedValue.state_version !== 1 ||
      !isSetupPhase(normalizedValue.phase) ||
      (normalizedValue.previous_phase !== null && !isSetupPhase(normalizedValue.previous_phase)) ||
      !isValidPreviousPhase(normalizedValue.phase, normalizedValue.previous_phase) ||
      typeof normalizedValue.updated_at !== "string" ||
      !isFiniteDate(normalizedValue.updated_at) ||
      !isSetupEvidence(normalizedValue.evidence, normalizedValue.phase)) {
    return notInstalledState();
  }
  return {
    state_version: 1,
    phase: normalizedValue.phase,
    previous_phase: normalizedValue.previous_phase,
    updated_at: normalizedValue.updated_at,
    evidence: cloneEvidence(normalizedValue.evidence)
  };
}

export function readSetupState(storage: SetupStateStorage): SetupState {
  return parseSetupState(storage.get<unknown>(SETUP_STATE_KEY));
}

export async function persistSetupState(
  storage: SetupStateStorage,
  state: SetupState
): Promise<void> {
  await storage.update(SETUP_STATE_KEY, sanitizeSetupState(state));
}

export function evidenceFromCompatibility(
  check: CompatibilityCheck
): SetupCompatibilityEvidence {
  return {
    server_version: jsonClone(check.server_version),
    contract_version: check.contract_version,
    read_tools_version: check.read_tools_version,
    provider_name: check.provider_name,
    database_schema_version: check.database_schema_version,
    embedding_generation: check.embedding_generation
  };
}

export function setupEvidence(
  state: SetupState,
  compatibility: SetupCompatibilityEvidence
): SetupEvidence {
  return {
    origin: state.evidence.origin,
    installation: state.evidence.installation,
    compatibility,
    bootstrap: null
  };
}

export function setupHealthyEvidenceMatches(
  state: SetupState,
  origin: string,
  check: CompatibilityCheck
): boolean {
  return (state.phase === "HEALTHY" || state.phase === "READY" || state.phase === "MCP_ENABLED") &&
    state.evidence.origin === origin &&
    state.evidence.compatibility !== null &&
    isDeepStrictEqual(state.evidence.compatibility, evidenceFromCompatibility(check));
}

export function setupBootstrapEvidenceMatches(
  state: SetupState,
  manifest: Record<string, unknown> | null,
  issueCount: number,
  prCount: number
): boolean {
  const evidence = state.evidence.bootstrap;
  return state.phase !== "HEALTHY" && state.phase !== "INSTALLED" &&
    evidence !== null && manifest !== null &&
    manifest.format === "themisdb-github-bootstrap-v1" &&
    manifest.schema_version === 1 &&
    manifest.status === "complete" &&
    manifest.repository === evidence.repository &&
    manifest.completed_at === evidence.completed_at &&
    manifest.issue_count === issueCount &&
    manifest.pr_count === prCount &&
    evidence.issue_count === issueCount &&
    evidence.pr_count === prCount;
}

export function sanitizeSetupState(state: SetupState): SetupState {
  return parseSetupState({
    state_version: 1,
    phase: state.phase,
    previous_phase: state.previous_phase,
    updated_at: state.updated_at,
    evidence: state.evidence
  });
}

function isSetupPhase(value: unknown): value is SetupPhase {
  return typeof value === "string" && (SETUP_PHASES as readonly string[]).includes(value);
}

function isValidPreviousPhase(
  phase: SetupPhase,
  previous: SetupPhase | null
): boolean {
  if (phase === "NOT_INSTALLED") return true;
  if (phase === "READY" && previous === "MCP_ENABLED") return true;
  const index = SETUP_PHASES.indexOf(phase);
  return previous === SETUP_PHASES[index - 1];
}

function isSetupEvidence(value: unknown, phase: SetupPhase): value is SetupEvidence {
  if (!isRecord(value)) return false;
  if (value.installation !== null && !isInstallationEvidence(value.installation)) return false;
  if (value.compatibility !== null && !isCompatibilityEvidence(value.compatibility)) return false;
  if (phase === "NOT_INSTALLED") {
    return value.origin === null && value.installation === null &&
      value.compatibility === null && value.bootstrap === null;
  }
  if (value.bootstrap !== null && !isBootstrapEvidence(value.bootstrap)) return false;
  if (typeof value.origin !== "string" || value.origin.length === 0) return false;
  if (phase !== "REVIEWED" && value.installation !== null &&
      (value.installation.executable_sha256 === null || value.installation.config_sha256 === null)) {
    return false;
  }
  if ((phase === "HEALTHY" || phase === "READY" || phase === "MCP_ENABLED") &&
      value.compatibility === null) return false;
  if ((phase === "REVIEWED" || phase === "INSTALLED") && value.compatibility !== null) return false;
  if ((phase === "REVIEWED" || phase === "INSTALLED" || phase === "HEALTHY") &&
      value.bootstrap !== null) return false;
  if ((phase === "READY" || phase === "MCP_ENABLED") && value.bootstrap === null) return false;
  return true;
}

function isBootstrapEvidence(value: unknown): value is BootstrapEvidence {
  return isRecord(value) &&
    typeof value.repository === "string" && value.repository.length > 0 &&
    value.database_schema_version === 1 &&
    Number.isSafeInteger(value.issue_count) && (value.issue_count as number) >= 0 &&
    Number.isSafeInteger(value.pr_count) && (value.pr_count as number) >= 0 &&
    typeof value.completed_at === "string" && isFiniteDate(value.completed_at);
}

function isInstallationEvidence(value: unknown): value is SetupInstallationEvidence {
  return isRecord(value) &&
    typeof value.package === "string" && value.package.length > 0 &&
    typeof value.release === "string" && value.release.length > 0 &&
    typeof value.source === "string" && value.source.length > 0 &&
    isSha256(value.sha256) &&
    (value.executable_sha256 === null || isSha256(value.executable_sha256)) &&
    (value.config_sha256 === null || isSha256(value.config_sha256));
}

function isCompatibilityEvidence(value: unknown): value is SetupCompatibilityEvidence {
  return isRecord(value) &&
    isJsonValue(value.server_version) &&
    value.contract_version === 1 &&
    value.read_tools_version === 1 &&
    typeof value.provider_name === "string" && value.provider_name.length > 0 &&
    value.database_schema_version === 1 &&
    value.embedding_generation === "not-used-for-read-only-snapshot-tools";
}

function cloneEvidence(evidence: SetupEvidence): SetupEvidence {
  return {
    origin: evidence.origin,
    installation: evidence.installation === null ? null : {
      package: evidence.installation.package,
      release: evidence.installation.release,
      source: evidence.installation.source,
      sha256: evidence.installation.sha256,
      executable_sha256: evidence.installation.executable_sha256,
      config_sha256: evidence.installation.config_sha256
    },
    compatibility: evidence.compatibility === null ? null : {
      server_version: jsonClone(evidence.compatibility.server_version),
      contract_version: evidence.compatibility.contract_version,
      read_tools_version: evidence.compatibility.read_tools_version,
      provider_name: evidence.compatibility.provider_name,
      database_schema_version: evidence.compatibility.database_schema_version,
      embedding_generation: evidence.compatibility.embedding_generation
    },
    bootstrap: evidence.bootstrap === null ? null : { ...evidence.bootstrap }
  };
}

function jsonClone<T>(value: T): T {
  return JSON.parse(JSON.stringify(value)) as T;
}

function isJsonValue(value: unknown): boolean {
  if (value === null || typeof value === "string" || typeof value === "boolean") return true;
  if (typeof value === "number") return Number.isFinite(value);
  if (Array.isArray(value)) return value.every(isJsonValue);
  if (!isRecord(value)) return false;
  return Object.values(value).every(isJsonValue);
}

function isSha256(value: unknown): value is string {
  return typeof value === "string" && /^[0-9a-f]{64}$/.test(value);
}

function isFiniteDate(value: string): boolean {
  return Number.isFinite(Date.parse(value));
}

function isRecord(value: unknown): value is Record<string, unknown> {
  return value !== null && typeof value === "object" && !Array.isArray(value);
}
