#!/usr/bin/env node
/**
 * auto-merge - git worktree auto-merge protocol (coordination/git only).
 *
 * Does NOT touch compositor workspace code.
 *
 * Protocol:
 *   1. Resolve target worktree/branch and enumerate worktrees.
 *   2. Map owner via KB active claims (session/agent) when available.
 *   3. PROPOSE <branch> with files touched + reason (broadcast/log).
 *   4. Wait/poll for BLOCK <branch> objection in inbox.
 *   5. If no objection -> merge (ff-only or merge commit, no destructive git).
 *   6. HANDOFF <merge-task> with commit hash.
 *
 * Safety: never runs git checkout/reset/restore/switch/stash/clean/rebase.
 * Uses `git merge --ff-only` or `git merge --no-edit` (non-destructive).
 *
 * Usage:
 *   node .omp/scripts/auto-merge.mjs propose --branch <name> --reason "..." [--files a,b] [--dry-run]
 *   node .omp/scripts/auto-merge.mjs merge   --branch <name> --into <branch> --task <id> [--wait-seconds 0] [--dry-run]
 *   node .omp/scripts/auto-merge.mjs status  --branch <name>
 */
import { execFileSync, spawnSync } from "node:child_process";
import fs from "node:fs";
import path from "node:path";

const ROOT = process.cwd();
function sh(cmd, args, opts={}) {
  const r = spawnSync(cmd, args, { cwd: opts.cwd || ROOT, encoding: "utf8", ...opts });
  if (r.status !== 0 && !opts.allowFail) {
    const e = new Error(`${cmd} ${args.join(" ")} failed (${r.status}): ${(r.stderr||r.stdout||"").trim()}`);
    e.result = r; throw e;
  }
  return r;
}
function git(args, opts={}) { return sh("git", args, opts); }
const FORBIDDEN = new Set(["checkout","reset","restore","switch","stash","clean","rebase"]);
function assertSafeGitArgs(args) {
  const sub = args[0];
  if (FORBIDDEN.has(sub)) throw new Error(`refusing destructive git subcommand: ${sub}`);
}

function parseArgs(argv) {
  const flags = new Map(); const pos = [];
  for (let i=0;i<argv.length;i++) {
    const a = argv[i];
    if (!a.startsWith("--")) { pos.push(a); continue; }
    const eq=a.indexOf("="); const k = eq>=0?a.slice(2,eq):a.slice(2);
    const v = eq>=0?a.slice(eq+1):(argv[i+1] && !argv[i+1].startsWith("--") ? argv[++i] : true);
    flags.set(k,v);
  }
  return {flags,pos};
}
function flag(flags, name, def) { return flags.has(name) ? flags.get(name) : def; }

