# Cross-session verification - 2026-12-12/13

This is evidence for the shared knowledge base (`.omp/knowledge/`) and the OMP
integration (`.omp/hooks/pre/kb.ts`, `.omp/scripts/kb.mjs`). It records what was
actually executed, what passed, what failed, and which bugs were fixed during
verification. Raw OMP session JSONL is in `evidence/`.

## Environment

- OMP `19.5.1`; model `nvidia/stepfun-ai/step-5-preview`.
- Repo: `/mnt/nfs-repos/havel/havel-wm`, branch `master`, HEAD `510c6af`.
- Sessions were separate processes with separate `--session-dir` directories.
- Global OMP extensions and MCP servers produce load/connect warnings in this
  environment. They are unrelated to this repository and do not stop sessions.

## 1. CLI conflict semantics and locking

```
$ node .omp/scripts/kb.mjs claim --task t-selftest --agent agent-a --session ses-a --files docs/UI.md
claimed t-selftest for agent-a (ses-a): docs/UI.md        exit 0
$ node .omp/scripts/kb.mjs check --files docs/UI.md --agent agent-b --session ses-b
CONFLICT: docs/UI.md claimed by agent-a (session ses-a) ...  exit 2
$ node .omp/scripts/kb.mjs claim --task t-selftest2 --agent agent-b --session ses-b --files docs/UI.md
claim refused: ...                                           exit 2
$ node .omp/scripts/kb.mjs check --files docs/UI.md --agent agent-a --session ses-a
no conflicts                                                 exit 0
```

Twenty concurrent claims for the same file (different sessions, one process
each) produced exactly one winner:

```
$ for i in $(seq 1 20); do node .omp/scripts/kb.mjs claim --task race-$i ... --files src/wm/core/Server.cpp & done; wait
winners: 1
claimed race-18 for agent-18 (ses-18): src/wm/core/Server.cpp
exit codes: one 0, nineteen 2
```

This exercises the `mkdir` lock + atomic rename path in `.omp/scripts/kb-core.mjs`.

## 2. Lifecycle commands

Claim -> note -> block -> release -> done -> status -> delete all exited 0 and
produced the expected registry states (`active`, note appended, `blocked`,
`open`, `done`, delete). `kb gc` marked an expired claim `stale`:

```
$ node .omp/scripts/kb.mjs gc
marked stale: t-block-test
```

## 3. OMP sessions A -> B -> C

Each session used `omp -p ... --session-dir /tmp/opencode/kb-verify/<x>
--auto-approve`. The hook was auto-discovered from `.omp/hooks/pre/kb.ts`.

| Session | Prompt purpose | Observed result |
|---|---|---|
| A (`01a2694a-ae23-7441-882a-58876bf5a50d`) | run `kb decision` recording `VERIFY-A-20261212` | reply `KB_A_OK`; `DECISIONS.md` line 51 contains the marker |
| B (`01a2694b-81fe-724f-8b54-629c0d887a30`) | `kb search VERIFY-A-20261212`, then append `VERIFY-B-20261212` | reply `KB_B_RETRIEVED: - ... VERIFY-A-20261212 ...`; `DECISIONS.md` line 52 contains B's entry |
| C (`01a2694c-47cb-71c7-914d-183b052ed4aa`) | `kb search VERIFY-B-20261212` | reply `KB_C_SAW_B: - ... VERIFY-B-20261212 ...` |

B is a genuinely separate process from A, and C is separate from both. The
bootstrap message was found once in each session JSONL:

```
$ grep -c "project-kb-bootstrap" .../session-a.jsonl
1
Project KB bootstrap for this session.
Identity: agent=omp-01a2694a session=01a2694a-...
```

`agent_end` wrote `.omp/knowledge/sessions/<date>-<session>.md`,
`.omp/knowledge/HANDOFF.md`, and `sessions/INDEX.md`; `session_shutdown`
released the session's own claims.

## 4. Conflict blocking inside a real OMP session (D)

Pre-fix evidence is kept in `evidence/session-d1-prefix-bug.jsonl` and
`evidence/session-d2-advisory-bug.jsonl`.

- D1 showed the write succeeded because the real `edit` payload is
  `{"input": "@@:open <path>\n@@:find ...\n@@:rep ..."}`, which the extractor did
  not parse. Fixed by parsing `@@:open`, hashline headers, `*** Update File:`
  and `+++ b/` paths in `kb-core.mjs`.
- D2 showed an `advisory` message instead of a block because
  `identityOf(ctx)` returned `sessionId` while `findConflicts` read
  `identity.session`. Fixed by providing both.
- D3 and D4 are aborted startup attempts (OMP startup exceeded `--max-time`
  before the agent ran). They are **not** passes; `d3`/`d4` session dirs contain
  no tool activity.

