#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <errno.h>
#include "audit.h" // FAT_IOCTL_RESTORE definido como _IOW('f', 1, char[256])

int main(int argc, char *argv[]) {
    if (argc != 3) {
        fprintf(stderr, "Uso: %s <punto_montaje> <path_a_restaurar>\n", argv[0]);
        fprintf(stderr, "Ejemplo: %s mnt /a.txt\n", argv[0]);
        return 1;
    }

    char events_path[512];
    snprintf(events_path, sizeof(events_path), "%s/.audit/events.bin", argv[1]);

    int fd = open(events_path, O_RDONLY);
    if (fd < 0) {
        perror("Error abriendo /.audit/events.bin");
        return 1;
    }

    // _IOW('f', 1, char[256]) copia exactamente 256 bytes
    char target_path[256];
    memset(target_path, 0, sizeof(target_path));
    strncpy(target_path, argv[2], sizeof(target_path) - 1);

    int res = ioctl(fd, FAT_IOCTL_RESTORE, target_path);
    if (res < 0) {
        fprintf(stderr, "Error al restaurar '%s': %s\n", target_path, strerror(errno));
        close(fd);
        return 1;
    } else if (res == 0) {
        printf("Restaurado exitosamente en su ubicación original: %s\n", target_path);
    } else if (res == 1) {
        printf("El directorio padre ya no existe. Restaurado en la raíz (/): %s\n", target_path);
    }

    close(fd);
    return 0;
}