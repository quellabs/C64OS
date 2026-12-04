/*
 * WRITE.PRG: checks the calls that write: k_open_mode, k_write, k_delete,
 * k_rename, k_mkdir and k_rmdir, including the ways they must fail. It
 * works in a directory WTEST of its own on the selected drive and removes
 * it again at the end. Each check prints OK or FAIL; the exit code is the
 * number of failures.
 */
#include "sdk/sixtyfour.h"
#include "sdk/check.h"

#define KERNEL_IMAGE 0xFFFFFFFF80000000ULL /* kernel memory: out of reach */
#define BIG_SIZE     100000                /* bytes in the big file: many clusters */

static uint8_t big[BIG_SIZE], back[4096];

/**
 * Compares memory.
 *
 * @param a  one block
 * @param b  the other
 * @param n  bytes to compare
 * @return   1 if they are the same, else 0
 */
static int same(const void *a, const void *b, uint64_t n) {
    const uint8_t *p = a, *q = b;
    for (uint64_t i = 0; i < n; i++) {
        if (p[i] != q[i]) {
            return 0;
        }
    }
    return 1;
}

/**
 * Reads a whole file and checks its content.
 *
 * @param path  the file
 * @param want  what it should hold
 * @param n     its length
 * @return      1 if it holds exactly that
 */
static int file_holds(const char *path, const void *want, uint64_t n) {
    int64_t file = k_open(path);
    if (file < 0) {
        return 0;
    }

    /* A piece at a time, then nothing more at the end. */
    uint64_t at = 0;
    int      ok = 1;
    int64_t  got;
    while (ok && (got = k_read(file, back, sizeof back)) > 0) {
        ok = at + (uint64_t)got <= n && same(back, (const uint8_t *)want + at, (uint64_t)got);
        at += (uint64_t)got;
    }
    k_close(file);
    return ok && got == 0 && at == n;
}

/**
 * Directories: made, refused when the name is taken or bad, and entered.
 */
static void check_mkdir(void) {
    check("MKDIR WTEST", k_mkdir("WTEST"), 0);
    check("MKDIR WTEST AGAIN", k_mkdir("wtest"), KERNAL_ERR_EXISTS);
    check("MKDIR /", k_mkdir("/"), KERNAL_ERR_EXISTS);
    check("MKDIR IN MISSING DIR", k_mkdir("NOSUCH/X"), KERNAL_ERR_NOT_FOUND);
    check("MKDIR BAD NAME", k_mkdir("BAD NAME"), KERNAL_ERR_BAD_NAME);
    check("MKDIR LONG NAME", k_mkdir("LONGERTHAN8"), KERNAL_ERR_BAD_NAME);
    check("CHDIR WTEST", k_chdir("WTEST"), 0);
}

/**
 * Writing a new file, and what an open file for writing refuses.
 */
static void check_write(void) {
    char    buf[16];
    int64_t file = k_open_mode("A.TXT", KERNAL_MODE_WRITE);
    check("CREATE A.TXT", file > 0, 1);
    check("WRITE 6", k_write(file, "HELLO ", 6), 6);
    check("WRITE 6 MORE", k_write(file, "WORLD\n", 6), 6);
    check("READ WRITE-ONLY", k_read(file, buf, 4), KERNAL_ERR_BAD_HANDLE);
    check("OPEN IT TO READ", k_open("A.TXT"), KERNAL_ERR_IN_USE);
    check("OPEN IT TO WRITE", k_open_mode("A.TXT", KERNAL_MODE_UPDATE), KERNAL_ERR_IN_USE);
    check("DELETE IT", k_delete("A.TXT"), KERNAL_ERR_IN_USE);
    check("RENAME IT", k_rename("A.TXT", "B.TXT"), KERNAL_ERR_IN_USE);
    check("CLOSE", k_close(file), 0);
    check("A.TXT HOLDS IT", file_holds("A.TXT", "HELLO WORLD\n", 12), 1);

    /* Read handles may share a file, but keep writers out. */
    int64_t r1 = k_open("A.TXT"), r2 = k_open("A.TXT");
    check("OPEN TWICE TO READ", r1 > 0 && r2 > 0, 1);
    check("WRITE A READ HANDLE", k_write(r1, "X", 1), KERNAL_ERR_READ_ONLY);
    check("OPEN TO APPEND", k_open_mode("A.TXT", KERNAL_MODE_APPEND), KERNAL_ERR_IN_USE);
    k_close(r1);
    k_close(r2);
}

/**
 * Appending, updating in place, and emptying by opening for writing.
 */
static void check_modes(void) {
    kernal_file_info_t info;
    int64_t            file = k_open_mode("A.TXT", KERNAL_MODE_APPEND);
    check("SEEK 0 IN APPEND", k_seek(file, 0), 0);
    check("APPEND GOES TO END", k_write(file, "MORE\n", 5), 5);
    k_close(file);
    check("APPENDED", file_holds("A.TXT", "HELLO WORLD\nMORE\n", 17), 1);

    char buf[17];
    file = k_open_mode("A.TXT", KERNAL_MODE_UPDATE);
    check("SEEK 6", k_seek(file, 6), 0);
    check("OVERWRITE", k_write(file, "THERE", 5), 5);
    check("SEEK 0", k_seek(file, 0), 0);
    check("READ IT BACK", k_read(file, buf, sizeof buf), 17);
    check("UPDATED", same(buf, "HELLO THERE\nMORE\n", 17), 1);
    k_close(file);

    file = k_open_mode("A.TXT", KERNAL_MODE_WRITE);
    k_close(file);
    check("EMPTIED", k_stat("A.TXT", &info) == 0 && info.size == 0, 1);
    check("APPEND MAKES FILE", (file = k_open_mode("NEW.TXT", KERNAL_MODE_APPEND)) > 0, 1);
    k_close(file);
    check("UPDATE MAKES FILE", (file = k_open_mode("NEW2.TXT", KERNAL_MODE_UPDATE)) > 0, 1);
    k_close(file);
    check("READ DOES NOT", k_open_mode("NEW3.TXT", KERNAL_MODE_READ), KERNAL_ERR_NOT_FOUND);
}

