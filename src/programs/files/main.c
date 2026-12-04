/*
 * FILES.PRG: shows the file and drive calls at work, and checks them. Lists
 * the drives and the current directory, reads README.TXT in small pieces,
 * goes into GAMES and back, and tries calls that must fail. Each check
 * prints OK or FAIL; the exit code is the number of failures.
 */
#include "sdk/sixtyfour.h"

#define KERNEL_IMAGE 0xFFFFFFFF80000000ULL /* kernel memory: out of reach */

static int failures;

/**
 * Prints a number in decimal, with a minus sign if it is negative.
 *
 * @param value  the number
 */
static void put_number(int64_t value) {
    char     digits[21];
    int      n         = 0;
    uint64_t magnitude = value < 0 ? 0 - (uint64_t)value : (uint64_t)value;
    if (value < 0) {
        k_putchar('-');
    }
    do {
        digits[n++] = (char)('0' + magnitude % 10);
        magnitude /= 10;
    } while (magnitude);
    while (n > 0) {
        k_putchar(digits[--n]);
    }
}

/**
 * Prints the result of a check and counts failures.
 *
 * @param what      what was checked
 * @param got       the call's result
 * @param expected  what it should be
 */
static void check(const char *what, int64_t got, int64_t expected) {
    if (got == expected) {
        k_color(K_LIGHT_GREEN, K_BLUE);
        k_puts(" OK   ");
    } else {
        k_color(K_LIGHT_RED, K_BLUE);
        k_puts(" FAIL ");
        failures++;
    }
    k_color(K_LIGHT_BLUE, K_BLUE);
    k_puts(what);
    if (got != expected) {
        k_puts(": ");
        put_number(got);
        k_puts(" NOT ");
        put_number(expected);
    }
    k_putchar('\n');
}

/**
 * Lists every drive with its label, size and free space.
 */
static void list_drives(void) {
    kernal_drive_info_t drive;
    for (int letter = 'A'; letter <= 'Z' && k_drive_info(letter, &drive) == 0; letter++) {
        k_puts("DRIVE ");
        k_putchar(drive.letter);
        k_puts(" \"");
        k_puts(drive.label);
        k_puts("\" ");
        put_number((int64_t)(drive.total_bytes / 1000000));
        k_puts(" MB, ");
        put_number((int64_t)(drive.free_bytes / 1000000));
        k_puts(" MB FREE\n");
    }
}

/**
 * Lists a directory: names, with sizes for files.
 *
 * @param path  the directory
 * @return      the number of entries, or a KERNAL_ERR_* code
 */
static int64_t list_directory(const char *path) {
    kernal_file_info_t info;
    int64_t            dir = k_opendir(path);
    if (dir < 0) {
        return dir;
    }
    int64_t count = 0, result;
    while ((result = k_readdir(dir, &info)) == 1) {
        k_puts("  ");
        k_puts(info.name);
        if (info.attributes & KERNAL_ATTR_DIRECTORY) {
            k_puts("/\n");
        } else {
            k_puts("  ");
            put_number((int64_t)info.size);
            k_putchar('\n');
        }
        count++;
    }
    k_close(dir);
    return result < 0 ? result : count;
}

/**
 * Prints the current directory.
 */
static void put_cwd(void) {
    char cwd[KERNAL_NAME_MAX + 1];
    k_puts("CURRENT DIRECTORY: ");
    k_putchar((int)k_drive_get());
    k_putchar(':');
    if (k_getcwd(cwd, sizeof cwd) >= 0) {
        k_puts(cwd);
    }
    k_putchar('\n');
}

/**
 * Reads README.TXT in pieces of 7 bytes and checks that the pieces add up
 * to its size; then seeks back and reads its start again.
 */
