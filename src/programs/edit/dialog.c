/*
 * The file dialog, for opening and for saving under a name. It fills the
 * page: a title bar with the directory shown, the list of what is in it
 * (the directory above, directories, files, then the drives), a line where
 * a file name can be typed, and a help bar, with empty rows between them.
 * The entry chosen is shown in the bar's colours.
 *
 * The arrow keys choose from the list; choosing a file puts its name in the
 * name line. RETURN takes the name typed, or the entry chosen if nothing is
 * typed: a directory or drive is entered, a file is the answer. BACKSPACE
 * on an empty name goes up a directory. ESC cancels.
 *
 * The dialog never changes a drive's current directory: it keeps its own
 * path from the root, so BASIC finds its directories as it left them.
 */
#include "edit.h"
#include "lib/lib.h"

#define MAX_ENTRIES 1024
#define HELP        "RETURN CHOOSE  BACKSPACE UP  ESC CANCEL"

/* Kinds of entries, in the order the list shows them. */
typedef enum {
    ENTRY_PARENT,
    ENTRY_DIRECTORY,
    ENTRY_FILE,
    ENTRY_DRIVE
} entry_kind_t;

typedef struct {
    entry_kind_t kind;
    uint64_t     size;
    char         name[PATH_SIZE];
} entry_t;

typedef struct {
    dialog_kind_t kind;
    int           drive;           /* its device number */
    char          dir[PATH_SIZE];  /* the directory shown, from the root */
    char          name[PATH_SIZE]; /* the name line */
    char          error[64];       /* shown in the help line until the next key */
    size_t        count;
    size_t        selected;
    size_t        first; /* the first entry on screen */
} dialog_t;

static entry_t entries[MAX_ENTRIES];

/**
 * A letter in upper case.
 *
 * @param c  the character
 * @return   c, in upper case if it is a letter
 */
static char upper(char c) {
    return c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
}

/**
 * Compares two names, ignoring case, as FAT does.
 *
 * @param a  a name
 * @param b  another name
 * @return   below 0, 0 or above 0 as a sorts before, with or after b
 */
static int compare_names(const char *a, const char *b) {
    while (*a && upper(*a) == upper(*b)) {
        a++;
        b++;
    }
    return upper(*a) - upper(*b);
}

/**
 * Whether one entry belongs before another: by kind, then by name.
 *
 * @param a  an entry
 * @param b  another entry
 * @return   true if a comes first
 */
static bool comes_before(const entry_t *a, const entry_t *b) {
    if (a->kind != b->kind) {
        return a->kind < b->kind;
    }
    return compare_names(a->name, b->name) < 0;
}

/**
 * Sorts the entries (insertion sort: directories are not that big).
 *
 * @param count  how many entries there are
 */
static void sort_entries(size_t count) {
    static entry_t moving;
    for (size_t i = 1; i < count; i++) {
        size_t j = i;
        moving   = entries[i];
        for (; j > 0 && comes_before(&moving, &entries[j - 1]); j--) {
            entries[j] = entries[j - 1];
        }
        entries[j] = moving;
    }
}

/**
 * Adds an entry to the list, if there is room.
 *
 * @param d     the dialog
 * @param kind  what it is
 * @param name  its name
 * @param size  a file's size
 */
static void add_entry(dialog_t *d, entry_kind_t kind, const char *name, uint64_t size) {
    if (d->count >= MAX_ENTRIES) {
        return;
    }
    entry_t *e = &entries[d->count++];
    e->kind    = kind;
    e->size    = size;
    e->name[0] = 0;
    text_append(e->name, sizeof e->name, name);
}

/**
 * Adds every drive to the list, as "#8", from the disks the KERNAL lists
 * (each disk names the device numbers on it, as "8 9").
 *
 * @param d  the dialog
 */
static void add_drives(dialog_t *d) {
    kernal_device_info_t info;
    int64_t              disks = k_device(KERNAL_DEVICE_DISK, 0, &info);

    for (int64_t i = 0; i < disks; i++) {
        k_device(KERNAL_DEVICE_DISK, (uint64_t)i, &info);

        /* Each number, ended by a space or the end, becomes "#n". */
        char   name[8] = "#";
        size_t n       = 1;
        for (const char *c = info.devices;; c++) {
            if (*c >= '0' && *c <= '9' && n + 1 < sizeof name) {
                name[n++] = *c;
                continue;
            }
            if (n > 1) {
                name[n] = 0;
                add_entry(d, ENTRY_DRIVE, name, 0);
                n = 1;
            }
            if (!*c) {
                break;
            }
        }
    }
}

