#include <inc/lib.h>

int flag[256];

int lsdir(const char *, const char *);
void ls1(const char *, bool, off_t, const char *);

/* Recursively list directories using depth-first traversal. */
static void
ls_recursive(const char *root) {
    static char path[MAXPATHLEN];

    static struct {
        size_t length;
        off_t offset;
    } frames[MAXPATHLEN];

    if (strnlen(root, MAXPATHLEN) >= MAXPATHLEN) {
        printf("Path is too long\n");
        return;
    }

    strcpy(path, root);

    size_t depth = 0;
    frames[0].length = strlen(path);
    frames[0].offset = 0;

    while (1) {
        /* List contents on the first visit. */
        if (frames[depth].offset == 0) {
            printf("\n%s:\n", path);

            if (lsdir(path, path) < 0)
                goto ascend;
        }

        int fd = open(path, O_RDONLY);

        if (fd < 0) {
            printf("open %s: %i\n", path, fd);
            goto ascend;
        }

        /* Continue scanning the parent directory. */
        if (seek(fd, frames[depth].offset) < 0) {
            close(fd);
            goto ascend;
        }

        struct File entry;
        ssize_t n;
        bool descend = false;

        while ((n = readn(fd, &entry, sizeof(entry))) ==
               sizeof(entry)) {
            frames[depth].offset += sizeof(entry);

            if (!entry.f_name[0] ||
                entry.f_type != FTYPE_DIR)
                continue;

            size_t name_len =
                strnlen(entry.f_name, MAXNAMELEN);

            if (name_len >= MAXNAMELEN)
                continue;

            if (!strcmp(entry.f_name, ".") ||
                !strcmp(entry.f_name, ".."))
                continue;

            size_t len = frames[depth].length;
            size_t sep = len > 0 && path[len - 1] != '/';

            if (len + sep + name_len >= MAXPATHLEN) {
                printf("Path is too long\n");
                continue;
            }

            /* Build the child directory path. */
            if (sep)
                path[len++] = '/';

            memcpy(path + len, entry.f_name, name_len);
            path[len + name_len] = '\0';

            depth++;
            frames[depth].length = len + name_len;
            frames[depth].offset = 0;

            descend = true;
            break;
        }

        close(fd);

        if (descend)
            continue;

        if (n < 0)
            printf("Error reading %s: %i\n", path, (int)n);

ascend:
        /* Return to the parent directory. */
        if (depth == 0)
            break;

        depth--;
        path[frames[depth].length] = '\0';
    }
}

void
ls(const char *path, const char *prefix) {
    int r;
    struct Stat st;

    if ((r = stat(path, &st)) < 0) {
        printf("stat %s: %i\n", path, r);
        return;
    }

    if (st.st_isdir && !flag['d']) {
        if (flag['R'])
            ls_recursive(path);
        else
            lsdir(path, prefix);
    } else {
        ls1(0, st.st_isdir, st.st_size, path);
    }
}

int
lsdir(const char *path, const char *prefix) {
    int fd;
    ssize_t n;
    struct File f;

    if ((fd = open(path, O_RDONLY)) < 0) {
        printf("open %s: %i\n", path, fd);
        return fd;
    }

    while ((n = readn(fd, &f, sizeof(f))) == sizeof(f)) {
        if (f.f_name[0])
            ls1(prefix, f.f_type == FTYPE_DIR,
                f.f_size, f.f_name);
    }

    close(fd);

    if (n > 0) {
        printf("short read in directory %s\n", path);
        return -E_INVAL;
    }

    if (n < 0) {
        printf("error reading directory %s: %i\n",
               path, (int)n);
        return n;
    }

    return 0;
}

void
ls1(const char *prefix, bool isdir, off_t size, const char *name) {
    const char *sep;

    if (flag['l'])
        printf("%11d %c ", size, isdir ? 'd' : '-');
    if (prefix) {
        if (prefix[0] && prefix[strlen(prefix) - 1] != '/')
            sep = "/";
        else
            sep = "";
        printf("%s%s", prefix, sep);
    }
    printf("%s", name);
    if (flag['F'] && isdir)
        printf("/");
    printf("\n");
}

void
usage(void) {
    printf("usage: ls [-dFlR] [file...]\n");
    exit();
}

void
umain(int argc, char **argv) {
    int i;
    struct Argstate args;

    argstart(&argc, argv, &args);
    while ((i = argnext(&args)) >= 0)
        switch (i) {
        case 'd':
        case 'F':
        case 'l':
        case 'R':
            flag[i]++;
            break;
        default:
            usage();
        }
    if (argc == 1) {
        char cwd[MAXPATHLEN];

        if (!getcwd(cwd, sizeof(cwd))) {
            printf("getcwd failed\n");
            return;
        }

        ls(cwd, "");
    }
    else {
        for (i = 1; i < argc; i++)
            ls(argv[i], argv[i]);
    }
}