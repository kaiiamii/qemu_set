#include <inc/lib.h>

static int
parse_octal(const char *s, uint16_t *out) {
    if (!s || *s == '\0')
        return -1;
    uint32_t val = 0;
    for (const char *p = s; *p != '\0'; p++) {
        if (*p < '0' || *p > '7')
            return -1;
        val = val * 8 + (uint32_t)(*p - '0');
        if (val > 0777)
            return -1;
    }
    *out = (uint16_t)val;
    return 0;
}

void
umain(int argc, char **argv) {
    if (argc != 3) {
        cprintf("Usage: chmod <octal perm> <path>\n");
        cprintf("  example: chmod 755 /hello\n");
        return;
    }

    uint16_t perm;
    if (parse_octal(argv[1], &perm) < 0) {
        cprintf("chmod: invalid permissions '%s' (expected octal 000-777)\n", argv[1]);
        return;
    }

    int res = chmod(argv[2], perm);
    if (res < 0) {
        cprintf("chmod %s: %i\n", argv[2], res);
    }
}