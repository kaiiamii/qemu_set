#include <inc/lib.h>

static void
check_stat_perm(const char *path, uint16_t expected) {
    struct Stat st;
    int r = stat(path, &st);
    if (r < 0)
        panic("stat(%s) failed: %i", path, r);
    if (st.st_perm != expected)
        panic("%s: expected perm %03o, got %03o", path, expected, st.st_perm);
}

static void
expect_fail(int res, const char *msg) {
    if (res >= 0)
        panic("FAIL: %s (expected error, got %d)", msg, res);
    cprintf("  [OK] %s -> %i\n", msg, res);
}

static void
expect_ok(int res, const char *msg) {
    if (res < 0)
        panic("FAIL: %s (got %i)", msg, res);
    cprintf("  [OK] %s\n", msg);
}

void
umain(int argc, char **argv) {
    const char *path = "/newmotd";
    const char *bin = "/hello";
    const char *ugfile = "/testug.txt";
    struct Stat st;
    int fd, r;
    uint16_t orig_motd_perm, orig_motd_uid, orig_motd_gid;
    uint16_t orig_hello_perm, orig_hello_uid, orig_hello_gid;

    cprintf("testchmod: starting...\n");

    /* 1. Save original permissions and owner via stat() */
    expect_ok(stat(path, &st), "stat /newmotd");
    orig_motd_perm = st.st_perm;
    orig_motd_uid = st.st_uid;
    orig_motd_gid = st.st_gid;

    expect_ok(stat(bin, &st), "stat /hello");
    orig_hello_perm = st.st_perm;
    orig_hello_uid = st.st_uid;
    orig_hello_gid = st.st_gid;

    /* 2. chmod() on nonexistent file should fail */
    expect_fail(chmod("/no_such_file_12345", 0400), "chmod on nonexistent file");

    /* 3-6. Old R/W/RW/stat checks run as non-root owner (uid=100, gid=10)
     *      because root (uid=0) bypasses permission checks. */
    expect_ok(chown(path, 100, 10), "root chown /newmotd to 100:10");

    envid_t pid = fork();
    if (pid == 0) {
        expect_ok(sys_setgid(10), "setgid(10)");
        expect_ok(sys_setuid(100), "setuid(100)");

        /* 3. No permissions (000): read, write and stat must fail */
        expect_ok(chmod(path, 0000), "chmod(/newmotd, 000)");
        if ((r = open(path, O_RDONLY)) != -E_NO_PERM)
            panic("open O_RDONLY with perm 000: expected %i, got %i", -E_NO_PERM, r);
        if ((r = open(path, O_WRONLY)) != -E_NO_PERM)
            panic("open O_WRONLY with perm 000: expected %i, got %i", -E_NO_PERM, r);
        if ((r = open(path, O_RDWR)) != -E_NO_PERM)
            panic("open O_RDWR with perm 000: expected %i, got %i", -E_NO_PERM, r);
        if ((r = stat(path, &st)) != -E_NO_PERM)
            panic("stat with perm 000: expected %i, got %i", -E_NO_PERM, r);
        cprintf("  [OK] perm 000 blocks R/W/RW/stat\n");

        /* 4. Read-only (0400): read succeeds, fstat matches, write/trunc fail */
        expect_ok(chmod(path, 0400), "chmod(/newmotd, 400)");
        check_stat_perm(path, 0400);

        if ((fd = open(path, O_RDONLY)) < 0)
            panic("open O_RDONLY with perm 400 failed: %i", fd);
        if ((r = fstat(fd, &st)) < 0)
            panic("fstat(%s) failed: %i", path, r);
        if (st.st_perm != 0400)
            panic("fstat perm mismatch: expected %03o, got %03o", 0400, st.st_perm);
        close(fd);

        if ((r = open(path, O_WRONLY)) != -E_NO_PERM)
            panic("open O_WRONLY with perm 400: expected %i, got %i", -E_NO_PERM, r);
        if ((r = open(path, O_RDONLY | O_TRUNC)) != -E_NO_PERM)
            panic("open O_TRUNC with perm 400: expected %i, got %i", -E_NO_PERM, r);
        cprintf("  [OK] perm 400 allows read/fstat and blocks write/trunc\n");

        /* 5. Write-only (0200): write succeeds, read and stat fail */
        expect_ok(chmod(path, 0200), "chmod(/newmotd, 200)");
        if ((r = open(path, O_RDONLY)) != -E_NO_PERM)
            panic("open O_RDONLY with perm 200: expected %i, got %i", -E_NO_PERM, r);
        if ((r = stat(path, &st)) != -E_NO_PERM)
            panic("stat with perm 200: expected %i, got %i", -E_NO_PERM, r);
        if ((fd = open(path, O_WRONLY)) < 0)
            panic("open O_WRONLY with perm 200 failed: %i", fd);
        close(fd);
        cprintf("  [OK] perm 200 allows write and blocks read/stat\n");

        /* 6. Read+Write (0600): RW succeeds */
        expect_ok(chmod(path, 0600), "chmod(/newmotd, 600)");
        check_stat_perm(path, 0600);
        if ((fd = open(path, O_RDWR)) < 0)
            panic("open O_RDWR with perm 600 failed: %i", fd);
        close(fd);
        cprintf("  [OK] perm 600 allows O_RDWR\n");

        exit();
    }
    wait(pid);

    /* Restore original /newmotd owner and permissions */
    expect_ok(chown(path, orig_motd_uid, orig_motd_gid), "restore /newmotd owner");
    expect_ok(chmod(path, orig_motd_perm), "restore /newmotd perm");

    /* 7. Exec permission check via spawn() as non-root owner */
    expect_ok(chown(bin, 100, 10), "root chown /hello to 100:10");
    pid = fork();
    if (pid == 0) {
        expect_ok(sys_setgid(10), "setgid(10)");
        expect_ok(sys_setuid(100), "setuid(100)");

        expect_ok(chmod(bin, 0400), "chmod(/hello, 400)");
        check_stat_perm(bin, 0400);
        if ((r = spawnl(bin, bin, 0)) != -E_NO_PERM)
            panic("spawn(%s) without EXEC: expected %i, got %i", bin, -E_NO_PERM, r);
        cprintf("  [OK] spawn without EXEC blocked\n");

        expect_ok(chmod(bin, 0500), "chmod(/hello, 500)");
        check_stat_perm(bin, 0500);
        if ((r = spawnl(bin, bin, 0)) < 0)
            panic("spawn(%s) with RX failed: %i", bin, r);
        wait(r);
        cprintf("  [OK] spawn with RX succeeded\n");

        exit();
    }
    wait(pid);

    /* Restore original /hello owner and permissions */
    expect_ok(chown(bin, orig_hello_uid, orig_hello_gid), "restore /hello owner");
    expect_ok(chmod(bin, orig_hello_perm), "restore /hello perm");

    /* 8. New UID/GID & owner/group/other/root matrix */
    cprintf("--- 9-bit UNIX owner/group/other/root tests ---\n");
    fd = open(ugfile, O_CREAT | O_RDWR | O_TRUNC);
    expect_ok(fd, "root create /testug.txt");
    write(fd, "secret", 6);
    close(fd);

    expect_ok(stat(ugfile, &st), "stat /testug.txt");
    assert(st.st_uid == 0 && st.st_gid == 0 && st.st_perm == 0644);
    expect_ok(chown(ugfile, 100, 10), "root chown /testug.txt 100:10");
    expect_ok(chmod(ugfile, 0640), "root chmod /testug.txt 0640");

    /* Other (uid=200, gid=20): denied everything */
    pid = fork();
    if (pid == 0) {
        expect_ok(sys_setgid(20), "other setgid(20)");
        expect_ok(sys_setuid(200), "other setuid(200)");
        expect_fail(open(ugfile, O_RDONLY), "other read denied");
        expect_fail(open(ugfile, O_WRONLY), "other write denied");
        expect_fail(chmod(ugfile, 0777), "other chmod denied");
        expect_fail(chown(ugfile, 200, 20), "other chown denied");
        expect_fail(sys_setuid(0), "other setuid(0) denied");
        exit();
    }
    wait(pid);

    /* Group (uid=200, gid=10): read OK, write/chmod denied */
    pid = fork();
    if (pid == 0) {
        expect_ok(sys_setgid(10), "group setgid(10)");
        expect_ok(sys_setuid(200), "group setuid(200)");
        int rfd = open(ugfile, O_RDONLY);
        expect_ok(rfd, "group read allowed");
        close(rfd);
        expect_fail(open(ugfile, O_WRONLY), "group write denied");
        expect_fail(chmod(ugfile, 0777), "group chmod denied");
        exit();
    }
    wait(pid);

    /* Owner (uid=100, gid=99): rw/chmod OK, chown denied */
    pid = fork();
    if (pid == 0) {
        expect_ok(sys_setgid(99), "owner setgid(99)");
        expect_ok(sys_setuid(100), "owner setuid(100)");
        int rwfd = open(ugfile, O_RDWR);
        expect_ok(rwfd, "owner rw allowed");
        close(rwfd);
        expect_ok(chmod(ugfile, 0600), "owner chmod 0600 allowed");
        expect_fail(chown(ugfile, 0, 0), "owner chown denied");
        exit();
    }
    wait(pid);

    /* Root still has full access even on 0600 */
    check_stat_perm(ugfile, 0600);
    int rfd = open(ugfile, O_RDWR);
    expect_ok(rfd, "root rw on 0600 allowed");
    close(rfd);

    cprintf("testchmod: OK\n");
}