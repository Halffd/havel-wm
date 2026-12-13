/**
 * Shared project knowledge base for havel-wm.
 *
 * This module is the single implementation behind both:
 *   - the `kb` CLI (`.omp/scripts/kb.mjs`), used by humans and agents;
 *   - the OMP extension (`.omp/hooks/pre/kb.ts`), which injects the
 *     brief at session start, journals sessions, and checks file claims
 *     before mutating tools run.
 *
 * Storage is repo-native and Git-tracked:
 *   .omp/knowledge/tasks.json      machine-readable task/claim registry
 *   .omp/knowledge/TASKS.md        rendered view of the registry
 *   .omp/knowledge/STATE.md        changing snapshot of the repository
 *   .omp/knowledge/DECISIONS.md    append-only decision log
 *   .omp/knowledge/BUGS.md         known bugs / blockers
 *   .omp/knowledge/HANDOFF.md      auto-generated latest-session handoff
 *   .omp/knowledge/HANDOFF.notes.md append-only handoff notes
 *   .omp/knowledge/sessions/*.md   selective per-session summaries
 *   .omp/knowledge/sessions/INDEX.md generated index
 *
 * No database, no network, no OMP internals. All writes are serialized
 * with a mkdir lock and published with rename(2).
 */

import fs from "node:fs/promises";
import path from "node:path";
import { fileURLToPath } from "node:url";

export const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "../..");
export const OMP_DIR = path.join(ROOT, ".omp");
export const KB_DIR = path.join(OMP_DIR, "knowledge");
export const SESSIONS_DIR = path.join(KB_DIR, "sessions");
export const VERIFICATION_DIR = path.join(KB_DIR, "verification");
export const REGISTRY_FILE = path.join(KB_DIR, "tasks.json");
export const LOCK_DIR = path.join(KB_DIR, ".lock");
export const STATE_FILE = path.join(KB_DIR, "STATE.md");
export const TASKS_FILE = path.join(KB_DIR, "TASKS.md");
export const DECISIONS_FILE = path.join(KB_DIR, "DECISIONS.md");
export const BUGS_FILE = path.join(KB_DIR, "BUGS.md");
export const HANDOFF_FILE = path.join(KB_DIR, "HANDOFF.md");
export const HANDOFF_NOTES_FILE = path.join(KB_DIR, "HANDOFF.notes.md");
export const SESSIONS_INDEX_FILE = path.join(SESSIONS_DIR, "INDEX.md");

export const DEFAULT_CLAIM_TTL_MS = Number(process.env.KB_CLAIM_TTL_MS || 8 * 60 * 60 * 1000);
export const LOCK_STALE_MS = 15_000;
export const LOCK_TIMEOUT_MS = 10_000;

const mutatingTools = new Set([
  "edit",
  "write",
  "apply_patch",
  "patch",
  "multiedit",
  "str_replace",
  "create",
  "delete",
  "move",
  "rename",
]);

const mutationCommandHints = [
  ">",
  ">>",
  "tee ",
  "sed -i",
  "perl -i",
  "truncate ",
  "dd ",
  "rm ",
  "mv ",
  "cp ",
  "install ",
  "chmod ",
  "chown ",
  "git checkout",
  "git restore",
  "git reset",
];

function sleep(ms) {
  return new Promise(resolve => setTimeout(resolve, ms));
}

export function nowIso() {
  return new Date().toISOString();
}

export function clip(value, limit) {
  const text = String(value ?? "");
  if (text.length <= limit) return text;
  return `${text.slice(0, limit).trimEnd()}\n... [truncated ${text.length - limit} chars]`;
}

export async function ensureDirs() {
  await fs.mkdir(SESSIONS_DIR, { recursive: true });
  await fs.mkdir(VERIFICATION_DIR, { recursive: true });
}