static void read_file(void) {
    kernal_file_info_t info;
    check("STAT README.TXT", k_stat("README.TXT", &info), 0);
    int64_t file = k_open("README.TXT");
    check("OPEN README.TXT", file > 0, 1);
    if (file <= 0) {
        return;
    }
    char    piece[8], first[8];
    int64_t total = 0, n;
    while ((n = k_read(file, piece, 7)) > 0) {
        if (total == 0) {
            for (int i = 0; i < 8; i++) {
                first[i] = piece[i];
            }
        }
        total += n;
    }
    check("READ TO THE END", n, 0);
    check("BYTES READ = SIZE", total, (int64_t)info.size);
    check("SEEK TO 0", k_seek(file, 0), 0);
    check("READ AGAIN", k_read(file, piece, 7), info.size < 7 ? (int64_t)info.size : 7);
    int same = 1;
    for (int i = 0; i < 7 && i < (int)info.size; i++) {
        same = same && piece[i] == first[i];
    }
    check("SAME BYTES", same, 1);
    check("SEEK PAST THE END", k_seek(file, info.size + 1), KERNAL_ERR_BAD_ARGUMENT);
    check("CLOSE", k_close(file), 0);
    check("CLOSE AGAIN", k_close(file), KERNAL_ERR_BAD_HANDLE);
}

/**
 * Calls that must fail, with the error they must give.
 */
static void check_errors(void) {
    kernal_file_info_t info;
    char               buf[4];
    check("OPEN MISSING FILE", k_open("NOSUCH.TXT"), KERNAL_ERR_NOT_FOUND);
    check("OPEN A DIRECTORY", k_open("GAMES"), KERNAL_ERR_IS_DIRECTORY);
    check("OPENDIR A FILE", k_opendir("README.TXT"), KERNAL_ERR_NOT_DIRECTORY);
    check("CHDIR INTO A FILE", k_chdir("README.TXT"), KERNAL_ERR_NOT_DIRECTORY);
    check("PATH THROUGH A FILE", k_stat("README.TXT/X", &info), KERNAL_ERR_NOT_DIRECTORY);
    check("READ BAD HANDLE", k_read(99, buf, sizeof buf), KERNAL_ERR_BAD_HANDLE);
    check("READ INTO KERNEL MEMORY", k_read(1, (void *)KERNEL_IMAGE, 4), KERNAL_ERR_BAD_ARGUMENT);
    check("READ INTO JUMP TABLE", k_read(1, (void *)KERNAL_TABLE, 4), KERNAL_ERR_BAD_ARGUMENT);
    check("PATH IN KERNEL MEMORY", k_stat((const char *)KERNEL_IMAGE, &info),
          KERNAL_ERR_BAD_ARGUMENT);
    check("GETCWD TINY BUFFER", k_getcwd(buf, 1), KERNAL_ERR_TOO_LONG);
    check("SELECT DRIVE Z", k_drive_set('Z'), KERNAL_ERR_NO_DRIVE);

    int64_t opened[KERNAL_FILES_MAX];
    int     all = 1;
    for (int i = 0; i < KERNAL_FILES_MAX; i++) {
        opened[i] = k_open("README.TXT");
        all       = all && opened[i] > 0;
    }
    check("OPEN 16 FILES", all, 1);
    check("OPEN A 17TH", k_open("README.TXT"), KERNAL_ERR_TOO_MANY_FILES);
    for (int i = 0; i < KERNAL_FILES_MAX; i++) {
        k_close(opened[i]);
    }
}

/**
 * Runs the demonstration and the checks.
 *
 * @return  the number of failed checks
 */
int main(void) {
    list_drives();
    put_cwd();
    check("LIST CURRENT DIRECTORY", list_directory("") > 0, 1);
    read_file();

    check("CHDIR GAMES", k_chdir("GAMES"), 0);
    put_cwd();
    check("LIST GAMES", list_directory(".") >= 0, 1);
    check("CHDIR ..", k_chdir(".."), 0);
    put_cwd();

    check_errors();
    if (failures == 0) {
        k_puts("ALL CHECKS PASSED\n");
    }
    return failures;
}
