#include <inc/lib.h>

void
umain(int argc, char **argv) {
    int r, fd;
    struct Stat st;

    r = mkdir("/itask_errors_data");
    assert(r == 0 || r == -E_FILE_EXISTS);

    /* Duplicate directory creation must fail. */
    assert(mkdir("/itask_errors_data") == -E_FILE_EXISTS);

    cprintf("Duplicate mkdir: OK\n");

    /* Missing parent directory. */
    assert(mkdir("/itask_errors_data/missing/child") < 0);

    cprintf("Missing parent: OK\n");

    /* Create a regular file. */
    fd = open("/itask_errors_data/file",
              O_CREAT | O_WRONLY | O_TRUNC);
    assert(fd >= 0);
    assert(write(fd, "hello", 5) == 5);
    assert(close(fd) == 0);

    /* A regular file cannot be a parent directory. */
    assert(mkdir("/itask_errors_data/file/child") < 0);

    cprintf("Invalid parent type: OK\n");

    /* Reject removal of nonempty directories. */
    assert(rmdir("/itask_errors_data") < 0);

    cprintf("Nonempty directory removal rejected: OK\n");

    /* Reject removal of regular files and root. */
    assert(rmdir("/itask_errors_data/file") < 0);
    assert(rmdir("/") < 0);

    cprintf("Invalid rmdir operations rejected: OK\n");

    /* Reject writes and truncation of directories. */
    assert(open("/itask_errors_data", O_WRONLY) < 0);
    assert(open("/itask_errors_data", O_RDWR) < 0);
    assert(open("/itask_errors_data", O_RDONLY | O_TRUNC) < 0);

    cprintf("Directory protection: OK\n");

    /* Check that failed operations did not destroy data. */
    assert(stat("/itask_errors_data/file", &st) == 0);
    assert(st.st_size == 5);

    fd = open("/itask_errors_data/file", O_RDONLY);
    assert(fd >= 0);

    char buf[5];
    assert(readn(fd, buf, sizeof(buf)) == sizeof(buf));
    assert(memcmp(buf, "hello", 5) == 0);
    assert(close(fd) == 0);

    cprintf("File preservation: OK\n");

    cprintf("All negative directory tests passed!\n");
}