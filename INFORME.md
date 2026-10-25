Informe breve sobre las desiciones del laboratorio.

- Decisiones de arquitectura (modularización del código)
- Qué información guardan para cada tipo de operación y por qué
- Detallar el algoritmo de restauración y detección de colisiones
- Explicar brevemente las decisiones de diseño

Parte 1:

-¿Dónde van a poner el código relacionado con logging? (¿nuevo archivo audit.c? ¿dentro de fat_fuse_ops.c?)
> El código relacionado con el logging decidimos ponerlo dentro de `fat_fuse_ops.c` por una cuestión simple: si las operaciones de FUSE ya se encuentran ahí ¿por que acomplejar la lectura de archivos?. Pusimos la llamada a la funcion  `fat_fuse_ops.c` después de la linea 94  por qué los hijos de / tienen que estar cargados para saber si .audit existe.


Por diseño, se decidio que `audit_init()` sea void por algo simple: se pide implementar un sistema de archivos forense, si falla el binario que nos da ayuda a seguir las cosas, el programa se aborta y no debe por qué seguir andando sin la feature principal, o sea el ser forense.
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

C create_audit_dir recibía audit_node como parámetro y le asignaba el nodo nuevo adentro. En C los parámetros son copias, así que el audit_node del llamador seguía en NULL.

Cadena de consecuencias:
1. create_events_bin recibía audit_node = NULL.
2. fat_tree_insert(tree, NULL, events_file) insertaba events.bin sin padre: estaba en el árbol, pero no como hijo de .audit.
3. ls lista los hijos de .audit en el árbol, y no tenía ninguno, así que salía vacío.
4. En la imagen, en cambio, la dentry se escribía bien, porque audit_dir sí era correcto.

el por que solo fallaba en el primero era por que en el segundo montaje no se crea nada. .audit y events.bin se leen del disco con fat_fuse_load_directory_children, que los inserta con el padre correcto. Como el disco estaba bien, al releerlo se arreglaba.

Arreglo: create_audit_dir devuelve el nodo, y el llamador lo asigna (audit_node = create_audit_dir(params)).


temporal, ignore:
```bs 
cp resources/fatfs.img disk.img            # imagen limpia (o usá la que ya tenés)
./fat-fuse -f disk.img mnt                 # terminal 1: montar → audit_init crea .audit/events.bin

# terminal 2:
echo hola > mnt/a.txt                      # genera eventos WRITE
rm mnt/a.txt                               # genera un UNLINK
mkdir mnt/dir                              # MKDIR
rmdir mnt/dir                              # RMDIR

./tools/audit_reader -v mnt/.audit/events.bin     # leerlo mientras está montado

```