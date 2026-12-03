# C64OS

A minimal x86-64 operating system for modern PCs, inspired by the Commodore 64.

The idea is not to emulate a C64, but to recreate how it *felt*: switch on and you're
straight at a `READY.` prompt, with a built-in BASIC and a hardware layer that stays
close to the metal. C64 ideas such as screen RAM, colour RAM, the 16-colour palette,
the border and the full-screen editor are kept; C64 limits such as the 40×25 screen
are not.

## Status

- Boots on UEFI PCs (x86-64) as a single `BOOTX64.EFI`, then leaves the firmware
  behind (`ExitBootServices`) and runs on its own: own GDT and IDT, 8259 PIC,
  60 Hz PIT timer, PS/2 keyboard driver
- Draws its own character screen on the framebuffer: 8×8 font, scaled to the
  resolution (about 45 rows), C64 palette, border, blinking cursor
- Screen editor: move the cursor anywhere and press RETURN to enter the line under it
- CPU exceptions show a red panic screen with the register contents
- The BASIC interpreter is a placeholder that replies `?SYNTAX ERROR`

**Keyboard on real hardware:** only PS/2 keyboards work for now. That covers QEMU and
the built-in keyboard of many laptops, but most desktop USB keyboards won't work
until there is a USB (xHCI) driver.

## Roadmap

1. ~~Leave UEFI: own GDT/IDT, exception screen, PIC, timer, PS/2 keyboard, blinking cursor~~
2. BASIC interpreter
3. USB (xHCI) keyboard support for PCs without PS/2
4. APIC/ACPI instead of the legacy PIC, for machines where the PIC is not wired up

## Requirements (Windows)

| Tool | Used for | Install |
|---|---|---|
| [NASM](https://www.nasm.us/) | assembly | `winget install NASM.NASM` |
| MinGW-w64 GCC (64-bit) | C code and linking | `winget install BrechtSanders.WinLibs.POSIX.UCRT` |
| [QEMU](https://www.qemu.org/) | running it (includes the OVMF UEFI firmware) | `winget install SoftwareFreedomConservancy.QEMU` |

## Build and run

```powershell
# Build only: produces build\esp\EFI\BOOT\BOOTX64.EFI
powershell -ExecutionPolicy Bypass -File .\build.ps1

# Build and boot in QEMU
powershell -ExecutionPolicy Bypass -File .\run.ps1

# Build with static analysis (cppcheck + GCC -fanalyzer); any finding fails the build
powershell -ExecutionPolicy Bypass -File .\build.ps1 -Analyze
```

Both analysers come with the WinLibs GCC package. To silence a finding that has been
checked and is a false positive, put `// cppcheck-suppress <id>` on the line above it.

(After `Set-ExecutionPolicy -Scope CurrentUser RemoteSigned` you can run `.\build.ps1`
and `.\run.ps1` directly.)

### On a real PC

1. Format a USB stick (or a small partition on it) as **FAT32**.
2. Copy `build\esp\EFI` to the root of the stick, so it contains `EFI\BOOT\BOOTX64.EFI`.
3. In the PC's firmware setup, disable **Secure Boot** and make sure it boots in
   **UEFI** mode (not Legacy/CSM).
4. Pick the `UEFI: <USB stick>` entry in the boot menu (usually F12, F11, F8 or Esc).

## Keys

| Key | Action |
|---|---|
| Arrow keys | Move the cursor anywhere on screen |
| Home / End | Start / end of line |
| Backspace | Delete left |
| Delete | Delete under the cursor |
| Return | Enter the line under the cursor |
| Esc | Clear the screen |

## Source layout

```
src/
├── boot/                 UEFI stage: the only code that talks to the firmware
│   ├── boot.asm            efi_main entry point
│   ├── efi_boot.c          framebuffer, memory map, ExitBootServices, kernel stack
│   └── efi.h               minimal UEFI type definitions
├── kernel/               the OS proper
│   ├── kernel.c/h          kernel_start and the READY. loop
│   ├── console.c/h         screen editor
│   └── panic.c/h           panic screen
├── drivers/              hardware drivers
│   ├── timer.c/h           8254 PIT at 60 Hz
│   ├── keyboard.c/h        key buffer shared by keyboard drivers
│   ├── ps2kbd.c/h          PS/2 keyboard (US layout)
│   └── video/              video "chip": screen RAM, colour RAM, palette, border, cursor
│       ├── video.c/h
│       └── font8x8.c, font.h
├── arch/x86_64/          CPU-specific code
│   ├── cpu.asm, cpu.h      GDT, interrupt entry stubs, stack switch, port I/O
│   ├── interrupts.c/h      IDT, exception and IRQ dispatch
│   └── pic.c/h             8259 interrupt controllers
└── lib/                  freestanding C library bits (memset, memcpy, ...)
tools/
└── qemu-test.py          boot headless, type keys, save screenshots to build/test/
```

Includes are written relative to `src/` (`#include "drivers/timer.h"`) and only point
down the layers: `boot` → `kernel` → `drivers` → `arch` → `lib`. Lower layers reach
higher ones only through registered callbacks (for example, the kernel registers its
panic screen as the exception handler).

To check a change without opening a window:

```powershell
python tools\qemu-test.py --keys "h e l l o ret" --shots 2 --gap 0.5
```

## Credits

The 8×8 font is [font8x8](https://github.com/dhepper/font8x8) by Daniel Hepper,
based on Marcel Sondaar's font and the IBM public-domain VGA fonts (public domain).
