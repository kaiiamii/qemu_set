#include <inc/lib.h>

void
umain(int argc, char **argv) {
    if (argc != 2) {
        printf("Usage: mkdir <directory>\n");
        return;
    }

    int res = mkdir(argv[1]);

    if (res < 0)
        printf("mkdir %s: %i\n", argv[1], res);
}