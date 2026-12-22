import assert from "node:assert/strict";
import { promises as fs } from "node:fs";
import { join } from "node:path";
import { test } from "node:test";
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
