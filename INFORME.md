Informe breve sobre las desiciones del laboratorio.

- Decisiones de arquitectura (modularización del código)
- Qué información guardan para cada tipo de operación y por qué
- Detallar el algoritmo de restauración y detección de colisiones
- Explicar brevemente las decisiones de diseño

### Parte 1:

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

### parte 4:

¿Solo necesitan el primer cluster o la cadena completa? ¿Por qué? ¿Necesitan guardar la dentry completa? ¿Para qué?  Usamos cadena completa, porque los archivos pueden estar fragmentados, y con el ejemplo de b.txt = [8, 9, 11].
El dentry tiene nombre, primer cluster, tamaño y si es un archivo/directorio (UNLINK/RMDIR), la fecha de creacion y modificaciones no son necesarias para recuperar un archivo/directorio. El archivo restaurado apareceria con la fecha de restauracion.

- write guarda sus clusters para detectar si alguien pisó los clusters de un archivo borrado.
- mkdir guarda el suyo por lo mismo. Si uno hace rm b.txt y después mkdir dir tomó el cluster 7 de b.txt

¿Cómo manejan archivos fragmentados (clusters no contiguos)? 
Un archivo continuo y uno fragmentado se guardan de la misma forma, y restore los resconstruiria igual por que sigue la lista de clusters. 

Nos decidimos en la "Opción 2: loguear parcialmente". En el código, tenemos un while que corta cuando se detectan más de 32 clusters, dejando la cadena queda incompleta, además no tenemos una forma de saber el resto mirando solamente el evento, con la excepcion de ver file_size (que menciona cuantos clusters deberia de tener), y si la lista de clusters tiene menos de lo que dice file_size, es por que está truncada.



Tests propios de logging:
```bash
# terminal 1:
cp resources/fatfs.img disk.img            # imagen limpia
./fat-fuse -f disk.img mnt                 # montar audit_init crea .audit/events.bin

# terminal 2:
echo hola > mnt/a.txt                      # genera eventos WRITE
rm mnt/a.txt                               # genera un UNLINK
mkdir mnt/dir                              # MKDIR
rmdir mnt/dir                              # RMDIR

# terminal 3:
./tools/audit_reader -v mnt/.audit/events.bin     # leerlo mientras está montado

```