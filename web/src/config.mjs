// ! LAS RUTAS DEPENDEN DE LA PC.
import path from "node:path";
import { fileURLToPath } from "node:url";

// Root del repo
const ROOT = fileURLToPath(new URL("../../", import.meta.url));
const MOUNT = path.join(ROOT, "mnt");

export default {
  ROOT,
  PORT: 3000,

  // Punto de montaje de fat-fuse y log de auditoría dentro de él
  MOUNT,
  EVENTS_FILE: path.join(MOUNT, ".audit", "events.bin"),

  // Binarios que genera `make` en la raíz del repo
  FUSE_BIN: path.join(ROOT, "fat-fuse"),
  RESTORE_BIN: path.join(ROOT, "restore"),
  READER_BIN: path.join(ROOT, "audit_reader"),

  // Imagen que el server monta con fat-fuse al arrancar.
  // Si mnt/ ya está montado, no se lanza otro fat-fuse y se usa el que corre.
  IMAGE: path.join(ROOT, "disk.img"),

  MAX_CLUSTERS: 32,     // MAX_WRITE_CLUSTERS de audit.h
  ATTR_CACHE_MS: 1100,  // sirve para esperar a que el kernel "se entere" de que events.bin crecio
};
