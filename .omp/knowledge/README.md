# havel-wm shared knowledge base

This directory is the persistent, cross-session memory for agents working on
`havel-wm`. It is ordinary Git-tracked Markdown plus one JSON registry; there is
no database, daemon or network dependency.

## Why

Separate OMP chat sessions start with empty conversation history. This base
gives every session the same answers to: what is true now, what was decided,
what is owned, what is broken, how to build/test, and what the previous session
left behind.

## Truth hierarchy

1. Live repository evidence (code, commands, current output).
2. `STATE.md` - current branch/dirty work/proof.
3. `DECISIONS.md` (append-only) and `BUGS.md`.
4. `sessions/*.md` selective summaries and `HANDOFF.md`.
5. Handoff notes.
6. Model memory / guesses (never authoritative).

If `STATE.md` disagrees with live evidence, fix `STATE.md` and record why.

## Files

| File | Role | Change policy |
|---|---|---|
| `STATE.md` | current snapshot: branch, dirty work, proof, next steps | update when reality changes |
| `TASKS.md` | rendered tasks and file ownership | generated from `tasks.json` |
| `tasks.json` | machine-readable task/claim registry | written only by `kb` CLI/hook |
| `DECISIONS.md` | durable decisions with sources | append-only; supersede, never rewrite |
| `BUGS.md` | observed bugs/blockers | update with evidence; remove only when fixed |
| `BUILD.md` | real build/test commands and caveats | update when commands change |
| `ARCHITECTURE.md` | short map + links to authoritative docs | keep short; link, don't duplicate |
| `HANDOFF.md` | auto-generated latest-session handoff | overwritten by the hook |
| `HANDOFF.notes.md` | manual/agent handoff notes | append-only |
| `sessions/*.md` | selective per-session summaries | overwritten per session id |
| `sessions/INDEX.md` | generated index of session summaries | generated |
| `verification/` | cross-session verification reports | keep as evidence; do not rewrite history |
| `verification/evidence/` | raw OMP session JSONL from verification runs | keep as evidence; never treat as canonical state |

## Automatic lifecycle

`.omp/hooks/pre/kb.ts` is discovered by OMP and:

- injects a `project-kb-bootstrap` message once per session via
  `before_agent_start`;
- journals a selective session summary on every `agent_end`;
- regenerates `HANDOFF.md` for the main session;
- regenerates `sessions/INDEX.md` and releases the session's claims on shutdown;
- checks mutating tool calls (`edit`, `write`, mutating `bash`) against live
  file claims.

`.omp/AGENTS.md` and `.omp/RULES.md` are OMP-native context/sticky rules. The
project skill `.omp/skills/project-knowledge/SKILL.md` documents retrieval.

## Commands

```bash
node .omp/scripts/kb.mjs brief
node .omp/scripts/kb.mjs status --json
node .omp/scripts/kb.mjs agents
node .omp/scripts/kb.mjs check --files src/wm/core/Server.cpp
node .omp/scripts/kb.mjs claim --task phase2-host --title "Havel host integration" \
  --agent <agent> --session <session> --files src/wm/havel/HavelHost.cpp,src/wm/havel/HavelHost.hpp
node .omp/scripts/kb.mjs heartbeat --task phase2-host
node .omp/scripts/kb.mjs release --task phase2-host
node .omp/scripts/kb.mjs done --task phase2-host --summary "host builds and tests pass"
node .omp/scripts/kb.mjs block --task phase2-host --text "linker error: ..."
node .omp/scripts/kb.mjs decision --text "..."
node .omp/scripts/kb.mjs handoff --note "..."
node .omp/scripts/kb.mjs search --query "havel engine"
node .omp/scripts/kb.mjs index
node .omp/scripts/kb.mjs gc
```

## Ownership model

- A claim is `active` while its heartbeat is younger than `KB_CLAIM_TTL_MS`
  (default 8 hours).
- A hard conflict is a live session claim that differs from the current session.
  It blocks main-session edits. Subagents get a warning because a parent's claim
  must not strand its own children.
- A `cli`/manual claim is advisory: it warns but does not block.
- `KB_CONFLICT_MODE=warn` downgrades blocking to warnings for a run.
- On normal shutdown, the session's claims are released to `open` so a crashed
  or finished session does not deadlock others. `kb gc` marks expired claims
  `stale`.

## Concurrency

All read-modify-write operations take `.omp/knowledge/.lock` (atomic `mkdir`,
15 s stale takeover, 10 s wait) and publish via `rename(2)`. The JSON registry is
authoritative; `TASKS.md` is regenerated from it. Do not hand-edit `tasks.json`.

## What not to store

- Full transcripts: they stay in OMP's session store.
- Secrets, tokens, credentials.
- Machine-specific absolute paths in shared entries (use repo-relative paths).
- Speculation presented as fact.

## Adding a new session summary

The hook does this automatically. To record a manual note, use
`kb handoff --note` (durable, append-only) or `kb decision` (durable choice).
