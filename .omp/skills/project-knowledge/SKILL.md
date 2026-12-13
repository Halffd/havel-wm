---
name: project-knowledge
description: Use when starting or resuming work in havel-wm, or when you need prior decisions, current state, active task/file ownership, known bugs, build/test commands, or a previous session's handoff. Explains the shared .omp/knowledge base and coordination commands.
---

# Project knowledge for havel-wm

The canonical shared state is Git-tracked under `.omp/knowledge/`. Individual
OMP transcripts are not canonical; they stay in the OMP session store, and only
selective summaries are written here.

## Load order

1. `.omp/knowledge/STATE.md` - current branch/dirty work/proof.
2. `.omp/knowledge/TASKS.md` - active tasks and file claims.
3. `.omp/knowledge/HANDOFF.md` + `.omp/knowledge/HANDOFF.notes.md` - last session.
4. `.omp/knowledge/DECISIONS.md` - durable decisions, append-only.
5. `.omp/knowledge/BUGS.md` - known bugs and blockers.
6. `.omp/knowledge/sessions/INDEX.md` - choose at most one relevant summary.

Use `node .omp/scripts/kb.mjs search --query <text>` to find a specific topic
instead of reading everything. The `project-kb-bootstrap` message injected by
`.omp/hooks/pre/kb.ts` already contains the compact brief.

## Commands

```bash
node .omp/scripts/kb.mjs brief
node .omp/scripts/kb.mjs status --json
node .omp/scripts/kb.mjs check --files <paths>
node .omp/scripts/kb.mjs claim --task <id> --title "<title>" --agent <agent> --session <session> --files <paths>
node .omp/scripts/kb.mjs release --task <id>
node .omp/scripts/kb.mjs done --task <id> --summary "<result>"
node .omp/scripts/kb.mjs decision --text "<durable choice>"
node .omp/scripts/kb.mjs handoff --note "<next step>"
node .omp/scripts/kb.mjs search --query "<topic>"
node .omp/scripts/kb.mjs index
```

## Conflict behavior

The OMP extension reads `tasks.json` on mutating `edit`/`write`/`bash` calls.
A hard conflict (another live session owns the file) blocks main-session edits
and is reported to subagents as additional context. Advisory conflicts (manual
`cli` claims) only warn. `KB_CONFLICT_MODE=warn` downgrades blocking to warning.
Claims expire after `KB_CLAIM_TTL_MS` (default 8h); `kb gc` marks them stale.

## Rules

- Current repository evidence outranks `STATE.md`; if they disagree, fix the
  state file and say so.
- Never rewrite `DECISIONS.md`; append and supersede.
- Never claim a build/test result without the current command output.
- Preserve uncommitted user work.
- Record file ownership before editing; release it when done.
