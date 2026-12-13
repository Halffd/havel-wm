// @ts-nocheck
/**
 * Project knowledge base integration for OMP.
 *
 * Discovered from `.omp/hooks/pre/kb.ts`. It does four things:
 *   1. injects a compact shared-knowledge brief once per session;
 *   2. journals a selective session summary at each agent_end;
 *   3. refuses/annotates edits to files claimed by another live session;
 *   4. writes the handoff and session index before the session exits.
 *
 * The storage/coordination implementation is `.omp/scripts/kb-core.mjs`,
 * shared with the `kb` CLI (`.omp/scripts/kb.mjs`).
 */

import type { ExtensionAPI } from "@oh-my-pi/pi-coding-agent";
import {
  KB_DIR,
  ROOT,
  buildBrief,
  commandMayMutate,
  commandMentionsFiles,
  extractToolPaths,
  findConflicts,
  heartbeatOwned,
  loadRegistry,
  recordSession,
  releaseSessionOwnership,
  taskIsFresh,
  writeHandoff,
  writeSessionsIndex,
} from "../../scripts/kb-core.mjs";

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

function warn(pi, message, details) {
  try {
    pi.logger?.warn?.(`[project-kb] ${message}`, details);
  } catch {
    // Logging must never break a session.
  }
}

function identityOf(ctx) {
  let sessionId = "unknown";
  try {
    sessionId = ctx.sessionManager?.getSessionId?.() || "unknown";
  } catch {
    sessionId = "unknown";
  }
  const agent =
    process.env.OMP_AGENT_NAME ||
    process.env.KB_AGENT ||
    `omp-${String(sessionId).replace(/[^A-Za-z0-9]/g, "").slice(0, 8) || "unknown"}`;
  return {
    sessionId,
    // findConflicts()/ownerMatches() read `session`; keep both names in sync.
    session: sessionId,
    agent,
    kind: ctx.agent?.kind || "main",
  };
}

function modelOf(ctx) {
  const model = ctx.model;
  if (!model) return "unknown";
  return model.id || model.name || model.displayName || "unknown";
}

function claimHint(identity) {
  return (
    `node .omp/scripts/kb.mjs claim --task <id> --title "<title>" ` +
    `--agent ${identity.agent} --session ${identity.sessionId} --files <comma-separated>`
  );
}

function conflictText(conflicts, identity) {
  const lines = conflicts.map(conflict =>
    conflict.hard
      ? `- HARD: ${conflict.file} is claimed by ${conflict.agent} (session ${conflict.session}) for task ${conflict.task} "${conflict.title}".`
      : `- advisory: ${conflict.file} is claimed by ${conflict.agent} (session ${conflict.session}) for task ${conflict.task} "${conflict.title}".`,
  );
  return [
    "Project KB ownership conflict.",
    ...lines,
    `Your identity: agent=${identity.agent} session=${identity.sessionId}.`,
    "Do not overwrite another live session's claim. Release it explicitly:",
    "  node .omp/scripts/kb.mjs release --task <id> --agent <agent> --session <session>",
    "Or claim the file for your own task:",
    `  ${claimHint(identity)}`,
  ].join("\n");
}

function buildBootstrap(identity, brief) {
  if (identity.kind === "sub") {
    return [
      "Project KB (subagent note).",
      `Identity: agent=${identity.agent} session=${identity.sessionId}.`,
      `Shared state lives in ${ROOT}/.omp/knowledge.`,
      "Before editing, run `node .omp/scripts/kb.mjs check --files <paths> --agent " +
        `${identity.agent} --session ${identity.sessionId}\` and do not edit files claimed by another live session.`,
      "Record durable findings with `node .omp/scripts/kb.mjs decision --text \"...\"` only when the parent asked you to.",
    ].join("\n");
  }
  return [
    `Project KB bootstrap for this session.`,
    `Identity: agent=${identity.agent} session=${identity.sessionId}.`,
    `Bootstrap hint: ${claimHint(identity)}`,
    "",
    brief,
  ].join("\n");
}

