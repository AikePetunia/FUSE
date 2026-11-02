// Front del visualizador: pide los eventos al servidor cada POLL_MS
// y dibuja timeline, contadores y archivos borrados.

const POLL_MS = 2000;
const OPS = ["WRITE", "UNLINK", "MKDIR", "RMDIR"];

const state = {
  events: [],
  deleted: [],
  filter: "all",
  search: "",
  signature: "",   // para no redibujar si no cambió nada
};

const $ = (id) => document.getElementById(id);

// ---------- helpers de DOM ----------
function el(tag, attrs = {}, children = []) {
  const node = document.createElement(tag);
  for (const [k, v] of Object.entries(attrs)) {
    if (k === "class") node.className = v;
    else if (k === "text") node.textContent = v;
    else if (v !== undefined && v !== null) node.setAttribute(k, v);
  }
  for (const child of [].concat(children)) {
    if (child == null) continue;
    node.append(child instanceof Node ? child : document.createTextNode(String(child)));
  }
  return node;
}

function opClass(op) {
  return "op-" + op.toLowerCase();
}

function badge(op) {
  return el("span", { class: `badge ${opClass(op)}`, text: op });
}

function clusterList(clusters, hits = new Set()) {
  return el("span", { class: "clusters" },
    clusters.map((c) => el("span", { class: hits.has(c) ? "is-hit" : "", text: c })));
}

function formatDate(ts) {
  const d = new Date(ts * 1000);
  const pad = (n) => String(n).padStart(2, "0");
  return `${d.getFullYear()}-${pad(d.getMonth() + 1)}-${pad(d.getDate())} ` +
         `${pad(d.getHours())}:${pad(d.getMinutes())}:${pad(d.getSeconds())}`;
}

function detail(label, value) {
  return el("div", {}, [el("dt", { text: label }), el("dd", {}, [value])]);
}

// Clusters a resaltar en cada evento: los involucrados en colisiones.
function collisionHits() {
  const hits = new Map(); // eventId -> Set(clusters)
  const add = (id, c) => {
    if (!hits.has(id)) hits.set(id, new Set());
    hits.get(id).add(c);
  };
  for (const f of state.deleted) {
    if (f.collision) {
      add(f.eventId, f.collision.cluster);
      add(f.collision.eventId, f.collision.cluster);
    }
  }
  return hits;
}

// ---------- render ----------
function renderStats() {
  $("stat-total").textContent = state.events.length;
  for (const op of OPS) {
    $("stat-" + op.toLowerCase()).textContent =
      state.events.filter((e) => e.op === op).length;
  }
}

function renderEvent(ev, hits) {
  const h = hits.get(ev.id) || new Set();
  const details = [];
  if (ev.op === "WRITE") {
    details.push(detail("offset", ev.offset), detail("size", ev.size),
                 detail("clusters", clusterList(ev.clusters, h)));
  } else if (ev.op === "MKDIR") {
    details.push(detail("cluster", clusterList(ev.clusters.slice(0, 1), h)),
                 detail("padre", ev.parent));
  } else {
    if (ev.op === "UNLINK") details.push(detail("size", ev.fileSize));
    details.push(detail("padre", ev.parent),
                 detail("cadena", clusterList(ev.clusters, h)));
  }

  return el("li", { class: `event ${opClass(ev.op)}`, "data-op": ev.op }, [
    el("span", { class: "event-dot", "aria-hidden": "true" }),
    el("div", { class: "event-body" }, [
      el("div", { class: "event-head" }, [
        badge(ev.op),
        el("code", { class: "path", text: ev.path || "(sin path)" }),
        el("span", { class: "event-id", text: "#" + ev.id }),
      ]),
      el("div", { class: "event-meta" }, [
        el("time", { text: formatDate(ev.timestamp) }),
        el("span", { text: ev.user || "—" }),
      ]),
      el("dl", { class: "event-details" }, details),
    ]),
  ]);
}

function renderTimeline() {
  const hits = collisionHits();
  const q = state.search.toLowerCase();
  const visible = state.events
    .filter((e) => state.filter === "all" || e.op === state.filter)
    .filter((e) => !q || e.path.toLowerCase().includes(q))
    .slice()
    .reverse(); // más nuevos arriba

  $("timeline").replaceChildren(...visible.map((ev) => renderEvent(ev, hits)));
  $("timeline-empty").hidden = visible.length > 0;
}

const STATE_LABEL = {
  ok: ["Parece recuperable", "state-ok"],
  bad: ["No recuperable", "state-bad"],
  exists: ["Ya existe", "state-warn"],
};

function renderDeleted() {
  const items = state.deleted.slice().reverse().map((f) => {
    const [label, cls] = STATE_LABEL[f.state] || ["?", "state-warn"];
    const hits = f.collision ? new Set([f.collision.cluster]) : new Set();

    // Solo los "bad" traen un motivo; "ok" y "exists" muestran tamaño y cadena.
    const meta = f.state === "bad"
      ? el("p", { class: "deleted-meta" }, [
          f.reason,
          f.clusters.length ? el("br") : null,
          f.clusters.length ? clusterList(f.clusters, hits) : null,
        ])
      : el("p", { class: "deleted-meta" },
          [`${f.fileSize} bytes · cadena `, clusterList(f.clusters)]);

    const button = el("button", {
      class: f.state === "ok" ? "btn btn-primary" : "btn",
      "data-path": f.path,
      text: "Restaurar",
    });
    // Si el server estima que no se puede, igual dejamos intentarlo solo si es "ok".
    button.disabled = f.state !== "ok";

    return el("li", { class: "deleted" }, [
      el("div", { class: "deleted-head" }, [
        el("code", { class: "path", text: f.path }),
        el("span", { class: `state ${cls}`, text: label }),
      ]),
      meta,
      button,
    ]);
  });

  $("deleted-list").replaceChildren(...items);
  $("deleted-empty").hidden = items.length > 0;
}

