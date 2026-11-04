Informe breve sobre las desiciones del laboratorio.

- Decisiones de arquitectura (modularización del código)
- Qué información guardan para cada tipo de operación y por qué
- Detallar el algoritmo de restauración y detección de colisiones
- Explicar brevemente las decisiones de diseño

### Parte 1:

#### 1. Decisiones de Arquitectura y Modularización del Código.

-¿Dónde van a poner el código relacionado con logging? (¿nuevo archivo audit.c? ¿dentro de fat_fuse_ops.c?)
> El código relacionado con el logging decidimos ponerlo dentro de `fat_fuse_ops.c` por una cuestión simple: si las operaciones de FUSE ya se encuentran ahí ¿por que acomplejar la lectura de archivos?. La llamada a la funcion  `audit_init()` se hace en `fat_fuse_init` despues de cargar los hijos de `/`, pues deben estar cargados para saber si .audit existe.


Por diseño, se decidio que `audit_init()` sea void por algo simple: se pide implementar un sistema de archivos forense, si no se puede crear el binario que nos da ayuda a seguir las cosas, el programa se aborta y no debe por qué seguir andando sin la feature principal, o sea el ser forense.
Además, si falla -> exit(1) siendo seguro, no hay un punto de montaje que desmontar por que se hace en fat_fuse_init

- ¿Qué funciones van a necesitar?
> fat_tree_node_search() -> buscar /, /.audit, /.audit/events.bin en el arbol
> fat_tree_get_file() -> sacar el fat_file de un nodo
> fat_file_init() -> Crear el fat_file en memoria (con is_dir true/false)
> fat_tree_insert() -> meterlo en el arbol (paso memoria)
> fat_file_add_child_direntry() -> escribir la dentry en el cluster del padre (paso de imagen)
> fat_fuse_load_directory_children() -> cargar los hijos de .audit desde el disco en el segundo montaje
> fat_error() -> printear errores antes de abortar

- ¿Cómo van a modularizar el código para mantenerlo limpio?
> En cuanto a la modularizacion, la creacion del .bin y .audit están en funciones separadas para facilitar la lectura del código.

Bug que tuvimos a la hora de desarrollar:
era un bug de primer montaje, con la imagen limpia, `ls mnt/.audit` salía vacio,en el segundo montaje andaba bien.

create_audit_dir recibía audit_node como parámetro y le asignaba el nodo nuevo adentro. En C los parámetros son copias, así que el audit_node del llamador seguía en NULL.

Cadena de consecuencias:
1. create_events_bin recibía audit_node = NULL.
2. fat_tree_insert(tree, NULL, events_file) insertaba events.bin sin padre: estaba en el árbol, pero no como hijo de .audit.
3. ls lista los hijos de .audit en el árbol, y no tenía ninguno, así que salía vacío.
4. En la imagen, en cambio, la dentry se escribía bien, porque audit_dir sí era correcto.

el por que solo fallaba en el primero era por que en el segundo montaje no se crea nada. .audit y events.bin se leen del disco con fat_fuse_load_directory_children, que los inserta con el padre correcto. Como el disco estaba bien, al releerlo se arreglaba.

Arreglo: create_audit_dir devuelve el nodo, y el llamador lo asigna (audit_node = create_audit_dir(params)).

### Parte 2 y Parte 3: Estructura de Logs, Registro y Verificación

#### 1. Estructura de Datos y Justificación del Tamaño

