# SIXTYFOUR OS

A minimal x86-64 operating system for modern PCs, inspired by the Commodore 64.

The idea is not to emulate a C64, but to recreate how it *felt*: switch on and you're
straight at a `READY.` prompt, with a built-in BASIC and a hardware layer that stays
close to the metal. C64 ideas such as fixed addresses, the border and the full-screen
editor are kept; C64 limits such as the 40×25 screen and the 16-colour palette are
not.

## Status

**Boot and kernel**

- UEFI PCs (x86-64). The loader (`BOOTX64.EFI`) loads the kernel (`\KERNAL`,
  spelled like the C64's ROM operating system), BASIC (`\BASIC`) and the
  KERNAL extensions (`\EXTENSIONS\*.KXT`); collects framebuffer, memory map
  and ACPI RSDP; builds page tables (all physical memory + kernel in the
  upper half); calls `ExitBootServices` and jumps to the kernel
- Own GDT and IDT, 8259 PIC, 60 Hz PIT timer, PS/2 keyboard, CMOS clock
- Physical page allocator (bitmap over all usable RAM, including what the
  firmware used) and kernel heap (`kmalloc`/`kfree`), both self-tested at
  every boot
- Fixed public memory map, the same on every PC
  ([docs/memory-map.md](docs/memory-map.md)): screen registers `0x1000`, text
  memory `0x10000`, 64 MB BASIC area `0x01000000`, bitmap `0xD0000000`;
  nothing at address 0
- Kernel exceptions show a red panic screen with the registers
- No prompt in the kernel: BASIC is the shell; without `\BASIC` it says
  `?BASIC NOT FOUND ERROR` and stops. What belongs in the kernel:
  docs/kernel-boundary.md. `SHOW DRIVES`/`PCI`/`USB` are BASIC's, from the
  kernel's device data (`k_device`)

**Screen**

- Screen memory works like a video chip: each text cell holds a character
  and its own RGB text and background colour (no palette); the kernel scans
  it 60 times a second and redraws what changed, so a write shows by itself.
  8×8 font with code page 437's characters, scaled to the resolution (about
  45 rows), border, blinking cursor
- One text mode, and graphics modes of any size (8 to 4096 pixels each way)
  at 8 bits (256-colour palette), 16 or 32, scaled to fill the screen. The
  bitmap replaces the text while shown (the text stays and comes back); the
  program draws on it with `src/gfx` (plot, line, box, fill) or directly,
  and text printed then is drawn into it
- `BOCHSVBE.KXT` ([docs/display.md](docs/display.md)): on QEMU's standard VGA a
  bitmap set with `SCREEN`/`SCREENRES` becomes a real video mode where the
  card can show it (`SCREEN 13` is 320×200×8 drawn straight into its
  memory). `SHOW DISPLAYS` and `SHOW DISPLAY "<id>"` list the cards and
  modes; `SCREENLIST` as in FreeBASIC
