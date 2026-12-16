/*
 * The KERNAL jump table: how programs call the kernel.
 *
 * Like the C64's KERNAL jump table at $FF81-$FFF3, a read-only page at a
 * fixed address holds one entry per function, KERNAL_STRIDE bytes apart.
 * A program calls an entry like an ordinary function (Microsoft x64
 * convention, at most 4 arguments, result in RAX); the entry switches to
 * the kernel with the syscall instruction, passing its number in EAX.
 *
 * The numbers below are the interface: new functions are only ever added at
 * the end, so programs keep working with newer kernels. Programs use the
 * k_* names from sdk/sixtyfour.h. Calls that can fail return a negative
 * KERNAL_ERR_* code.
 */
#ifndef SIXTYFOUR_SHARED_KERNAL_H
#define SIXTYFOUR_SHARED_KERNAL_H

#include <stdint.h>
#include "shared/screen.h"

#define KERNAL_TABLE  0x0000F000ULL /* address of entry 0 */
#define KERNAL_STRIDE 16            /* bytes per entry */

/* The table's entries take their arguments as the Microsoft x64 calling
 * convention passes them (RCX, RDX, R8, R9), whatever compiler built the
 * program (docs/programs.md): a pointer to one carries this mark. */
#define KERNAL_CALL __attribute__((ms_abi))

enum kernal_call {
    KERNAL_EXIT,       /* void exit(int code): end the program */
    KERNAL_PUTCHAR,    /* void putchar(int c): print a character */
    KERNAL_PUTS,       /* void puts(const char *s): print a string */
    KERNAL_CLEAR,      /* void clear(void): clear the screen */
    KERNAL_CURSOR_GET, /* void cursor_get(int *col, int *row) */
    KERNAL_CURSOR_SET, /* int cursor_set(int col, int row): 0, or -1 if off screen */
    KERNAL_COLOR,      /* void color(uint32 fg, uint32 bg): text colours, 0x00RRGGBB */
    KERNAL_GETKEY,     /* int getkey(void): wait for a key */
    KERNAL_TRYKEY,     /* int trykey(void): a key, or KEY_NONE */
    KERNAL_READLINE,   /* int readline(char *buf, int size, int flags): edit a line */
    KERNAL_TICKS,      /* uint64 ticks(void): 60 Hz counter since boot (the C64's TI) */
    KERNAL_OPEN,       /* int64 open(const char *path): a file handle, or an error */
    KERNAL_READ,    /* int64 read(int64 handle, void *buf, uint64 size): bytes read, 0 at the end */
    KERNAL_SEEK,    /* int64 seek(int64 handle, uint64 position): 0, or an error */
    KERNAL_CLOSE,   /* int64 close(int64 handle): 0, or an error */
    KERNAL_STAT,    /* int64 stat(const char *path, kernal_file_info_t *info) */
    KERNAL_OPENDIR, /* int64 opendir(const char *path): a directory handle, or an error */
    KERNAL_READDIR, /* int64 readdir(int64 handle, kernal_file_info_t *info): 1, 0 at the end */
    KERNAL_CHDIR,   /* int64 chdir(const char *path): 0, or an error */
    KERNAL_GETCWD,  /* int64 getcwd(char *buf, uint64 size): the path's length, or an error */
    KERNAL_DRIVE_GET,  /* int64 drive_get(void): the selected drive's device number, or an error */
    KERNAL_DRIVE_SET,  /* int64 drive_set(int device): 0, or an error */
    KERNAL_DRIVE_INFO, /* int64 drive_info(int device, kernal_drive_info_t *info) */
    KERNAL_MEM_GROW,   /* int64 mem_grow(int64 bytes): the heap's old end, or an error */
    KERNAL_MEM_INFO,   /* int64 mem_info(kernal_mem_info_t *info): 0, or an error */
    KERNAL_RUN,        /* int64 run(const char *path, kernal_run_info_t *info) */
    KERNAL_GFX_MODE,   /* int64 gfx_mode(int mode): 0, or an error */
    KERNAL_GFX_INFO,   /* int64 gfx_info(kernal_gfx_info_t *info): 0, or an error */
    KERNAL_GFX_SET,    /* int64 gfx_set(uint32 width, uint32 height, uint32 depth, uint32 pages) */
    KERNAL_DEVICE,     /* int64 device(int kind, uint64 index, kernal_device_info_t *info): count */
    KERNAL_OPEN_MODE,  /* int64 open_mode(const char *path, int mode): a file handle, or an error */
    KERNAL_WRITE,      /* int64 write(int64 handle, const void *buf, uint64 size): bytes written */
    KERNAL_DELETE,     /* int64 delete(const char *path): 0, or an error */
    KERNAL_RENAME,     /* int64 rename(const char *from, const char *to): 0, or an error */
    KERNAL_MKDIR,      /* int64 mkdir(const char *path): 0, or an error */
    KERNAL_RMDIR,      /* int64 rmdir(const char *path): 0, or an error */
    KERNAL_CLOCK,      /* int64 clock(kernal_clock_t *now): 0, or an error */
    KERNAL_CURSOR_SHOW, /* int cursor_show(int show): shows (1) or hides (0) the text
                           cursor, -1 leaves it; whether it showed before, 1 or 0 */
    KERNAL_DISPLAY,     /* int64 display(uint64 index, kernal_display_info_t *info): count */
    KERNAL_TEXT_COPY,   /* int64 text_copy(uint32 from, uint32 to): copy the text printed into a
                           bitmap page onto another (the program copies the pixels) */
    KERNAL_GFX_SYNC,    /* int64 gfx_sync(void): wait for the next frame */
    KERNAL_TEXT_VIEW,   /* int64 text_view(uint32 top, uint32 bottom): keep text to these rows
                           (from 0) of the screen shown: 0, or an error */
    KERNAL_TEXT_CLEAR,  /* int64 text_clear(uint32 top, uint32 bottom): clear these rows and go
                           to the start of the first: 0, or an error */
    KERNAL_SOUND,       /* int64 sound(uint32 hz, uint32 ms): play a tone; 0 ms: silence */
    KERNAL_PLAY,        /* int64 play(uint32 track, const kernal_midi_t *events, uint64 count):
                           add music to a track: how many were taken, or an error */
    KERNAL_PLAYING,     /* int64 playing(uint32 track): events still to play, or an error;
                           track KERNAL_TRACKS: files that play */
    KERNAL_SILENCE,     /* int64 silence(void): end all sound of this screen: 0 */
    KERNAL_PLAY_FILE,   /* int64 play_file(const char *path): play a .MID or .WAV: 0, or an error */
    KERNAL_KEY_DOWN,    /* int key_down(uint32 scancode): 1 if the key is held down, else 0 */
    KERNAL_MOUSE_GET, /* int64 mouse_get(kernal_mouse_t *out): where the mouse is: 0, or an error */
    KERNAL_MOUSE_SET, /* int64 mouse_set(int32 x, int32 y, int32 visible, int32 clip): move it */
    KERNAL_MOUSE_END, /* void mouse_end(void): no pointer any more */
    KERNAL_TEXT_GET,  /* int64 text_get(uint32 col, uint32 row, screen_cell_t *out): a cell of
                         the text the program prints to: 0, or an error */
    KERNAL_CALL_COUNT
};