export async function readText(file, fallback = "") {
  try {
    return await fs.readFile(file, "utf8");
  } catch (error) {
    if (error && error.code === "ENOENT") return fallback;
    throw error;
  }
}

export async function writeTextAtomic(file, text) {
  await fs.mkdir(path.dirname(file), { recursive: true });
  const tmp = `${file}.tmp-${process.pid}-${Math.random().toString(16).slice(2)}`;
  await fs.writeFile(tmp, text, "utf8");
  await fs.rename(tmp, file);
}

/**
 * Serialize read-modify-write operations with an atomic mkdir lock.
 * A crashed process leaves the directory behind; after LOCK_STALE_MS it is
 * considered abandoned and removed. Callers must not nest this lock.
 */
export async function withLock(fn, options = {}) {
  await ensureDirs();
  const timeoutMs = options.timeoutMs ?? LOCK_TIMEOUT_MS;
  const started = Date.now();
  for (;;) {
    try {
      await fs.mkdir(LOCK_DIR);
      break;
    } catch (error) {
      if (!error || error.code !== "EEXIST") throw error;
      const stat = await fs.stat(LOCK_DIR).catch(() => null);
      if (stat && Date.now() - stat.mtimeMs > LOCK_STALE_MS) {
        await fs.rm(LOCK_DIR, { recursive: true, force: true });
        continue;
      }
      if (Date.now() - started > timeoutMs) {
        throw new Error(`kb: timed out waiting for ${path.relative(ROOT, LOCK_DIR)}`);
      }
      await sleep(25);
    }
  }
  try {
    return await fn();
  } finally {
    await fs.rm(LOCK_DIR, { recursive: true, force: true });
  }
}

export function emptyRegistry() {
  return { version: 1, updatedAt: nowIso(), tasks: {} };
}

export async function loadRegistry() {
  await ensureDirs();
  const raw = await readText(REGISTRY_FILE, "");
  if (!raw.trim()) return emptyRegistry();
  let parsed;
  try {
    parsed = JSON.parse(raw);
  } catch (error) {
    throw new Error(
      `kb: ${path.relative(ROOT, REGISTRY_FILE)} is not valid JSON: ${error.message}. ` +
        "Fix or restore the file; it is not reset automatically.",
    );
  }
  if (!parsed || typeof parsed !== "object" || !parsed.tasks || typeof parsed.tasks !== "object") {
    throw new Error(`kb: ${path.relative(ROOT, REGISTRY_FILE)} has an unexpected shape.`);
  }
  return parsed;
}

export async function saveRegistry(registry) {
  registry.updatedAt = nowIso();
  await writeTextAtomic(REGISTRY_FILE, `${JSON.stringify(registry, null, 2)}\n`);
  await writeTextAtomic(TASKS_FILE, renderTasksMd(registry));
}

export function defaultAgent() {
  return process.env.OMP_AGENT_NAME || process.env.KB_AGENT || "cli";
}

export function defaultSession() {
  return process.env.OMP_SESSION_ID || "cli";
}

export function normalizeFileList(files) {
  const list = Array.isArray(files) ? files : String(files ?? "").split(/[,\s]+/);
  const seen = new Set();
  const out = [];
  for (const item of list) {
    const raw = String(item ?? "").trim();
    if (!raw) continue;
    const absolute = path.isAbsolute(raw) ? path.normalize(raw) : path.resolve(ROOT, raw);
    const relative = path.relative(ROOT, absolute);
    if (relative.startsWith("..") || path.isAbsolute(relative)) {
      throw new Error(`kb: path is outside the repository: ${raw}`);
    }
    const normalized = relative.split(path.sep).join("/");
    if (normalized === "" || normalized === ".") continue;
    if (!seen.has(normalized)) {
      seen.add(normalized);
      out.push(normalized);
    }
  }
  return out;
}

