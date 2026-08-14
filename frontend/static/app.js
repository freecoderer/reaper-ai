(() => {
  const HINTS = [
    "Set tempo to 92.",
    "Create a piano track.",
    "Create an 8-bar D major chord progression.",
    "Make it quieter.",
    "Make drums that fit this.",
    "Make the second chorus bigger.",
    "Undo that.",
  ];

  const turnsEl = document.getElementById("turns");
  const projectEl = document.getElementById("project");
  const planEl = document.getElementById("plan");
  const resultEl = document.getElementById("result");
  const errorEl = document.getElementById("error");
  const errorSection = document.getElementById("error-section");
  const connectionEl = document.getElementById("connection");
  const form = document.getElementById("composer");
  const input = document.getElementById("utterance");
  const sendBtn = document.getElementById("send");
  const hintsEl = document.getElementById("hints");

  let busy = false;
  let lastPlan = null;
  let lastResult = null;

  function pretty(value) {
    if (value == null) {
      return "—";
    }
    return JSON.stringify(value, null, 2);
  }

  async function api(path, options) {
    const response = await fetch(path, {
      headers: { Accept: "application/json", ...(options && options.headers) },
      ...options,
    });
    const text = await response.text();
    let payload = {};
    try {
      payload = text ? JSON.parse(text) : {};
    } catch (err) {
      throw new Error(`Invalid JSON from ${path}`);
    }
    return payload;
  }

  function setConnection(status) {
    const connected = Boolean(status.connected);
    const executing = Boolean(status.executing) || busy;
    connectionEl.className = "pill";
    if (executing) {
      connectionEl.classList.add("executing");
      connectionEl.textContent = "Executing…";
      return;
    }
    if (connected) {
      const version = status.version ? ` · ${status.version}` : "";
      connectionEl.classList.add("connected");
      connectionEl.textContent = `Connected${version}`;
      return;
    }
    connectionEl.classList.add("disconnected");
    connectionEl.textContent = "Disconnected";
  }

  function renderProject(project) {
    if (!project) {
      projectEl.className = "card muted";
      projectEl.textContent = "Waiting for REAPER…";
      return;
    }
    const transport = project.transport || {};
    const transportLabel = transport.playing ? "playing" : "stopped";
    const tracks = (project.tracks || [])
      .map(
        (track) =>
          `<li class="track-row"><span>${escapeHtml(track.name || track.id || "Track")}</span><span>${track.itemCount || 0} items</span></li>`,
      )
      .join("");
    const sections = (project.sections || [])
      .map((section) => {
        const bars = section.lengthBars != null ? `${section.lengthBars} bars` : "";
        return `<li class="section-row"><span>${escapeHtml(section.name || section.type || "Section")}</span><span>${escapeHtml(bars)}</span></li>`;
      })
      .join("");
    projectEl.className = "card";
    projectEl.innerHTML = `
      <p class="kicker">${escapeHtml(String(project.tempo ?? "—"))} BPM · ${escapeHtml(project.timeSignature || "4/4")}</p>
      <div>${escapeHtml(transportLabel)} · ${project.trackCount || 0} tracks</div>
      ${tracks ? `<ul class="tracks">${tracks}</ul>` : ""}
      ${sections ? `<ul class="tracks">${sections}</ul>` : ""}
    `;
  }

  function renderPlan(plan) {
    lastPlan = plan || lastPlan;
    planEl.textContent = lastPlan ? pretty(lastPlan) : "No plan yet.";
  }

  function renderResult(result) {
    lastResult = result || lastResult;
    resultEl.textContent = lastResult ? pretty(lastResult) : "No result yet.";
  }

  function renderError(error) {
    if (!error) {
      errorSection.hidden = true;
      errorEl.textContent = "";
      return;
    }
    errorSection.hidden = false;
    errorEl.textContent = `${error.code || "ERROR"}: ${error.message || ""}`;
  }

  function escapeHtml(value) {
    return String(value)
      .replace(/&/g, "&amp;")
      .replace(/</g, "&lt;")
      .replace(/>/g, "&gt;")
      .replace(/"/g, "&quot;");
  }

  function addTurn(turn) {
    const empty = turnsEl.querySelector(".empty");
    if (empty) {
      empty.remove();
    }
    const item = document.createElement("li");
    const role = turn.role || "assistant";
    item.className = `turn ${role}${turn.status === "error" ? " error" : ""}`;
    const meta = document.createElement("div");
    meta.className = "meta";
    meta.textContent = role === "user" ? "You" : turn.status === "error" ? "Error" : "Agent";
    const body = document.createElement("p");
    if (role === "user") {
      body.textContent = turn.utterance || "";
    } else if (turn.error) {
      body.textContent = `${turn.error.code}: ${turn.error.message}`;
    } else {
      const intents = ((turn.plan && turn.plan.intents) || []).map((intent) => intent.type).join(", ");
      body.textContent = (turn.plan && turn.plan.plan) || "Done.";
      if (intents) {
        const line = document.createElement("div");
        line.className = "plan-line";
        line.textContent = intents;
        item.append(meta, body, line);
        turnsEl.append(item);
        turnsEl.scrollTop = turnsEl.scrollHeight;
        return;
      }
    }
    item.append(meta, body);
    turnsEl.append(item);
    turnsEl.scrollTop = turnsEl.scrollHeight;
  }

  function ensureEmptyState() {
    if (turnsEl.children.length === 0) {
      const empty = document.createElement("li");
      empty.className = "empty";
      empty.textContent = "Send an instruction. REAPER executes through Command IR.";
      turnsEl.append(empty);
    }
  }

  async function refresh() {
    const status = await api("/api/status");
    setConnection(status);
    renderProject(status.project);
    renderPlan(status.lastPlan);
    renderResult(status.lastResults && status.lastResults.length ? status.lastResults : null);
    renderError(status.lastError);
    return status;
  }

  async function loadTurns() {
    const payload = await api("/api/turns");
    turnsEl.innerHTML = "";
    const turns = payload.turns || [];
    if (!turns.length) {
      ensureEmptyState();
      return;
    }
    turns.forEach(addTurn);
  }

  async function runAction(path, body) {
    if (busy) {
      return;
    }
    busy = true;
    sendBtn.disabled = true;
    setConnection({ connected: true, executing: true });
    try {
      const payload = await api(path, {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: body ? JSON.stringify(body) : "{}",
      });
      const userText =
        (body && body.utterance) ||
        (path === "/api/undo" ? "Undo" : null) ||
        (path === "/api/redo" ? "Redo" : null) ||
        payload.utterance;
      if (payload.turn) {
        if (userText) {
          addTurn({ role: "user", utterance: userText, status: "ok" });
        }
        addTurn(payload.turn);
      } else if (payload.error) {
        addTurn({ role: "assistant", status: "error", error: payload.error });
      }
      renderPlan(payload.plan);
      renderResult(payload.results);
      renderError(payload.error);
      await refresh();
    } catch (err) {
      renderError({ code: "UI_ERROR", message: String(err) });
    } finally {
      busy = false;
      sendBtn.disabled = false;
      await refresh();
    }
  }

  form.addEventListener("submit", (event) => {
    event.preventDefault();
    const utterance = input.value.trim();
    if (!utterance) {
      return;
    }
    input.value = "";
    runAction("/api/chat", { utterance });
  });

  input.addEventListener("keydown", (event) => {
    if (event.key === "Enter" && !event.shiftKey) {
      event.preventDefault();
      form.requestSubmit();
    }
  });

  document.getElementById("undo").addEventListener("click", () => runAction("/api/undo"));
  document.getElementById("redo").addEventListener("click", () => runAction("/api/redo"));
  document.getElementById("retry").addEventListener("click", () => runAction("/api/retry"));

  HINTS.forEach((hint) => {
    const button = document.createElement("button");
    button.type = "button";
    button.className = "hint";
    button.textContent = hint;
    button.addEventListener("click", () => {
      input.value = hint;
      input.focus();
    });
    hintsEl.append(button);
  });

  ensureEmptyState();
  refresh().then(loadTurns).catch((err) => {
    renderError({ code: "UI_ERROR", message: String(err) });
    setConnection({ connected: false });
  });
  setInterval(() => {
    if (!busy) {
      refresh().catch(() => setConnection({ connected: false }));
    }
  }, 2000);
})();