/**
 * Reads a drive as the dialog names it: "#" and a device number.
 *
 * @param text  the text, such as "#9"
 * @return      the device number, or -1 if the text is not one
 */
static int parse_device(const char *text) {
    if (text[0] != '#' || !text[1]) {
        return -1;
    }

    /* Digits only, and no more than a device number needs. */
    int device = 0;
    for (const char *c = text + 1; *c; c++) {
        if (*c < '0' || *c > '9' || device > 255) {
            return -1;
        }
        device = device * 10 + (*c - '0');
    }
    return device;
}

/**
 * Reads the directory shown into the list, sorted, with ".." above it and
 * the drives after it.
 *
 * @param d  the dialog
 * @return   0, or a KERNAL_ERR_* code (the list then holds only the drives)
 */
static int64_t read_directory(dialog_t *d) {
    d->count    = 0;
    d->selected = 0;
    d->first    = 0;

    int64_t handle = k_drive_set(d->drive);
    handle         = handle < 0 ? handle : k_opendir(d->dir);
    if (handle >= 0) {
        if (strcmp(d->dir, "/") != 0) {
            add_entry(d, ENTRY_PARENT, "..", 0);
        }
        kernal_file_info_t info;
        while (k_readdir(handle, &info) > 0) {
            bool is_dir = (info.attributes & KERNAL_ATTR_DIRECTORY) != 0;
            add_entry(d, is_dir ? ENTRY_DIRECTORY : ENTRY_FILE, info.name, info.size);
        }
        k_close(handle);
        sort_entries(d->count);
    }

    add_drives(d);
    return handle < 0 ? handle : 0;
}

/**
 * Builds a path from a directory and a name in it.
 *
 * @param out   receives the path
 * @param dir   the directory, from the root
 * @param name  the name; one starting with '/' is a path from the root already
 */
static void join_path(char *out, const char *dir, const char *name) {
    out[0] = 0;
    if (name[0] != '/') {
        text_append(out, PATH_SIZE, dir);
        if (strcmp(dir, "/") != 0) {
            text_append(out, PATH_SIZE, "/");
        }
    }
    text_append(out, PATH_SIZE, name);
}

/**
 * Shows another directory; if it cannot be read, the drive's root instead.
 *
 * @param d     the dialog
 * @param path  the directory, from the root
 */
static void show_directory(dialog_t *d, const char *path) {
    d->dir[0] = 0;
    text_append(d->dir, sizeof d->dir, path);
    int64_t result = read_directory(d);
    if (result < 0) {
        text_append(d->error, sizeof d->error, error_text(result));
        memcpy(d->dir, "/", 2);
        read_directory(d);
    }
}

/**
 * Goes up to the directory around the one shown.
 *
 * @param d  the dialog
 */
static void go_up(dialog_t *d) {
    char   path[PATH_SIZE];
    size_t len = strlen(d->dir);

    /* Cut off the last name; what is left of "/GAMES" is "/". */
    memcpy(path, d->dir, len + 1);
    while (len > 1 && path[len - 1] != '/') {
        len--;
    }
    path[len > 1 ? len - 1 : 1] = 0;
    show_directory(d, path);
}

/**
 * Shows another drive, in its current directory.
 *
 * @param d       the dialog
 * @param device  the drive's device number
 */
static void go_drive(dialog_t *d, int device) {
    char path[PATH_SIZE];
    if (k_drive_set(device) < 0 || k_getcwd(path, sizeof path) < 0) {
        text_append(d->error, sizeof d->error, error_text(KERNAL_ERR_NO_DRIVE));
        return;
    }
    d->drive = device;
    show_directory(d, path);
}

/**
 * Draws one entry of the list: its name, and its size or what it is.
 *
 * @param d    the dialog
 * @param row  the screen row
 * @param i    the entry, or past the last for an empty row
 */