/* What calls return when they fail: always negative. */
enum kernal_error {
    KERNAL_ERR_BAD_ARGUMENT   = -1,  /* a pointer the program cannot use, a bad value */
    KERNAL_ERR_NOT_FOUND      = -2,  /* no such file or directory */
    KERNAL_ERR_NOT_DIRECTORY  = -3,  /* a directory was needed, it is a file */
    KERNAL_ERR_IS_DIRECTORY   = -4,  /* a file was needed, it is a directory */
    KERNAL_ERR_TOO_LONG       = -5,  /* a path too long, or a buffer too small for it */
    KERNAL_ERR_DISK           = -6,  /* the drive could not be read, or is damaged */
    KERNAL_ERR_TOO_MANY_FILES = -7,  /* all handles are in use */
    KERNAL_ERR_NO_DRIVE       = -8,  /* no drive with that device number, or no drives at all */
    KERNAL_ERR_BAD_HANDLE     = -9,  /* not an open handle, or the wrong kind */
    KERNAL_ERR_NO_MEMORY      = -10, /* not enough memory, or no room left in the area */
    KERNAL_ERR_NOT_PROGRAM    = -11, /* not a program (.PRG) for the program area */
    KERNAL_ERR_BUSY           = -12, /* the program area is in use by the caller itself */
    KERNAL_ERR_EXISTS         = -13, /* the name is taken */
    KERNAL_ERR_DISK_FULL      = -14, /* no room left on the drive, or in the directory */
    KERNAL_ERR_BAD_NAME       = -15, /* not a name a new file or directory can have (8.3) */
    KERNAL_ERR_NOT_EMPTY      = -16, /* the directory still holds files or directories */
    KERNAL_ERR_IN_USE         = -17, /* the file is open, or the directory is a current one */
    KERNAL_ERR_READ_ONLY      = -18, /* the file is read-only, or open for reading only */
    KERNAL_ERR_STOPPED        = -19, /* STOP (CTRL+ESC) was pressed while waiting for input */
    KERNAL_ERR_NOT_SOUND      = -20, /* not a .MID or .WAV file the KERNAL can play */
    KERNAL_ERR_NO_MOUSE       = -21, /* no mouse, or another screen has it */
    KERNAL_ERR_TAB            = -22, /* TAB was pressed: the line so far, to complete */
};

