import { createHash, randomUUID } from "node:crypto";
import { constants, promises as fs, readFileSync, realpathSync } from "node:fs";
import { dirname, isAbsolute, join, normalize } from "node:path";
import { notInstalledState, parseSetupState, type SetupState } from "./setupState";

export const REGISTRY_VERSION = 1;
export const REGISTRY_FILENAME = "repository-registry.json";
export const PORT_RANGE = { first: 28100, last: 39100 } as const;
const LOCK_MAX_AGE_MS = 5 * 60 * 1000;

export type RepositoryLifecycleState =
  | "configured"
  | "running"
  | "stopped"
  | "failed";

export interface RepositoryRegistration {
  repository_id: string;
  origin_identity: {
    identity: string | null;
    url: string | null;
    github_repository: string | null;
  };
  path_identity: {
    identity: string;
    root: string;
  };
  data_directory: string;
  base_url: string;
  port: number;
  install_runtime_identity: {
    identity: string | null;
    release: string | null;
    package_sha256: string | null;
    executable_sha256: string | null;
    installation_directory: string | null;
  };
  state: RepositoryLifecycleState;
  lifecycle_owner: {
    kind: "vsix-window";
    owner_id: string | null;
    pid: number | null;
    window_pid: number | null;
  };
  setup: SetupState;
  created_at: string;
  updated_at: string;
  last_used_at: string;
}

interface RegistryManifest {
  manifest_version: 1;
  repositories: RepositoryRegistration[];
}

export interface WorkspaceRepository {
  id: string;
  root: string;
  pathIdentity: string;
}

export function repositoryIdForPath(root: string): WorkspaceRepository {
  if (!isAbsolute(root)) throw new Error("The workspace repository path must be absolute.");
  const lexical = normalize(root);
  let normalized = lexical;
  try { normalized = realpathSync.native(lexical); }
  catch (error) {
    if ((error as NodeJS.ErrnoException).code !== "ENOENT") throw error;
    // A not-yet-present path remains a deterministic literal; setup itself still must create/use local storage.
  }
  const canonicalInput = process.platform === "win32" ? normalized.toLowerCase() : normalized;
  return {
    id: sha256(`path:${canonicalInput}`),
    root: normalized,
    pathIdentity: sha256(canonicalInput)
  };
}

export function resolveSingleWorkspaceRepository(
  folders: ReadonlyArray<{ uri: { scheme: string; fsPath: string } }> | undefined
): WorkspaceRepository {
  if (!folders || folders.length !== 1) {
    throw new Error(
      "ThemisDB DevDB requires one workspace repository. Multi-root workspaces are not automatically routed."
    );
  }
  if (folders[0].uri.scheme !== "file") {
    throw new Error("ThemisDB DevDB requires a local file workspace repository.");
  }
  return repositoryIdForPath(folders[0].uri.fsPath);
}

export class RepositoryRegistry {
  readonly path: string;

  constructor(private readonly globalStoragePath: string) {
    this.path = join(globalStoragePath, REGISTRY_FILENAME);
  }

  async initialize(): Promise<void> {
    await fs.mkdir(this.globalStoragePath, { recursive: true, mode: 0o700 });
    await this.withLock(async () => {
      const manifest = await this.read();
      await this.writeIfMissing(manifest);
      await fs.rm(`${this.path}.bak`, { force: true });
    });
  }

  async find(repositoryId: string): Promise<RepositoryRegistration | undefined> {
    const manifest = await this.read();
    return manifest.repositories.find(repository => repository.repository_id === repositoryId);
  }

  findSync(repositoryId: string): RepositoryRegistration | undefined {
    try {
      return this.readSync()
        .repositories.find(repository => repository.repository_id === repositoryId);
    } catch {
      return undefined;
    }
  }

  async list(): Promise<RepositoryRegistration[]> {
    return (await this.read()).repositories;
  }

