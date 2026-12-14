/*
 * TFileDialog: choosing a file to open or to save as. It has the name
 * line, the files of a directory in two columns (the directory above as
 * "../", directories with a "/" after them, files, then the drives as
 * "#8"), an information pane with the directory and the focused entry,
 * and the Open (or Save) and Cancel buttons. Moving in the list puts the
 * focused entry's name in the name line. Opening a name that is a
 * directory, "..", or a drive goes there; any other name is the file
 * chosen. Where the files come from is a tv_file_system_t: the KERNAL's
 * (sixtyfs.c) or the tests'.
 *
 * The dialog keeps its own directory, from the drive's root: it changes
 * no drive's current directory.
 */
#include "tvision/tvision.h"
#include "lib/lib.h"

#define MAX_FILES 1024

/* cpInfoPane, of the dialog's palette. */
static const char info_palette[] = "\x1E";

/* Kinds of entries, in the order the list shows them. */
typedef enum {
    ENTRY_PARENT,
    ENTRY_DIRECTORY,
    ENTRY_FILE,
    ENTRY_DRIVE
} entry_kind_t;

/* An entry: text is what the list and the name line show. */
typedef struct {
    entry_kind_t kind;
    uint64_t     size;
    char         text[TV_PATH_SIZE + 1];
} entry_t;

typedef struct {
    tv_dialog_t             dialog;
    const tv_file_system_t *fs;
    tv_input_line_t        *name;
    tv_list_viewer_t       *files;
    entry_t                *entries;
    entry_t               **order; /* the entries sorted */
    int                     count, last_focused;
    int                     drive;
    char                    dir[TV_PATH_SIZE];
    char                    result[TV_PATH_SIZE];
    const char             *error; /* shown in the pane until the focus moves */
} file_dialog_t;

/* The information pane (TFileInfoPane). */
typedef struct {
    tv_view_t      view;
    file_dialog_t *fd;
} info_pane_t;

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
 * Whether one entry belongs before another: by kind, then by name with
 * case ignored, as FAT compares names.
 *
 * @param a  an entry
 * @param b  another entry
 * @return   true if a comes first
 */
static bool comes_before(const entry_t *a, const entry_t *b) {
    if (a->kind != b->kind) {
        return a->kind < b->kind;
    }
    const char *p = a->text, *q = b->text;
    while (*p && upper(*p) == upper(*q)) {
        p++;
        q++;
    }
    return upper(*p) < upper(*q);
}

/**
 * Adds an entry, if there is room.
 *
 * @param fd    the dialog
 * @param kind  what it is
 * @param name  its name
 * @param size  a file's size
 */
static void add_entry(file_dialog_t *fd, entry_kind_t kind, const char *name, uint64_t size) {
    if (fd->count >= MAX_FILES) {
        return;
    }
    entry_t *e = &fd->entries[fd->count];
    size_t   n = strlen(name);
    n          = n < TV_PATH_SIZE - 1 ? n : TV_PATH_SIZE - 1;
    memcpy(e->text, name, n);
    e->text[n] = 0;
    if (kind == ENTRY_DIRECTORY || kind == ENTRY_PARENT) {
        memcpy(e->text + n, "/", 2);
    }
    e->kind                = kind;
    e->size                = size;
    fd->order[fd->count++] = e;
}

/**
 * Takes an entry the file system lists (a tv_dir_add_fn_t).
 *
 * @param ctx        the dialog
 * @param name       its name
 * @param size       a file's size
 * @param directory  whether it is a directory
 */
static void add_listed(void *ctx, const char *name, uint64_t size, bool directory) {
    if (strcmp(name, ".") != 0 && strcmp(name, "..") != 0) {
        add_entry(ctx, directory ? ENTRY_DIRECTORY : ENTRY_FILE, name, size);
    }
}

/**
 * Adds the drives, as "#8".
 *
 * @param fd  the dialog
 */
static void add_drives(file_dialog_t *fd) {
    int devices[32];
    int count = fd->fs->drives(devices, 32);
    for (int i = 0; i < count; i++) {
        char name[8] = "#";
        int  n = 1, d = devices[i];
        for (int div = 100; div > 0; div /= 10) {
            if (d >= div || div == 1) {
                name[n++] = (char)('0' + d / div % 10);
            }
        }
        name[n] = 0;
        add_entry(fd, ENTRY_DRIVE, name, 0);
    }
}

