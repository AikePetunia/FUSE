import fs from "node:fs";
import path from "node:path";
import { execFile } from "node:child_process";
import config from "./config.mjs";

const { MOUNT, EVENTS_FILE, READER_BIN, MAX_CLUSTERS } = config;

// Eventos + archivos borrados con su estado estimado
export async function getEventsPayload() {
  const events = await readEvents();
  return { events, deleted: deletedFiles(events) };
}

export function isLogAvailable() {
  return fs.existsSync(EVENTS_FILE);
}

// Ejecuta  y lee audit_reader.c para parsear a json para que sea legible.
function readEvents() {
  return new Promise((resolve, reject) => {
    execFile(READER_BIN, ["--json", EVENTS_FILE], { maxBuffer: 64 * 1024 * 1024 },
      (err, stdout, stderr) => {
        if (err) return reject(new Error((stderr || err.message).trim()));
        try {
          resolve(JSON.parse(stdout));
        } catch (e) {
          reject(new Error("audit_reader devolvió JSON inválido: " + e.message));
        }
      });
  });
}

// Un archivo está "borrado" si su último evento es un UNLINK.
// Para cada uno estima si se puede recuperar, con el mismo criterio que fat-fuse.
function deletedFiles(events) {
  const lastByPath = new Map();
  events.forEach((ev, idx) => lastByPath.set(ev.path, idx));

  const result = [];
  for (const [p, idx] of lastByPath) {
    if (events[idx].op === "UNLINK") result.push(estimateRecovery(events, idx));
  }
  return result;
}

// Asigna un estado a un archivo borrado: "ok", "exists" o "bad".
function estimateRecovery(events, unlinkIdx) {
  const ev = events[unlinkIdx];
  const item = {
    path: ev.path,
    eventId: ev.id,
    fileSize: ev.fileSize,
    clusters: ev.clusters,
  };

  if (fs.existsSync(path.join(MOUNT, ev.path))) {
    return { ...item, state: "exists" };
  }
  if (ev.clusters.length === 0) {
    return bad(item, "El evento no tiene cadena de clusters");
  }
  if (ev.clusters.length >= MAX_CLUSTERS) {
    return bad(item, `Cadena incompleta (más de ${MAX_CLUSTERS} clusters)`);
  }

  const collision = findCollision(events, unlinkIdx);
  if (collision) {
    const { cluster, op, path: other, eventId } = collision;
    return bad(item, `El cluster ${cluster} lo usó ${op} ${other} (#${eventId})`, collision);
  }
  return { ...item, state: "ok" };
}

function bad(item, reason, collision) {
  return collision
    ? { ...item, state: "bad", reason, collision }
    : { ...item, state: "bad", reason };
}

function findCollision(events, unlinkIdx) {
  const chain = new Set(events[unlinkIdx].clusters);

  for (let j = unlinkIdx + 1; j < events.length; j++) {
    const later = events[j];
    const hit = clustersUsedBy(later).find((c) => chain.has(c));
    if (hit !== undefined) {
      return { eventId: later.id, op: later.op, path: later.path, cluster: hit };
    }
  }
  return null;
}

function clustersUsedBy(ev) {
  if (ev.op === "WRITE") return ev.clusters;
  if (ev.op === "MKDIR") return ev.clusters.slice(0, 1);
  return [];
}
