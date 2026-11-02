# Visualizador web (punto estrella)
ES LOCAL. 
## flujo

```
navegador ──HTTP──► server.mjs (Express, localhost:3000)
                       │
                       ├── GET /api/events  ──execFile──► ./audit_reader --json <montaje>/.audit/events.bin
                       │                                   (C: convierte el binario a JSON)
                       │
                       ├── POST /api/restore ─execFile──► ./restore <montaje> <path>
                       │                       └────────► ./audit_reader --json   (eventos actualizados)
                       │
                       └── GET /api/log ◄── salida de ./fat-fuse -f  (los DEBUG de la terminal)
```

- **El binario lo convierte C.** `audit_reader --json` lee `events.bin` con el mismo `audit_event_t` de `audit.h` y lo imprime como un array JSON. El server solo ejecuta ese programa y usa su salida, así que **la estructura del evento vive en un solo lugar** (`audit.h`).
- **Restore:** cuando se aprieta el botón, el server ejecuta `restore` y, al terminar, vuelve a leer el log con `audit_reader --json` para devolver los eventos actualizados en la misma respuesta.
- **Terminal de fat-fuse:** el server captura la salida de fat-fuse (stdout y stderr) línea por línea y la guarda en memoria (las últimas 2000). La página la pide cada segundo.

la magia lo hace `{execFile} de "node:child_process"`

## Requisitos

- Node.js 16 o más nuevo, con `npm`.
- Compilar todo desde la raíz del repo con `make`. Genera `fat-fuse`, `restore` y `audit_reader`.

## correrlo:

Una sola terminal, desde la raíz del repo:

```bash
make
cp resources/fatfs.img disk.img      # imagen limpia (opcional)
cd web
npm install                          # solo la primera vez
npm start
```
> Si `mnt/` ya está montado, el server no lanza otro fat-fuse: usa el que está y avisa en el panel del log.

***es probable que no funcione a la primera. por favor, mirar .config.mjs***

### Generar eventos

Para generar eventos, ver `informe.md`. Pero es de la misma manera de siempre