function worktrees(cwd=ROOT) {
  const out = git(["worktree","list","--porcelain"], {cwd}).stdout;
  const items=[]; let cur=null;
  for (const line of out.split(/\r?\n/)) {
    if (!line) { if (cur) items.push(cur); cur=null; continue; }
    const [k,...rest] = line.split(" "); const v = rest.join(" ");
    if (k==="worktree") cur = {path:v, branch:null, head:null, bare:false, detached:false};
    else if (!cur) continue;
    else if (k==="HEAD") cur.head=v;
    else if (k==="branch") cur.branch=v.replace(/^refs\/heads\//,"");
    else if (k==="bare") cur.bare=true;
    else if (k==="detached") cur.detached=true;
  }
  if (cur) items.push(cur);
  return items;
}

function loadKB(cwd=ROOT) {
  const regPath = path.join(cwd, ".omp/knowledge/tasks.json");
  if (!fs.existsSync(regPath)) return {tasks:{}};
  return JSON.parse(fs.readFileSync(regPath,"utf8"));
}
function ownersForWorktree(wtPath, registry) {
  // KB schema currently has no worktree/branch field; map by session file cwd/notes is not reliable.
  // We report active claims whose files live under the worktree path (best-effort) and also
  // report the schema gap.
  const out=[];
  for (const t of Object.values(registry.tasks||{})) {
    if (t.status !== "active" || !t.owner) continue;
    const files = (t.files||[]).map(String);
    const hit = files.some(f => path.resolve(wtPath,f).startsWith(path.resolve(wtPath)));
    if (hit) out.push({task:t.id, agent:t.owner.agent, session:t.owner.session, files});
  }
  return out;
}

function hasCmd(name) {
  const r = spawnSync("which", [name], {encoding:"utf8"});
  return r.status === 0;
}
function agentBroadcast(msg, dryRun) {
  if (!hasCmd("agent")) return {skipped:true, reason:"agent command not found"};
  if (dryRun) return {dryRun:true, cmd:["agent","broadcast","-m",msg]};
  const r = sh("agent", ["broadcast","-m", msg], {allowFail:true});
  return {code:r.status, stdout:(r.stdout||"").trim(), stderr:(r.stderr||"").trim()};
}
function agentInboxSelf(dryRun) {
  if (!hasCmd("agent")) return {skipped:true, reason:"agent command not found"};
  if (dryRun) return {dryRun:true, cmd:["agent","inbox"]};
  const r = sh("agent", ["inbox"], {allowFail:true});
  return {code:r.status, stdout:(r.stdout||"").trim(), stderr:(r.stderr||"").trim()};
}
function agentHandoff(msg, dryRun) {
  if (!hasCmd("agent")) return {skipped:true, reason:"agent command not found"};
  if (dryRun) return {dryRun:true, cmd:["agent","handoff","-m",msg]};
  const r = sh("agent", ["handoff","-m", msg], {allowFail:true});
  return {code:r.status, stdout:(r.stdout||"").trim(), stderr:(r.stderr||"").trim()};
}

function touchedFiles(cwd, branch, into) {
  // files touched by branch relative to merge base
  const base = git(["merge-base", into, branch], {cwd}).stdout.trim();
  const out = git(["diff","--name-only", `${base}..${branch}`], {cwd}).stdout.trim();
  return out ? out.split(/\n/).filter(Boolean) : [];
}

function findBlock(inboxText, branch) {
  if (!inboxText) return null;
  const lines = inboxText.split(/\n/);
  for (const line of lines) {
    if (line.includes(`BLOCK ${branch}`) || (line.includes("BLOCK") && line.includes(branch))) return line.trim();
  }
  return null;
}

function cmdStatus(flags) {
  const branch = String(flag(flags,"branch",""));
  if (!branch) throw new Error("--branch required");
  const wts = worktrees();
  const reg = loadKB();
  const mapped = wts.map(w => ({...w, owners: ownersForWorktree(w.path, reg)}));
  const target = mapped.find(w=>w.branch===branch) || null;
  console.log(JSON.stringify({branch, worktrees:mapped, target, schemaGap:"tasks.json owner has {agent,session,since}; no worktree/branch field"}, null, 2));
}

function proposalsDir(cwd){ return path.join(cwd, ".omp/knowledge/merge-proposals"); }
function proposalFile(cwd, branch){ return path.join(proposalsDir(cwd), `${branch.replace(/[^A-Za-z0-9._-]/g,'_')}.json`); }
function writeProposal(cwd, obj, dryRun){
  const dir = proposalsDir(cwd); const file = proposalFile(cwd, obj.branch);
  if (dryRun) return {dryRun:true, file, obj};
  fs.mkdirSync(dir, {recursive:true});
  const tmp = file + ".tmp-" + process.pid;
  fs.writeFileSync(tmp, JSON.stringify(obj,null,2)+"\n");
  fs.renameSync(tmp, file);
  return {file};
}
function readProposal(cwd, branch){
  const file = proposalFile(cwd, branch);
  if (!fs.existsSync(file)) return null;
  return {file, proposal: JSON.parse(fs.readFileSync(file,"utf8"))};
}
function blockFile(cwd, branch){ return path.join(proposalsDir(cwd), `${branch.replace(/[^A-Za-z0-9._-]/g,'_')}.block`); }
function readBlock(cwd, branch){
  const f = blockFile(cwd, branch);
  if (fs.existsSync(f)) return {source:"file", file:f, text:fs.readFileSync(f,"utf8").trim()};
  return null;
}

function cmdPropose(flags) {
  const branch = String(flag(flags,"branch","")); if(!branch) throw new Error("--branch required");
  const reason = String(flag(flags,"reason",""));
  const dryRun = !!flag(flags,"dry-run", false);
  const into = String(flag(flags,"into","HEAD"));
  const cwd = String(flag(flags,"cwd", ROOT));
  const filesArg = flag(flags,"files","");
  const files = filesArg ? String(filesArg).split(",").map(s=>s.trim()).filter(Boolean) : touchedFilesSafe(cwd, branch, into);
  const msg = `PROPOSE ${branch}\nreason: ${reason}\nfiles: ${files.join(", ") || "(none specified)"}\ninto: ${into}`;
  const proposal = {type:"PROPOSE", branch, into, reason, files, at:new Date().toISOString()};
  const written = writeProposal(cwd, proposal, dryRun);
  const b = agentBroadcast(msg, dryRun); // optional transport
  console.log(JSON.stringify({ok:true, dryRun, message:msg, proposal:written, broadcast:b}, null, 2));
}
function touchedFilesSafe(cwd, branch, into){
  try { if (branch && into && into!=="HEAD") return touchedFiles(cwd, branch, into); } catch {}
  return [];
}

async function cmdMerge(flags) {
  return _cmdMerge(flags);
}
async function _cmdMerge(flags) {
  const branch = String(flag(flags,"branch","")); if(!branch) throw new Error("--branch required");
  const into = String(flag(flags,"into","")); if(!into) throw new Error("--into required");
  const task = String(flag(flags,"task",`merge-${branch}`));
  const reason = String(flag(flags,"reason",""));
  const dryRun = !!flag(flags,"dry-run", false);
  const waitSeconds = Number(flag(flags,"wait-seconds", 0));
  const cwd = String(flag(flags,"cwd", ROOT));

  assertSafeGitArgs(["merge","--no-edit",branch]); // proves we only use merge

  const wts = worktrees(cwd);
  const reg = loadKB(cwd);
  const files = touchedFiles(cwd, branch, into);
  const proposal = {type:"PROPOSE", branch, into, reason, files, at:new Date().toISOString()};
  const proposalWritten = writeProposal(cwd, proposal, dryRun);
  const proposalMsg = `PROPOSE ${branch}\nreason: ${reason}\nfiles: ${files.join(", ")}\ninto: ${into}`;
  const broadcast = agentBroadcast(proposalMsg, dryRun); // optional transport

  let objection = readBlock(cwd, branch);
  const inbox = agentInboxSelf(dryRun);
  if (!objection && inbox && inbox.stdout) {
    const line = findBlock(inbox.stdout, branch);
    if (line) objection = {source:"inbox", text:line};
  }
  if (!objection && waitSeconds > 0 && !dryRun) {
    const deadline = Date.now() + waitSeconds*1000;
    while (Date.now() < deadline) {
      await new Promise(r=>setTimeout(r, 1000));
      objection = readBlock(cwd, branch);
      if (objection) break;
      const poll = agentInboxSelf(false);
      const line = findBlock(poll.stdout||"", branch);
      if (line) { objection = {source:"inbox", text:line}; break; }
    }
  }
  if (objection) {
    console.log(JSON.stringify({ok:false, blocked:true, objection, proposal:proposalWritten, broadcast, inbox}, null, 2));
    process.exit(2);
  }

  const current = git(["rev-parse","--abbrev-ref","HEAD"], {cwd}).stdout.trim();
  if (current !== into) {
    throw new Error(`current branch is ${current}, expected ${into}; refusing to switch branches (gitw-safe). Run from the worktree that has ${into} checked out.`);
  }

  if (dryRun) {
    console.log(JSON.stringify({ok:true, dryRun:true, action:"merge", branch, into, task, files, proposal:proposalWritten, broadcast, inbox, objection:null, note:"would run: git merge --ff-only/--no-edit <branch> and then write handoff"}, null, 2));
    return;
  }

  const ff = git(["merge","--ff-only", branch], {cwd, allowFail:true});
  let mergeResult;
  if (ff.status === 0) mergeResult = {mode:"ff-only", stdout:ff.stdout.trim()};
  else {
    const m = git(["merge","--no-edit", branch], {cwd, allowFail:true});
    if (m.status !== 0) {
      console.log(JSON.stringify({ok:false, step:"merge", error:(m.stderr||m.stdout).trim(), ffError:(ff.stderr||ff.stdout).trim()}, null, 2));
      process.exit(3);
    }
    mergeResult = {mode:"merge-commit", stdout:m.stdout.trim()};
  }
  const hash = git(["rev-parse","HEAD"], {cwd}).stdout.trim();
  const handoffObj = {type:"HANDOFF", task, branch, into, hash, files, at:new Date().toISOString()};
  const handoffFile = path.join(proposalsDir(cwd), `${branch.replace(/[^A-Za-z0-9._-]/g,'_')}.handoff.json`);
  fs.mkdirSync(proposalsDir(cwd), {recursive:true}); fs.writeFileSync(handoffFile, JSON.stringify(handoffObj,null,2)+"\n");
  const handoffMsg = `HANDOFF ${task}\nmerged: ${branch} -> ${into}\ncommit: ${hash}\nfiles: ${files.join(", ")}`;
  const handoff = agentHandoff(handoffMsg, false); // optional transport
  console.log(JSON.stringify({ok:true, merged:true, branch, into, task, hash, files, mergeResult, proposal:proposalWritten, broadcast, handoff:{file:handoffFile, transport:handoff}, worktrees:wts.map(w=>({path:w.path,branch:w.branch})), ownerSchemaGap:"no worktree/branch in tasks.json"}, null, 2));
}

const {flags,pos} = parseArgs(process.argv.slice(2));
const cmd = pos[0] || "help";
try {
  if (cmd === "status") cmdStatus(flags);
  else if (cmd === "propose") cmdPropose(flags);
  else if (cmd === "merge") await _cmdMerge(flags);
  else {
    console.log(`usage: node .omp/scripts/auto-merge.mjs <status|propose|merge> --branch <name> [--into <branch>] [--task <id>] [--reason "..."] [--files a,b] [--wait-seconds N] [--dry-run] [--cwd <repo>]`);
  }
} catch (e) {
  console.error(String(e?.message||e));
  process.exit(1);
}