  async create(input: {
    workspace: WorkspaceRepository;
    originUrl: string | null;
    githubRepository: string | null;
    port: number;
    globalBackendsPath: string;
  }): Promise<RepositoryRegistration> {
    return this.mutate(manifest => {
      const existing = manifest.repositories.find(value => value.repository_id === input.workspace.id);
      if (existing) return existing;
      if (manifest.repositories.some(value =>
        value.path_identity.identity === input.workspace.pathIdentity ||
        value.port === input.port)) {
        throw new Error("Repository path or deterministic port conflicts with another registration.");
      }
      const now = new Date().toISOString();
      const contextDirectory = join(input.globalBackendsPath, "repositories", input.workspace.id);
      const registration: RepositoryRegistration = {
        repository_id: input.workspace.id,
        origin_identity: {
          identity: input.originUrl === null ? null : sha256(normalizeOriginIdentity(input.originUrl)),
          url: input.originUrl,
          github_repository: input.githubRepository
        },
        path_identity: {
          identity: input.workspace.pathIdentity,
          root: input.workspace.root
        },
        data_directory: join(contextDirectory, "data"),
        base_url: `http://127.0.0.1:${input.port}`,
        port: input.port,
        install_runtime_identity: {
          identity: null,
          release: null,
          package_sha256: null,
          executable_sha256: null,
          installation_directory: null
        },
        state: "configured",
        lifecycle_owner: { kind: "vsix-window", owner_id: null, pid: null, window_pid: null },
        setup: notInstalledState(),
        created_at: now,
        updated_at: now,
        last_used_at: now
      };
      manifest.repositories.push(registration);
      return registration;
    });
  }

  async update(repositoryId: string, update: (current: RepositoryRegistration) => RepositoryRegistration): Promise<RepositoryRegistration> {
    return this.mutate(manifest => {
      const index = manifest.repositories.findIndex(value => value.repository_id === repositoryId);
      if (index < 0) {
        throw new Error("This workspace repository is not configured. Run ThemisDB setup explicitly.");
      }
      const next = validateRegistration(update(structuredClone(manifest.repositories[index])));
      if (next.repository_id !== repositoryId || next.path_identity.root !== manifest.repositories[index].path_identity.root) {
        throw new Error("Repository identity is immutable within one registry entry.");
      }
      next.updated_at = new Date().toISOString();
      manifest.repositories[index] = next;
      return next;
    });
  }

  async clearLifecycleOwnerIfOwned(
    repositoryId: string,
    expected: { ownerId: string; pid: number | null },
    state: "stopped" | "failed"
  ): Promise<boolean> {
    return this.withLock(async () => {
      const manifest = await this.read();
      const index = manifest.repositories.findIndex(value => value.repository_id === repositoryId);
      if (index < 0) {
        throw new Error("This workspace repository is not configured. Run ThemisDB setup explicitly.");
      }
      const current = manifest.repositories[index];
      if (current.lifecycle_owner.owner_id !== expected.ownerId ||
          current.lifecycle_owner.pid !== expected.pid) {
        return false;
      }
      const next = validateRegistration({
        ...current,
        state,
        lifecycle_owner: {
          kind: "vsix-window", owner_id: null, pid: null, window_pid: null
        },
        updated_at: new Date().toISOString()
      });
      manifest.repositories[index] = next;
      const temporary = join(dirname(this.path), `.${randomUUID()}.tmp`);
      await fs.writeFile(temporary, JSON.stringify(manifest, null, 2), { flag: "wx", mode: 0o600 });
      await this.replaceManifest(temporary);
      return true;
    });
  }

  async adoptInstallationIfUnregistered(
    repositoryId: string,
    installation: {
      runtimeIdentity: string;
      tag: string;
      packageSha256: string;
      executableSha256: string;
      directory: string;
      port: number;
    }
  ): Promise<RepositoryRegistration> {
    return this.update(repositoryId, current => {
      if (current.port !== installation.port) {
        throw new Error("Installation recovery refused: receipt port does not match this repository registration.");
      }
      const runtime = current.install_runtime_identity;
      if (!Object.values(runtime).every(value => value === null)) {
        throw new Error("Installation publication refused: runtime identity was already registered; no replacement is allowed.");
      }
      return {
        ...current,
        install_runtime_identity: {
          identity: installation.runtimeIdentity,
          release: installation.tag,
          package_sha256: installation.packageSha256,
          executable_sha256: installation.executableSha256,
          installation_directory: installation.directory
        },
        data_directory: join(installation.directory, "data")
      };
    });
  }

