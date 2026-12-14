// Deterministic integration test for the project-kb hook's subagent path.
//
// Why: the tool_call hook must hard-block a main session that edits a file
// claimed by another live session, but a subagent of the claiming session must
// only receive a warning. Before this test that branch was unverified.
//
// It loads the real hook module and invokes its tool_call handler. It does not
// start OMP and does not touch repository files; it creates one short-lived
// claim in tasks.json and deletes it again.
//
// Run: bun .omp/knowledge/verification/subagent-conflict.test.ts

import path from "node:path";
import factory from "../../hooks/pre/kb.ts";

delete process.env.OMP_AGENT_NAME;
delete process.env.KB_AGENT;

const root = path.resolve(import.meta.dir, "../../..");
const kbCli = path.join(root, ".omp/scripts/kb.mjs");
const taskId = `subagent-conflict-test-${process.pid}`;
const scratchFile = ".omp/knowledge/verification/conflict-scratch-subagent.txt";
const ownerAgent = "kb-subagent-test-owner";
const ownerSession = `${taskId}-owner`;

const kb = (...args) => {
  const result = Bun.spawnSync(["node", kbCli, ...args], { cwd: root });
  return {
    code: result.exitCode,
    out: result.stdout.toString().trim(),
    err: result.stderr.toString().trim(),
  };
};

const claim = kb(
  "claim",
  "--task", taskId,
  "--title", "subagent conflict branch test",
  "--agent", ownerAgent,
  "--session", ownerSession,
  "--files", scratchFile,
);
if (claim.code !== 0) {
  throw new Error(`could not create test claim: ${claim.err || claim.out}`);
}

let failed = 0;
try {
  const handlers = new Map();
  const pi = {
    on(event, handler) {
      if (!handlers.has(event)) handlers.set(event, []);
      handlers.get(event).push(handler);
    },
    logger: { warn() {}, debug() {}, info() {}, error() {} },
  };
  factory(pi);

  const toolCall = handlers.get("tool_call")?.[0];
  if (!toolCall) throw new Error("hook did not register a tool_call handler");

  const ctxFor = (kind, sessionId) => ({
    cwd: root,
    model: { id: "test" },
    agent: { kind },
    sessionManager: { getSessionId: () => sessionId },
  });
  const writeEvent = { toolName: "write", input: { path: scratchFile, content: "x" } };

  const sub = await toolCall(writeEvent, ctxFor("sub", `${taskId}-sub`));
  const main = await toolCall(writeEvent, ctxFor("main", `${taskId}-main`));

  const checks = [
    ["subagent gets additionalContext", typeof sub?.additionalContext === "string"],
    ["subagent is not hard-blocked", sub?.block !== true],
    ["subagent context names the owner", sub?.additionalContext?.includes(ownerAgent) === true],
    ["main session is blocked", main?.block === true],
    ["main block reason mentions HARD", main?.reason?.includes("HARD") === true],
  ];

  for (const [name, ok] of checks) {
    console.log(`${ok ? "PASS" : "FAIL"}: ${name}`);
    if (!ok) failed += 1;
  }
} finally {
  const cleanup = kb("release", "--task", taskId, "--force", "--delete");
  if (cleanup.code !== 0) {
    console.error(`cleanup failed: ${cleanup.err || cleanup.out}`);
    failed += 1;
  }
}

process.exitCode = failed ? 1 : 0;