#define KERNAL_FILES_MAX 16  /* handles open at once */
#define KERNAL_NAME_MAX  255 /* longest file name, and longest path */
#define KERNAL_LABEL_MAX 11  /* longest drive label */

/* KERNAL_READLINE's flags. */
#define KERNAL_READLINE_STOP 1 /* STOP (CTRL+ESC) ends the typing: KERNAL_ERR_STOPPED */
#define KERNAL_READLINE_STAY 2 /* the cursor stays just after the text, not on the next row */
#define KERNAL_READLINE_TAB  4 /* TAB at the end of the line ends the typing: KERNAL_ERR_TAB */
#define KERNAL_READLINE_MORE 8 /* go on with the line TAB ended, typing buf's text in first */

/* The kinds of hardware KERNAL_DEVICE describes. */
#define KERNAL_DEVICE_DISK     0 /* a drive (disk), as SHOW DRIVES lists them */
#define KERNAL_DEVICE_PCI      1 /* a PCI device */
#define KERNAL_DEVICE_USB      2 /* a USB device */
#define KERNAL_DEVICE_USB_HOST 3 /* a USB host controller: only counted */
#define KERNAL_DEVICE_DISPLAY  4 /* a display: a graphics card, or the firmware's screen */

/* Colour depths, as bits in kernal_display_info_t and kernal_display_mode_t. */
#define KERNAL_DEPTH_8  0x1 /* 8 bits per pixel, a palette */
#define KERNAL_DEPTH_16 0x2 /* 16, RGB565 */
#define KERNAL_DEPTH_32 0x4 /* 32, 0x00RRGGBB */

#define KERNAL_DISPLAY_MODES_MAX 32 /* modes kernal_display_info_t lists at most */

/* How KERNAL_OPEN_MODE opens a file. */
#define KERNAL_MODE_READ   0 /* read; the file must exist (as KERNAL_OPEN) */
#define KERNAL_MODE_WRITE  1 /* write; an existing file is emptied first */
#define KERNAL_MODE_APPEND 2 /* write, always at the end */
#define KERNAL_MODE_UPDATE 3 /* read and write, anywhere up to the end */

/* File attributes (kernal_file_info_t.attributes). */
#define KERNAL_ATTR_READ_ONLY 0x01
#define KERNAL_ATTR_HIDDEN    0x02
#define KERNAL_ATTR_SYSTEM    0x04
#define KERNAL_ATTR_DIRECTORY 0x10

/* A date and time of day, as KERNAL_CLOCK gives the clock's and a file's
 * last change is recorded. */
typedef struct {
    uint16_t year;   /* such as 2026 */
    uint8_t  month;  /* 1-12 */
    uint8_t  day;    /* 1-31 */
    uint8_t  hour;   /* 0-23 */
    uint8_t  minute; /* 0-59 */
    uint8_t  second; /* 0-59 */
    uint8_t  reserved;
} kernal_clock_t;

/* A file or directory, as KERNAL_STAT and KERNAL_READDIR describe it. */
typedef struct {
    uint64_t       size;                      /* bytes; 0 for a directory */
    uint32_t       attributes;                /* KERNAL_ATTR_* */
    kernal_clock_t modified;                  /* its last change, to 2 seconds */
    char           name[KERNAL_NAME_MAX + 1]; /* as stored on the disk */
} kernal_file_info_t;

/* One piece of hardware, as KERNAL_DEVICE describes it: data, which BASIC's
 * SHOW lays out. Which fields count depends on the kind; the others are
 * zero or empty. Text is cut short if it does not fit. */
