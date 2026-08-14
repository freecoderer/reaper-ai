import { FormEvent, KeyboardEvent, useEffect, useRef, useState } from "react";
import { getStatus, getTurns, postChat, postRedo, postRetry, postUndo } from "./api";
import type { ChatResponse, ErrorPayload, ProductionPlan, ProjectSummary, StatusResponse, Turn } from "./types";

const HINTS = [
  "Set tempo to 92.",
  "Create a piano track.",
  "Create an 8-bar D major chord progression.",
  "Make it quieter.",
  "Make drums that fit this.",
  "Make the second chorus bigger.",
  "Undo that.",
];

function pretty(value: unknown): string {
  if (value == null) {
    return "No data yet.";
  }
  return JSON.stringify(value, null, 2);
}

function connectionClass(status: StatusResponse | null, busy: boolean): string {
  if (busy || status?.executing) {
    return "pill executing";
  }
  if (status?.connected) {
    return "pill connected";
  }
  return "pill disconnected";
}

function connectionLabel(status: StatusResponse | null, busy: boolean): string {
  if (busy || status?.executing) {
    return "Executing…";
  }
  if (status?.connected) {
    return status.version ? `Connected · ${status.version}` : "Connected";
  }
  return "Disconnected";
}

function userTextFor(path: string, payload: ChatResponse, utterance?: string): string | undefined {
  if (utterance) {
    return utterance;
  }
  if (path === "undo") {
    return "Undo";
  }
  if (path === "redo") {
    return "Redo";
  }
  return payload.utterance;
}

function intentsFor(turn: Turn): string {
  return (turn.plan?.intents ?? []).map((intent) => intent.type).join(", ");
}