export function taskIsFresh(task, now = Date.now(), ttlMs = DEFAULT_CLAIM_TTL_MS) {
  if (!task || task.status !== "active" || !task.owner) return false;
  const heartbeat = Date.parse(task.heartbeatAt || task.owner.since || task.updatedAt || "");
  if (!Number.isFinite(heartbeat)) return false;
  return now - heartbeat <= ttlMs;
}

export function ownerMatches(task, identity) {
  const owner = task.owner;
  if (!owner) return false;
  const session = identity.session || "cli";
  const agent = identity.agent || "cli";
  if (session !== "cli" && owner.session === session) return true;
  if (agent !== "cli" && owner.agent === agent) return true;
  return false;
}

function isHardConflict(task, identity) {
  const ownerSession = task.owner?.session || "cli";
  const session = identity.session || "cli";
  // Manual shell claims (session "cli") are advisory. A live session claim
  // is a hard conflict for a different live session.
  return ownerSession !== "cli" && session !== "cli" && ownerSession !== session;
}

export function findConflicts(registry, files, identity, now = Date.now()) {
  const wanted = normalizeFileList(files);
  const conflicts = [];
  for (const task of Object.values(registry.tasks || {})) {
    if (!taskIsFresh(task, now)) continue;
    if (ownerMatches(task, identity)) continue;
    for (const file of wanted) {
      if (!Array.isArray(task.files) || !task.files.includes(file)) continue;
      conflicts.push({
        file,
        task: task.id,
        title: task.title || task.id,
        agent: task.owner?.agent || "unknown",
        session: task.owner?.session || "cli",
        since: task.owner?.since || null,
        heartbeatAt: task.heartbeatAt || null,
        hard: isHardConflict(task, identity),
      });
    }
  }
  return conflicts;
}

export function extractPathsFromToolInput(args) {
  const out = [];
  if (!args || typeof args !== "object") return out;
  const push = value => {
    if (typeof value !== "string" || !value.trim()) return;
    // Tool arguments can be patches; only keep values that look like paths.
    if (value.length > 4096) return;
    out.push(value.trim());
  };
  for (const key of ["path", "file_path", "filePath", "target", "notebook_path", "destination", "source", "rename", "move"]) {
    push(args[key]);
  }
  for (const key of ["paths", "file_paths"]) {
    if (Array.isArray(args[key])) for (const value of args[key]) push(value);
  }
  // `write` accepts a list of files; older shapes used strings, newer ones
  // use objects with their own path.
  for (const key of ["files", "edits"]) {
    if (!Array.isArray(args[key])) continue;
    for (const value of args[key]) {
      if (typeof value === "string") push(value);
      else if (value && typeof value === "object") {
        push(value.path);
        push(value.file_path);
        push(value.rename);
        push(value.move);
      }
    }
  }
  // The built-in `edit` tool accepts several payload syntaxes in a single
  // string: hashline (`@@:open <path>`), apply_patch (`*** Update File:`),
  // unified diff (`+++ b/<path>`), and plain patches (`--- a/<path>`).
  for (const key of ["input", "_input", "patch", "diff"]) {
    if (typeof args[key] === "string") out.push(...extractPathsFromText(args[key]));
  }
  return [...new Set(out)];
}