- Screen editor: move anywhere and press RETURN to enter the line under the
  cursor. A line wider than the screen runs on over the next rows and is
  entered whole from any of them (the C64's line link table); typing past a
  row's edge moves the line below down
- Twelve screens, Alt+F1 to F12, each with its own `READY.`, screen memory,
  bitmap and display mode, at the same addresses: one shows, all keep
  running. The timer switches between programs (never inside a kernel
  call); each has its own address space. A grey bar shows which screen is
  on the monitor while Alt is held and just after a switch

**BASIC** ([docs/basic.md](docs/basic.md))

- The `READY.` prompt is FreeBASIC (`-lang fb`): structured, no line numbers,
  FreeBASIC code runs unchanged. Own additions: `$` hex, the prompt's
  commands, `POKE32`/`PEEK32`, the `SixtyFour` namespace. Missing: "Not in
  the first version"; differences, and fbc bugs not copied: "Known
  differences from FreeBASIC"
- A typed line runs at once; programs are `.BAS` text files, run with
  `LOAD "GUESS.BAS"` and `RUN`, checked as a whole first. `TYPE` records,
  files (`OPEN`, `KILL`, `CHDIR`), graphics (`SCREEN 13`, `PSET`, `LINE`),
  `PEEK`/`POKE`, `SHOW`; FreeBASIC's `.bi` headers on drive A
- Keyboard and mouse for games: `MULTIKEY` (keys held down), `GETMOUSE`/`SETMOUSE`
- Sound: `BEEP`, and General MIDI with a built-in synthesizer: `PLAY` (note
  strings), `SOUND`, instruments, and `PLAYFILE` for `.MID` and `.WAV` files,
  in the background, also on hidden screens
- Ships with the system like the C64's BASIC ROM: the loader reads
  `\BASIC`, the kernel runs it in ring 3 at `0x08000000`, outside the
  program area

**Programs** ([docs/programs.md](docs/programs.md))

- `LOAD "HELLO.PRG"` and `RUN` load an ELF file at 4 GiB (`0x100000000`) and
  run it in ring 3, one at a time per screen, then return to BASIC; its heap
  grows as far as RAM allows (`k_mem_grow`)
- Kernel calls through a KERNAL jump table at `0x0000F000` (system calls
  behind it): files and directories through handles (`k_open_mode`,
  `k_read`, `k_write`, `k_readdir`, ...), rename, delete, change directory,
  select drive; `k_run` runs a program and returns (how BASIC runs them)
- A crash ends the program with a C64-style error (`?ILLEGAL ADDRESS ERROR AT
  00000001000012E6`) and the system carries on
- SDK (`src/sdk`) and seven example programs
- Turbo Vision ([docs/tvision.md](docs/tvision.md)): a C library in the
  design of Borland's Turbo Vision 2.0 (desktop, windows, dialogs, menus,
  controls, editor), linked into every `.PRG`, with a Workbench 1.3 style
- `EDIT.PRG`, built on it: full-screen editor for `.BAS` and other text
  files. Ctrl+O file dialog (folders, files, drives; type a new name for a
  new file), Ctrl+S save, Ctrl+W save as, Ctrl+N new, Ctrl+Q quit, INSERT
  toggles overwrite, F1 keys. Status bar with file, line, column and mode;
  asks before dropping changes; restores the screen on quit

**Hardware: KERNAL extensions** ([docs/extensions.md](docs/extensions.md))

- `\EXTENSIONS\*.KXT`: ELF images relocated into the kernel's half (code
  read-only, data not executable). Each tag names the hardware it is for;
  the kernel walks PCI and USB and gives each device to the best match. The
  kernel sends request messages, as on the Amiga; extensions reach the
  kernel only through a table of entry points. Without the folder the
  machine still starts, on PS/2, and says so
- `NVME.KXT` (M.2 SSDs) and `AHCI.KXT` (SATA, 48-bit): read and write every
  drive, polled; NVMe drives are numbered first
- `XHCI.KXT`, `USBHUB.KXT`, `USBKBD.KXT`, `USBMOUSE.KXT`, `USBMSC.KXT`: xHCI
  controllers taken over from the firmware, polled 60 times a second;
  devices on ports and behind hubs (nested too), found at start-up only.
  Keyboards (boot protocol, US layout, key repeat) next to PS/2; sticks,
  card readers and external disks (Bulk-Only, SCSI) read and written like
  any drive; mice move a pointer for programs that ask (`GETMOUSE`)
- `BOCHSVBE.KXT` (QEMU's standard VGA, see Screen) and `HDAUDIO.KXT` (Intel
  HD Audio: 48 kHz stereo mixer; without a card, sound commands do nothing)

**Drives and files, the Commodore way**

- Every FAT32 or FAT16 partition (GPT, MBR, or none) gets a device number,
  8, 9, ... up to 30. No filesystem of its own; others may follow
