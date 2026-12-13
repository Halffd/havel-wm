#!/usr/bin/env node
/**
 * kb - project knowledge base CLI for havel-wm.
 *
 * Run `node .omp/scripts/kb.mjs help` for the command list.
 * All state lives under `.omp/knowledge/` and is safe to commit.
 */

import {
  BUGS_FILE,
  DECISIONS_FILE,
  HANDOFF_FILE,
  HANDOFF_NOTES_FILE,
  ROOT,
  appendDecision,
  appendHandoffNote,
  buildBrief,
  defaultAgent,
  defaultSession,
  findConflicts,
  gcStale,
  identityInfo,
  loadRegistry,
  normalizeFileList,
  nowIso,
  ownerMatches,
  readText,
  saveRegistry,
  searchKnowledge,
  taskIsFresh,
  withLock,
  writeSessionsIndex,
} from "./kb-core.mjs";

function usage() {
  return `kb - havel-wm shared project knowledge

Usage:
  node .omp/scripts/kb.mjs <command> [options]

Read:
  brief                         compact boot brief (state, tasks, handoff)
  status [--json]               full task registry
  agents [--json]               active claims and owners
  check --files <a,b> [--json]  detect file conflicts (exit 2 on hard conflict)
  search --query <text>         search knowledge files
  handoff [--show]              show the latest handoff + manual notes

Write:
  claim --task <id> --files <a,b> [--title <t>] [--agent <a>] [--session <s>]
  release --task <id> [--agent <a>] [--session <s>] [--force] [--delete]
  done --task <id> [--summary <text>]
  block --task <id> --text <reason>
  heartbeat --task <id> [--agent <a>] [--session <s>]
  note --task <id> --text <text>
  decision --text <text>        append to DECISIONS.md
  handoff --note <text>         append to HANDOFF.notes.md
  index                         regenerate sessions/INDEX.md
  gc                            mark stale claims stale (TTL ${"KB_CLAIM_TTL_MS"}, default 8h)
  render                        regenerate TASKS.md from tasks.json

Identity defaults to $OMP_AGENT_NAME / $KB_AGENT for --agent and
$OMP_SESSION_ID for --session. Agents should pass both explicitly so the
OMP extension can tell their own claims from other sessions' claims.
`;
}

function parseArgs(argv) {
  const flags = new Map();
  const positional = [];
  for (let index = 0; index < argv.length; index += 1) {
    const arg = argv[index];
    if (arg === "--") {
      positional.push(...argv.slice(index + 1));
      break;
    }
    if (!arg.startsWith("--")) {
      positional.push(arg);
      continue;
    }
    const equals = arg.indexOf("=");
    let key;
    let value;
    if (equals >= 0) {
      key = arg.slice(2, equals);
      value = arg.slice(equals + 1);
    } else {
      key = arg.slice(2);
      const next = argv[index + 1];
      if (next !== undefined && !next.startsWith("--")) {
        value = next;
        index += 1;
      } else {
        value = true;
      }
    }
    if (key === "files" || key === "file") {
      if (!flags.has("files")) flags.set("files", []);
      flags.get("files").push(value);
    } else {
      flags.set(key, value);
    }
  }
  return { flags, positional };
}

function flag(flags, names, fallback) {
  for (const name of names) {
    if (flags.has(name)) return flags.get(name);
  }
  return fallback;
}

function has(flags, name) {
  return flags.has(name);
}

function required(flags, names, label) {
  const value = flag(flags, names);
  if (value === undefined || value === true || String(value).trim() === "") {
    throw new Error(`kb: missing --${label}`);
  }
  return String(value);
}

function filesFlag(flags) {
  const raw = flags.get("files") || [];
  const list = [];
  for (const item of raw) {
    if (item === true) continue;
    if (Array.isArray(item)) list.push(...item);
    else list.push(...String(item).split(/[,\s]+/));
  }
  return normalizeFileList(list);
}

async function readStdin() {
  let text = "";
  for await (const chunk of process.stdin) text += chunk;
  return text;
}

async function textFlag(flags, names, label) {
  const value = flag(flags, names);
  if (value === undefined || value === true) throw new Error(`kb: missing --${label}`);
  if (String(value) === "-") return (await readStdin()).trim();
  return String(value).trim();
}

function printResult(result, json) {
  if (json) {
    process.stdout.write(`${JSON.stringify(result, null, 2)}\n`);
    return;
  }
  process.stdout.write(`${result}\n`);
}

function formatConflicts(conflicts) {
  if (!conflicts.length) return "no conflicts";
  return conflicts
    .map(
      conflict =>
        `${conflict.hard ? "CONFLICT" : "advisory"}: ${conflict.file} claimed by ${conflict.agent} ` +
        `(session ${conflict.session}) for task ${conflict.task} - ${conflict.title}`,
    )
    .join("\n");
}

