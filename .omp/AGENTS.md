# havel-wm - OMP project context

> **Source of truth:** live repository evidence > `.omp/knowledge/STATE.md` >
> `.omp/knowledge/DECISIONS.md` and `BUGS.md` > session summaries/handoff > model memory.
>
> **Stale-source warning:** the imported root `AGENTS.md` contains build and
> `src/havel-lang/` instructions copied from the Havel monorepo. They do not
> describe this repository. Use `.omp/knowledge/BUILD.md` for the real CMake
> build and test commands. Do not delete the root file; it still carries the
> shared git-safety, evidence, and Havel-syntax rules.

@../AGENTS.md

## Shared knowledge base (mandatory)

Every OMP session in this repository gets a `project-kb-bootstrap` message from
`.omp/hooks/pre/kb.ts`. It contains the current state, active file claims and the
latest handoff. If that message is missing, run:

```bash
node .omp/scripts/kb.mjs brief
```

Load, in this order:

1. `.omp/knowledge/STATE.md` - what is true right now (branch, dirty work, proof).
2. `.omp/knowledge/TASKS.md` - who owns which files/tasks.
3. `.omp/knowledge/HANDOFF.md` plus `HANDOFF.notes.md` - what the last session left.
4. Only when relevant: `.omp/knowledge/DECISIONS.md`, `BUGS.md`, and
   `.omp/knowledge/sessions/INDEX.md` (then one session summary, not all of them).

Do not dump the whole repository or every session into context. Retrieve
selectively with `kb search` / `kb status` / one session file.

## Coordination protocol

Before editing shared files, claim them:

```bash
node .omp/scripts/kb.mjs claim \
  --task <id> --title "<short title>" \
  --agent <agent> --session <session> \
  --files path/one.cpp,path/two.hpp
```

- The bootstrap message gives you the exact `<agent>` and `<session>` values.
- Never edit a file claimed by another live session. The `tool_call` hook blocks
  main-session `edit`/`write`/mutating `bash` calls on hard conflicts.
- Release when done: `kb release --task <id>`; mark completion:
  `kb done --task <id> --summary "<what changed>"`.
- Record durable choices in `DECISIONS.md` with `kb decision --text "..."`.
- Update `STATE.md` when the repository state changes. Never rewrite or delete
  old `DECISIONS.md` entries; supersede them with a new entry.
- Before ending, run `kb handoff --note "<next step / caveat>"` and regenerate
  the index with `kb index`. The hook also writes an automatic handoff.

## Commands

```bash
node .omp/scripts/kb.mjs brief
node .omp/scripts/kb.mjs status --json
node .omp/scripts/kb.mjs check --files src/wm/core/Server.cpp
node .omp/scripts/kb.mjs search --query "havel host ownership"
node .omp/scripts/kb.mjs handoff
node .omp/scripts/kb.mjs help
```

## Repository facts

- This is `havel-wm`, a wlroots 0.20 Wayland compositor in C++23 with Qt shell
  applications and an embedded Havel language host. It is **not** the Havel
  monorepo.
- Real build entry point: `./build.sh` (a thin `cmake -B build` wrapper) or the
  explicit CMake commands in `.omp/knowledge/BUILD.md`.
- The working tree can contain user-owned uncommitted work. Treat it as
  user-owned: do not revert, clean or overwrite it. Ask before destructive git
  operations.
- Never claim tests pass without current command output. Record the exact
  command and summary in the handoff/state.
