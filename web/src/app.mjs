// Endpoints HTTP del visualizador.
// - GET  /api/status   -> si el filesystem está montado
// - GET  /api/events   -> events.bin convertido a JSON por audit_reader + archivos borrados con su estado estimado
// - POST /api/restore  -> ejecuta ./restore <montaje> <path> y devuelve los eventos actualizados
// - GET  /api/log      -> salida de la terminal de fat-fuse (DEBUG)

import express from "express";
import path from "node:path";
import { fileURLToPath } from "node:url";

// config (es un obj) para el back. Las rutas son hardcodeadas, es probable que falle según la pc en la que corre el back.
import config from "./config.mjs";

// lee el log de auditoría.
// El events.bin es convertido a JSON en audit_reader.C
// acá solo se ejecuta y se estima qué archivos borrados se pueden recuperar.
import { getEventsPayload, isLogAvailable } from "./audit.mjs";

// Ejecuta ./restore `montaje` `path` a fat-fuse recuperar un archivo.
import { restoreFile, isValidPath } from "./restore.mjs";

// Captura de la terminal de fat-fuse (los DEBUG): el server lanza fat-fuse y guarda su salida.
import { getLog, getLogSource } from "./fuseLog.mjs";

const { ROOT, MOUNT, EVENTS_FILE, ATTR_CACHE_MS } = config;

export function createApp() {
  const app = express();
  app.use(express.json({ limit: "4kb" }));
  app.use(express.static(fileURLToPath(new URL("../public", import.meta.url))));

  app.get("/api/status", getStatus);
  app.get("/api/events", getEvents);
  app.post("/api/restore", postRestore);
  app.get("/api/log", getLogLines);

  return app;
}

function getStatus(req, res) {
  const rel = path.relative(ROOT, MOUNT);
  res.json({
    mounted: isLogAvailable(),
    mount: rel.startsWith("..") ? MOUNT : rel || ".",
    logSource: getLogSource(),
  });
}

async function getEvents(req, res) {
  if (!isLogAvailable()) {
    return res.status(503).json({ error: `No se encontró ${EVENTS_FILE}. ¿se monto montado fat-fuse?` });
  }
  try {
    res.json(await getEventsPayload());
  } catch (err) {
    res.status(500).json({ error: err.message });
  }
}

async function postRestore(req, res) {
  const target = req.body && req.body.path;
  if (!isValidPath(target)) {
    return res.status(400).json({ ok: false, message: "Path no valido" });
  }

  const result = await restoreFile(target);

  await sleep(ATTR_CACHE_MS);
  try {
    Object.assign(result, await getEventsPayload());
  } catch {
    // si falla la lectura, el front vuelve a pedir los eventos solo
  }
  res.json(result);
}

function getLogLines(req, res) {
  res.json(getLog(Number(req.query.since) || 0));
}

function sleep(ms) {
  return new Promise((r) => setTimeout(r, ms));
}
