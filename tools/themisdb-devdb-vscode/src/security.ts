import { createHash, randomUUID } from "node:crypto";
import { normalizeBaseUrl } from "./devdbClient";

const PROFILE_KEY = "themisdbDevdb.profileNamespace";
const LEGACY_SECRET_KEY = "themisdbDevdb.bearerToken";
interface ProfileState {
  get<T>(key: string): T | undefined;
  update(key: string, value: unknown): Thenable<void>;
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