- ¿Qué información guardan para cada tipo de operación y por qué?
> Para garantizar la alineación exacta a 1 cluster (512 bytes) y simplificar la lectura/escritura de eventos, definimos la estructura packed `audit_event_t` usando una `union` interna que separa los datos según el tipo de operación (`OP_WRITE`, `OP_UNLINK`, `OP_MKDIR`, `OP_RMDIR`):
> * **Campos generales:**
>   - `event_id`: ID secuencial único para mantener el orden cronológico.
>   - `timestamp`: Unix timestamp del momento de la operación.
>   - `operation_type`: Enum que indica la acción (OP_WRITE, OP_UNLINK, OP_MKDIR, OP_RMDIR).
>   - `username`: Usuario que ejecutó la operación (resuelto vía fuse_get_context()).
>   - `filepath`: Ruta absoluta del archivo o directorio afectado.
> * **Estructura `write_info` (para `OP_UNLINK` y `OP_RMDIR`):**
>   - `offset`: Desplazamiento desde el inicio del archivo donde se realizó la escritura.
>   - `size`: Cantidad de bytes escritos.
>   - `clusters[MAX_WRITE_CLUSTERS]`: Lista de clusters modificados/asignados en la escritura (usada para la posterior detección de colisiones de datos).
> * **Estructura `unlink_info` (para `OP_UNLINK` y `OP_RMDIR`):**
>   - `first_cluster`: El cluster inicial (primer cluster de la cadena del archivo/directorio borrado), fundamental para apuntar el inicio de los datos al reconstruir la entrada `dentry`.
>   - `file_size`: El tamaño en bytes del archivo original, necesario para restaurar el campo de tamaño en la `dentry`.
>   - `parent_dir_cluster`: El cluster del directorio padre donde residía el archivo/directorio, lo que permite reinsertar la entrada en su ubicación original (o detectar si el padre fue eliminado).
>   - `clusters[MAX_WRITE_CLUSTERS]`: La cadena completa de clusters asignados (hasta 32 clusters) al momento del borrado para verificar si fueron sobrescritos.

- ¿Por qué el tamaño es exactamente de 512 bytes?
> Usamos un padding explícito (`_padding[512]`) verificado con `static_assert(sizeof(audit_event_t) == 512)` para garantizar que cada evento ocupe exactamente **512 bytes**.
> Esto coincide de forma exacta con el tamaño de 1 cluster en nuestra imagen FAT32 de prueba. Al tener un tamaño fijo alineado:
> 1. Simplifica enormemente la lectura y el cálculo de offsets directos en el binario (`índice * 512`).
> 2. Evita fragmentación y garantiza escrituras limpias en el archivo de logs.

#### 2. Manejo de IDs Secuenciales y Registro de Escritura

- ¿Cómo manejan el ID secuencial de eventos?
> En `fat_fuse_init()` al montar la imagen, leemos el tamaño del archivo `/.audit/events.bin`. El ID inicial se calcula como `file_size / sizeof(audit_event_t)`. A partir de allí, en cada nueva operación registrada se incrementa la variable global `current_event_id++`, asegurando la continuidad del ID entre montajes y desmontajes.

- Interceptación en escrituras:
> En `fat_fuse_write()`, una vez realizada la escritura física mediante `fat_file_pwrite()`, construimos la estructura `audit_event_t` cargando los metadatos de usuario, path, offset y tamaño. Luego recorremos la cadena de clusters afectada mediante `fat_table_read_cluster_value()` para llenar el arreglo `clusters[32]`. Finalmente, `audit_log_write()` añade (append) el evento al final de `events.bin`.


### parte 4:

#### 1. Decisiones de Arquitectura y Modularización del Código.

¿Solo necesitan el primer cluster o la cadena completa? ¿Por qué? ¿Necesitan guardar la dentry completa? ¿Para qué?  Usamos cadena completa, porque los archivos pueden estar fragmentados, y con el ejemplo de b.txt = [8, 9, 11].
El dentry tiene nombre, primer cluster, tamaño y si es un archivo/directorio (UNLINK/RMDIR), la fecha de creacion y modificaciones no son necesarias para recuperar un archivo/directorio. El archivo restaurado apareceria con la fecha de restauracion.

- write guarda sus clusters para detectar si alguien pisó los clusters de un archivo borrado.
- mkdir guarda el suyo por lo mismo. Si uno hace rm b.txt y después mkdir dir tomó el cluster 7 de b.txt

¿Cómo manejan archivos fragmentados (clusters no contiguos)? 
Un archivo continuo y uno fragmentado se guardan de la misma forma, y restore los resconstruiria igual por que sigue la lista de clusters. 

Nos decidimos en la "Opción 2: loguear parcialmente". En el código, tenemos un while que corta cuando se detectan más de 32 clusters, dejando la cadena queda incompleta, además no tenemos una forma de saber el resto mirando solamente el evento, con la excepcion de ver file_size (que menciona cuantos clusters deberia de tener), y si la lista de clusters tiene menos de lo que dice file_size, es por que está truncada.

