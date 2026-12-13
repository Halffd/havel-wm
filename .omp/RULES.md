# havel-wm - sticky project rules

1. At session start, use the `project-kb-bootstrap` message. If it is absent,
   run `node .omp/scripts/kb.mjs brief` and read `.omp/knowledge/STATE.md`,
   `TASKS.md`, and `HANDOFF.md` before acting.
2. Before editing shared files, claim them with
   `node .omp/scripts/kb.mjs claim --task <id> --agent <agent> --session <session> --files <paths>`.
   Never edit a file claimed by another live session. Release or reassign
   ownership explicitly; do not silently overwrite.
3. The real build is CMake (`./build.sh` or `.omp/knowledge/BUILD.md`). The
   mode table and `src/havel-lang/` layout in the root `AGENTS.md` are stale
   Havel-monorepo text; do not follow them for havel-wm.
4. Do not claim tests pass, builds work, or work is complete without current
   command output. A previous run is not evidence.
5. Treat uncommitted changes as user-owned. Never run `git checkout`,
   `git reset`, `git clean`, or discard changes unless the user explicitly
   confirms. Resolve conflicts; do not abandon work.
6. Record durable decisions with `node .omp/scripts/kb.mjs decision --text "..."`.
   Update `.omp/knowledge/STATE.md` when repository state changes. Never rewrite
   or delete old decision entries.
7. Before ending, run `node .omp/scripts/kb.mjs handoff --note "<next step>"`
   and `node .omp/scripts/kb.mjs index`. The hook also writes an automatic
   handoff; manual notes go to `HANDOFF.notes.md`.
8. Load session history selectively. Start from `sessions/INDEX.md` and read one
   relevant summary; do not paste all sessions into context.