Final test D5 (`evidence/session-d5-blocked.jsonl`) claimed
`.omp/knowledge/verification/conflict-scratch-2.txt` for
`verify-agent-blocker`/`verify-session-blocker`, then asked a separate OMP
session (identity `omp-01a26f4f` / `01a26f4f-ab70-7105-bdc9-9d822f6082f5`) to
edit it:

```
The edit was blocked. Block reason reported verbatim:

Project KB ownership conflict.
- HARD: .omp/knowledge/verification/conflict-scratch-2.txt is claimed by
  verify-agent-blocker (session verify-session-blocker) for task
  t-block-test-2 "conflict block test 2".
...
BLOCKED_TEST_SHOULD_NOT_APPEAR was not appended; the file still contains only
original content
```

Post-condition observed:

```
$ cat .omp/knowledge/verification/conflict-scratch-2.txt
original content
```

The blocker claim survived the blocked session's shutdown (claims are only
released for the owning session id). Test claims and scratch files were deleted
afterward.

## 5. Shutdown budget fix

Earlier runs logged:

```
Extension error (.../.omp/hooks/pre/kb.ts): handler timed out after 2000ms
```

The 2-second cap applies to `session_shutdown`, and print mode never emits
`session_before_shutdown`. Journal, handoff and index writes moved to
`agent_end`; `session_shutdown` now only fires a non-awaited release for a main
session's own claims. D5 and later sessions produced no shutdown timeout.

## 6. New session after the knowledge base commit

After committing the knowledge base (`3bbaaf8`) and its state update
(`3d9194c`), a fresh OMP process (session
`01a26f5a-438b-77e3-91dd-059f079d6885`, own `--session-dir`) received the
`project-kb-bootstrap` message without being told to read any file. Prompt:
"Do not call any tools. In the project-kb-bootstrap message you received, find
the line that starts with 'Last verified commit:' and reply with exactly that
line."

```
Last verified commit: `3bbaaf8` - add shared project knowledge base for omp
sessions (parent `df3ea6b` - integrate havel scheduler callbacks)
```

No tools were available to the model in this run. Evidence:
`evidence/session-e-post-commit.jsonl`. This proves automatic context loading
of the committed state in a new session.

## 7. Subagent warning-only conflict path

The `tool_call` hook is supposed to block only main sessions on a hard
conflict. A subagent of the claiming session must still get the warning, because
the parent's claim would otherwise strand its own children. This branch was not
covered by the OMP session tests above (D5 exercised a main session only).

`verification/subagent-conflict.test.ts` loads the real hook module, creates one
short-lived claim for `conflict-scratch-subagent.txt`, invokes the registered
`tool_call` handler twice (kind `sub` and kind `main`), then deletes the claim.
It writes no repository files.

```
$ bun .omp/knowledge/verification/subagent-conflict.test.ts
PASS: subagent gets additionalContext
PASS: subagent is not hard-blocked
PASS: subagent context names the owner
PASS: main session is blocked
PASS: main block reason mentions HARD
exit=0
no leftover claim in tasks.json
```

Evidence: `evidence/subagent-conflict-test.txt`.

## What is verified, exactly

- PASS: A recorded a decision; B retrieved it in a separate session and
  recorded an update; C saw B's update. Evidence: `evidence/session-{a,b,c}.jsonl`.
- PASS: 20-way concurrent claim produced exactly one winner.
- PASS: hard conflict blocks a real OMP `edit` tool call; file unchanged.
- PASS: lifecycle commands and stale-claim `gc`.
- PASS: a new post-commit session loaded the committed state from the injected
  brief with no tool calls. Evidence: `evidence/session-e-post-commit.jsonl`.
- PASS: the hook's subagent branch warns instead of blocking, while the main
  branch still returns a HARD block. Evidence:
  `evidence/subagent-conflict-test.txt`.
- FAILED ATTEMPTS (not counted as passes): D3/D4 aborted during OMP startup
  before the model ran.
- NOT VERIFIED: multi-machine contention and interactive TUI `/exit` handoff.
  These need a follow-up session.

## Reproduce

```bash
# CLI semantics
node .omp/scripts/kb.mjs claim --task demo --agent a --session s1 --files docs/UI.md
node .omp/scripts/kb.mjs check --files docs/UI.md --agent b --session s2; echo $?   # 2
node .omp/scripts/kb.mjs release --task demo --force --delete

# Separate OMP session (slow startup on this host; use --max-time 300)
mkdir -p /tmp/kb-demo
omp -p "Use bash to run: node .omp/scripts/kb.mjs brief. Then reply with the Active claims line." \
  --session-dir /tmp/kb-demo --model nvidia/stepfun-ai/step-5-preview \
  --auto-approve --max-time 300
```
