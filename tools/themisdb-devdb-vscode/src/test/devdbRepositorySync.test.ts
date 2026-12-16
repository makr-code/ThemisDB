import assert from "node:assert/strict";
import { mkdtemp, mkdir, rm, symlink, writeFile } from "node:fs/promises";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { test } from "node:test";
import {
  syncRepositorySnapshot, type RepositorySyncTarget
} from "../devdbRepositorySync";

class FakeRepositoryTarget implements RepositorySyncTarget {
  manifest: Record<string, unknown> | null = null;
  readonly records = new Map<string, Record<string, unknown>>();
  writes = 0;
  failAtWrite = 0;

  async readRepositoryManifest(): Promise<Record<string, unknown> | null> {
    return this.manifest ? { ...this.manifest } : null;
  }

  async writeRepositoryManifest(manifest: Record<string, unknown>): Promise<void> {
    this.manifest = { ...manifest };
  }

  async writeRepositoryFiles(records: Array<Record<string, unknown>>): Promise<void> {
    this.writes++;
    if (this.failAtWrite === this.writes) throw new Error("injected write failure");
    for (const record of records) {
      this.records.set(record.path_hash as string, { ...record });
    }
  }
}

test("repository sync stores bounded text snapshots and skips unsafe content", async () => {
  const root = await mkdtemp(join(tmpdir(), "themis-repo-sync-"));
  try {
    await writeFile(join(root, "README.md"), "# Safe\n");
    await writeFile(join(root, ".env"), "TOKEN=secret\n");
    await writeFile(join(root, "token.txt"), "github_pat_example12345678901234567890\n");
    await writeFile(join(root, "binary.dat"), Buffer.from([0, 1, 2, 3]));
    await mkdir(join(root, "node_modules"));
    await writeFile(join(root, "node_modules", "ignored.txt"), "ignored");
    try {
      await symlink(join(root, "README.md"), join(root, "README-link.md"));
    } catch {
      // Windows environments without symlink privilege still exercise the other guards.
    }

    const target = new FakeRepositoryTarget();
    const result = await syncRepositorySnapshot({ target, root });
    assert.equal(result.files_added, 1);
    assert.equal(result.files_deleted, 0);
    assert.ok(result.files_skipped >= 4);
    const [record] = target.records.values();
    assert.equal(record.path, "README.md");
    assert.equal(record.content, "# Safe\n");
    assert.equal(record.deleted, false);
    assert.equal((target.manifest?.files as Record<string, string>) &&
      Object.keys(target.manifest!.files as Record<string, string>).length, 1);
  } finally {
    await rm(root, { recursive: true, force: true });
  }
});

test("repository sync upserts changes and writes deletion tombstones", async () => {
  const root = await mkdtemp(join(tmpdir(), "themis-repo-sync-"));
  try {
    const source = join(root, "src", "main.ts");
    await mkdir(join(root, "src"));
    await writeFile(source, "export const value = 1;\n");
    const target = new FakeRepositoryTarget();
    const first = await syncRepositorySnapshot({ target, root });
    assert.equal(first.files_added, 1);

    await writeFile(source, "export const value = 2;\n");
    const second = await syncRepositorySnapshot({ target, root });
    assert.equal(second.files_added, 0);
    assert.equal(second.files_updated, 1);
    assert.equal([...target.records.values()][0].content, "export const value = 2;\n");

    await rm(source);
    const third = await syncRepositorySnapshot({ target, root });
    assert.equal(third.files_deleted, 1);
    const tombstone = [...target.records.values()][0];
    assert.equal(tombstone.deleted, true);
    assert.equal(tombstone.content, null);
    assert.equal(tombstone.bytes, 0);
  } finally {
    await rm(root, { recursive: true, force: true });
  }
});

test("repository sync rejects a different root", async () => {
  const firstRoot = await mkdtemp(join(tmpdir(), "themis-repo-sync-a-"));
  const secondRoot = await mkdtemp(join(tmpdir(), "themis-repo-sync-b-"));
  try {
    await writeFile(join(firstRoot, "a.txt"), "a");
    const target = new FakeRepositoryTarget();
    await syncRepositorySnapshot({ target, root: firstRoot });
    await assert.rejects(
      syncRepositorySnapshot({ target, root: secondRoot }),
      /different root/
    );
  } finally {
    await rm(firstRoot, { recursive: true, force: true });
    await rm(secondRoot, { recursive: true, force: true });
  }
});

test("repository sync resumes the matching in-progress scan checkpoint", async () => {
  const root = await mkdtemp(join(tmpdir(), "themis-repo-sync-"));
  try {
    for (let index = 0; index < 101; index++) {
      await writeFile(join(root, `file-${index}.txt`), `value-${index}`);
    }
    const target = new FakeRepositoryTarget();
    target.failAtWrite = 2;
    await assert.rejects(syncRepositorySnapshot({ target, root }), /injected write failure/);
    assert.equal(target.manifest?.status, "in_progress");
    assert.equal(target.manifest?.next_batch, 1);

    target.failAtWrite = 0;
    const result = await syncRepositorySnapshot({ target, root });
    assert.equal(result.files_added, 101);
    assert.equal(result.files_updated, 0);
    assert.equal(target.records.size, 101);
    assert.equal(target.manifest?.status, "complete");
  } finally {
    await rm(root, { recursive: true, force: true });
  }
});