- At READY., the JiffyDOS/CMD wedge: `@$` directory (`@$:*.TXT`,
  `@$:GAMES/`), `@#9` select device, `@CD:GAMES`/`@CD:..`/`@CD//`, `@S:`
  scratch, `@R:NEW=OLD`, `@C:NEW=OLD`, `@MD:`/`@RD:`, `@T:FILE` show text,
  `/NAME` load, `^NAME` load and run, `@` alone drive status (`62, FILE NOT
  FOUND,00,00`). `LOAD "GUESS.BAS",9` loads from another device
- Each device has its own current directory; paths use `/` and never carry
  a device. Long names are read; new names are 8.3. STOP (CTRL+ESC) stops a
  long listing
- Create, write, truncate, delete, rename and move files and directories,
  from programs (KERNAL calls) and BASIC (`OPEN ... FOR OUTPUT`/`APPEND`,
  `PRINT #`, `KILL`, `NAME`, `MKDIR`, `RMDIR`, `FILECOPY`)

**Keyboard on real hardware:** PS/2 and USB keyboards work, also behind a
hub such as a monitor's. Plug the keyboard in before SIXTYFOUR OS starts:
devices plugged in later are not seen yet.

## Roadmap

1. ~~Boot: separate UEFI loader and kernel, boot info, ExitBootServices~~
2. ~~Minimal kernel: physical page allocator, heap, console, `READY.` prompt~~
3. Interactive environment: BASIC at the `READY.` prompt (started: files,
   drives, graphics, sound, programs)
4. ~~Privilege separation: TSS, ring 3, system calls, page permissions~~
5. ~~Several programs at once, each with its own screen~~ (twelve screens,
   Alt+F1 to F12)
6. Hardware abstraction: PCI, USB (xHCI) keyboard, virtual device registers
   (started: PCI, USB, KERNAL extensions)
7. Graphics and an optional desktop (started: display driver, Turbo Vision)
8. APIC instead of the legacy PIC

## Requirements (Windows)

