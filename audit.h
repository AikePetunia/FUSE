#ifndef AUDIT_H
#define AUDIT_H

#include <stdint.h>
#include "assert.h"
#include <sys/ioctl.h>

#define FAT_IOCTL_RESTORE _IOW('f', 1, char[256])

typedef enum {
    OP_WRITE = 0,
    OP_UNLINK = 1,
    OP_MKDIR = 2,
    OP_RMDIR = 3,
} operation_type_t;

#define MAX_WRITE_CLUSTERS 32

typedef union __attribute__((packed)) {
    struct __attribute__((packed)) {
        uint64_t event_id;       // ID secuencial
        uint64_t timestamp;      // Unix timestamp
        uint32_t operation_type; // Tipo de operación (enum)
        char username[64];       // Usuario que realizó la operación
        char filepath[256];      // Path del archivo

        // Información específica de la operación. solo se puede hacer 1 operacion a la vez.
        // Se escribe **o** se borra
        union  {
         struct  {
            uint64_t offset;         // Para write: offset
            uint64_t size;           // Para write: tamaño
            uint32_t clusters[MAX_WRITE_CLUSTERS];
         } write_info;

         struct {
            uint32_t first_cluster;         // Para write: offset
            uint32_t file_size;             // Tamaño original para restaurar la dentry
            uint32_t parent_dir_cluster;   // Cluster del directorio donde vivía el archivo
            uint32_t clusters[MAX_WRITE_CLUSTERS];
         } unlink_info;
        };

    } data;

    // Padding para completar tamaño fijo
    uint8_t _padding[512];
} audit_event_t;

static_assert(sizeof(audit_event_t) == 512, "audit_event_t debe medir 512 bytes.");

#endif /* AUDIT_H */
