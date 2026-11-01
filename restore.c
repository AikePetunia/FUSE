#include <stdio.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include "audit.h" // Aquí debe estar definido FAT_IOCTL_RESTORE como _IOW('f', 1, char[256])

int main(int argc, char *argv[]) {
    // Abrimos el punto de montaje (ej: /mnt/fuse)
    int fd = open(argv[1], O_RDONLY);
    if (fd < 0) {
        perror("Error abriendo fd");
        return 1;
    }

    // Enviamos el path objetivo (ej: /dir1/file.txt)
    int res = ioctl(fd, FAT_IOCTL_RESTORE, argv[2]);
    if (res < 0) {
        perror("Fallo ioctl");
    } else {
        printf("Comando aceptado por FUSE.\n");
    }

    close(fd);
    return res;
}