/**
 * Sorts the entries (insertion sort of pointers: directories are not that
 * big).
 *
 * @param fd  the dialog
 */
static void sort_entries(file_dialog_t *fd) {
    for (int i = 1; i < fd->count; i++) {
        entry_t *moving = fd->order[i];
        int      j      = i;
        for (; j > 0 && comes_before(moving, fd->order[j - 1]); j--) {
            fd->order[j] = fd->order[j - 1];
        }
        fd->order[j] = moving;
    }
}

/**
 * Reads a directory into the list: ".." unless it is the root, its
 * entries, the drives.
 *
 * @param fd     the dialog
 * @param drive  the drive
 * @param dir    the directory, from the root
 * @return       0, or the file system's error (the list is then empty)
 */
static int read_directory(file_dialog_t *fd, int drive, const char *dir) {
    fd->count = 0;
    if (strcmp(dir, "/") != 0) {
        add_entry(fd, ENTRY_PARENT, "..", 0);
    }
    int result = fd->fs->read_dir(drive, dir, add_listed, fd);
    if (result < 0) {
        fd->count = 0;
        tv_list_viewer_set_range(fd->files, 0);
        return result;
    }
    add_drives(fd);
    sort_entries(fd);

    fd->drive = drive;
    memmove(fd->dir, dir, strlen(dir) + 1);
    tv_list_viewer_set_range(fd->files, fd->count);
    tv_list_viewer_focus_item(fd->files, 0);
    fd->last_focused = fd->files->focused;
    return 0;
}

/**
 * Builds a path from the directory shown and a name in it.
 *
 * @param fd    the dialog
 * @param out   receives the path (TV_PATH_SIZE bytes)
 * @param name  the name; one starting with '/' is a path from the root
 */
static void join_path(const file_dialog_t *fd, char *out, const char *name) {
    size_t len = 0;
    if (name[0] != '/') {
        len = strlen(fd->dir);
        memcpy(out, fd->dir, len);
        if (len > 1) {
            out[len++] = '/';
        }
    }
    size_t n = strlen(name);
    n        = len + n < TV_PATH_SIZE ? n : TV_PATH_SIZE - 1 - len;
    memcpy(out + len, name, n);
    out[len + n] = 0;
}

/**
 * Goes to a directory; if it cannot be read, says why and shows the one
 * shown before again (its drive's root if that fails too).
 *
 * @param fd     the dialog
 * @param drive  the drive
 * @param dir    the directory, from the root
 */
static void go_to(file_dialog_t *fd, int drive, const char *dir) {
    int result = read_directory(fd, drive, dir);
    fd->error  = result < 0 ? fd->fs->error_text(result) : NULL;
    if (result < 0 && read_directory(fd, fd->drive, fd->dir) < 0) {
        read_directory(fd, fd->drive, "/");
    }
    tv_input_line_set_text(fd->name, "");
    tv_draw_view(&fd->dialog.window.group.view);
}

/**
 * Goes up to the directory around the one shown.
 *
 * @param fd  the dialog
 */
static void go_up(file_dialog_t *fd) {
    char   path[TV_PATH_SIZE];
    size_t len = strlen(fd->dir);
    memcpy(path, fd->dir, len + 1);

    /* Cut off the last name; what is left of "/GAMES" is "/". */
    while (len > 1 && path[len - 1] != '/') {
        len--;
    }
    path[len > 1 ? len - 1 : 1] = 0;
    go_to(fd, fd->drive, path);
}

/**
 * Reads a drive as the dialog names it: "#" and its device number.
 *
 * @param text  the text, such as "#9"
 * @return      the device number, or -1 if the text is not one
 */