### parte 5:

#### 1. Decisiones de Arquitectura y Modularización del Código.

Para implementar la recuperación de archivos borrados sin alterar innecesariamente el esqueleto provisto por la cátedra, se modularizó la lógica de la siguiente manera:

fat_fuse_ops.c: Se siguio utilizando la misma logica de antes con fat_fuse_ops.c, si las operaciones de FUSE ya se encuentran ahí ¿por que acomplejar la lectura de archivos?. Centralizamos la logica del comando restore en llamadas del ioctl por lo especial que es ioctl (es una syscall que permite las aplicaciones del espacio de usuario enviar device-specific commands hacia los drivers del kernel)

Respecto a las responsabilidades, las tareas de bajo nivel (como el recorrido del archivo binario (`.audit.bin`)) estan de forma independiente de las llamadas estándar de FUSE, desacoplando la auditoría forense del ciclo normal de lectura y escritura del sistema de archivos.

Tocamos algo del codigo base por que cuando se recuperaba un .txt por ejemplo, se agregaba un '\0'. Pasamos de fat_file_unlink a fat_file_init (solo para directorios), porque si no, ningún archivo volvía "intacto"

Solo se recuperan archivos. (Con su correspondiente notificacion al usuario sobre los directorios)

Limitaciones:
- El log puede pisar archivos borrados events.bin crece y toma clusters libres sin generar eventos.
- touch no se loguea (no hay OP_MKNOD).
- Las fechas original se pierden (ver punto 4)
- Si el archivo ocupa más de 32 clusters no se recupera.

`restore.c` devuelve 0, 1, -EEXIST, -ENOENT, -EFBIG, -EBUSY.
#### 2. ¿Por qué ioctl? (Opcion 1)

Para invocar el `restore` del file system desde un programa de usuario, descartamos la opcion 2 (Interceptando escrituras a un archivo especial) pues era menos robusto, y más dificil de implemenetar a comparacion de la opcion 1 (ioctl).

> FUSE ofrece la callback ioctl(), para poder definir comandos personalizados orientados a dispositivos o volúmenes montados. Dado que FUSE rechaza ejecutar ioctl directamente sobre directorios (retornando errores de tipo ENOTTY), la herramienta de usuario restore.c se diseñó para abrir el archivo binario interno de logs (/.audit/events.bin) ubicado dentro del punto de montaje y emitir el comando FAT_IOCTL_RESTORE definido mediante el macro _IOW('f', 1,char[256]).

#### 3. Algoritmo de Restauración y Detección de Colisiones

Diseñamos un pipeline de 5 etapas para asegurar la consistencia forense en audit_restore():

>Búsqueda del evento (OP_UNLINK): 
Se recorre events.bin de atrás hacia adelante en bloques fijos de 512 bytes para localizar la última traza de eliminación del archivo consultado. Si no existe o su último evento no fue un borrado, se rechaza de inmediato con -ENOENT.

> Validación de precondiciones:
Existencia previa: Se comprueba que el archivo no exista actualmente en el árbol de directorios en memoria (-EEXIST).
Integridad de la cadena: Se contrasta el tamaño del archivo (file_size) con la cantidad de clusters válidos almacenados en el evento de borrado (MAX_WRITE_CLUSTERS = 32), nos negamos la recuperación si la cadena está truncada (-EFBIG), pues un archivo sin una pizca de informacion es algo corrupto (para nosotros).

> Detección de Colisiones (Núcleo de seguridad):
Colisión por Log: Se barren todos los eventos posteriores al UNLINK registrado. Si algún OP_WRITE o OP_MKDIR posterior utilizó al menos uno de los clusters pertenecientes a la cadena del archivo borrado, se considera que la información fue sobrescrita y se aborta con -EBUSY.

Colisión en la FAT actual: Se consulta directamente el estado físico actual de la tabla FAT mediante fat_table_is_cluster_used() para cada cluster de la cadena, protegiendo al sistema frente a modificaciones ocurridas por operaciones no logueadas (como un touch o mknod).


> Reconstrucción física y en memoria:

Se restablecen los enlaces en la tabla FAT llamando secuencialmente a fat_table_set_next_cluster() y cerrando con el marcador de fin de cadena (FAT_CLUSTER_END_OF_CHAIN_MAX).