export function extractPathsFromText(text) {
  const out = [];
  for (const line of String(text ?? "").split("\n")) {
    const trimmed = line.trim();
    const open = trimmed.match(/^@@:open\s+(.+)$/);
    if (open) {
      out.push(open[1].trim());
      continue;
    }
    const header = trimmed.match(/^\[(.+?)(?:#[0-9A-F]{4})?\]$/);
    if (header) {
      out.push(header[1].trim());
      continue;
    }
    const applyPatch = trimmed.match(/^\*\*\* (?:Update|Add|Delete|Move to) File:\s*(.+)$/);
    if (applyPatch) {
      out.push(applyPatch[1].trim());
      continue;
    }
    const diff = trimmed.match(/^(?:\+\+\+|---) [ab]\/(.+)$/);
    if (diff) {
      out.push(diff[1].trim());
    }
  }
  return out.filter(value => value && !value.includes("\0"));
}


export function extractToolPaths(toolName, args) {
  if (!mutatingTools.has(String(toolName))) return [];
  try {
    return normalizeFileList(extractPathsFromToolInput(args));
  } catch {
    return [];
  }
}

export function commandMayMutate(command) {
  const text = String(command || "");
  return mutationCommandHints.some(hint => text.includes(hint));
}

export function commandMentionsFiles(command, files) {
  const text = String(command || "").replaceAll("\\", "/");
  return files.filter(file => {
    if (!file) return false;
    return text.includes(file) || text.includes(path.join(ROOT, file).replaceAll("\\", "/"));
  });
}

export function renderTasksMd(registry) {
  const now = Date.now();
  const tasks = Object.values(registry.tasks || {}).sort((a, b) =>
    String(a.id).localeCompare(String(b.id)),
  );
  const active = tasks.filter(task => task.status === "active");
  const blocked = tasks.filter(task => task.status === "blocked");
  const closed = tasks.filter(task => task.status === "done" || task.status === "open" || task.status === "stale");
  const lines = [
    "# Tasks and file ownership",
    "",
    "Generated from `.omp/knowledge/tasks.json` by `node .omp/scripts/kb.mjs render`.",
    `Updated: ${registry.updatedAt || nowIso()}`,
    "",
    "Statuses: `active` (claimed, fresh), `blocked`, `open` (released), `done`, `stale`.",
    "A live claim older than the TTL is ignored by conflict checks and can be reclaimed.",
    "",
    "## Active",
    "",
  ];
  if (!active.length) lines.push("_None._");
  else {
    lines.push("| Task | Owner | Session | Files | Heartbeat | Title |");
    lines.push("|---|---|---|---|---|---|");
    for (const task of active) {
      const fresh = taskIsFresh(task, now);
      lines.push(
        `| ${cell(task.id)} | ${cell(task.owner?.agent || "-")} | ${cell(task.owner?.session || "-")} | ${cell(
          (task.files || []).join(", ") || "-",
        )} | ${cell(fresh ? task.heartbeatAt || "-" : `STALE ${task.heartbeatAt || "-"}`)} | ${cell(task.title || "")} |`,
      );
    }
  }
  lines.push("", "## Blocked", "");
  if (!blocked.length) lines.push("_None._");
  else {
    lines.push("| Task | Owner | Reason |");
    lines.push("|---|---|---|");
    for (const task of blocked) {
      const last = (task.notes || []).slice(-1)[0];
      lines.push(`| ${cell(task.id)} | ${cell(task.owner?.agent || "-")} | ${cell(last?.text || "")} |`);
    }
  }
  lines.push("", "## Closed / released (last 30)", "");
  if (!closed.length) lines.push("_None._");
  else {
    lines.push("| Task | Status | Files | Summary |");
    lines.push("|---|---|---|---|");
    for (const task of closed.slice(-30).reverse()) {
      lines.push(
        `| ${cell(task.id)} | ${cell(task.status)} | ${cell((task.files || []).join(", ") || "-")} | ${cell(
          task.summary || (task.notes || []).slice(-1)[0]?.text || "",
        )} |`,
      );
    }
  }
  lines.push("");
  return lines.join("\n");
}

function cell(value) {
  return String(value ?? "").replaceAll("|", "\\|").replaceAll("\n", " ");
}

export function messageText(message) {
  if (!message) return "";
  if (typeof message.content === "string") return message.content;
  if (!Array.isArray(message.content)) return "";
  const parts = [];
  for (const block of message.content) {
    if (!block || typeof block !== "object") continue;
    if (block.type === "text" && typeof block.text === "string") parts.push(block.text);
    if (block.type === "thinking" && typeof block.thinking === "string" && parts.length === 0) {
      // Thinking is not a result. Keep it out of summaries.
    }
  }
  return parts.join("\n").trim();
}

export function toolCallsFromMessages(messages) {
  const calls = [];
  for (const message of messages || []) {
    if (!message || message.role !== "assistant" || !Array.isArray(message.content)) continue;
    for (const block of message.content) {
      if (!block || block.type !== "toolCall") continue;
      const args = block.arguments && typeof block.arguments === "object" ? block.arguments : {};
      calls.push({
        id: block.id || "",
        name: block.name || "tool",
        args,
        paths: extractPathsFromToolInput(args),
        command: typeof args.command === "string" ? args.command : undefined,
      });
    }
  }
  return calls;
}

export function touchedFilesFromMessages(messages) {
  const files = [];
  for (const call of toolCallsFromMessages(messages)) {
    if (!mutatingTools.has(call.name)) continue;
    for (const raw of call.paths) {
      try {
        for (const file of normalizeFileList([raw])) {
          if (!files.includes(file)) files.push(file);
        }
      } catch {
        // Outside-repo paths are recorded verbatim in the tool activity section.
      }
    }
  }
  return files;
}

export function lastMessageOfRole(messages, role) {
  for (let index = (messages || []).length - 1; index >= 0; index -= 1) {
    const message = messages[index];
    if (message && message.role === role) return message;
  }
  return undefined;
}

export function sessionFileName(sessionId, startedAt = nowIso()) {
  const date = String(startedAt).slice(0, 10) || nowIso().slice(0, 10);
  const safe = String(sessionId || "unknown").replace(/[^A-Za-z0-9._-]+/g, "-").replace(/^-+|-+$/g, "");
  return `${date}-${safe || "unknown"}.md`;
}

export function sessionFileFor(sessionId, startedAt) {
  return path.join(SESSIONS_DIR, sessionFileName(sessionId, startedAt));
}

export async function recordSession({ sessionId, agent, kind, cwd, model, messages, startedAt, updatedAt }) {
  await ensureDirs();
  const file = sessionFileFor(sessionId, startedAt);
  const all = Array.isArray(messages) ? messages : [];
  const lastRequest = lastMessageOfRole(all, "user");
  const lastResult = lastMessageOfRole(all, "assistant");
  const calls = toolCallsFromMessages(all);
  const touched = touchedFilesFromMessages(all);
  const shown = all.slice(-80);
  const lines = [
    `# Session ${sessionId || "unknown"}`,
    "",
    `- Agent: ${agent || "unknown"} (${kind || "main"})`,
    `- Model: ${model || "unknown"}`,
    `- CWD: ${cwd || ROOT}`,
    `- Started: ${startedAt || "unknown"}`,
    `- Updated: ${updatedAt || nowIso()}`,
    `- Messages: ${all.length}`,
    "",
    "## Last request",
    "",
    clip(messageText(lastRequest) || "_None._", 2000),
    "",
    "## Last result",
    "",
    clip(messageText(lastResult) || "_None._", 3000),
    "",
    "## Tool activity",
    "",
  ];
  if (!calls.length) lines.push("_None._");
  else {
    for (const call of calls.slice(-80)) {
      const detail = call.paths.length ? call.paths.join(", ") : call.command ? `$ ${clip(call.command, 240)}` : "";
      lines.push(`- \`${call.name}\`${detail ? ` ${detail}` : ""}`);
    }
  }
  lines.push("", "## Touched files", "");
  if (!touched.length) lines.push("_None._");
  else for (const file of touched) lines.push(`- \`${file}\``);
  lines.push("", "## Transcript summary (selective)", "");
  for (const message of shown) {
    const role = message?.role || "unknown";
    const text = messageText(message);
    if (!text) continue;
    lines.push(`### ${role} - ${message.timestamp ? new Date(message.timestamp).toISOString() : "unknown"}`);
    lines.push("");
    lines.push(clip(text, 800));
    lines.push("");
  }
  await writeTextAtomic(file, `${lines.join("\n").trimEnd()}\n`);
  return { file, touched, lastRequest: messageText(lastRequest), lastResult: messageText(lastResult), calls };
}

export async function writeHandoff({ sessionId, agent, kind, cwd, model, messages, startedAt, registry }) {
  const all = Array.isArray(messages) ? messages : [];
  if (!all.length) return null;
  await ensureDirs();
  const lastRequest = lastMessageOfRole(all, "user");
  const lastResult = lastMessageOfRole(all, "assistant");
  const touched = touchedFilesFromMessages(all);
  const reg = registry || (await loadRegistry());
  const owned = Object.values(reg.tasks || {}).filter(
    task => task.status === "active" && task.owner && task.owner.session === sessionId,
  );
  const lines = [
    "# Handoff",
    "",
    `<!-- generated by .omp/hooks/pre/kb.ts at ${nowIso()} -->`,
    "",
    `- Session: ${sessionId || "unknown"}`,
    `- Agent: ${agent || "unknown"} (${kind || "main"})`,
    `- Model: ${model || "unknown"}`,
    `- CWD: ${cwd || ROOT}`,
    `- Started: ${startedAt || "unknown"}`,
    `- Updated: ${nowIso()}`,
    "",
    "## Last request",
    "",
    clip(messageText(lastRequest) || "_None._", 2000),
    "",
    "## Last result",
    "",
    clip(messageText(lastResult) || "_None._", 4000),
    "",
    "## Touched files",
    "",
  ];
  if (!touched.length) lines.push("_None._");
  else for (const file of touched) lines.push(`- \`${file}\``);
  lines.push("", "## Tasks still owned by this session", "");
  if (!owned.length) lines.push("_None._");
  else for (const task of owned) lines.push(`- \`${task.id}\` ${task.title || ""} (${(task.files || []).join(", ")})`);
  lines.push(
    "",
    "## Continue here",
    "",
    "1. Run `node .omp/scripts/kb.mjs brief`.",
    "2. Read `.omp/knowledge/STATE.md` and `.omp/knowledge/TASKS.md`.",
    `3. For older context: \`node .omp/scripts/kb.mjs search --query <text>\` or read \`.omp/knowledge/sessions/${sessionFileName(
      sessionId,
      startedAt,
    )}\`.`,
    "",
    "Manual notes are kept separately in `.omp/knowledge/HANDOFF.notes.md`.",
    "",
  );
  await writeTextAtomic(HANDOFF_FILE, lines.join("\n"));
  return HANDOFF_FILE;
}

export async function writeSessionsIndex() {
  await ensureDirs();
  const entries = [];
  let names = [];
  try {
    names = await fs.readdir(SESSIONS_DIR);
  } catch (error) {
    if (!error || error.code !== "ENOENT") throw error;
  }
  for (const name of names) {
    if (!name.endsWith(".md") || name === "INDEX.md") continue;
    const file = path.join(SESSIONS_DIR, name);
    const text = await readText(file, "");
    const title = (text.match(/^# (.+)$/m) || [])[1] || name;
    const updated = (text.match(/^- Updated: (.+)$/m) || [])[1] || "";
    const resultSection = (text.split("## Last result")[1] || "").split("\n## ")[0];
    const result = clip(resultSection.replace(/^[\s\S]*?\n\n/, "").trim(), 180).replaceAll("\n", " ");
    entries.push({ name, title, updated, result });
  }
  entries.sort((a, b) => b.name.localeCompare(a.name));
  const lines = [
    "# Session history index",
    "",
    "Generated by `.omp/hooks/pre/kb.ts` / `node .omp/scripts/kb.mjs index`.",
    "Full transcripts stay in OMP's session store; these are selective summaries.",
    "",
    "| Updated | Session | Summary |",
    "|---|---|---|",
  ];
  if (!entries.length) lines.push("| - | - | _No sessions recorded yet._ |");
  else {
    for (const entry of entries.slice(0, 100)) {
      lines.push(`| ${cell(entry.updated)} | [${cell(entry.title)}](${encodeURI(entry.name)}) | ${cell(entry.result)} |`);
    }
  }
  lines.push("");
  await writeTextAtomic(SESSIONS_INDEX_FILE, lines.join("\n"));
}

export async function buildBrief(options = {}) {
  await ensureDirs();
  const state = await readText(STATE_FILE, "_STATE.md missing._");
  const registry = await loadRegistry();
  const tasks = renderTasksMd(registry);
  const handoff = await readText(HANDOFF_FILE, "_No handoff recorded yet._");
  const notes = await readText(HANDOFF_NOTES_FILE, "");
  const active = Object.values(registry.tasks || {}).filter(task => taskIsFresh(task));
  const lines = [
    "# havel-wm shared knowledge brief",
    "",
    `Generated: ${nowIso()}`,
    `Repo root: ${ROOT}`,
    "",
    "## Truth hierarchy",
    "",
    "live repository evidence > STATE.md > DECISIONS.md / BUGS.md > session summaries > handoff > model memory.",
    "",
    "## Coordination rules",
    "",
    "- Before editing shared files, claim them: `node .omp/scripts/kb.mjs claim --task <id> --title \"<title>\" --agent <agent> --session <session> --files <paths>`.",
    "- Never edit a file claimed by another live session. If you need it, release or reassign the claim explicitly.",
    "- Record durable decisions with `node .omp/scripts/kb.mjs decision --text \"...\"`.",
    "- Update `.omp/knowledge/STATE.md` when the repository state changes; do not rewrite history in DECISIONS.md.",
    "- Do not claim tests pass without current command output.",
    "",
    `Active claims: ${active.length}`,
    "",
    "## Current state (excerpt)",
    "",
    clip(state, 3000),
    "",
    "## Tasks (rendered)",
    "",
    clip(tasks, 2500),
    "",
  ];
  if (notes.trim()) {
    lines.push("## Manual handoff notes (excerpt)", "", clip(notes, 2000), "");
  }
  lines.push(
    "## Latest session (automatic handoff, excerpt)",
    "",
    clip(handoff, 1800),
    "",
    "## Selective retrieval",
    "",
    "- `node .omp/scripts/kb.mjs status` - full task registry as JSON.",
    "- `node .omp/scripts/kb.mjs search --query <text>` - search STATE, DECISIONS, BUGS, handoffs and session summaries.",
    "- `node .omp/scripts/kb.mjs index` - regenerate `.omp/knowledge/sessions/INDEX.md`.",
    "- Read `.omp/knowledge/README.md` for the full protocol.",
    "",
  );
  return lines.join("\n");
}

export async function appendDecision({ text, agent, session }) {
  const body = String(text || "").trim();
  if (!body) throw new Error("kb: decision text is empty");
  await withLock(async () => {
    const existing = await readText(DECISIONS_FILE, "");
    const header = existing.trim()
      ? ""
      : "# Decisions\n\nAppend-only. Newest last. Never rewrite or delete an entry; supersede it with a new one.\n\n## Log\n\n";
    const line = `- ${nowIso()} [${agent || defaultAgent()}${session && session !== "cli" ? `/${session}` : ""}] ${body}\n`;
    await writeTextAtomic(DECISIONS_FILE, `${existing}${header}${line}`);
  });
}

export async function appendHandoffNote({ text, agent, session }) {
  const body = String(text || "").trim();
  if (!body) throw new Error("kb: handoff note is empty");
  await withLock(async () => {
    const existing = await readText(HANDOFF_NOTES_FILE, "");
    const header = existing.trim()
      ? ""
      : "# Handoff notes\n\nAppend-only notes from agents; the auto-generated `HANDOFF.md` is separate.\n\n";
    const line = `- ${nowIso()} [${agent || defaultAgent()}${session && session !== "cli" ? `/${session}` : ""}] ${body}\n`;
    await writeTextAtomic(HANDOFF_NOTES_FILE, `${existing}${header}${line}`);
  });
}

export async function releaseSessionOwnership(sessionId) {
  if (!sessionId || sessionId === "cli") return 0;
  return withLock(async () => {
    const registry = await loadRegistry();
    let released = 0;
    for (const task of Object.values(registry.tasks || {})) {
      if (task.status !== "active" || !task.owner || task.owner.session !== sessionId) continue;
      task.notes = Array.isArray(task.notes) ? task.notes : [];
      task.notes.push({ at: nowIso(), agent: "kb", text: `session ${sessionId} ended; claim released` });
      task.owner = null;
      task.status = "open";
      task.updatedAt = nowIso();
      released += 1;
    }
    if (released) await saveRegistry(registry);
    return released;
  });
}

export async function heartbeatOwned(sessionId, agent) {
  if (!sessionId || sessionId === "cli") return 0;
  return withLock(async () => {
    const registry = await loadRegistry();
    let touched = 0;
    for (const task of Object.values(registry.tasks || {})) {
      if (task.status !== "active" || !task.owner) continue;
      if (task.owner.session !== sessionId && !(agent && task.owner.agent === agent)) continue;
      task.heartbeatAt = nowIso();
      task.updatedAt = nowIso();
      touched += 1;
    }
    if (touched) await saveRegistry(registry);
    return touched;
  });
}

export async function gcStale(ttlMs = DEFAULT_CLAIM_TTL_MS) {
  return withLock(async () => {
    const registry = await loadRegistry();
    const now = Date.now();
    const stale = [];
    for (const task of Object.values(registry.tasks || {})) {
      if (task.status !== "active") continue;
      if (taskIsFresh(task, now, ttlMs)) continue;
      task.notes = Array.isArray(task.notes) ? task.notes : [];
      task.notes.push({
        at: nowIso(),
        agent: "kb",
        text: `claim stale: heartbeat ${task.heartbeatAt || "missing"} exceeded ${ttlMs}ms`,
      });
      task.status = "stale";
      task.updatedAt = nowIso();
      stale.push(task.id);
    }
    if (stale.length) await saveRegistry(registry);
    return stale;
  });
}

export async function searchKnowledge(query, limit = 80) {
  const needle = String(query || "").trim();
  if (!needle) throw new Error("kb: search query is empty");
  const lower = needle.toLowerCase();
  const results = [];
  async function walk(dir) {
    let entries = [];
    try {
      entries = await fs.readdir(dir, { withFileTypes: true });
    } catch (error) {
      if (!error || error.code !== "ENOENT") throw error;
      return;
    }
    for (const entry of entries) {
      if (entry.name === ".lock" || entry.name.startsWith(".tmp-")) continue;
      const full = path.join(dir, entry.name);
      if (entry.isDirectory()) {
        await walk(full);
        continue;
      }
      if (!entry.isFile()) continue;
      if (!/\.(md|json|txt|log)$/i.test(entry.name)) continue;
      const stat = await fs.stat(full).catch(() => null);
      if (!stat || stat.size > 512 * 1024) continue;
      const text = await readText(full, "");
      const lines = text.split("\n");
      for (let index = 0; index < lines.length; index += 1) {
        if (!lines[index].toLowerCase().includes(lower)) continue;
        results.push({
          file: path.relative(ROOT, full).split(path.sep).join("/"),
          line: index + 1,
          text: clip(lines[index].trim(), 240),
        });
        if (results.length >= limit) return;
      }
    }
  }
  await walk(KB_DIR);
  return results;
}

export function identityInfo() {
  return { agent: defaultAgent(), session: defaultSession() };
}