static int parse_drive(const char *text) {
    if (text[0] != '#' || !text[1]) {
        return -1;
    }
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
 * Goes to a drive, in its current directory.
 *
 * @param fd     the dialog
 * @param drive  its device number
 */
static void go_drive(file_dialog_t *fd, int drive) {
    char dir[TV_PATH_SIZE];
    int  result = fd->fs->current_dir(drive, dir, sizeof dir);
    if (result < 0) {
        fd->error = fd->fs->error_text(result);
        tv_input_line_select_all(fd->name, true);
        tv_draw_view(&fd->dialog.window.group.view);
        return;
    }
    go_to(fd, drive, dir);
}

/**
 * Opens a name: a drive, "..", or a directory is gone to; anything else
 * is the file chosen (TFileDialog::valid).
 *
 * @param fd    the dialog
 * @param name  the name, from the name line or the list
 * @return      true if it is the file chosen
 */
static bool open_name(file_dialog_t *fd, const char *name) {
    char   typed[TV_PATH_SIZE];
    size_t len = strlen(name);
    len        = len < sizeof typed ? len : sizeof typed - 1;
    memcpy(typed, name, len);
    typed[len] = 0;

    /* A drive, or up: "..", "../". */
    bool dir_only                   = len > 1 && typed[len - 1] == '/';
    typed[dir_only ? len - 1 : len] = 0;
    if (parse_drive(typed) >= 0) {
        go_drive(fd, parse_drive(typed));
        return false;
    }
    if (strcmp(typed, "..") == 0) {
        go_up(fd);
        return false;
    }

    /* A directory is gone to; anything else is the file. */
    char path[TV_PATH_SIZE];
    join_path(fd, path, typed);
    if (dir_only || fd->fs->kind(fd->drive, path) == 1) {
        go_to(fd, fd->drive, path);
        return false;
    }
    memcpy(fd->result, path, strlen(path) + 1);
    return true;
}

/**
 * TFileDialog::valid: Open takes the name typed, or the focused entry if
 * none is typed; only a file ends the dialog.
 *
 * @param v        the dialog
 * @param command  the command it ends with
 * @return         false to stay
 */
static bool file_dialog_valid(tv_view_t *v, uint16_t command) {
    file_dialog_t *fd = (file_dialog_t *)v;
    if (command == TV_CM_CANCEL || command == 0) {
        return true;
    }
    const char *name = fd->name->data;
    while (*name == ' ') {
        name++;
    }
    if (!*name) {
        if (fd->count == 0) {
            return false;
        }
        name = fd->order[fd->files->focused]->text;
    }
    return open_name(fd, name);
}

/**
 * TFileDialog::handleEvent: a double click in the list opens the entry;
 * moving the list's focus puts its name in the name line.
 *
 * @param v  the dialog
 * @param e  the event
 */
static void file_dialog_handle_event(tv_view_t *v, tv_event_t *e) {
    file_dialog_t *fd = (file_dialog_t *)v;
    if (e->what == TV_EV_BROADCAST && e->message.command == TV_CM_LIST_ITEM_SELECTED) {
        tv_event_t ok      = { .what = TV_EV_COMMAND };
        ok.message.command = TV_CM_OK;
        tv_put_event(v, &ok);
        tv_clear_event(v, e);
        return;
    }
    tv_dialog_vtable.handle_event(v, e);

    /* The list's focus moved: its entry goes in the name line. */
    if (fd->files->focused != fd->last_focused && fd->count > 0) {
        fd->last_focused = fd->files->focused;
        fd->error        = NULL;
        tv_input_line_set_text(fd->name, fd->order[fd->files->focused]->text);
        tv_draw_view(v);
    }
}

/**
 * Frees the entries.
 *
 * @param v  the dialog
 */
static void file_dialog_shutdown(tv_view_t *v) {
    const file_dialog_t *fd = (const file_dialog_t *)v;
    tv_free(fd->entries);
    tv_free(fd->order);
    tv_window_shutdown(v);
}

static const tv_vtable_t file_dialog_vtable = {
    .base         = &tv_dialog_vtable,
    .name         = "TFileDialog",
    .handle_event = file_dialog_handle_event,
    .valid        = file_dialog_valid,
    .shutdown     = file_dialog_shutdown,
};

/**
 * The text of an entry in the list (TFileList::getText).
 *
 * @param l     the list
 * @param item  the entry
 * @return      its text
 */
static const char *file_text(tv_list_viewer_t *l, int item) {
    const file_dialog_t *fd = (const file_dialog_t *)l->view.owner;
    return fd->order[item]->text;
}

/**
 * Appends a number to a text.
 *
 * @param out    the text
 * @param size   its room in bytes
 * @param value  the number
 */
static void append_number(char *out, size_t size, uint64_t value) {
    char   digits[24];
    size_t n = 0, len = strlen(out);
    do {
        digits[n++] = (char)('0' + value % 10);
        value /= 10;
    } while (value > 0);
    while (n > 0 && len + 1 < size) {
        out[len++] = digits[--n];
    }
    out[len] = 0;
}

/**
 * Appends a text to another, as far as there is room.
 *
 * @param out   the text
 * @param size  its room in bytes
 * @param s     what to append
 */
static void append(char *out, size_t size, const char *s) {
    size_t len = strlen(out);
    while (*s && len + 1 < size) {
        out[len++] = *s++;
    }
    out[len] = 0;
}

/**
 * The pane's second line: an error, or the focused entry and its size or
 * kind.
 *
 * @param fd    the dialog
 * @param out   receives it
 * @param size  its room in bytes
 */
static void entry_info(const file_dialog_t *fd, char *out, size_t size) {
    out[0] = 0;
    if (fd->error) {
        append(out, size, fd->error);
        return;
    }
    if (fd->count == 0) {
        return;
    }
    static const char *const kinds[] = { "Up", "Directory", "", "Drive" };
    const entry_t           *e       = fd->order[fd->files->focused];
    append(out, size, e->text);
    append(out, size, "  ");
    if (e->kind == ENTRY_FILE) {
        append_number(out, size, e->size);
        append(out, size, " bytes");
    } else {
        append(out, size, kinds[e->kind]);
    }
}

/**
 * TFileInfoPane::draw: the drive and directory, then the focused entry.
 *
 * @param v  the pane
 */
static void info_draw(tv_view_t *v) {
    const file_dialog_t *fd                      = ((info_pane_t *)v)->fd;
    tv_color_t           color                   = tv_get_color(v, 1);
    char                 line[TV_PATH_SIZE + 32] = " #";
    tv_draw_buffer_t     b;

    append_number(line, sizeof line, (uint64_t)fd->drive);
    append(line, sizeof line, " ");
    append(line, sizeof line, fd->dir);
    tv_move_char(&b, 0, ' ', color, v->size.x);
    tv_move_str(&b, 0, line, color);
    tv_write_line(v, 0, 0, v->size.x, 1, &b);

    line[0] = ' ';
    entry_info(fd, line + 1, sizeof line - 1);
    tv_move_char(&b, 0, ' ', color, v->size.x);
    tv_move_str(&b, 0, line, color);
    tv_write_line(v, 0, 1, v->size.x, v->size.y - 1, &b);
}

/**
 * TFileInfoPane::getPalette.
 *
 * @param v  the pane
 * @return   its palette
 */
static tv_palette_t info_get_palette(const tv_view_t *v) {
    (void)v;
    return tv_palette(info_palette, sizeof info_palette - 1);
}

static const tv_vtable_t info_vtable = {
    .base        = &tv_view_vtable,
    .name        = "TFileInfoPane",
    .draw        = info_draw,
    .get_palette = info_get_palette,
};

/**
 * Adds a view with a label above it.
 *
 * @param g     the dialog's group
 * @param v     the view
 * @param x     the label's column
 * @param y     its row
 * @param text  its text
 */
static void add_labelled(tv_group_t *g, tv_view_t *v, int x, int y, const char *text) {
    tv_rect_t r = tv_rect(x, y, x + (int)tv_cstr_len(text) + 2, y + 1);
    tv_insert(g, v);
    tv_insert(g, tv_label_new(&r, text, v));
}

/**
 * Puts the dialog's views in: the name line, the list with its scroll
 * bar, the buttons and the pane (TFileDialog's constructor).
 *
 * @param fd      the dialog
 * @param button  the first button's title, such as "~O~pen"
 * @return        false without memory
 */
static bool add_views(file_dialog_t *fd, const char *button) {
    tv_group_t *g        = &fd->dialog.window.group;
    tv_rect_t   r        = tv_rect(3, 3, 31, 4);
    fd->name             = tv_input_line_new(&r, TV_PATH_SIZE - 1);
    r                    = tv_rect(3, 14, 34, 15);
    tv_scroll_bar_t *bar = tv_scroll_bar_new(&r);
    fd->files            = tv_alloc_zero(sizeof *fd->files);
    info_pane_t *info    = tv_alloc_zero(sizeof *info);
    if (!fd->name || !bar || !fd->files || !info) {
        return false;
    }
    add_labelled(g, &fd->name->view, 2, 2, "~N~ame");
    r = tv_rect(3, 6, 34, 14);
    tv_list_viewer_init(fd->files, &r, 2, NULL, bar);
    fd->files->get_text = file_text;
    add_labelled(g, &fd->files->view, 2, 5, "~F~iles");
    tv_insert(g, &bar->view);

    r = tv_rect(35, 3, 46, 5);
    tv_insert(g, tv_button_new(&r, button, TV_CM_OK, TV_BF_DEFAULT));
    r = tv_rect(35, 6, 46, 8);
    tv_insert(g, tv_button_new(&r, "Cancel", TV_CM_CANCEL, 0));
    r = tv_rect(1, 16, 48, 18);
    tv_view_init(&info->view, &r);
    info->view.vt = &info_vtable;
    info->fd      = fd;
    tv_insert(g, &info->view);
    return true;
}

/**
 * Makes the dialog, with room for the entries.
 *
 * @param fs      the file system
 * @param title   its title
 * @param button  the first button's title
 * @return        the dialog, or NULL without memory
 */
static file_dialog_t *file_dialog_new(const tv_file_system_t *fs, const char *title,
                                      const char *button) {
    file_dialog_t *fd = tv_alloc_zero(sizeof *fd);
    if (!fd) {
        return NULL;
    }
    tv_rect_t r = tv_rect(0, 0, 49, 19);
    tv_dialog_init(&fd->dialog, &r, title);
    fd->dialog.window.group.view.vt = &file_dialog_vtable;
    fd->dialog.window.group.view.options |= TV_OF_CENTERED;
    fd->fs      = fs;
    fd->dir[0]  = '/';
    fd->entries = tv_alloc(sizeof *fd->entries * MAX_FILES);
    fd->order   = tv_alloc(sizeof *fd->order * MAX_FILES);
    if (!fd->entries || !fd->order || !add_views(fd, button)) {
        tv_destroy(&fd->dialog.window.group.view);
        return NULL;
    }
    return fd;
}

/**
 * Starts in the directory of a file, with its name in the name line, or
 * in the drive's current directory if there is no file yet.
 *
 * @param fd     the dialog
 * @param drive  the drive
 * @param path   the file's path from the root, or ""
 */
static void start(file_dialog_t *fd, int drive, const char *path) {
    fd->drive = drive;
    if (!path[0]) {
        go_drive(fd, drive);
        return;
    }
    char   dir[TV_PATH_SIZE];
    size_t cut = strlen(path);
    while (cut > 0 && path[cut - 1] != '/') {
        cut--;
    }
    memcpy(dir, path, cut);
    dir[cut > 1 ? cut - 1 : 1] = 0;
    dir[0]                     = '/';
    go_to(fd, drive, dir);
    tv_input_line_set_text(fd->name, path + cut);
}

/**
 * Lets the user choose a file in a file dialog.
 *
 * @param fs      where the files are
 * @param title   the dialog's title, such as "Open a File"
 * @param button  its first button's title, such as "~O~pen"
 * @param drive   the drive to start on; receives the file's drive
 * @param path    the file to start from, from the root, or ""; receives
 *                the file chosen (TV_PATH_SIZE bytes)
 * @return        true if a file was chosen, false if cancelled
 */
bool tv_file_dialog(const tv_file_system_t *fs, const char *title, const char *button, int *drive,
                    char *path) {
    file_dialog_t *fd = file_dialog_new(fs, title, button);
    if (!fd) {
        return false;
    }
    start(fd, *drive, path);
    tv_select(&fd->name->view);

    tv_view_t *v      = &fd->dialog.window.group.view;
    bool       chosen = tv_exec_view(&tv_desk_top->group, v) == TV_CM_OK;
    if (chosen) {
        *drive = fd->drive;
        memcpy(path, fd->result, strlen(fd->result) + 1);
    }
    tv_destroy(v);
    return chosen;
}
