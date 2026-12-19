import assert from "node:assert/strict";
import { mkdtemp, rm, writeFile } from "node:fs/promises";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { test } from "node:test";
import {
  importReviewedChat, inspectChatExport, loadReviewedChat, splitReviewedRefs,
  validateReviewedChat
} from "../devdbChatIngest";

test("chat export inspection suggests only explicit same-repository URLs", async () => {
  const root = await mkdtemp(join(tmpdir(), "themis-chat-ingest-"));
  try {
    const input = join(root, "export.json");
    await writeFile(input, JSON.stringify({
      responderUsername: "copilot",
      requests: [{
        message: {
          text: "See https://github.com/makr-code/ThemisDB/issues/12 and https://github.com/other/repo/issues/9"
        },
        response: [
          { value: "Related to https://github.com/makr-code/ThemisDB/pull/7." },
          { toolCall: { hidden: "https://github.com/makr-code/ThemisDB/issues/99" } }
        ]
      }]
    }));
    const result = await inspectChatExport(input, "makr-code/ThemisDB");
    assert.deepEqual(result, {
      request_count: 1,
      suggested_refs: ["issue:12", "pr:7"],
      suggestions_truncated: false
    });
  } finally {
    await rm(root, { recursive: true, force: true });
  }
});

test("reviewed chat validation bounds fields and accepts explicit evidence refs", () => {
  assert.deepEqual(splitReviewedRefs(" issue:12, pr:7 "), ["issue:12", "pr:7"]);
  const valid = validateReviewedChat({
    reviewed_id: "review-001",
    summary: "Reviewed summary.",
    created_at: "2026-12-16T10:00:00Z",
    refs: ["issue:12", "pr:7", `commit:${"a".repeat(40)}`, "file:src/a.cpp"]
  });
  assert.equal(valid.reviewed_id, "review-001");
  assert.throws(() => validateReviewedChat({
    reviewed_id: "review-001",
    summary: "x",
    created_at: "2026-12-16",
    refs: []
  }), /timestamp/);
  assert.throws(() => validateReviewedChat({
    reviewed_id: "review-001",
    summary: "x",
    created_at: "2026-12-16T10:00:00Z",
    refs: ["file:../secret"]
  }), /references/);
  assert.throws(() => validateReviewedChat({
    reviewed_id: "review-001",
    summary: "x".repeat(8193),
    created_at: "2026-12-16T10:00:00Z",
    refs: []
  }), /summary/);
});

test("reviewed cloud chat file accepts only the exact redacted contract", async () => {
  const root = await mkdtemp(join(tmpdir(), "themis-reviewed-chat-"));
  try {
    const input = join(root, "reviewed.json");
    const reviewed = {
      reviewed_id: "cloud-review-001",
      summary: "Redacted cloud-chat outcome.",
      created_at: "2026-12-16T12:00:00Z",
      refs: ["issue:42"]
    };
    await writeFile(input, JSON.stringify(reviewed));
    assert.deepEqual(await loadReviewedChat(input), reviewed);
    await writeFile(input, JSON.stringify({ ...reviewed, transcript: "must never be accepted" }));
    await assert.rejects(loadReviewedChat(input), /exactly reviewed_id/);
  } finally {
    await rm(root, { recursive: true, force: true });
  }
});

test("reviewed chat import writes exact redacted document under stable ID", async () => {
  const writes: Array<Record<string, unknown>> = [];
  const id = await importReviewedChat({
    async writeReviewedChat(document) { writes.push(document); }
  }, {
    reviewed_id: "review-001",
    summary: "Reviewed, redacted summary.",
    created_at: "2026-12-16T10:00:00Z",
    refs: ["issue:12"]
  });
  assert.match(id, /^chat:[0-9a-f]{64}$/);
  assert.deepEqual(writes, [{
    id,
    summary: "Reviewed, redacted summary.",
    created_at: "2026-12-16T10:00:00Z",
    refs: ["issue:12"]
  }]);
  const second = await importReviewedChat({
    async writeReviewedChat() {}
  }, {
    reviewed_id: "review-001",
    summary: "Different summary.",
    created_at: "2026-12-16T10:00:00Z",
    refs: []
  });
  assert.equal(second, id);
});

test("chat export rejects oversized and unsupported structures", async () => {
  const root = await mkdtemp(join(tmpdir(), "themis-chat-ingest-"));
  try {
    const input = join(root, "export.json");
    await writeFile(input, JSON.stringify({ responderUsername: "copilot", requests: {} }));
    await assert.rejects(
      inspectChatExport(input, "makr-code/ThemisDB"),
      /unsupported/i
    );
  } finally {
    await rm(root, { recursive: true, force: true });
  }
});
