import { execFile } from "node:child_process";
import config from "./config.mjs";

const { MOUNT, RESTORE_BIN } = config;

export function restoreFile(target) {
  return new Promise((resolve) => {
    // execFile no pasa por una shell: el path llega como un argumento literal (Por eso la ejecucion depende la pc (ver `config.mjs`)).
    execFile(RESTORE_BIN, [MOUNT, target], { timeout: 10000 }, (err, stdout, stderr) => {
      const message = (stdout + stderr).trim();
      if (err) {
        resolve({ ok: false, message: message || err.message });
      } else {
        resolve({ ok: true, inRoot: restoredInRoot(message), message });
      }
    });
  });
}

export function isValidPath(target) {
  return typeof target === "string" &&
    target.startsWith("/") &&
    target.length < 256 &&
    !target.includes("\0");
}

function restoredInRoot(message) {
  return /ra[ií]z/i.test(message);
}