Se inicializa una nueva entrada de directorio (dentry) apuntando al primer cluster original (c[0]), reasignando su tamaño y escribiéndola físicamente en el cluster del directorio padre.

Se inserta el nodo reconstruido en el árbol de búsqueda en memoria (fat_tree_insert), logrando que el archivo vuelva a ser visible de forma inmediata en comandos como ls o cat sin requerir un nuevo montaje.

#### 4. Casos Borde

Para los casos bordes, tuvimos en mente que "el usuario no es predecible, pero no somos quien para adivinar su proximo paso", por eso no intentamos adivinar que quiso hacer: cada caso que no podemos resolver termina en un error especificio, en vez de un fallo den silencio.

> ¿Qué sucede si el directorio padre ya no existe? 
El algoritmo evalúa el cluster del directorio contenedor (parent_dir_cluster). Si este fue eliminado o reutilizado por otra estructura, el archivo no se pierde: se reubica de manera segura en la raíz (/) y el sistema retorna un código de advertencia (1) para notificar al usuario.

> ¿Qué pasa si el archivo nunca fue borrado o no figura en los registros?
En la busqueda no encontrará el evento OP_UNLINK asociado, por lo que el comando finaliza de manera controlada devolviendo un error -ENOENT.

> Crecimiento y persistencia de los logs
El directorio /.audit y su archivo events.bin persisten porque cada evento se escribe en la imagen en el momento (con fat_file_pwrite), y porque audit_init carga lo que ya existe al montar. Al desmontar no pasa nada especial.

> ¿Qué pasa si ya hay otro archivo con el mismo nombre?
Si al restaurar en / ya existe /nombre, también devolvemos -EEXIST
Si un archivo se borró varias veces, se restaura el borrado más reciente

### estrella parte 5 (Visualizador web):

Esto no es final. Estoy solamente "planteando" la arquitectura:

Usamos ia para hacer un diseño web (el mismo diseño ), pero el funcionamiento es bastante sencillo.
Utilizamos express para el pequeño backend, nodejs para la interaccion con C y, una web estatica (html + css) que sería el front, siendo la logica:

>Para obtener la info del .bin:
Tenemos una funcion en C que formatea el .bin a json para que en js sea mucho más facil de leer y parsear, para mostrarlo fácilmente en la web.
Luego, el log que deja el empezar a usar imagenes, simplementes se captura el output de la terminal, se parsea y tambien se muestra en web, pasandose la info como json o un txt (tengo q ver)

Para poder llamar funciones de WEB a C:
En nodejs hay una libreria que deja invocar terminales, dejando pasar input y pudiendo formatear el output, guardandolo o pasandolo entre archivos. 
Cuando se clickea "restore" se llama una funcion en el SO, que es simplemente una terminal ejecuta el programa `./restore ./file.txt`. Es con execFile.

Ejecucion y dependencias:

```bash 
make
cd web && npm install && IMAGE=disk.img npm start 
```
### ! importante:
El `&& image=disk-img npm start` es para que en la web salga el log. si no, no puede leer el out de la ejecucion y parsearlo para mostrarlo en la web

TEMPORAL
```bash
git add .
git clang-format                        
git diff                               
git add -u                              
git commit                             
```

> Tests del restore

```bash
# terminal 1: imagen limpia y montaje
cp resources/fatfs.img disk.img
./fat-fuse -f disk.img mnt

# ===== Test 1: restore exitoso (datos intactos) =====
yes C | head -c 3000 > mnt/c.txt        # archivo de 3 clusters
md5sum mnt/c.txt                        # anotar el hash
rm mnt/c.txt
./restore mnt /c.txt
# esperado: "Restaurado exitosamente en su ubicación original: /c.txt"
md5sum mnt/c.txt
# esperado: mismo hash que antes del rm

# ===== Test 2: restore con conflicto =====
echo hola > mnt/b.txt
rm mnt/b.txt
mkdir mnt/dir                           
./restore mnt /b.txt
# esperado: "Error al restaurar '/b.txt': Device or resource busy"
./tools/audit_reader -v mnt/.audit/events.bin
# esperado: UNLINK de /b.txt y el MKDIR de /dir comparten un cluster
```