static void draw_entry(const dialog_t *d, uint32_t row, size_t i) {
    char line[PATH_SIZE + 32] = "  ";
    if (i < d->count) {
        const entry_t *e = &entries[i];
        text_append(line, sizeof line, e->name);

        /* The size or kind goes in a column after the longest 8.3 name. */
        static const char *const kinds[] = { "<UP>", "<DIR>", "", "<DRIVE>" };
        char                     what[21];
        if (e->kind == ENTRY_FILE) {
            format_number(what, e->size);
        } else {
            what[0] = 0;
            text_append(what, sizeof what, kinds[e->kind]);
        }
        for (size_t len = strlen(line); len < 16; len++) {
            line[len]     = ' ';
            line[len + 1] = 0;
        }
        text_append(line, sizeof line, " ");
        text_append(line, sizeof line, what);
    }
    screen_text(0, row, line, screen_cols(), i == d->selected && i < d->count);
}

#define LIST_ROW 2 /* the list's first row, under the title bar and an empty row */

/**
 * How many rows the list has: all but the title bar, the name line, the
 * help bar and the empty rows after each of the first two and the list.
 *
 * @return  rows
 */
static uint32_t list_rows(void) {
    return screen_rows() - 6;
}

/**
 * Draws the dialog and puts the cursor at the end of the name line.
 *
 * @param d  the dialog
 */
static void draw(const dialog_t *d) {
    char title[PATH_SIZE + 16];
    title[0] = 0;
    text_append(title, sizeof title, d->kind == DIALOG_OPEN ? " OPEN FILE  " : " SAVE AS  ");
    char drive[8];
    device_text(drive, d->drive);
    text_append(title, sizeof title, drive);
    text_append(title, sizeof title, " ");
    text_append(title, sizeof title, d->dir);
    screen_text(0, 0, title, screen_cols(), true);
    screen_text(0, 1, "", screen_cols(), false);

    for (uint32_t row = 0; row < list_rows(); row++) {
        draw_entry(d, LIST_ROW + row, d->first + row);
    }
    screen_text(0, LIST_ROW + list_rows(), "", screen_cols(), false);

    /* The name line, then help or an error. */
    uint32_t name_row             = screen_rows() - 3;
    char     name[PATH_SIZE + 16] = "FILE NAME: ";
    text_append(name, sizeof name, d->name);
    screen_text(0, name_row, name, screen_cols(), false);
    screen_text(0, name_row + 1, "", screen_cols(), false);
    screen_text(0, screen_rows() - 1, d->error[0] ? d->error : HELP, screen_cols(), true);

    size_t col = strlen(name);
    screen_cursor(col < screen_cols() ? (uint32_t)col : screen_cols() - 1, name_row);
}

/**
 * Moves the selection and scrolls the list so that it stays in view. A
 * file chosen puts its name in the name line; anything else empties it.
 *
 * @param d      the dialog
 * @param delta  how many entries to move, negative for up
 */
static void move_selection(dialog_t *d, int64_t delta) {
    if (d->count == 0) {
        return;
    }
    int64_t to  = (int64_t)d->selected + delta;
    int64_t max = (int64_t)d->count - 1;
    d->selected = (size_t)(to < 0 ? 0 : to > max ? max : to);

    if (d->selected < d->first) {
        d->first = d->selected;
    } else if (d->selected >= d->first + list_rows()) {
        d->first = d->selected - list_rows() + 1;
    }

    d->name[0] = 0;
    if (entries[d->selected].kind == ENTRY_FILE) {
        text_append(d->name, sizeof d->name, entries[d->selected].name);
    }
}

/**
 * Acts on the entry chosen: enters a directory or drive, or takes a file.
 *
 * @param d     the dialog
 * @param path  receives a file's path from the root
 * @return      true if a file was taken
 */
static bool choose_entry(dialog_t *d, char *path) {
    if (d->count == 0) {
        return false;
    }

    const entry_t *e = &entries[d->selected];
    char           sub[PATH_SIZE];
    switch (e->kind) {
    case ENTRY_PARENT:
        go_up(d);
        return false;
    case ENTRY_DIRECTORY:
        join_path(sub, d->dir, e->name);
        show_directory(d, sub);
        return false;
    case ENTRY_DRIVE:
        go_drive(d, parse_device(e->name));
        return false;
    default:
        join_path(path, d->dir, e->name);
        return true;
    }
}