  setupStorage(repositoryId: string): {
    get<T>(key: string): T | undefined;
    update(key: string, value: unknown): Thenable<void>;
  } {
    const key = "themisdbDevdb.setupState";
    return {
      get: <T>(requested: string): T | undefined => {
        if (requested !== key) return undefined;
        try {
          return this.readSync().repositories
            .find(value => value.repository_id === repositoryId)?.setup as T | undefined;
        } catch {
          return undefined;
        }
      },
      update: async (requested: string, value: unknown): Promise<void> => {
        if (requested !== key) throw new Error("Unexpected setup state key.");
        await this.update(repositoryId, current => ({ ...current, setup: parseSetupState(value) }));
      }
    };
  }

  private async read(): Promise<RegistryManifest> {
    const candidates = [this.path, `${this.path}.bak`];
    for (let attempt = 0; attempt < 3; ++attempt) {
      for (const candidate of candidates) {
        try {
          return parseManifest(JSON.parse(await fs.readFile(candidate, "utf8")));
        } catch (error) {
          if ((error as NodeJS.ErrnoException).code !== "ENOENT") {
            throw new Error(`Repository registry could not be read safely: ${String(error)}`);
          }
        }
      }
    }
    return { manifest_version: 1, repositories: [] };
  }

  private readSync(): RegistryManifest {
    const candidates = [this.path, `${this.path}.bak`];
    for (let attempt = 0; attempt < 3; ++attempt) {
      for (const candidate of candidates) {
        try {
          return parseManifest(JSON.parse(readFileSync(candidate, "utf8")));
        } catch (error) {
          if ((error as NodeJS.ErrnoException).code !== "ENOENT") throw error;
        }
      }
    }
    return { manifest_version: 1, repositories: [] };
  }

  private async writeIfMissing(manifest: RegistryManifest): Promise<void> {
    try {
      await fs.writeFile(this.path, JSON.stringify(manifest, null, 2), {
        flag: constants.O_WRONLY | constants.O_CREAT | constants.O_EXCL,
        mode: 0o600
      });
    } catch (error) {
      if ((error as NodeJS.ErrnoException).code !== "EEXIST") throw error;
    }
  }

  private async mutate<T>(mutator: (manifest: RegistryManifest) => T): Promise<T> {
    await fs.mkdir(dirname(this.path), { recursive: true, mode: 0o700 });
    return this.withLock(async () => {
      const manifest = await this.read();
      const value = mutator(manifest);
      const temporary = join(dirname(this.path), `.${randomUUID()}.tmp`);
      await fs.writeFile(temporary, JSON.stringify(manifest, null, 2), { flag: "wx", mode: 0o600 });
      await this.replaceManifest(temporary);
      return value;
    });
  }

  private async replaceManifest(temporary: string): Promise<void> {
    try {
      await fs.rename(temporary, this.path);
      await fs.rm(`${this.path}.bak`, { force: true });
      return;
    } catch (error) {
      const code = (error as NodeJS.ErrnoException).code;
      if (code !== "EEXIST" && code !== "EPERM") throw error;
    }
    const backup = `${this.path}.bak`;
    await fs.rm(backup, { force: true });
    await fs.rename(this.path, backup);
    try {
      await fs.rename(temporary, this.path);
    } catch (error) {
      await fs.rename(backup, this.path).catch(() => undefined);
      throw error;
    }
    await fs.rm(backup, { force: true });
  }

