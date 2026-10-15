Informe breve sobre las desiciones del laboratorio.

- Decisiones de arquitectura (modularización del código)
- Qué información guardan para cada tipo de operación y por qué
- Detallar el algoritmo de restauración y detección de colisiones
- Explicar brevemente las decisiones de diseño

Parte 1:

¿Dónde van a poner el código relacionado con logging? (¿nuevo archivo
audit.c? ¿dentro de fat_fuse_ops.c?)
El código relacionado con el logging decidimos ponerlo dentro de `fat_fuse_ops.c` por una cuestión simple: si las operaciones de FUSE ya se encuentran ahí ¿por que acomplejisar la lectura de archivos?

Por diseño, se decidio que fat_fuse_create_log_system() es void por algo simple: se pide implementar un sistema de archivos forense, si falla, el programa se aborta, no debe por qué seguir andando sin la feature principal, o sea el ser forense.
si falla -> exit(0) siendo seguro pùes no hay un punto de montaje que desmontar

- ¿Qué funciones van a necesitar? (ej: audit_init(),
  audit_write_event(), audit_read_event())

- ¿Cómo van a modularizar el código para mantenerlo limpio?