/**
 * Acts on the name typed: "#9" goes to a drive, ".." up, the name of a
 * directory into it; any other name is the file.
 *
 * @param d     the dialog
 * @param path  receives the file's path from the root
 * @return      true if a file was taken
 */
static bool choose_name(dialog_t *d, char *path) {
    char typed[PATH_SIZE];
    memcpy(typed, d->name, strlen(d->name) + 1);
    d->name[0] = 0;

    int device = parse_device(typed);
    if (device >= 0) {
        go_drive(d, device);
        return false;
    }
    if (strcmp(typed, "..") == 0) {
        go_up(d);
        return false;
    }

    /* A directory is entered; anything else is the file's name. */
    join_path(path, d->dir, typed);
    kernal_file_info_t info;
    if (k_drive_set(d->drive) == 0 && k_stat(path, &info) == 0
        && (info.attributes & KERNAL_ATTR_DIRECTORY)) {
        show_directory(d, path);
        return false;
    }
    return true;
}

/**
 * Handles one key in the dialog.
 *
 * @param d     the dialog
 * @param key   the key
 * @param path  receives the file's path when one is chosen
 * @return      1 if a file was chosen, -1 if cancelled, 0 to go on
 */
static int handle_key(dialog_t *d, int key, char *path) {
    int64_t page = (int64_t)list_rows();
    size_t  len  = strlen(d->name);

    switch (key) {
    case KEY_CLEAR:
        return -1;
    case KEY_RETURN:
        return (len ? choose_name(d, path) : choose_entry(d, path)) ? 1 : 0;
    case KEY_BACKSPACE:
        if (len) {
            d->name[len - 1] = 0;
        } else {
            go_up(d);
        }
        return 0;
    case KEY_UP:
    case KEY_DOWN:
    case KEY_PAGE_UP:
    case KEY_PAGE_DOWN:
        move_selection(d, key == KEY_UP        ? -1
                          : key == KEY_DOWN    ? 1
                          : key == KEY_PAGE_UP ? -page
                                               : page);
        return 0;
    case KEY_HOME:
    case KEY_END:
        move_selection(d, key == KEY_HOME ? -(int64_t)d->count : (int64_t)d->count);
        return 0;
    default:
        if (key >= 0x20 && key < 0x7F && len + 1 < sizeof d->name) {
            d->name[len]     = (char)key;
            d->name[len + 1] = 0;
        }
        return 0;
    }
}

/**
 * Starts the dialog in the directory of a file, or in the drive's current
 * directory if there is no file yet.
 *
 * @param d      the dialog
 * @param drive  the drive's device number
 * @param path   the file's path from the root, or ""
 */
static void start(dialog_t *d, int drive, const char *path) {
    d->drive    = drive;
    d->name[0]  = 0;
    d->error[0] = 0;
    if (!path[0]) {
        go_drive(d, drive);
        return;
    }

    /* The directory part of the path, and the file's name in the name line. */
    char   dir[PATH_SIZE];
    size_t cut = strlen(path);
    while (cut > 0 && path[cut - 1] != '/') {
        cut--;
    }
    memcpy(dir, path, cut);
    dir[cut > 1 ? cut - 1 : 1] = 0;
    dir[0]                     = '/';
    show_directory(d, dir);
    text_append(d->name, sizeof d->name, path + cut);
}

/**
 * Lets the user choose a file to open or to save as.
 *
 * @param kind   DIALOG_OPEN or DIALOG_SAVE (only the title differs)
 * @param drive  the drive to start on; receives the file's drive
 * @param path   the file to start from, from the root, or ""; receives the
 *               file chosen (PATH_SIZE bytes)
 * @return       true if a file was chosen, false if cancelled
 */
bool dialog_choose(dialog_kind_t kind, int *drive, char *path) {
    static dialog_t d;
    char            chosen[PATH_SIZE];
    d.kind = kind;
    start(&d, *drive, path);

    /* Keys until a file is chosen or ESC; path stays as it was on ESC. */
    for (;;) {
        draw(&d);
        int key    = keys_without_shift(screen_getkey());
        d.error[0] = 0;

        int result = handle_key(&d, key, chosen);
        if (result < 0) {
            return false;
        }
        if (result > 0) {
            *drive = d.drive;
            memcpy(path, chosen, strlen(chosen) + 1);
            return true;
        }
    }
}
