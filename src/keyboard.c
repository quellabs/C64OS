#include "keyboard.h"

static EFI_SYSTEM_TABLE *sys;

void keyboard_init(EFI_SYSTEM_TABLE *st)
{
    sys = st;
    sys->ConIn->Reset(sys->ConIn, 0);
}

int keyboard_getkey(void)
{
    EFI_SIMPLE_TEXT_INPUT_PROTOCOL *in = sys->ConIn;

    for (;;) {
        EFI_INPUT_KEY key;
        uint64_t      index;

        sys->BootServices->WaitForEvent(1, &in->WaitForKey, &index);
        if (EFI_ERROR(in->ReadKeyStroke(in, &key)))
            continue;

        switch (key.ScanCode) {
        case EFI_SCAN_UP:     return KEY_UP;
        case EFI_SCAN_DOWN:   return KEY_DOWN;
        case EFI_SCAN_LEFT:   return KEY_LEFT;
        case EFI_SCAN_RIGHT:  return KEY_RIGHT;
        case EFI_SCAN_HOME:   return KEY_HOME;
        case EFI_SCAN_END:    return KEY_END;
        case EFI_SCAN_DELETE: return KEY_DELETE;
        case EFI_SCAN_ESC:    return KEY_CLEAR;
        }
        if (key.UnicodeChar != 0 && key.UnicodeChar < 0x80)
            return key.UnicodeChar;
        /* Other keys (function keys, non-ASCII characters) are ignored for now. */
    }
}
