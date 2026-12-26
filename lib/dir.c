#include <inc/lib.h>

/* Create a new directory. */
int
mkdir(const char *dirname) {
    int fd;

    if ((fd = open(dirname, O_MKDIR | O_EXCL)) < 0)
        return fd;

    return close(fd);
}
/* Return the current working directory. */
char *
getcwd(char *buf, int maxlen) {
    if (!buf || maxlen <= 0)
        return NULL;

    const char *cwd = (const char *)thisenv->workpath;
    size_t len = strnlen(cwd, ENV_WORKPATH_MAX);

    if (len >= ENV_WORKPATH_MAX ||
        len + 1 > (size_t)maxlen)
        return NULL;

    memcpy(buf, cwd, len + 1);

    return buf;
}