typedef struct {
    uint64_t size;            /* DISK: bytes; DISPLAY: its memory in bytes */
    uint16_t vendor, product; /* PCI: vendor and device ID; USB: vendor and product ID */
    uint8_t  bus, dev, fn;    /* PCI: where it is, written bus:dev.fn */
    uint8_t  class_code;      /* PCI, USB: the class code */
    uint8_t  subclass;        /* PCI, USB */
    uint8_t  prog_if;         /* PCI: programming interface; USB: protocol */
    char     type[24];        /* DISK: controller ("NVME"); PCI, USB: the class by name, or "";
                                 DISPLAY: the extension that drives it, or "" */
    char     vendor_name[16]; /* PCI: the vendor by name, or "" */
    char     place[24];       /* USB: controller, root port and hub ports, as "1-2.3" */
    char     speed[8];        /* USB: "HIGH", "SUPER", ... */
    char     table[8];        /* DISK: partition table, "GPT", "MBR" or "NONE" */
    char     devices[56];     /* DISK: the device numbers on it, as "8 9", or "" */
    char     name[48];        /* DISK, DISPLAY: the model; USB: product name, else manufacturer */
    char     id[24];          /* DISPLAY: its device ID, "PCI 00:02.0", or "GOP" */
    uint32_t width, height;   /* DISPLAY: the mode it shows now; 0 if none */
    uint32_t depth;           /* DISPLAY: that mode's bits per pixel */
    char     alias[8];        /* DISPLAY: a short alias of id, "RUHS" (kernal_device_alias) */
} kernal_device_info_t;

/* The letters and digits of a device alias: no 0, O, 1, I or L, which look
 * alike. */
#define KERNAL_ALIAS_DIGITS "23456789ABCDEFGHJKMNPQRSTUVWXYZ"
#define KERNAL_ALIAS_LENGTH 4

/**
 * Makes a device ID's alias: four letters and digits, a hash of the ID in
 * capitals (FNV-1a, 32 bits, written in base 31), so it stays the same as
 * long as the ID does. "PCI 00:02.0" is "RUHS".
 *
 * @param id     the device ID
 * @param alias  receives the alias, ended by a 0: room for 5 characters
 */
static inline void kernal_device_alias(const char *id, char *alias) {
    uint32_t hash = 0x811C9DC5u;
    for (; *id; id++) {
        char c = *id >= 'a' && *id <= 'z' ? (char)(*id - 'a' + 'A') : *id;
        hash   = (hash ^ (uint8_t)c) * 0x01000193u;
    }

    /* The lowest base-31 digit first. */
    for (int i = 0; i < KERNAL_ALIAS_LENGTH; i++) {
        alias[i] = KERNAL_ALIAS_DIGITS[hash % 31];
        hash /= 31;
    }
    alias[KERNAL_ALIAS_LENGTH] = '\0';
}

/* A mode a display can show: a size, and the depths it shows it in. */
typedef struct {
    uint32_t width, height; /* pixels */
    uint32_t depths;        /* KERNAL_DEPTH_* */
    uint32_t reserved;
} kernal_display_mode_t;

/* The mouse, as KERNAL_MOUSE_GET tells it. */
typedef struct {
    int32_t  x, y;    /* the bitmap's pixel it is on; in text mode the column and row */
    int32_t  wheel;   /* how far the wheel was turned away from the user, in all */
    uint32_t buttons; /* the ones down: bit 0 left, 1 right, 2 middle, 3 and 4 the side */
    int32_t  clip;    /* what KERNAL_MOUSE_SET last said of it */
    int32_t  reserved;
} kernal_mouse_t;

#define KERNAL_MOUSE_KEEP INT32_MIN /* KERNAL_MOUSE_SET: leave x, or y, as it is */

#define KERNAL_TRACKS  16    /* tracks of music */
#define KERNAL_MIDI_HZ 48000 /* its clock */

/* A piece of music for KERNAL_PLAY: a MIDI message, and when. General
 * MIDI: 16 channels, whose number is the low half of the status, with
 * 128 instruments, and drums on the tenth (9). A status of 0 is only a
 * pause. */
typedef struct {
    uint32_t wait;   /* after the one before it, in 1/KERNAL_MIDI_HZ seconds */
    uint8_t  status; /* 0x90 + channel: note on; 0x80: off; 0xC0: instrument; ... */
    uint8_t  data1, data2;
    uint8_t  unused; /* 0 */
} kernal_midi_t;

