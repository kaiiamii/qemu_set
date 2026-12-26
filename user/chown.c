#include <inc/lib.h>

static int
parse_u16(const char *s, uint16_t *out) {
    if (!s || *s == '\0')
        return -1;
    uint32_t val = 0;
    for (const char *p = s; *p != '\0'; p++) {
        if (*p < '0' || *p > '9')
            return -1;
        val = val * 10 + (uint32_t)(*p - '0');
        if (val > 65535)
            return -1;
    }
    *out = (uint16_t)val;
    return 0;
}

void
umain(int argc, char **argv) {
    if (argc != 4) {
        cprintf("Usage: chown <uid> <gid> <path>\n");
        return;
    }

    uint16_t uid, gid;
    if (parse_u16(argv[1], &uid) < 0) {
        cprintf("chown: invalid uid '%s'\n", argv[1]);
        return;
    }
    if (parse_u16(argv[2], &gid) < 0) {
        cprintf("chown: invalid gid '%s'\n", argv[2]);
        return;
    }

    int res = chown(argv[3], uid, gid);
    if (res < 0) {
        cprintf("chown %s: %i\n", argv[3], res);
    }
}