async function cmdBrief() {
  process.stdout.write(`${await buildBrief()}\n`);
}

async function cmdStatus(args) {
  const { flags } = args;
  const registry = await loadRegistry();
  const json = has(flags, "json");
  if (json) {
    printResult(registry, true);
    return 0;
  }
  const tasks = Object.values(registry.tasks || {});
  const active = tasks.filter(task => taskIsFresh(task));
  const lines = [
    `kb registry: ${ROOT}/.omp/knowledge/tasks.json`,
    `updated: ${registry.updatedAt || "-"}`,
    `tasks: ${tasks.length} total, ${active.length} active/fresh`,
    "",
  ];
  if (!tasks.length) lines.push("_No tasks recorded._");
  else {
    lines.push("| ID | Status | Owner | Session | Files | Title |");
    lines.push("|---|---|---|---|---|---|");
    for (const task of tasks.sort((a, b) => String(a.id).localeCompare(String(b.id)))) {
      lines.push(
        `| ${task.id} | ${task.status}${task.status === "active" && !taskIsFresh(task) ? " (expired)" : ""} | ${task.owner?.agent || "-"} | ${
          task.owner?.session || "-"
        } | ${(task.files || []).join(", ") || "-"} | ${task.title || ""} |`,
      );
    }
  }
  printResult(lines.join("\n"), false);
  return 0;
}

async function cmdAgents(args) {
  const { flags } = args;
  const registry = await loadRegistry();
  const active = Object.values(registry.tasks || {}).filter(task => taskIsFresh(task));
  const rows = active.map(task => ({
    task: task.id,
    title: task.title || task.id,
    agent: task.owner?.agent || "unknown",
    session: task.owner?.session || "cli",
    files: task.files || [],
    heartbeatAt: task.heartbeatAt,
  }));
  if (has(flags, "json")) {
    printResult(rows, true);
    return 0;
  }
  if (!rows.length) printResult("no active claims", false);
  else {
    printResult(
      rows
        .map(
          row =>
            `${row.task}: ${row.agent} (${row.session}) heartbeat=${row.heartbeatAt} files=${row.files.join(", ")}`,
        )
        .join("\n"),
      false,
    );
  }
  return 0;
}

async function cmdCheck(args) {
  const { flags } = args;
  const files = filesFlag(flags);
  if (!files.length) throw new Error("kb: check requires --files");
  const identity = {
    agent: String(flag(flags, ["agent"], defaultAgent())),
    session: String(flag(flags, ["session"], defaultSession())),
  };
  const registry = await loadRegistry();
  const conflicts = findConflicts(registry, files, identity);
  if (has(flags, "json")) {
    printResult({ files, identity, conflicts, ok: !conflicts.some(c => c.hard) }, true);
  } else {
    printResult(formatConflicts(conflicts), false);
  }
  return conflicts.some(conflict => conflict.hard) ? 2 : 0;
}

async function cmdClaim(args) {
  const { flags } = args;
  const taskId = required(flags, ["task", "id"], "task");
  const title = String(flag(flags, ["title"], taskId));
  const identity = {
    agent: String(flag(flags, ["agent"], defaultAgent())),
    session: String(flag(flags, ["session"], defaultSession())),
  };
  const files = filesFlag(flags);
  if (!files.length) throw new Error("kb: claim requires --files");
  let code = 0;
  let message = "";
  await withLock(async () => {
    const registry = await loadRegistry();
    const conflicts = findConflicts(registry, files, identity);
    const existing = registry.tasks[taskId];
    if (existing && taskIsFresh(existing) && !ownerMatches(existing, identity)) {
      conflicts.push({
        file: files.join(", "),
        task: existing.id,
        title: existing.title || existing.id,
        agent: existing.owner?.agent || "unknown",
        session: existing.owner?.session || "cli",
        since: existing.owner?.since || null,
        heartbeatAt: existing.heartbeatAt || null,
        hard: true,
      });
    }
    if (conflicts.length) {
      code = 2;
      message = `claim refused:\n${formatConflicts(conflicts)}\n\nUse \`release --task <id>\` or wait for the TTL.`;
      return;
    }
    const task = existing || {
      id: taskId,
      title,
      status: "active",
      createdAt: nowIso(),
      notes: [],
      files: [],
    };
    task.title = title || task.title || taskId;
    task.status = "active";
    task.owner = { agent: identity.agent, session: identity.session, since: nowIso() };
    task.heartbeatAt = nowIso();
    task.updatedAt = nowIso();
    task.files = [...new Set([...(task.files || []), ...files])].sort();
    task.notes = Array.isArray(task.notes) ? task.notes : [];
    task.notes.push({
      at: nowIso(),
      agent: identity.agent,
      text: `claimed ${files.join(", ")}${identity.session !== "cli" ? ` (session ${identity.session})` : ""}`,
    });
    registry.tasks[taskId] = task;
    await saveRegistry(registry);
    code = 0;
    message = `claimed ${taskId} for ${identity.agent} (${identity.session}): ${files.join(", ")}`;
  });
  printResult(message, false);
  return code;
}

