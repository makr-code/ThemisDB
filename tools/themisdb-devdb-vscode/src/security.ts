import { createHash, randomUUID } from "node:crypto";
import { DevDbError, normalizeBaseUrl } from "./devdbClient";

const PROFILE_KEY = "themisdbDevdb.profileNamespace";
const LEGACY_SECRET_KEY = "themisdbDevdb.bearerToken";
const DEFAULT_ORIGIN = "http://127.0.0.1:28091";

interface ConfigurationInspection {
  globalValue?: unknown;
  defaultValue?: unknown;
  workspaceValue?: unknown;
  workspaceFolderValue?: unknown;
}

interface ProfileState {
  get<T>(key: string): T | undefined;
  update(key: string, value: unknown): Thenable<void>;
}

export function userOrigin(inspection: ConfigurationInspection | undefined): string {
  const configured = inspection?.globalValue ?? inspection?.defaultValue ?? DEFAULT_ORIGIN;
  if (typeof configured !== "string") {
    throw new DevDbError("User-level DevDB base URL must be a string.");
  }
  return normalizeBaseUrl(configured);
}

export function secretKey(profileId: string, origin: string): string {
  const normalized = normalizeBaseUrl(origin);
  const digest = createHash("sha256").update(JSON.stringify([profileId, normalized])).digest("hex");
  return `${LEGACY_SECRET_KEY}.v2.${digest}`;
}

let profileCreation: Promise<string> | undefined;

export async function profileId(state: ProfileState, create: boolean): Promise<string | undefined> {
  const existing = state.get<unknown>(PROFILE_KEY);
  if (typeof existing === "string" && existing.length > 0) {
    return existing;
  }
  if (!create) {
    return undefined;
  }
  if (!profileCreation) {
    profileCreation = (async () => {
      const id = randomUUID();
      await state.update(PROFILE_KEY, id);
      return id;
    })().finally(() => {
      profileCreation = undefined;
    });
  }
  return profileCreation;
}

export { LEGACY_SECRET_KEY };
