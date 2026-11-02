import fs from "node:fs";
import path from "node:path";
import { execFileSync, spawn } from "node:child_process";
import config from "./config.mjs";

const { ROOT, MOUNT, EVENTS_FILE, FUSE_BIN } = config;
const LOG_MAX = 2000;
const logLines = []; // { n, text }
let logCounter = 0;
let logSource = "ninguna";
let fuseProcess = null;

// Lanza fat-fuse sobre `image` y guarda todo lo que imprime.
// Si el montaje ya está en uso, no hace nada (se usa el fat-fuse que ya corre).
export function startFuse(image) {
  if (isMounted()) {
    pushLog(`[server] ${MOUNT} ya está montado: no se lanza fat-fuse.`);
    return;
  }
  fs.mkdirSync(MOUNT, { recursive: true });
  logSource = `fat-fuse lanzado por el server (${path.relative(ROOT, image)})`;
  pushLog(`[server] ${FUSE_BIN} -f ${image} ${MOUNT}`);

  fuseProcess = spawn(FUSE_BIN, ["-f", image, MOUNT]);
  const onData = lineSplitter(pushLog);
  fuseProcess.stdout.on("data", onData);
  fuseProcess.stderr.on("data", onData);
  fuseProcess.on("exit", (code, signal) => {
    pushLog(`[server] fat-fuse terminó (${signal || "código " + code})`);
    fuseProcess = null;
  });
}

// Desmonta el fat-fuse que lanzó el server (si lanzó uno).
export function stopFuse() {
  if (!fuseProcess) return;
  try {
    execFileSync("fusermount", ["-u", MOUNT]);
  } catch {
    fuseProcess.kill("SIGTERM");
  }
}

// Líneas posteriores a la número `since`.
export function getLog(since) {
  return {
    source: logSource,
    last: logCounter,
    lines: logLines.filter((l) => l.n > since),
  };
}

export function getLogSource() {
  return logSource;
}


export function pushLog(text) {
  logLines.push({ n: ++logCounter, text });
  if (logLines.length > LOG_MAX) logLines.shift();
}

// Corta un stream en líneas, guardando el pedazo incompleto para la próxima vez.
export function lineSplitter(onLine) {
  let pending = "";
  return (chunk) => {
    pending += chunk.toString();
    const parts = pending.split("\n");
    pending = parts.pop();
    for (const line of parts) if (line.length) onLine(line);
  };
}

export function isMounted() {
  try {
    return fs.readFileSync("/proc/mounts", "utf8").split("\n")
      .some((l) => l.split(" ")[1] === MOUNT);
  } catch {
    return fs.existsSync(EVENTS_FILE);
  }
}


