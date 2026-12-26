#include <inc/lib.h>

void
umain(int argc, char **argv) {
    int r, fd;
    struct Stat st;
    const char msg[] = "Hello from nested directory!";
    char buf[sizeof(msg)];

    /* Create nested directories. */
    r = mkdir("/itask_dirs_data");
    assert(r == 0 || r == -E_FILE_EXISTS);

    r = mkdir("/itask_dirs_data/docs");
    assert(r == 0 || r == -E_FILE_EXISTS);

    assert(stat("/itask_dirs_data/docs", &st) == 0);
    assert(st.st_isdir);

    cprintf("Directory creation: OK\n");

    /* Create a file inside a nested directory. */
    fd = open("/itask_dirs_data/docs/file",
              O_CREAT | O_RDWR | O_TRUNC);
    assert(fd >= 0);

    assert(write(fd, msg, sizeof(msg)) == sizeof(msg));
    assert(seek(fd, 0) == 0);
    assert(readn(fd, buf, sizeof(buf)) == sizeof(buf));
    assert(memcmp(buf, msg, sizeof(msg)) == 0);
    assert(close(fd) == 0);

    cprintf("Nested file operations: OK\n");

    /* Remove an empty directory. */
    assert(mkdir("/itask_dirs_data/empty") == 0);
    assert(rmdir("/itask_dirs_data/empty") == 0);

    assert(open("/itask_dirs_data/empty", O_RDONLY) == -E_NOT_FOUND);

    cprintf("Empty directory removal: OK\n");

    /* Reuse a removed directory entry. */
    assert(mkdir("/itask_dirs_data/empty") == 0);
    assert(rmdir("/itask_dirs_data/empty") == 0);

    cprintf("Directory recreation: OK\n");

    cprintf("All directory tests passed!\n");
}