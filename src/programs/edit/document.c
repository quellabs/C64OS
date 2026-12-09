/*
 * The file being edited: starting a new text, loading a file, saving it.
 *
 * Paths are kept from the drive's root ("/GAMES/GUESS.BAS") with the drive's
 * device number apart, and the drive is selected before each file call: the KERNAL
 * takes paths on the selected drive. Files are loaded with CR LF line ends
 * turned into LF, and saved with LF, as BASIC writes them.
 */
#include "edit.h"
#include "lib/lib.h"

/**
 * A KERNAL error code in words, for the status line.
 *
 * @param code  a KERNAL_ERR_* code
 * @return      the text
 */
const char *error_text(int64_t code) {
    static const char *const texts[] = {
        "BAD ARGUMENT",  "FILE NOT FOUND",    "NOT A DIRECTORY", "IS A DIRECTORY",
        "PATH TOO LONG", "DISK ERROR",        "TOO MANY FILES",  "NO SUCH DRIVE",
        "BAD HANDLE",    "OUT OF MEMORY",     "NOT A PROGRAM",   "BUSY",
        "FILE EXISTS",   "DISK FULL",         "BAD FILE NAME",   "DIRECTORY NOT EMPTY",
        "FILE IN USE",   "FILE IS READ-ONLY",
    };
    if (code < 0 && -code <= (int64_t)(sizeof texts / sizeof texts[0])) {
        return texts[-code - 1];
    }
    return "ERROR";
}

/**
 * Puts a message in the status line: a text, then an error's words.
 *
 * @param ed    the editor
 * @param what  the text, such as "CANNOT SAVE: "
 * @param code  a KERNAL_ERR_* code
 */
static void report(editor_t *ed, const char *what, int64_t code) {
    ed->message[0] = 0;
    text_append(ed->message, sizeof ed->message, what);
    text_append(ed->message, sizeof ed->message, error_text(code));
}

/**
 * Starts an empty text without a file name, on the selected drive.
 *
 * @param ed  the editor
 */
void document_new(editor_t *ed) {
    buffer_clear(&ed->text);
    ed->cursor  = 0;
    ed->top     = 0;
    ed->left    = 0;
    ed->col     = 0;
    ed->changed = false;
    ed->path[0] = 0;

    int64_t drive = k_drive_get();
    ed->drive     = drive > 0 ? (int)drive : 8;
}

/**
 * Takes out the CR of each CR LF pair, in place.
 *
 * @param data  the bytes
 * @param size  how many
 * @return      how many are left
 */
static size_t strip_cr(char *data, size_t size) {
    size_t out = 0;
    for (size_t i = 0; i < size; i++) {
        if (!(data[i] == '\r' && i + 1 < size && data[i + 1] == '\n')) {
            data[out++] = data[i];
        }
    }
    return out;
}

/**
 * Reads a whole file into the text.
 *
 * @param ed    the editor
 * @param path  the file, on the selected drive
 * @param size  its size
 * @return      0, or a KERNAL_ERR_* code (the text is then empty)
 */
static int64_t read_file(editor_t *ed, const char *path, uint64_t size) {
    char *data = buffer_fill_begin(&ed->text, size);
    if (!data) {
        return KERNAL_ERR_NO_MEMORY;
    }
    int64_t handle = k_open(path);
    if (handle < 0) {
        return handle;
    }

    /* Read until the size is reached or the file ends early. */
    uint64_t got = 0;
    int64_t  n   = 1;
    while (got < size && n > 0) {
        n = k_read(handle, data + got, size - got);
        got += n > 0 ? (uint64_t)n : 0;
    }
    k_close(handle);
    if (n < 0) {
        return n;
    }
    buffer_fill_end(&ed->text, strip_cr(data, got));
    return 0;
}

/**
 * Loads a file to edit. A file that does not exist yet starts as an empty
 * text with that name, which saving creates.
 *
 * @param ed     the editor
 * @param drive  the file's drive: its device number
 * @param path   the file's path from the drive's root
 * @return       true if the editor now holds the file
 */
bool document_load(editor_t *ed, int drive, const char *path) {
    kernal_file_info_t info;
    int64_t            result = k_drive_set(drive);
    result                    = result < 0 ? result : k_stat(path, &info);

    /* A new file, or an error that leaves the text as it was. */
    if (result == KERNAL_ERR_NOT_FOUND) {
        document_new(ed);
        text_append(ed->message, sizeof ed->message, "NEW FILE");
    } else if (result == 0 && (info.attributes & KERNAL_ATTR_DIRECTORY)) {
        report(ed, "CANNOT OPEN: ", KERNAL_ERR_IS_DIRECTORY);
        return false;
    } else if (result < 0) {
        report(ed, "CANNOT OPEN: ", result);
        return false;
    } else {
        /* A file that cannot be read leaves an empty, nameless text: saving
         * it must not overwrite the file. */
        document_new(ed);
        result = read_file(ed, path, info.size);
        if (result < 0) {
            document_new(ed);
            report(ed, "CANNOT OPEN: ", result);
            return false;
        }
    }

    ed->drive = drive;
    memcpy(ed->path, path, strlen(path) + 1);
    return true;
}

/**
 * Writes the text to a file, replacing what was in it.
 *
 * @param ed     the editor
 * @param drive  the file's drive: its device number
 * @param path   the file's path from the drive's root
 * @return       true if it was saved; the editor then names that file
 */
bool document_save(editor_t *ed, int drive, const char *path) {
    int64_t handle = k_drive_set(drive);
    handle         = handle < 0 ? handle : k_open_mode(path, KERNAL_MODE_WRITE);
    if (handle < 0) {
        report(ed, "CANNOT SAVE: ", handle);
        return false;
    }

    /* The text is in two runs, before and after the gap. */
    const char *first, *second;
    size_t      first_len, second_len;
    buffer_halves(&ed->text, &first, &first_len, &second, &second_len);
    int64_t written = k_write(handle, first, first_len);
    if (written == (int64_t)first_len) {
        written = k_write(handle, second, second_len) == (int64_t)second_len ? 0 : -1;
    }
    k_close(handle);
    if (written != 0) {
        report(ed, "CANNOT SAVE: ", written < 0 ? written : KERNAL_ERR_DISK_FULL);
        return false;
    }

    ed->drive   = drive;
    ed->changed = false;
    memcpy(ed->path, path, strlen(path) + 1);
    text_append(ed->message, sizeof ed->message, "SAVED");
    return true;
}

/**
 * Whether a file or directory exists.
 *
 * @param drive  its drive: its device number
 * @param path   its path from the drive's root
 * @return       true if it does
 */
bool document_exists(int drive, const char *path) {
    kernal_file_info_t info;
    return k_drive_set(drive) == 0 && k_stat(path, &info) == 0;
}

/**
 * Writes a drive's device number as the wedge's @# names it: "#8".
 *
 * @param out     receives the text, NUL-terminated (8 bytes are enough)
 * @param device  the device number
 */
void device_text(char *out, int device) {
    out[0] = '#';
    format_number(out + 1, (uint64_t)device);
}

/**
 * The file's name for the status bar: device and path, as "#8 /GUESS.BAS",
 * or UNTITLED.
 *
 * @param ed  the editor
 * @return    the name (valid until the next call)
 */
const char *document_name(const editor_t *ed) {
    static char name[PATH_SIZE + 8];
    if (!ed->path[0]) {
        return "UNTITLED";
    }
    device_text(name, ed->drive);
    text_append(name, sizeof name, " ");
    text_append(name, sizeof name, ed->path);
    return name;
}
