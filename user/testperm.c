#include <inc/lib.h>

void
umain(int argc, char **argv) {
    struct Stat st;
    int r;
    const char *args[] = { "/hello", NULL };

    /* 1. Проверка прав через stat() */
    if ((r = stat("/newmotd", &st)) < 0 || st.st_perm != 0644)
        panic("stat /newmotd: r=%d perm=0%o", r, (unsigned)st.st_perm);

    if ((r = stat("/hello", &st)) < 0 || (st.st_perm & 0555) != 0555)
        panic("stat /hello: r=%d perm=0%o", r, (unsigned)st.st_perm);

    /* 2. Разрешённые операции */
    if ((r = open("/newmotd", O_RDONLY)) < 0)
        panic("open /newmotd RO failed: %d", r);
    close(r);

    if ((r = spawn("/hello", args)) < 0)
        panic("spawn /hello failed: %d", r);

    /* 3. Запрещённые операции (-E_NO_PERM) */
    if ((r = chmod("/newmotd", 0444)) < 0)
        panic("chmod /newmotd 0444 failed: %d", r);

    /* Сбрасываем UID на обычного пользователя (не root) */
    if ((r = sys_setuid(1000)) < 0)
        panic("sys_setuid(1000) failed: %d", r);

    if ((r = open("/newmotd", O_WRONLY)) != -E_NO_PERM)
        panic("expected -E_NO_PERM on write, got %d", r);

    if ((r = spawn("/newmotd", args)) != -E_NO_PERM)
        panic("expected -E_NO_PERM on spawn, got %d", r);

    cprintf("testperm: OK\n");
}