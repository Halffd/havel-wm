# Decisions

Append-only. Newest last. Never rewrite or delete an entry; supersede it with a
new one. Each entry names its source so later sessions can check the evidence.

## Log

- 2026-12-08 [owner] `window.hv` backend: option (a). One API; `wm.*`
  compositor primitives are consumed inside `modules/app/window.hv` behind
  `display.isWayland`; flat `window_*` host functions are deleted as the class's
  methods migrate onto them. No shadow module. Source:
  `docs/ARCHITECTURE_MAP.md` (signed-off section).
- 2026-12-08 [owner] IPC: keep the socket, shrink the surface. `havel_eval`
  plus a small set of external debug/integration commands. Every other
  capability routes through the same native implementation the script surface
  uses; duplicate command paths are deleted. Source:
  `docs/ARCHITECTURE_MAP.md`.
- 2026-12-08 [owner] Plugin granularity. Native-required: anything touching the
  scene graph, output damage, input device lifecycle, or protocols.
  Havel-migratable: `AltTab`, `Overview`, `Notifications`, `CustomLayouts`,
  `WindowSnap`, `HotCorners`, `Scale`, `Draw`, `FPS`, `WorkspaceInfoBar`.
  Native until Phase Three proves the adapter path: `ServerDecoration`,
  `Wallpaper` (damage), `Gamma`, `Zoom`. Source: `docs/ARCHITECTURE_MAP.md`.
- 2026-12-08 [owner] X11 scope: `window.hv` stays dual-backend.
  `display.isWayland` switches backends; the WM's `wm.*` module is preferred when
  present; standalone Havel apps on X11 keep the FFI path. No regression for
  non-WM usage. Source: `docs/ARCHITECTURE_MAP.md`.
- 2026-12-08 [owner] Committed size flow: both, staged. The model subscribes to
  commits so `Window.width` stops reading 0; the model rect is deleted once the
  adapter path is verified. A stale-reading model never stays the primary
  source. Source: `docs/ARCHITECTURE_MAP.md`.
- 2026-12-08 [owner] `HavelLangStubs.cpp` is not a permanent file (already
  deleted in `38679b1`). Phase Two's first commit is the embed gate
  `test-havel-embed` (HavelEngine from an arbitrary non-Havel main, linking the
  three archives directly); it must print `embed test PASS` and exit 0 before
  any adapter work. Verified 2026-12-09: PASSES. Source:
  `docs/ARCHITECTURE_MAP.md`.
- 2026-12-12 [agent] Knowledge base storage: Git-tracked Markdown plus one
  machine-readable `tasks.json` registry under `.omp/knowledge/`. No external
  database. Writes use a `mkdir` lock and atomic `rename`. Rationale: works
  offline, reviewable in diffs, no OMP internals, no new service.
- 2026-12-12 [agent] Knowledge base authority: live repository evidence
  outranks `STATE.md`; `DECISIONS.md` is append-only; individual OMP transcripts
  are not canonical. Session files under `.omp/knowledge/sessions/` are
  selective summaries, not full transcripts.
- 2026-12-12 [agent] Coordination: live sessions own file claims in
  `tasks.json`. Main-session `edit`/`write`/mutating `bash` calls on another live
  session's claim are blocked by the project hook; subagents receive a warning.
  Manual `cli` claims are advisory. Claims expire after `KB_CLAIM_TTL_MS`
  (default 8h).