export default function App() {
  const [status, setStatus] = useState<StatusResponse | null>(null);
  const [turns, setTurns] = useState<Turn[]>([]);
  const [draft, setDraft] = useState("");
  const [busy, setBusy] = useState(false);
  const [plan, setPlan] = useState<ProductionPlan | null>(null);
  const [result, setResult] = useState<unknown>(null);
  const [error, setError] = useState<ErrorPayload | null>(null);
  const [project, setProject] = useState<ProjectSummary | null>(null);
  const listRef = useRef<HTMLOListElement | null>(null);
  const projectView = project ?? status?.project ?? null;

  useEffect(() => {
    let cancelled = false;
    async function load() {
      try {
        const next = await getStatus();
        const history = await getTurns();
        if (cancelled) {
          return;
        }
        setStatus(next);
        setTurns(history);
        setPlan(next.lastPlan ?? null);
        setResult(next.lastResults && next.lastResults.length ? next.lastResults : null);
        setError(next.lastError ?? next.error ?? null);
        setProject(next.project ?? null);
      } catch (err) {
        if (!cancelled) {
          setStatus({ connected: false });
          setError({ code: "UI_ERROR", message: String(err) });
        }
      }
    }
    void load();
    const timer = window.setInterval(() => {
      if (busy) {
        return;
      }
      void getStatus()
        .then((next) => {
          setStatus(next);
          setProject(next.project ?? null);
          if (next.lastPlan) {
            setPlan(next.lastPlan);
          }
          if (next.lastResults && next.lastResults.length) {
            setResult(next.lastResults);
          }
          setError(next.lastError ?? next.error ?? null);
        })
        .catch(() => setStatus({ connected: false }));
    }, 2000);
    return () => {
      cancelled = true;
      window.clearInterval(timer);
    };
  }, [busy]);

  useEffect(() => {
    const node = listRef.current;
    if (node) {
      node.scrollTop = node.scrollHeight;
    }
  }, [turns]);

  async function run(action: () => Promise<ChatResponse>, path: string, utterance?: string) {
    if (busy) {
      return;
    }
    setBusy(true);
    try {
      const payload = await action();
      const user = userTextFor(path, payload, utterance);
      setTurns((current) => {
        const next = [...current];
        if (user) {
          next.push({ role: "user", status: "ok", utterance: user });
        }
        if (payload.turn) {
          next.push(payload.turn);
        } else if (payload.error) {
          next.push({ role: "assistant", status: "error", error: payload.error });
        }
        return next;
      });
      setPlan(payload.plan ?? null);
      setResult(payload.results ?? null);
      setError(payload.error ?? null);
      if (payload.project) {
        setProject(payload.project);
      }
      const nextStatus = await getStatus();
      setStatus(nextStatus);
      setProject(nextStatus.project ?? payload.project ?? null);
    } catch (err) {
      setError({ code: "UI_ERROR", message: String(err) });
    } finally {
      setBusy(false);
    }
  }

  function onSubmit(event: FormEvent) {
    event.preventDefault();
    const utterance = draft.trim();
    if (!utterance) {
      return;
    }
    setDraft("");
    void run(() => postChat(utterance), "chat", utterance);
  }

  function onComposerKey(event: KeyboardEvent<HTMLTextAreaElement>) {
    if (event.key === "Enter" && !event.shiftKey) {
      event.preventDefault();
      event.currentTarget.form?.requestSubmit();
    }
  }

  return (
    <>
      <header className="top">
        <div className="brand">
          <span className="mark" aria-hidden="true" />
          <div>
            <h1>reaper-ai</h1>
            <p className="tag">Natural-language production · REAPER stays the editor</p>
          </div>
        </div>
        <div className="top-actions">
          <div className={connectionClass(status, busy)} role="status">
            {connectionLabel(status, busy)}
          </div>
          <button type="button" className="ghost" disabled={busy} onClick={() => void run(postUndo, "undo")}>
            Undo
          </button>
          <button type="button" className="ghost" disabled={busy} onClick={() => void run(postRedo, "redo")}>
            Redo
          </button>
          <button type="button" className="ghost" disabled={busy} onClick={() => void run(postRetry, "retry")}>
            Retry
          </button>
        </div>
      </header>
      <main className="layout">
        <section className="chat-panel" aria-label="Conversation">
          <ol className="turns" ref={listRef}>
            {turns.length === 0 ? (
              <li className="empty">Send an instruction. REAPER executes through Command IR.</li>
            ) : (
              turns.map((turn, index) => (
                <li
                  key={turn.id ?? `${turn.role}-${index}`}
                  className={`turn ${turn.role}${turn.status === "error" ? " error" : ""}`}
                >
                  <div className="meta">
                    {turn.role === "user" ? "You" : turn.status === "error" ? "Error" : "Agent"}
                  </div>
                  <p>
                    {turn.role === "user"
                      ? turn.utterance
                      : turn.error
                        ? `${turn.error.code}: ${turn.error.message}`
                        : turn.plan?.plan || "Done."}
                  </p>
                  {turn.role === "assistant" && !turn.error && intentsFor(turn) ? (
                    <div className="plan-line">{intentsFor(turn)}</div>
                  ) : null}
                </li>
              ))
            )}
          </ol>
          <form className="composer" onSubmit={onSubmit}>
            <label className="sr-only" htmlFor="utterance">
              Instruction
            </label>
            <textarea
              id="utterance"
              rows={2}
              value={draft}
              placeholder="Set tempo to 92."
              onChange={(event) => setDraft(event.target.value)}
              onKeyDown={onComposerKey}
            />
            <div className="composer-row">
              <div className="hints">
                {HINTS.map((hint) => (
                  <button key={hint} type="button" className="hint" onClick={() => setDraft(hint)}>
                    {hint}
                  </button>
                ))}
              </div>
              <button type="submit" id="send" className="primary" disabled={busy}>
                Send
              </button>
            </div>
          </form>
        </section>
        <aside className="side" aria-label="Session">
          <section>
            <h2>Project</h2>
            {projectView ? (
              <div className="card">
                <p className="kicker">
                  {projectView.tempo ?? "—"} BPM · {projectView.timeSignature || "4/4"}
                </p>
                <div>
                  {projectView.transport?.playing ? "playing" : "stopped"} · {projectView.trackCount} tracks
                </div>
                {projectView.tracks.length > 0 ? (
                  <ul className="tracks">
                    {projectView.tracks.map((track) => (
                      <li className="track-row" key={track.id ?? track.name}>
                        <span>{track.name || track.id || "Track"}</span>
                        <span>{track.itemCount} items</span>
                      </li>
                    ))}
                  </ul>
                ) : null}
                {projectView.sections.length > 0 ? (
                  <ul className="tracks">
                    {projectView.sections.map((section) => (
                      <li className="section-row" key={section.id ?? section.name}>
                        <span>{section.name || section.type}</span>
                        <span>{section.lengthBars != null ? `${section.lengthBars} bars` : ""}</span>
                      </li>
                    ))}
                  </ul>
                ) : null}
              </div>
            ) : (
              <div className="card muted">Waiting for REAPER…</div>
            )}
          </section>
          <section>
            <h2>Plan</h2>
            <pre className="card code">{plan ? pretty(plan) : "No plan yet."}</pre>
          </section>
          <section>
            <h2>Result</h2>
            <pre className="card code">{result ? pretty(result) : "No result yet."}</pre>
          </section>
          {error ? (
            <section>
              <h2>Error</h2>
              <div className="card error" role="alert">
                {error.code}: {error.message}
              </div>
            </section>
          ) : null}
        </aside>
      </main>
    </>
  );
}