export default function (pi: ExtensionAPI) {
  let injected = false;
  let startedAt = new Date().toISOString();
  let lastMessages = [];
  let shutdownDone = false;

  const snapshot = async (ctx, messages, withHandoff) => {
    const identity = identityOf(ctx);
    if (!messages.length) return identity;
    await recordSession({
      sessionId: identity.sessionId,
      agent: identity.agent,
      kind: identity.kind,
      cwd: ctx.cwd,
      model: modelOf(ctx),
      messages,
      startedAt,
      updatedAt: new Date().toISOString(),
    });
    if (withHandoff && identity.kind === "main") {
      await writeHandoff({
        sessionId: identity.sessionId,
        agent: identity.agent,
        kind: identity.kind,
        cwd: ctx.cwd,
        model: modelOf(ctx),
        messages,
        startedAt,
      });
    }
    await writeSessionsIndex();
    return identity;
  };

  pi.on("session_start", async (_event, ctx) => {
    startedAt = new Date().toISOString();
    injected = false;
    shutdownDone = false;
  });

  pi.on("before_agent_start", async (_event, ctx) => {
    if (injected) return;
    injected = true;
    const identity = identityOf(ctx);
    try {
      const brief = identity.kind === "main" ? await buildBrief() : "";
      return {
        message: {
          customType: "project-kb-bootstrap",
          content: buildBootstrap(identity, brief),
          display: false,
          attribution: "agent",
        },
      };
    } catch (error) {
      warn(pi, "bootstrap injection failed", { error: String(error) });
      return undefined;
    }
  });

  pi.on("tool_call", async (event, ctx) => {
    const name = String(event.toolName || "");
    const input = event.input && typeof event.input === "object" ? event.input : {};
    const identity = identityOf(ctx);
    let files = [];
    try {
      if (mutatingTools.has(name)) files = extractToolPaths(name, input);
      if (name === "bash" && typeof input.command === "string" && commandMayMutate(input.command)) {
        const registry = await loadRegistry();
        const claimed = Object.values(registry.tasks || {})
          .filter(task => taskIsFresh(task))
          .flatMap(task => task.files || []);
        files = commandMentionsFiles(input.command, claimed);
      }
    } catch (error) {
      warn(pi, "conflict extraction failed", { error: String(error) });
      return undefined;
    }
    if (!files.length) return undefined;
    try {
      const registry = await loadRegistry();
      const conflicts = findConflicts(registry, files, identity);
      if (!conflicts.length) return undefined;
      const text = conflictText(conflicts, identity);
      const hard = conflicts.some(conflict => conflict.hard);
      // Blocking is limited to main sessions so a parent's claim does not
      // strand its own subagents. Subagents still receive the warning.
      if (hard && identity.kind === "main" && process.env.KB_CONFLICT_MODE !== "warn") {
        return { block: true, reason: text };
      }
      return { additionalContext: text };
    } catch (error) {
      warn(pi, "conflict check failed", { error: String(error) });
      return undefined;
    }
  });

  pi.on("agent_end", async (event, ctx) => {
    const messages = Array.isArray(event.messages) ? event.messages : [];
    if (messages.length) lastMessages = messages;
    try {
      // agent_end has the generic handler budget, unlike session_shutdown
      // (2s), so all journal/handoff/index work happens here. Print mode
      // sessions never emit session_before_shutdown.
      const identity = await snapshot(ctx, messages, true);
      await heartbeatOwned(identity.sessionId, identity.agent);
    } catch (error) {
      warn(pi, "agent_end journal failed", { error: String(error) });
    }
  });

  pi.on("session_before_shutdown", async (_event, ctx) => {
    try {
      await snapshot(ctx, lastMessages, true);
    } catch (error) {
      warn(pi, "pre-shutdown snapshot failed", { error: String(error) });
    }
  });

  pi.on("session_shutdown", async (_event, ctx) => {
    // Notification-only teardown with a hard 2-second budget. The summary and
    // handoff were written at agent_end; here we only drop this session's
    // claims so a finished session cannot deadlock another.
    if (shutdownDone) return;
    shutdownDone = true;
    // Never await here: this event has a hard 2s cap and filesystem latency
    // on network mounts can exceed it. Claims are bounded by KB_CLAIM_TTL_MS
    // and `kb gc` cleans up anything this best-effort release misses.
    const identity = identityOf(ctx);
    if (identity.kind === "main") {
      void releaseSessionOwnership(identity.sessionId).catch(error => {
        warn(pi, "shutdown release failed", { error: String(error) });
      });
    }
  });
}
