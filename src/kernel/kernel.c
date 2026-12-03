#include "kernel/kernel.h"
#include "kernel/console.h"
#include "kernel/panic.h"
#include "arch/x86_64/cpu.h"
#include "arch/x86_64/interrupts.h"
#include "arch/x86_64/pic.h"
#include "drivers/ps2kbd.h"
#include "drivers/timer.h"
#include "drivers/video/video.h"

void kernel_start(void)
{
    /* The screen first, so everything after it can report errors. */
    if (!video_init(&boot_info.framebuffer))
        for (;;)
            cpu_halt();     /* nowhere to show an error */

    /* Own CPU tables next, so any crash from here on shows the panic screen. */
    gdt_init();
    idt_init();
    exception_set_handler(panic_exception);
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
