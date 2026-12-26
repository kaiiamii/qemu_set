#include <inc/lib.h>

void
umain(int argc, char **argv) {
    if (argc != 2) {
        printf("Usage: rmdir <directory>\n");
        return;
    }

    int res = rmdir(argv[1]);

    if (res < 0)
        printf("rmdir %s: %i\n", argv[1], res);
}