/**
 * A file over many clusters, written and read in pieces of odd sizes.
 */
static void check_big(void) {
    for (int i = 0; i < BIG_SIZE; i++) {
        big[i] = (uint8_t)(i * 7 + i / 251);
    }

    int64_t file = k_open_mode("BIG.BIN", KERNAL_MODE_WRITE);
    int     ok   = file > 0;
    for (int at = 0; ok && at < BIG_SIZE; at += 3001) {
        int n = BIG_SIZE - at < 3001 ? BIG_SIZE - at : 3001;
        ok    = k_write(file, big + at, (uint64_t)n) == n;
    }
    check("WRITE 100000 BYTES", ok, 1);
    check("CLOSE BIG.BIN", k_close(file), 0);
    check("BIG.BIN HOLDS THEM", file_holds("BIG.BIN", big, BIG_SIZE), 1);
}

/**
 * Renaming and moving, and what must not be renamed or removed.
 */
static void check_rename(void) {
    kernal_file_info_t info;
    check("RENAME A TO B", k_rename("A.TXT", "B.TXT"), 0);
    check("A IS GONE", k_stat("A.TXT", &info), KERNAL_ERR_NOT_FOUND);
    check("RENAME TO TAKEN NAME", k_rename("B.TXT", "BIG.BIN"), KERNAL_ERR_EXISTS);
    check("MOVE TO MISSING DIR", k_rename("B.TXT", "SUB/C.TXT"), KERNAL_ERR_NOT_FOUND);
    check("MKDIR SUB", k_mkdir("SUB"), 0);
    check("MOVE INTO SUB", k_rename("B.TXT", "SUB/C.TXT"), 0);
    check("SUB/C.TXT IS THERE", k_stat("SUB/C.TXT", &info), 0);
    check("MOVE DIR INTO ITSELF", k_rename("SUB", "SUB/SUB2"), KERNAL_ERR_BAD_ARGUMENT);

    check("RENAME CURRENT DIR", k_rename("/WTEST", "/WTEST2"), KERNAL_ERR_IN_USE);
    check("RMDIR CURRENT DIR", k_rmdir("."), KERNAL_ERR_IN_USE);
    check("RMDIR /", k_rmdir("/"), KERNAL_ERR_IN_USE);
    check("RMDIR FULL DIR", k_rmdir("SUB"), KERNAL_ERR_NOT_EMPTY);
    check("RMDIR A FILE", k_rmdir("BIG.BIN"), KERNAL_ERR_NOT_DIRECTORY);
    check("DELETE A DIR", k_delete("SUB"), KERNAL_ERR_IS_DIRECTORY);
}

/**
 * Bad arguments: a mode that does not exist, data in kernel memory.
 */
static void check_arguments(void) {
    int64_t file = k_open_mode("NEW.TXT", KERNAL_MODE_UPDATE);
    check("BAD MODE", k_open_mode("A.TXT", 7), KERNAL_ERR_BAD_ARGUMENT);
    check("WRITE KERNEL MEMORY", k_write(file, (const void *)KERNEL_IMAGE, 4),
          KERNAL_ERR_BAD_ARGUMENT);
    check("WRITE BAD HANDLE", k_write(99, "X", 1), KERNAL_ERR_BAD_HANDLE);
    check("RENAME FROM KERNEL", k_rename((const char *)KERNEL_IMAGE, "X"), KERNAL_ERR_BAD_ARGUMENT);
    k_close(file);
}

/**
 * Removes everything again, and WTEST itself; an open directory handle
 * keeps a directory from being removed.
 */
static void clean_up(void) {
    kernal_file_info_t info;
    check("DELETE SUB/C.TXT", k_delete("SUB/C.TXT"), 0);
    int64_t dir = k_opendir("SUB");
    check("RMDIR OPEN DIR", k_rmdir("SUB"), KERNAL_ERR_IN_USE);
    k_close(dir);
    check("RMDIR SUB", k_rmdir("SUB"), 0);
    check("DELETE THE REST", k_delete("BIG.BIN") | k_delete("NEW.TXT") | k_delete("NEW2.TXT"), 0);
    check("CHDIR /", k_chdir("/"), 0);
    check("RMDIR WTEST", k_rmdir("WTEST"), 0);
    check("WTEST IS GONE", k_stat("WTEST", &info), KERNAL_ERR_NOT_FOUND);
}

/**
 * Runs the checks.
 *
 * @return  the number of failed checks
 */
int main(void) {
    check_mkdir();
    check_write();
    check_modes();
    check_big();
    check_rename();
    check_arguments();
    clean_up();
    if (check_failures() == 0) {
        k_puts("ALL CHECKS PASSED\n");
    }
    return check_failures();
}
