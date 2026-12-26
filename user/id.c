#include <inc/lib.h>

void
umain(int argc, char **argv) {
    cprintf("uid=%u gid=%u\n", thisenv->env_uid, thisenv->env_gid);
}