function renderAll() {
  renderStats();
  renderTimeline();
  renderDeleted();
}

// ---------- estado de conexión ----------
function setStatus(ok, text) {
  $("status").classList.toggle("is-offline", !ok);
  $("status-text").textContent = text;
  if (ok) $("last-update").textContent = new Date().toLocaleTimeString();
}

// ---------- datos ----------
// Pide JSON a la API. Un 404 casi siempre significa que la página no la sirve
// server.js (por ejemplo, abierta con Live Server o como archivo local).
async function getJSON(url) {
  const res = await fetch(url);
  if (res.status === 404) {
    throw new Error("La API no responde (404). Abrí la página desde http://localhost:3000 (npm start)");
  }
  const body = await res.json();
  if (!res.ok) throw new Error(body.error || res.statusText);
  return body;
}

// Devuelve true si pudo leer los eventos (lo usa el polling para espaciar los reintentos).
async function load() {
  try {
    const body = await getJSON("/api/events");

    const signature = JSON.stringify(body);
    setStatus(true, `Montado · ${body.events.length} eventos`);
    if (signature === state.signature) return true;

    state.signature = signature;
    state.events = body.events;
    state.deleted = body.deleted;
    renderAll();
    return true;
  } catch (err) {
    setStatus(false, err.message || "Sin conexión");
    return false;
  }
}

function showResult(kind, title, message) {
  const box = $("restore-result");
  box.className = `result result-${kind}`;
  $("restore-title").textContent = title;
  $("restore-message").textContent = message;
  box.hidden = false;
}

async function restore(path, button) {
  button.disabled = true;
  button.classList.add("is-loading");
  button.textContent = "Restaurando…";
  try {
    const res = await fetch("/api/restore", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ path }),
    });
    const body = await res.json();
    if (!body.ok) showResult("bad", "No se pudo restaurar", body.message);
    else if (body.inRoot) showResult("warn", "Restaurado en /", body.message);
    else showResult("ok", "Restaurado", body.message);

    // El server ya devuelve el log actualizado (convertido a JSON por audit_reader)
    if (body.events) {
      state.events = body.events;
      state.deleted = body.deleted;
      state.signature = "";
      renderAll();
    }
  } catch (err) {
    showResult("bad", "Error de conexión", err.message);
  }
  await load();
}

// ---------- log de la terminal de fat-fuse ----------
const LOG_POLL_MS = 1000;
const LOG_DOM_MAX = 800;
const logState = { since: 0, filter: "" };

function logLineClass(text) {
  if (/colisi[oó]n|error|fallo|failed/i.test(text)) return "log-bad";
  if (/restore|restaurad/i.test(text)) return "log-ok";
  if (text.startsWith("[server]")) return "log-server";
  return "";
}

function matchesLogFilter(text) {
  return !logState.filter || text.toLowerCase().includes(logState.filter);
}

function appendLog(lines) {
  const box = $("log");
  const atBottom = box.scrollHeight - box.scrollTop - box.clientHeight < 30;

  for (const { text } of lines) {
    const line = el("div", { class: "log-line " + logLineClass(text), text });
    line.hidden = !matchesLogFilter(text);
    box.append(line);
  }
  while (box.childElementCount > LOG_DOM_MAX) box.firstElementChild.remove();
  if (atBottom) box.scrollTop = box.scrollHeight;
  $("log-empty").hidden = box.childElementCount > 0;
}

async function loadLog() {
  try {
    const body = await getJSON("/api/log?since=" + logState.since);
    $("log-source").textContent = body.source;
    if (body.lines.length) {
      appendLog(body.lines);
      logState.since = body.last;
    }
    return true;
  } catch {
    // sin conexión: lo indica el estado de arriba
    return false;
  }
}

$("log-filter").addEventListener("input", (e) => {
  logState.filter = e.target.value.trim().toLowerCase();
  for (const line of $("log").children) line.hidden = !matchesLogFilter(line.textContent);
});

$("log-clear").addEventListener("click", () => {
  $("log").replaceChildren();
  $("log-empty").hidden = false;
});

// ---------- eventos de la UI ----------
$("filters").addEventListener("click", (e) => {
  const chip = e.target.closest(".chip");
  if (!chip) return;
  state.filter = chip.dataset.op;
  for (const c of $("filters").querySelectorAll(".chip")) {
    const active = c === chip;
    c.classList.toggle("is-active", active);
    c.setAttribute("aria-pressed", String(active));
  }
  renderTimeline();
});

$("search").addEventListener("input", (e) => {
  state.search = e.target.value.trim();
  renderTimeline();
});

$("deleted-list").addEventListener("click", (e) => {
  const button = e.target.closest("button[data-path]");
  if (button && !button.disabled) restore(button.dataset.path, button);
});

// Polling: mientras la API responde, consulta cada `delay` ms.
// Si falla, espacia los reintentos (x2 cada vez, hasta MAX_RETRY_MS) para no
// llenar la consola de errores; apenas vuelve a responder, retoma el ritmo normal.
const MAX_RETRY_MS = 15000;

function poll(fn, delay) {
  let wait = delay;
  const tick = async () => {
    const ok = await fn();
    wait = ok ? delay : Math.min(wait * 2, MAX_RETRY_MS);
    setTimeout(tick, wait);
  };
  tick();
}

poll(load, POLL_MS);
poll(loadLog, LOG_POLL_MS);
