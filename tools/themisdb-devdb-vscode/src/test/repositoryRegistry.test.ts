import assert from "node:assert/strict";
import { promises as fs } from "node:fs";
import { join } from "node:path";
import { mock, test } from "node:test";
import {
  PORT_RANGE, RepositoryRegistry, deterministicPort, repositoryIdForPath
} from "../repositoryRegistry";

async function fixture(run: (directory: string) => Promise<void>): Promise<void> {
  const directory = await fs.mkdtemp(join(process.cwd(), ".registry-test-"));
  try { await run(directory); }
  finally { await fs.rm(directory, { recursive: true, force: true, maxRetries: 5, retryDelay: 100 }); }
}

test("registry identity is stable and exact for one workspace path", () => {
  const root = join(process.cwd(), ".registry-repository");
  assert.deepEqual(repositoryIdForPath(root), repositoryIdForPath(root));
  assert.notEqual(repositoryIdForPath(root).id, repositoryIdForPath(`${root}-other`).id);
  const port = deterministicPort("repo");
  assert.ok(port >= PORT_RANGE.first && port <= PORT_RANGE.last);
});

test("repository registry persists isolated endpoint, data, runtime, owner and setup state", () => fixture(async directory => {
  const registry = new RepositoryRegistry(directory);
  await registry.initialize();
  const workspace = repositoryIdForPath(join(directory, "repo-a"));
  const registration = await registry.create({
    workspace,
    originUrl: "https://github.com/example/repo-a.git",
    githubRepository: "example/repo-a",
    port: deterministicPort(workspace.id),
    globalBackendsPath: join(directory, "backends")
  });
  assert.equal(registration.base_url, `http://127.0.0.1:${registration.port}`);
  assert.match(registration.data_directory, /backends[\\/]repositories[\\/][0-9a-f]{64}[\\/]data$/);
  assert.equal(registration.setup.phase, "NOT_INSTALLED");
  assert.equal(registration.lifecycle_owner.owner_id, null);
  assert.equal(registration.lifecycle_owner.window_pid, null);
  assert.equal((await registry.list()).length, 1);
  assert.equal((await registry.create({
    workspace,
    originUrl: "https://github.com/other/unrelated.git",
    githubRepository: "other/unrelated",
    port: registration.port + 1,
    globalBackendsPath: join(directory, "other")
  })).repository_id, registration.repository_id);

  await registry.setupStorage(workspace.id).update("themisdbDevdb.setupState", registration.setup);
  await assert.rejects(registry.update(workspace.id, current => ({
    ...current,
    repository_id: "different"
  })), /identity|immutable/);
  const reloaded = await new RepositoryRegistry(directory).find(workspace.id);
  assert.deepEqual(
    { ...reloaded, updated_at: registration.updated_at },
    registration
  );
  assert.equal(JSON.stringify(reloaded).includes("bearer"), false);
}));

test("registry refuses path, endpoint and port collisions without choosing another repository", () => fixture(async directory => {
  const registry = new RepositoryRegistry(directory);
  await registry.initialize();
  const workspaceA = repositoryIdForPath(join(directory, "repo-a"));
  const workspaceB = repositoryIdForPath(join(directory, "repo-b"));
  const port = deterministicPort(workspaceA.id);
  await registry.create({
    workspace: workspaceA, originUrl: null, githubRepository: "example/a", port,
    globalBackendsPath: join(directory, "backends")
  });
  await assert.rejects(registry.create({
    workspace: workspaceB, originUrl: null, githubRepository: "example/b", port,
    globalBackendsPath: join(directory, "backends")
  }), /conflicts/);
  assert.equal((await registry.list()).length, 1);
}));

