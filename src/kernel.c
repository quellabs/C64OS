#include "kernel.h"
#include "console.h"
#include "cpu.h"
#include "interrupts.h"
#include "pic.h"
#include "ps2kbd.h"
#include "timer.h"
#include "video.h"

void kernel_start(void)
{
    /* Own CPU tables first, so any crash from here on shows the panic screen. */
    gdt_init();
    idt_init();
    pic_init();
    timer_init();
    bool have_keyboard = ps2kbd_init();
    cpu_sti();

    const video_info_t *vi = video_info();

    video_set_border(COLOR_LIGHT_BLUE);
    console_init(COLOR_LIGHT_BLUE, COLOR_BLUE);
    console_clear();

    console_puts("\n    **** C64OS V" C64OS_VERSION " ****\n\n ");
    console_put_uint(boot_info.free_memory / (1024 * 1024));
    console_puts(" MB RAM FREE  ");
    console_put_uint(vi->width);
    console_puts("X");
    console_put_uint(vi->height);
    console_puts(" PIXELS  ");
    console_put_uint(vi->cols);
    console_puts("X");
    console_put_uint(vi->rows);
    console_puts(" CHARACTERS\n\n");
    if (!have_keyboard)
        console_puts("?NO PS/2 KEYBOARD CONTROLLER FOUND\n\n");
    console_puts("READY.\n");

    /* Placeholder for the BASIC interpreter: edit lines on screen, echo them back. */
    char line[256];
    for (;;) {
        if (console_read_line(line, sizeof line) > 0) {
            console_puts("?SYNTAX ERROR: ");
            console_puts(line);
            console_puts("\nREADY.\n");
        }
    }
}
