import config from "./src/config.mjs";
import { createApp } from "./src/app.mjs";
import { startFuse, stopFuse, getLogSource } from "./src/fuseLog.mjs";

const { PORT, MOUNT, IMAGE } = config;

startFuse(IMAGE);

const server = createApp().listen(PORT, () => {
  console.log(`http://localhost:${PORT}`);
  console.log(`Montaje:      ${MOUNT}`);
  console.log(`Log de fuse:  ${getLogSource()}`);
});

for (const sig of ["SIGINT", "SIGTERM"]) {
  process.on(sig, () => {
    stopFuse();
    server.close();
    process.exit(0);
  });
}