test("registry lock reconciles empty, partial, crashed and PID-reused owners without signaling them", () =>
  fixture(async directory => {
    const registry = new RepositoryRegistry(directory);
    await registry.initialize();
    const workspace = repositoryIdForPath(join(directory, "repo-lock"));
    await registry.create({
      workspace, originUrl: null, githubRepository: "example/lock",
      port: deterministicPort(workspace.id), globalBackendsPath: join(directory, "backends")
    });
    const cases: Array<{ name: string; owner?: unknown }> = [
      { name: "empty" },
      { name: "partial", owner: "{" },
      {
        name: "crashed",
        owner: { owner: "crash", pid: 2147483647, created_at: new Date().toISOString() }
      },
      {
        name: "pid-reused",
        owner: { owner: "old", pid: process.pid, created_at: new Date(Date.now() - 600_000).toISOString() }
      }
    ];
    const signals: Array<number | NodeJS.Signals | undefined> = [];
    const kill = mock.method(process, "kill", ((pid: number, signal?: number | NodeJS.Signals) => {
      signals.push(signal);
      if (pid === process.pid) return true;
      const error = new Error("no such process") as NodeJS.ErrnoException;
      error.code = "ESRCH";
      throw error;
    }) as typeof process.kill);
    try {
      for (const candidate of cases) {
        const lock = `${registry.path}.lock`;
        await fs.mkdir(lock);
        if (candidate.owner !== undefined) {
          await fs.writeFile(join(lock, "owner.json"),
            typeof candidate.owner === "string" ? candidate.owner : JSON.stringify(candidate.owner));
        }
        const old = new Date(Date.now() - (candidate.name === "crashed" ? 0 : 600_000));
        await fs.utimes(lock, old, old);
        await registry.update(workspace.id, current => ({
          ...current, last_used_at: new Date().toISOString()
        }));
        await assert.rejects(fs.stat(lock), { code: "ENOENT" });
      }
      assert.ok(signals.every(signal => signal === 0));
    } finally {
      kill.mock.restore();
    }
  }));

test("Windows replacement keeps readers on the backup while repeated writes preserve the live registry", () =>
  fixture(async directory => {
    const registry = new RepositoryRegistry(directory);
    await registry.initialize();
    const workspace = repositoryIdForPath(join(directory, "repo-windows-race"));
    await registry.create({
      workspace, originUrl: null, githubRepository: "example/windows-race",
      port: deterministicPort(workspace.id), globalBackendsPath: join(directory, "backends")
    });

    const originalRename = fs.rename.bind(fs);
    let exposeGap!: () => void;
    const gapExposed = new Promise<void>(resolve => { exposeGap = resolve; });
    let continueReplacement!: () => void;
    const replacementMayContinue = new Promise<void>(resolve => { continueReplacement = resolve; });
    let pauseOnce = true;
    let backupRestores = 0;
    const rename = mock.method(fs, "rename", async (
      source: Parameters<typeof fs.rename>[0], destination: Parameters<typeof fs.rename>[1]
    ) => {
      const from = String(source);
      const to = String(destination);
      if (from === `${registry.path}.bak` && to === registry.path) backupRestores++;
      if (to === registry.path && from.endsWith(".tmp") &&
          await fs.lstat(registry.path).then(() => true, () => false)) {
        const error = new Error("Windows cannot replace an existing file") as NodeJS.ErrnoException;
        error.code = "EPERM";
        throw error;
      }
      await originalRename(source, destination);
      if (pauseOnce && from === registry.path && to === `${registry.path}.bak`) {
        pauseOnce = false;
        exposeGap();
        await replacementMayContinue;
      }
    });
    try {
      const firstWrite = registry.update(workspace.id, current => ({
        ...current, last_used_at: new Date().toISOString()
      }));
      await gapExposed;
      assert.equal((await registry.find(workspace.id))?.repository_id, workspace.id);
      assert.equal((await new RepositoryRegistry(directory).find(workspace.id))?.repository_id, workspace.id);
      assert.equal(registry.findSync(workspace.id)?.repository_id, workspace.id);
      assert.equal(backupRestores, 0);
      continueReplacement();
      await firstWrite;

      const readers = Array.from({ length: 6 }, async () => {
        for (let index = 0; index < 30; ++index) {
          assert.equal((await registry.find(workspace.id))?.repository_id, workspace.id);
        }
      });
      const writers = (async () => {
        for (let index = 0; index < 20; ++index) {
          await registry.update(workspace.id, current => ({
            ...current, last_used_at: new Date(Date.now() + index + 1).toISOString()
          }));
        }
      })();
      await Promise.all([...readers, writers]);
      assert.equal((await registry.list()).length, 1);
      assert.equal(backupRestores, 0);
      await assert.rejects(fs.stat(`${registry.path}.bak`), { code: "ENOENT" });
    } finally {
      continueReplacement();
      rename.mock.restore();
    }
  }));