async function cmdRelease(args) {
  const { flags } = args;
  const taskId = required(flags, ["task", "id"], "task");
  const identity = {
    agent: String(flag(flags, ["agent"], defaultAgent())),
    session: String(flag(flags, ["session"], defaultSession())),
  };
  const force = has(flags, "force");
  const remove = has(flags, "delete");
  let code = 0;
  let message = "";
  await withLock(async () => {
    const registry = await loadRegistry();
    const task = registry.tasks[taskId];
    if (!task) {
      code = 1;
      message = `unknown task: ${taskId}`;
      return;
    }
    if (task.owner && !ownerMatches(task, identity) && !force) {
      code = 2;
      message = `refusing to release ${taskId}: owned by ${task.owner.agent} (${task.owner.session}); pass --force to override`;
      return;
    }
    if (remove) {
      delete registry.tasks[taskId];
      await saveRegistry(registry);
      code = 0;
      message = `deleted task ${taskId}`;
      return;
    }
    task.notes = Array.isArray(task.notes) ? task.notes : [];
    task.notes.push({ at: nowIso(), agent: identity.agent, text: "released" });
    task.owner = null;
    task.status = "open";
    task.updatedAt = nowIso();
    await saveRegistry(registry);
    code = 0;
    message = `released ${taskId}`;
  });
  printResult(message, false);
  return code;
}

async function cmdDone(args) {
  const { flags } = args;
  const taskId = required(flags, ["task", "id"], "task");
  const summary = String(flag(flags, ["summary"], "") || "");
  let message = "";
  await withLock(async () => {
    const registry = await loadRegistry();
    const task = registry.tasks[taskId];
    if (!task) throw new Error(`unknown task: ${taskId}`);
    task.status = "done";
    task.owner = null;
    task.summary = summary || task.summary || "";
    task.updatedAt = nowIso();
    task.notes = Array.isArray(task.notes) ? task.notes : [];
    task.notes.push({ at: nowIso(), agent: defaultAgent(), text: `done${summary ? `: ${summary}` : ""}` });
    await saveRegistry(registry);
    message = `done ${taskId}${summary ? `: ${summary}` : ""}`;
  });
  printResult(message, false);
  return 0;
}

async function cmdBlock(args) {
  const { flags } = args;
  const taskId = required(flags, ["task", "id"], "task");
  const reason = await textFlag(flags, ["text", "reason"], "text");
  let message = "";
  await withLock(async () => {
    const registry = await loadRegistry();
    const task = registry.tasks[taskId];
    if (!task) throw new Error(`unknown task: ${taskId}`);
    task.status = "blocked";
    task.updatedAt = nowIso();
    task.notes = Array.isArray(task.notes) ? task.notes : [];
    task.notes.push({ at: nowIso(), agent: defaultAgent(), text: `blocked: ${reason}` });
    await saveRegistry(registry);
    message = `blocked ${taskId}: ${reason}`;
  });
  printResult(message, false);
  return 0;
}

async function cmdHeartbeat(args) {
  const { flags } = args;
  const taskId = required(flags, ["task", "id"], "task");
  const identity = {
    agent: String(flag(flags, ["agent"], defaultAgent())),
    session: String(flag(flags, ["session"], defaultSession())),
  };
  let code = 0;
  let message = "";
  await withLock(async () => {
    const registry = await loadRegistry();
    const task = registry.tasks[taskId];
    if (!task) {
      code = 1;
      message = `unknown task: ${taskId}`;
      return;
    }
    if (!task.owner || !ownerMatches(task, identity)) {
      code = 2;
      message = `refusing heartbeat ${taskId}: not owned by ${identity.agent} (${identity.session})`;
      return;
    }
    task.heartbeatAt = nowIso();
    task.updatedAt = nowIso();
    await saveRegistry(registry);
    message = `heartbeat ${taskId}`;
  });
  printResult(message, false);
  return code;
}

async function cmdNote(args) {
  const { flags } = args;
  const taskId = required(flags, ["task", "id"], "task");
  const text = await textFlag(flags, ["text", "note"], "text");
  let message = "";
  await withLock(async () => {
    const registry = await loadRegistry();
    const task = registry.tasks[taskId];
    if (!task) throw new Error(`unknown task: ${taskId}`);
    task.notes = Array.isArray(task.notes) ? task.notes : [];
    task.notes.push({ at: nowIso(), agent: defaultAgent(), text });
    task.updatedAt = nowIso();
    await saveRegistry(registry);
    message = `noted ${taskId}`;
  });
  printResult(message, false);
  return 0;
}

