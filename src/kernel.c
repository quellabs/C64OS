#include "efi.h"
#include "console.h"
#include "keyboard.h"
#include "video.h"

#define C64OS_VERSION "0.2"

/* Called from efi_main in boot.asm. */
EFI_STATUS kernel_main(EFI_HANDLE image, EFI_SYSTEM_TABLE *st)
{
    (void)image;

    /* Disable the firmware's 5-minute watchdog, which would reset the machine. */
    st->BootServices->SetWatchdogTimer(0, 0, 0, NULL);

    if (!video_init(st)) {
        st->ConOut->OutputString(st->ConOut,
            u"C64OS: no usable graphics framebuffer (UEFI GOP) found.\r\n");
        st->BootServices->Stall(5 * 1000 * 1000);
        return EFI_UNSUPPORTED;     /* back to the firmware boot manager */
    }
    keyboard_init(st);

    const video_info_t *vi = video_info();

    video_set_border(COLOR_LIGHT_BLUE);
    console_init(COLOR_LIGHT_BLUE, COLOR_BLUE);
    console_clear();

    console_puts("\n    **** C64OS V" C64OS_VERSION " ****\n\n ");
    console_put_uint(vi->width);
    console_puts("X");
    console_put_uint(vi->height);
    console_puts(" PIXELS  ");
    console_put_uint(vi->cols);
    console_puts("X");
    console_put_uint(vi->rows);
    console_puts(" CHARACTERS\n\nREADY.\n");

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