  private async withLock<T>(operation: () => Promise<T>): Promise<T> {
    const lock = `${this.path}.lock`;
    const deadline = Date.now() + 30_000;
    const owner = randomUUID();
    for (;;) {
      try {
        await fs.mkdir(lock, { mode: 0o700 });
      } catch (error) {
        if ((error as NodeJS.ErrnoException).code !== "EEXIST") throw error;
        if (await this.lockIsStale(lock)) {
          await this.quarantineLock(lock);
          continue;
        }
        if (Date.now() >= deadline) throw new Error("Repository registry is busy in another VS Code window.");
        await new Promise(resolve => setTimeout(resolve, 100));
        continue;
      }
      const temporary = join(lock, `.owner-${owner}.tmp`);
      try {
        await fs.writeFile(temporary, JSON.stringify({
          owner,
          pid: process.pid,
          created_at: new Date().toISOString()
        }), { flag: "wx", mode: 0o600 });
        await fs.rename(temporary, join(lock, "owner.json"));
        return await operation();
      } finally {
        await this.releaseLock(lock, owner);
      }
    }
  }

  private async lockIsStale(lock: string): Promise<boolean> {
    const stat = await fs.stat(lock).catch(error => {
      if ((error as NodeJS.ErrnoException).code === "ENOENT") return undefined;
      throw error;
    });
    if (!stat) return false;
    const age = Date.now() - stat.mtimeMs;
    if (age >= LOCK_MAX_AGE_MS) return true;
    let holder: unknown;
    try {
      holder = JSON.parse(await fs.readFile(join(lock, "owner.json"), "utf8"));
    } catch {
      return false;
    }
    return !(isRecord(holder) && typeof holder.owner === "string" &&
      Number.isInteger(holder.pid) && (holder.pid as number) > 0 &&
      isFiniteDate(String(holder.created_at)) && processAlive(holder.pid as number));
  }

  private async quarantineLock(lock: string): Promise<void> {
    const stale = `${lock}.stale-${randomUUID()}`;
    try {
      await fs.rename(lock, stale);
    } catch (error) {
      if ((error as NodeJS.ErrnoException).code === "ENOENT") return;
      throw error;
    }
    await fs.rm(stale, { recursive: true, force: true, maxRetries: 3, retryDelay: 50 });
  }

  private async releaseLock(lock: string, owner: string): Promise<void> {
    let holder: unknown;
    try {
      holder = JSON.parse(await fs.readFile(join(lock, "owner.json"), "utf8"));
    } catch (error) {
      if ((error as NodeJS.ErrnoException).code !== "ENOENT") throw error;
      try {
        await fs.lstat(join(lock, `.owner-${owner}.tmp`));
      } catch {
        return;
      }
      const abandoned = `${lock}.release-${owner}`;
      try {
        await fs.rename(lock, abandoned);
      } catch (renameError) {
        if ((renameError as NodeJS.ErrnoException).code === "ENOENT") return;
        throw renameError;
      }
      await fs.rm(abandoned, { recursive: true, force: true, maxRetries: 3, retryDelay: 50 });
      return;
    }
    if (!isRecord(holder) || holder.owner !== owner) return;
    const released = `${lock}.release-${owner}`;
    await fs.rename(lock, released);
    await fs.rm(released, { recursive: true, force: true, maxRetries: 3, retryDelay: 50 });
  }
}

export function deterministicPort(repositoryId: string): number {
  const bytes = createHash("sha256").update(repositoryId).digest();
  const count = PORT_RANGE.last - PORT_RANGE.first + 1;
  return PORT_RANGE.first + bytes.readUInt32BE(0) % count;
}

function normalizeOriginIdentity(value: string): string {
  return value.trim().replace(/\.git$/i, "").replace(/\/$/, "").toLowerCase();
}

function sha256(value: string): string {
  return createHash("sha256").update(value).digest("hex");
}

function processAlive(pid: number): boolean {
  try {
    process.kill(pid, 0);
    return true;
  } catch {
    return false;
  }
}