- 2026-12-12T08:07:35.463Z [verify-agent-a/verify-session-a] VERIFY-A-20261212: session A recorded a durable decision
- 2026-12-12T08:08:38.201Z [verify-agent-b/verify-session-b] VERIFY-B-20261212: session B retrieved the A record and recorded this update
- 2026-12-12T11:06:27.149Z [cli] Embedded Havel callbacks use the existing VM Scheduler/ExecutionEngine from the compositor frame loop; persistent hotkey goroutines replace synthetic C API globals. Main-script entry callables must carry their owning chunk because persistent callbacks can run first and change current_chunk.
- 2026-12-13T12:16:51.834Z [kb-maintainer/verification] Knowledge base integration must journal and write the handoff in agent_end, not session_shutdown: print mode never emits session_before_shutdown and session_shutdown has a 2s cap. session_shutdown only fire-and-forgets release of a main session's own claims.
- 2026-12-13T12:16:52.042Z [kb-maintainer/verification] Conflict blocking treats a different live session claim as hard. The agent identity must supply both sessionId and session because findConflicts/ownerMatches read session. The built-in edit tool payload is hashline (input: '@@:open <path> ...'), so path extraction must parse it; otherwise claims do not protect edits.
- 2026-12-14T00:21:43.699Z [cli] Owner approved the refreshed Phase Zero recovery map and selected Phase One native stability only. Preserve runtime/API/plugin migration boundaries while native startup, rendering, input, focus, and window lifecycle defects are addressed.
- 2026-12-14T04:35:31.077Z [cli] Module loading in the compositor embed verified 2026-12-14 (task module-load-proof): configure with HAVEL_ARCHIVE_DIR=/host/havel/build-debug (build-native plugins link the now-missing libffi.so.7); make havel-wm rc=0; unit binaries test-havel-embed, test-keybinding, test-window-rules, test-scene-graph, test-keybinding-manager, test-renderer-selection, test-app-icons (25/25), test-font (18/18) all rc=0; over havel_eval use compositor/sys/shell/ffi/window all load and the window module selects the havel-wm backend. Stale plugin ids need 'make havel_mod_ffi' in the monorepo build-debug (host id 0x8eab3987 vs stale plugin 0x7d27ddf3).
- 2026-12-14T09:49:19.262Z [cli] Native frame invariant: every successful scene-output commit must be followed by wlr_scene_output_send_frame_done, including normal, zoom, scale-reset, and capture paths. XWayland uses frame callbacks to throttle attachment of resized buffers.
- 2026-12-15T00:15:51.236Z [cli] Virtual keyboards must forward the compositor-updated XKB modifier state to the seat after every key press and release. wl_seat capabilities alone only creates the keyboard resource; it does not deliver Ctrl/Alt/Meta state.
- 2026-12-15T06:56:06.929Z [cli] Committed-size stage one is verified: XDG and XWayland surface commits update View::geom() without reconfiguring clients. Maximize/restore no longer requests 0x0. Keep the model rect; stage-two deletion remains unapproved and unverified.
- 2026-12-16T21:06:32.743Z [cli] Verification debt prevention: no test result enters persistent project state (STATE.md, HANDOFF, session notes) without an execution receipt recording the exact command, binary identity (build time + commit), exit status, PASS/FAIL/SKIP counts, and the terminal summary marker. A supervised process exiting 0 is NOT a suite completion; an absent summary line means INCONCLUSIVE. Never infer why a truncated run stopped. Never label a failing expectation stale without reading its assertion and the code path it asserts.
- 2026-12-17T15:06:34.211Z [cli] havel-wm VM ASAN heap-buffer-overflow (VM::getServiceRegistry <- VMApi::VMApi <- registerDefaultHostFunctions) after the 2026-12-17 00:38 rebuild: /host/havel/build-wm-embed/libhavel_lang.a was deleted by a concurrent process during/after the relink. Not a source defect: the same Server.cpp change was compiled into a binary whose harness run passed 160 checks. Any rebuild on a shared host must re-verify the embed archive exists (ar t lists members) before trusting a link.
- 2026-12-17T15:59:05.883Z [cli] CORRECTION (supersedes, does not delete) to the VM-ASAN root-cause note: the language-archive drift explanation was a HYPOTHESIS, not a demonstrated fact. Demonstrated facts only: (a) getServiceRegistry() is a trivial void* getter; ASAN reports READ of size 8 heap-buffer-overflow there, reached VMApi ctor <- registerDefaultHostFunctions <- VM::VM; (b) it reproduces on every isolated-HOME boot AND with the real HOME, but the acceptance harness boots the same binary family green (run 2: 160 passed incl. test-havel-embed); (c) /host/havel/build-wm-embed/libhavel_lang.a (the monolithic archive the 13:05 passing binary used) was deleted 12-17 00:38 and the arch-verifiable fallback (/host/havel/build-debug split archives) now links. Candidate mechanisms remain unverified: mixed VM class layouts between WM code compiled against live headers and the archives, or an ordering/allocation difference in how the harness boots vs a direct boot. Do not cite drift as established.
- 2026-12-17T19:32:17.429Z [cli] HAVEL-WM EMBED AUDIT (read-only, 2026-12-17): HavelHost owns one VM, created inside the C API (havel_newstate -> make_shared<VM> at havel_state.cpp:68-72; havel-wm reads the pointer via havel_cpp_vm at HavelHost.cpp:1548 into raw m_vm). Lifetime = shared_ptr inside HavelState, destroyed by havel_close (HavelHost.cpp:1520-1526); HavelHost never constructs a VM itself. Scheduler reached only via vm->setScheduler(&Scheduler::instance()) at HavelHost.cpp:1582-1583 and vm->getScheduler() at 1491, 1817-1818. Compositor host functions are registered through havel_pushcfunction_with_ctx (C API, HavelHost.cpp:1610-1781), which forwards into vm->registerHostFunction (havel_state.cpp:261-289) - the SAME VM host-function table registerDefaultHostFunctions populates (VM.cpp:165/225 called from VM ctor). No parallel VMApi/ServiceRegistry install: only one VMApi use at HavelHost.cpp:1572 for eager module plugins. getServiceRegistry() returns null in this embed (nothing in WM calls setServiceRegistry), so every VMApi ctor static_cast of nullptr occurs - live since registerDefaultHostFunctions runs on the VM ctor in the C-API path.