/* A display, as KERNAL_DISPLAY describes it: what its modes are. Index n is
 * the same display as KERNAL_DEVICE_DISPLAY's n. A bitmap of a size and
 * depth listed here is a real mode of the card; any other is kept in RAM
 * and drawn scaled into the screen. */
typedef struct {
    /* The largest real mode in 8, 16 and 32 bits, depths its one bit: the
     * widest SIXTYFOUR takes, as tall as fits in the card's memory with it;
     * all 0 for a depth the display does not show. */
    kernal_display_mode_t largest[3];
    uint32_t              width_step; /* any width that is a multiple of this, up to the
                                         largest, is shown exactly; 0: only those listed */
    uint32_t              depths;     /* KERNAL_DEPTH_*: the depths it shows */
    uint32_t              mode_count; /* entries used in modes */
    uint32_t              reserved;
    kernal_display_mode_t modes[KERNAL_DISPLAY_MODES_MAX]; /* smallest first */
} kernal_display_info_t;

/* A drive, as KERNAL_DRIVE_INFO describes it. */
typedef struct {
    uint64_t total_bytes;
    uint64_t free_bytes;
    uint8_t  device;                      /* its device number, 8 and up */
    char     label[KERNAL_LABEL_MAX + 1]; /* may be empty */
} kernal_drive_info_t;

/* What a program asks for as it starts (SIXTYFOUR_MEMORY in the SDK): an
 * ELF note, name "SIXTYFOUR", type KERNAL_NOTE_MEMORY, in its file. The
 * loader sets the memory aside before the program runs, or does not run
 * it (KERNAL_ERR_NO_MEMORY). Without the note: KERNAL_STACK_DEFAULT of
 * stack, no heap set aside. */
#define KERNAL_NOTE_NAME     "SIXTYFOUR"
#define KERNAL_NOTE_MEMORY   1
#define KERNAL_STACK_DEFAULT 0x100000ULL /* 1 MiB */

typedef struct {
    uint32_t name_size; /* sizeof KERNAL_NOTE_NAME, 10 */
    uint32_t desc_size; /* 16: the two sizes below */
    uint32_t type;      /* KERNAL_NOTE_MEMORY */
    char     name[12];  /* KERNAL_NOTE_NAME, padded to 4 bytes */
    uint64_t stack;     /* the stack's size in bytes; 0: KERNAL_STACK_DEFAULT */
    uint64_t heap;      /* heap set aside: KERNAL_MEM_GROW up to this cannot fail */
} kernal_memory_note_t;

/* The program's memory, as KERNAL_MEM_INFO describes it. The heap lies
 * between the program's image and its stack, from heap_start to heap_end;
 * KERNAL_MEM_GROW moves heap_end, up to heap_limit at most. */
typedef struct {
    uint64_t heap_start; /* just after the image, page-aligned */
    uint64_t heap_end;   /* the end now: the next byte KERNAL_MEM_GROW hands out */
    uint64_t heap_limit; /* the furthest heap_end can go (a guard page below the stack):
                            terabytes away, so the RAM is the real limit */
    uint64_t free_bytes; /* RAM not in use, besides the heap set aside and not yet used */
} kernal_mem_info_t;

/* The screen, as KERNAL_GFX_INFO describes it. Bitmap colours are palette
 * indexes at 8 bits, otherwise 0x00RRGGBB; the modes are SCREEN_MODE_*
 * (shared/screen.h). */
typedef struct {
    uint32_t width, height; /* the bitmap in pixels, as KERNAL_GFX_SET made it */
    uint32_t cols, rows;    /* text memory's grid in cells */
    uint32_t mode;          /* SCREEN_MODE_* shown now */
    uint32_t depth;         /* bits per bitmap pixel: 8, 16 or 32 */
    uint32_t pitch;         /* bytes per bitmap row */
    uint32_t pages;         /* the bitmap's pages */
    uint32_t page_size;     /* bytes from one page to the next */
} kernal_gfx_info_t;

/* How a program started with KERNAL_RUN ended. */
typedef struct {
    int64_t  exit_code;     /* the code it passed to KERNAL_EXIT, if it did not crash */
    uint32_t crashed;       /* 1 if a CPU exception ended it */
    uint32_t vector;        /* if it crashed: the exception number */
    uint64_t address;       /* if it crashed: the instruction's address */
    uint64_t fault_address; /* if it crashed on a page fault: the address it touched */
    uint32_t stopped;       /* 1 if STOP (CTRL+ESC) ended it */
    uint32_t reserved;
} kernal_run_info_t;

#endif