function parseManifest(value: unknown): RegistryManifest {
  if (!isRecord(value) || value.manifest_version !== 1 || !Array.isArray(value.repositories)) {
    throw new Error("Unsupported or malformed repository registry.");
  }
  const repositories = value.repositories.map(validateRegistration);
  const ids = new Set<string>();
  const paths = new Set<string>();
  const ports = new Set<number>();
  for (const repository of repositories) {
    if (ids.has(repository.repository_id) || paths.has(repository.path_identity.identity) || ports.has(repository.port)) {
      throw new Error("Repository registry contains duplicate identity, path or port.");
    }
    ids.add(repository.repository_id);
    paths.add(repository.path_identity.identity);
    ports.add(repository.port);
  }
  return { manifest_version: 1, repositories };
}

function validateRegistration(value: unknown): RepositoryRegistration {
  if (!isRecord(value) || typeof value.repository_id !== "string" || !isRecord(value.origin_identity) ||
      !isRecord(value.path_identity) || typeof value.data_directory !== "string" ||
      typeof value.base_url !== "string" || !Number.isInteger(value.port) ||
      !isRecord(value.install_runtime_identity) || !isRecord(value.lifecycle_owner) ||
      typeof value.created_at !== "string" || typeof value.updated_at !== "string" ||
      typeof value.last_used_at !== "string") {
    throw new Error("Malformed repository registration.");
  }
  const registration = {
    ...value,
    setup: parseSetupState(value.setup)
  } as unknown as RepositoryRegistration;
  const lifecycleStates = ["configured", "running", "stopped", "failed"];
  const origin = value.origin_identity as Record<string, unknown>;
  const path = value.path_identity as Record<string, unknown>;
  const runtime = value.install_runtime_identity as Record<string, unknown>;
  const owner = value.lifecycle_owner as Record<string, unknown>;
  const windowPid = owner.window_pid === undefined ? owner.pid : owner.window_pid;
  if ((origin.identity !== null && typeof origin.identity !== "string") ||
      (origin.url !== null && typeof origin.url !== "string") ||
      (origin.github_repository !== null && typeof origin.github_repository !== "string") ||
      typeof path.identity !== "string" || typeof path.root !== "string" ||
      (runtime.identity !== null && !isSha256(runtime.identity)) ||
      (runtime.release !== null && typeof runtime.release !== "string") ||
      (runtime.package_sha256 !== null && !isSha256(runtime.package_sha256)) ||
      (runtime.executable_sha256 !== null && !isSha256(runtime.executable_sha256)) ||
      (runtime.installation_directory !== null && typeof runtime.installation_directory !== "string") ||
      !lifecycleStates.includes(registration.state) ||
      owner.kind !== "vsix-window" ||
      (owner.owner_id !== null && typeof owner.owner_id !== "string") ||
      (owner.pid !== null && (!Number.isInteger(owner.pid) || (owner.pid as number) <= 0)) ||
      (windowPid !== null && (!Number.isInteger(windowPid) || (windowPid as number) <= 0)) ||
      !isFiniteDate(registration.created_at) ||
      !isFiniteDate(registration.updated_at) ||
      !isFiniteDate(registration.last_used_at) ||
      !/^http:\/\/127\.0\.0\.1:\d+$/.test(registration.base_url) ||
      registration.port < 1024 || registration.port > 65535 ||
      registration.base_url !== `http://127.0.0.1:${registration.port}` ||
      registration.path_identity.identity !== sha256(registration.path_identity.root.toLowerCase()) &&
        registration.path_identity.identity !== sha256(registration.path_identity.root) ||
      registration.repository_id !== sha256(`path:${registration.path_identity.root.toLowerCase()}`) &&
        registration.repository_id !== sha256(`path:${registration.path_identity.root}`)) {
    throw new Error("Repository registration identity or numeric loopback endpoint is invalid.");
  }
  return {
    ...registration,
    lifecycle_owner: {
      kind: "vsix-window",
      owner_id: owner.owner_id as string | null,
      pid: owner.pid as number | null,
      window_pid: windowPid as number | null
    }
  };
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