async function cmdDecision(args) {
  const { flags } = args;
  const text = await textFlag(flags, ["text"], "text");
  await appendDecision({
    text,
    agent: String(flag(flags, ["agent"], defaultAgent())),
    session: String(flag(flags, ["session"], defaultSession())),
  });
  printResult(`appended decision (${DECISIONS_FILE.replace(`${ROOT}/`, "")})`, false);
  return 0;
}

async function cmdHandoff(args) {
  const { flags } = args;
  if (has(flags, "note")) {
    const text = await textFlag(flags, ["note"], "note");
    await appendHandoffNote({
      text,
      agent: String(flag(flags, ["agent"], defaultAgent())),
      session: String(flag(flags, ["session"], defaultSession())),
    });
    printResult(`appended handoff note (${HANDOFF_NOTES_FILE.replace(`${ROOT}/`, "")})`, false);
    return 0;
  }
  const handoff = await readText(HANDOFF_FILE, "_No auto handoff recorded yet._");
  const notes = await readText(HANDOFF_NOTES_FILE, "_No manual handoff notes yet._");
  printResult(`${handoff.trim()}\n\n---\n\n# Manual handoff notes\n\n${notes.trim()}`, false);
  return 0;
}

async function cmdSearch(args) {
  const { flags } = args;
  const query = required(flags, ["query", "q"], "query");
  const results = await searchKnowledge(query);
  if (has(flags, "json")) {
    printResult(results, true);
    return 0;
  }
  if (!results.length) printResult(`no matches for ${JSON.stringify(query)}`, false);
  else printResult(results.map(row => `${row.file}:${row.line}: ${row.text}`).join("\n"), false);
  return 0;
}

async function cmdIndex() {
  await writeSessionsIndex();
  printResult(`wrote ${ROOT}/.omp/knowledge/sessions/INDEX.md`, false);
  return 0;
}

async function cmdGc() {
  const stale = await gcStale();
  printResult(stale.length ? `marked stale: ${stale.join(", ")}` : "no stale claims", false);
  return 0;
}

async function cmdRender() {
  await withLock(async () => {
    const registry = await loadRegistry();
    await saveRegistry(registry);
  });
  printResult(`wrote ${ROOT}/.omp/knowledge/TASKS.md`, false);
  return 0;
}

async function cmdPaths() {
  printResult(
    [
      `root: ${ROOT}`,
      `knowledge: ${ROOT}/.omp/knowledge`,
      `registry: ${ROOT}/.omp/knowledge/tasks.json`,
      `state: ${ROOT}/.omp/knowledge/STATE.md`,
      `tasks: ${ROOT}/.omp/knowledge/TASKS.md`,
      `decisions: ${ROOT}/.omp/knowledge/DECISIONS.md`,
      `bugs: ${ROOT}/.omp/knowledge/BUGS.md`,
      `handoff: ${ROOT}/.omp/knowledge/HANDOFF.md`,
      `sessions: ${ROOT}/.omp/knowledge/sessions`,
      `identity: ${identityInfo().agent} / ${identityInfo().session}`,
    ].join("\n"),
    false,
  );
  return 0;
}

async function main() {
  const argv = process.argv.slice(2);
  const { flags, positional } = parseArgs(argv);
  const command = positional[0] || (has(flags, "help") ? "help" : "brief");
  const args = { flags, positional: positional.slice(1) };
  switch (command) {
    case "help":
    case "-h":
      process.stdout.write(usage());
      return 0;
    case "brief":
      await cmdBrief();
      return 0;
    case "status":
      return cmdStatus(args);
    case "agents":
      return cmdAgents(args);
    case "check":
      return cmdCheck(args);
    case "claim":
      return cmdClaim(args);
    case "release":
      return cmdRelease(args);
    case "done":
      return cmdDone(args);
    case "block":
      return cmdBlock(args);
    case "heartbeat":
      return cmdHeartbeat(args);
    case "note":
      return cmdNote(args);
    case "decision":
      return cmdDecision(args);
    case "handoff":
      return cmdHandoff(args);
    case "search":
      return cmdSearch(args);
    case "index":
      return cmdIndex();
    case "gc":
      return cmdGc();
    case "render":
      return cmdRender();
    case "paths":
      return cmdPaths();
    default:
      process.stderr.write(`kb: unknown command: ${command}\n\n${usage()}`);
      return 1;
  }
}

main()
  .then(code => {
    process.exitCode = typeof code === "number" ? code : 0;
  })
  .catch(error => {
    process.stderr.write(`${error && error.stack ? error.stack : String(error)}\n`);
    process.exitCode = 1;
  });