| Tool | Used for | Install |
|---|---|---|
| [NASM](https://www.nasm.us/) | assembly | `winget install NASM.NASM` |
| [LLVM](https://llvm.org/) | C code (clang), linking (ld.lld, lld-link), layout check (clang-format), static analysis | `winget install LLVM.LLVM` |
| MinGW-w64 GCC (64-bit) | the host-side tests, cppcheck | `winget install BrechtSanders.WinLibs.POSIX.UCRT` |
| [Python 3](https://www.python.org/) | style check, static analysis runner, disk images | `winget install Python.Python.3.13` |
| [QEMU](https://www.qemu.org/) | running it (includes the OVMF UEFI firmware) | `winget install SoftwareFreedomConservancy.QEMU` |

## Build and run

```powershell
# Build only: produces build\esp\EFI\BOOT\BOOTX64.EFI, build\esp\KERNAL,
# build\esp\BASIC and build\esp\EXTENSIONS\*.KXT
powershell -ExecutionPolicy Bypass -File .\build.ps1

# Build and boot in QEMU
powershell -ExecutionPolicy Bypass -File .\run.ps1

# Quicker: compile only, without the checks and tests (do a full build
# before committing)
powershell -ExecutionPolicy Bypass -File .\build.ps1 -Quick
powershell -ExecutionPolicy Bypass -File .\run.ps1 -Quick

# Boot what was built last, without building
powershell -ExecutionPolicy Bypass -File .\run.ps1 -NoBuild
```

In QEMU, SIXTYFOUR OS gets an NVMe drive, `build\disk.img`, which shows up as device 8.
It is a FAT32 disk built from the `disk\` folder the first time `run.ps1` runs;
add files there and run `.\run.ps1 -NewDisk` to rebuild it. (The boot drive
itself is on SATA, made by QEMU from `build\esp` as FAT16: it is device 9.
What is written there goes into `build\esp` through QEMU's virtual FAT, which
is not made for heavy use.) QEMU's UEFI firmware
stores its settings in a file `NVVARS` on that disk; that is normal.

Every build runs static analysis before compiling, and any finding stops it:

1. `tools/check-style.py`: the code style rules in [CLAUDE.md](CLAUDE.md)
2. clang-format: the layout in `.clang-format` (`tools\format.ps1` fixes it)
3. cppcheck
4. jscpd, if installed: copied code
5. clang's static analyser (`tools/analyze.py`)

and the compiler treats all warnings as errors. The analyser looks at one
file at a time; where the code relies on something it cannot see from
there, `ANALYZER_ASSUME` (`src/lib/analyzer.h`) tells it.

After compiling, the build runs the host-side tests: BASIC's (`tests/basic`),
Turbo Vision's (`tests/tvision`), `lib.c`'s (`tests/lib`), the sound code's
(`tests/sound`), USB mouse reports (`tests/usb`), and the FAT32 code's
(`tests/fs`), which change a disk image made by
`make-disk.py` and then have `tools/check-fat.py` check it. `check-fat.py`
works on any image (`python tools\check-fat.py build\disk.img --list`), and
`.\tools\test-fs.ps1 -Large` also tests 4 KiB sectors.

cppcheck and the GCC for the host-side tests come with the WinLibs package.
To silence a cppcheck finding that has been checked and is a false positive, put
`// cppcheck-suppress <id>` on the line above it.

(After `Set-ExecutionPolicy -Scope CurrentUser RemoteSigned` you can run `.\build.ps1`
and `.\run.ps1` directly.)

### On a real PC

1. Format a USB stick (or a small partition on it) as **FAT32**.
2. Copy the contents of `build\esp` (the `EFI` and `EXTENSIONS` folders and the files `KERNAL` and
   `BASIC`) to the root of the stick, so it contains `EFI\BOOT\BOOTX64.EFI`, `EXTENSIONS\*.KXT`,
   `KERNAL` and `BASIC`.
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
| Return | Enter the line under the cursor, all its rows if it runs over several |
| Esc | Clear the screen |
| Alt+F1 to F12 | puts that screen on the monitor, with a `READY.` of its own |
| Alt (held) | a grey bar at the bottom shows which screen is on the monitor; it also shows for a moment after each switch |
| Ctrl+Esc | STOP (the C64's RUN/STOP): stops a BASIC program, a listing or a running .PRG |

## Source layout

```
src/
├── shared/               headers shared by loader, kernel and programs
│   ├── boot_info.h         boot protocol: what the loader hands to the kernel
│   ├── kernal.h            the KERNAL jump table: address and entries
│   └── keys.h              key codes
├── boot/                 the loader, BOOTX64.EFI: the only code that talks to the firmware
│   ├── boot.asm            efi_main entry point
│   ├── loader.c            framebuffer, ACPI, load kernel and BASIC, memory map, ExitBootServices
│   ├── paging.c/h          initial page tables (identity map, physical window, kernel)
│   └── efi.h               minimal UEFI type definitions
├── kernel/               the OS proper (KERNAL, with drivers/, arch/, lib/)
│   ├── kernel.c/h          kernel_main: sets everything up and runs BASIC
│   ├── task.c/h            tasks: a program's screen, memory and files; taking turns
│   ├── screens.c/h         the twelve screens and the keys that choose one
│   ├── programs.c/h        load and run .PRG files and BASIC's ROM, KERNAL jump table, crashes
│   ├── syscalls.c/h        what the jump table's entries do
│   ├── files.c/h           files and drives for programs: handles, paths, reading
│   ├── files_write.c       opening for writing, writing, delete, rename, directories
│   ├── devices.c/h         k_device: the hardware found, as data
│   ├── graphics.c/h        the KERNAL_GFX_* calls: display mode, bitmap size, depth and pages
│   ├── music.c/h           PLAYFILE: music and sound files read into memory for the sound driver
│   ├── kxt_api.c           the extension API: the KERNAL's entry points for extensions
│   ├── kxt_load.c          loading the KERNAL extensions (\EXTENSIONS\*.KXT) into the extension area
│   ├── banner.c/h          start-up screen: RAM, processor, screen, keyboard
│   ├── console.c/h         screen editor
│   ├── pages.c/h           physical page allocator
│   ├── heap.c/h            kmalloc / kfree
│   ├── memmap.c/h          public memory map (BASIC area, framebuffer)
│   ├── selftest.c/h        boot-time checks of memory management
│   └── panic.c/h           panic screen
├── basic/                BASIC, the READY. prompt (\BASIC, at 0x08000000)
│   ├── lexer, parser, rules/, ast/   reading a program into a syntax tree
│   ├── semantic, visitors/, symbols  checking it before it runs
│   ├── interpreter/        running the tree: values, heap, statements, files, graphics
│   ├── program.c/h         LOAD: the program in memory, #INCLUDE
│   ├── session.c/h         READY.: lines typed, RUN, errors
│   └── main.c              the KERNAL calls BASIC uses
├── fs/                   filesystems
│   ├── partitions.c/h      GPT and MBR partition tables
│   ├── fat32.c/h           FAT32: mounting and reading
│   ├── fat32_write.c       FAT32: creating, writing, deleting, renaming
│   ├── fat32_internal.h    what the two FAT32 files share
│   └── volumes.c/h         device numbers, selected drive, current directories, paths
├── drivers/              the hardware the KERNAL handles itself, and the core extensions plug into
│   ├── timer.c/h           8254 PIT at 60 Hz
│   ├── keyboard.c/h        key buffer shared by the PS/2 keyboard and USBKBD.KXT
│   ├── ps2kbd.c/h          PS/2 keyboard (US layout)
│   ├── mouse.c/h           the mouse, per task: where it is, its buttons
│   ├── rtc.c/h             the CMOS real-time clock
│   ├── pci.c/h             PCI bus: find devices, configuration space, BARs
│   ├── kxt.c/h             devices and extensions: matching, requests (docs/extensions.md)
│   ├── drives.c/h          list of drives (disks); reading and writing them by request
│   ├── usb/usb.c/h         USB core: devices the host controller finds, offered to extensions
│   ├── sound/              mixer, General MIDI synthesizer, MIDI and WAV files
│   └── video/              video "chip": text memory, palette, border, cursor
│       ├── video.c/h       text memory, the border and the refresh
│       ├── bitmap.c        the bitmap: offscreen in RAM, or native in the card's memory
│       ├── display.c       the graphics card an extension added: its modes and palette
│       ├── bar.c           the screen bar: which screen is on the monitor
│       └── pointer.c       the mouse pointer, drawn over the refresh
├── arch/x86_64/          CPU-specific code
│   ├── entry.asm           kernel_entry: kernel stack, calls kernel_main
│   ├── cpu.asm, cpu.h      GDT, interrupt entry stubs, ring 3 entry/exit, syscall entry
│   ├── usermode.c/h        TSS, syscall setup
│   ├── interrupts.c/h      IDT, exception and IRQ dispatch
│   ├── paging.c/h          page tables: map pages, physical memory window
│   ├── cpuinfo.c/h         processor name (CPUID)
│   └── pic.c/h             8259 interrupt controllers
├── lib/                  freestanding C library bits (memset, memcpy, ...), image loader (ELF, PE32+)
├── gfx/                  drawing into the bitmap (plot, line, box, fill), linked into BASIC and programs
├── kxt/                  KERNAL extensions, one folder each, built to \EXTENSIONS\NAME.KXT
│   ├── nvme/               NVMe SSDs
│   ├── ahci/               SATA disks (AHCI)
│   ├── xhci/               USB host controllers (xHCI)
│   ├── usbhub/, usbkbd/, usbmouse/, usbmsc/   USB hubs, keyboards, mice, mass storage
│   ├── bochsvbe/           QEMU's standard VGA: real video modes
│   └── hdaudio/            sound (Intel HD Audio)
├── tvision/              Turbo Vision: text-mode windows, dialogs, menus, editor (docs/tvision.md)
├── sdk/                  for programs: sixtyfour.h (k_* functions), start.c (entry point), check.c (test helpers)
└── programs/             one folder per program, built to build/programs/NAME.PRG
docs/
├── basic.md              BASIC: the language, its statements and functions, how it differs from FreeBASIC
├── display.md            the display: real video modes, native and offscreen bitmaps
├── extensions.md         KERNAL extensions (.KXT): tags, matching, requests, the extension API
├── kernel-boundary.md    what goes in the kernel and what stays out
├── memory-map.md         the address space: what lives where
├── programs.md           .PRG files, the KERNAL jump table, writing a program
└── tvision.md            Turbo Vision: the library, its objects, styles
tests/
├── basic/                BASIC's host-side tests (tools/test-basic.ps1)
├── fs/                   the FAT32 code's host-side tests, on disk images (tools/test-fs.ps1)
├── lib/                  memcpy and the other lib.c functions (tools/test-lib.ps1)
├── sound/                MIDI and WAV files (tools/test-sound.ps1)
├── tvision/              Turbo Vision, with scripted keys and mouse (tools/test-tvision.ps1)
└── usb/                  USB mice's reports (tools/test-usb.ps1)
tools/
├── check-style.py        code style check, run by build.ps1
├── check-fat.py          checks the FAT32 or FAT16 filesystem on a disk image, as a disk checker would
├── make-disk.py          build a FAT32 (or FAT16) disk image from folders, for testing
├── make-tune.py          write disk/TUNE.MID, a short original tune for PLAYFILE
├── make-chime.py         write disk/CHIME.WAV, a synthesized bell chime for PLAYFILE
├── test-basic.ps1        build and run tests/basic, run by build.ps1
├── test-fs.ps1           build and run tests/fs and check the image, run by build.ps1
├── test-lib.ps1, test-sound.ps1, test-tvision.ps1, test-usb.ps1   the other host-side tests, run by build.ps1
├── analyze.py            clang's static analyser, run by build.ps1
├── format.ps1            reformat src/ with clang-format
└── qemu-test.py          boot headless, type keys, save screenshots to build/test/
```

Includes are written relative to `src/` (`#include "drivers/timer.h"`). The loader
(`boot/`) and the kernel are separate programs that share only `shared/` and `lib/`.
Within the kernel, includes only point down the layers: `kernel` → `fs` → `drivers`
→ `arch` → `lib` → `shared`. Lower layers reach higher ones only through registered callbacks
(for example, the kernel registers its panic screen as the exception handler).

The loader passes the physical address of a `boot_info_t` (see
`src/shared/boot_info.h`) to `kernel_entry` in RCX, with interrupts off and its own
page tables active: all physical memory mapped both identity and at
`0xFFFF800000000000`, and the kernel at `0xFFFFFFFF80000000`. The kernel then
removes the identity map; see [docs/memory-map.md](docs/memory-map.md).

To check a change without opening a window:

```powershell
python tools\qemu-test.py --keys "h e l l o ret" --shots 2 --gap 0.5
python tools\qemu-test.py --memory 8G
python tools\qemu-test.py --keys "s h o w spc p c i ret" --qemu-args "-device qemu-xhci"
python tools\make-disk.py build\disk.img --from some\folder --label MYDISK
python tools\qemu-test.py --keys "d i r ret" --qemu-args "-drive file=build/disk.img,if=none,id=d0,format=raw -device nvme,serial=sixtyfour,drive=d0"
python tools\qemu-test.py --keys "s h o w spc d r i v e s ret" --qemu-args "-drive file=build/sata.img,if=none,id=s0,format=raw -device ide-hd,drive=s0,bus=ide.2"
```

## Credits

The 8×8 font is [font8x8](https://github.com/dhepper/font8x8) by Daniel Hepper,
based on Marcel Sondaar's font and the IBM public-domain VGA fonts (public domain).
Its code page 437 pictures (codes 1-31 and 127), box drawing and shades, and a
few signs the set lacks, are SIXTYFOUR's own.
