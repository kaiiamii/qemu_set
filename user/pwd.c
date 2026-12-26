#include <inc/lib.h>

void
umain(int argc, char **argv) {
    char path[MAXPATHLEN];

    if (argc != 1) {
        printf("Usage: pwd\n");
        return;
    }

    if (!getcwd(path, sizeof(path))) {
        printf("getcwd failed\n");
        return;
    }

    printf("%s\n", path);
}