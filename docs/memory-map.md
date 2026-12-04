# C64OS memory map

On the C64 every address had a fixed meaning. C64OS keeps that idea for the
part of the address space that programs see, but the addresses are
**virtual**: the kernel builds them with page tables, so they are the same on
every PC, whatever its RAM size or hardware. Physical addresses never appear
in this map.

x86-64 splits the address space into a lower half (from `0`) and an upper half
(up to `0xFFFFFFFFFFFFFFFF`), with a gap in between that cannot be used.

## Lower half: the public map

What programs see. These addresses are part of the OS's interface: once
published, an address does not move.

| Address | Size | What | Status |
|---|---|---|---|
| `0x00000000` | 60 KiB | Nothing mapped: catches null pointers | done |
| `0x0000F000` | 4 KiB | KERNAL jump table (read-only) | done |
| `0x00010000` | 16 MiB | BASIC area | done (mapped, zeroed RAM) |
| `0x04000000` | 192 MiB | Program area: the running `.PRG`, its stack at the top | done |
| `0x40000000` | | Native application regions | later (milestone 5/6) |
| `0xE0000000` | up to 256 MiB | Framebuffer | done |
| `0xF0000000` | 1 MiB | Device registers | later (milestone 3+) |

### KERNAL jump table: `0x0000F000`

The entry points of the kernel's functions for programs, 16 bytes apart,
like the C64's KERNAL jump table at `$FF81`. See [programs.md](programs.md).

### BASIC area: `0x00010000`, 16 MiB

RAM for BASIC. BASIC divides it up itself, the way C64 BASIC divided its
memory: program text, variables, arrays and strings. Programs use it with
`PEEK`/`POKE`; nothing in it is allocated by the kernel. 16 MiB is enough for
most BASIC programs; a BASIC-style way to get more memory may come later.

### Program area: `0x04000000`, 192 MiB

The one program (`.PRG`) that runs at a time, like CP/M's transient program
area: its image from `0x04000000`, then its heap, which the program grows
with `k_mem_grow`; an unmapped guard page at `0x0FEFF000`; its 1 MiB stack
ending at `0x10000000`. Mapped as the program starts and grows, and freed
when it ends. See
[programs.md](programs.md).

### Native application regions: from `0x40000000`

Programs other than BASIC (written in C, for example) get their own regions,
placed by a program loader (see section 11 of the architecture brief). Not
designed yet.

### Framebuffer: `0xE0000000`

The screen's pixels, mapped directly: writing a pixel here changes the screen.
Each pixel is 32 bits. Resolution and layout differ per PC, so programs read
width, height, pixels per scan line and byte order from the device registers
first.

### Device registers: `0xF0000000`

One 4 KiB block per device (system, text, graphics, keyboard, timer, ...), as
in section 7 of the brief. These are **not memory**: the range is left
unmapped, and accesses are handled in software (BASIC's `PEEK`/`POKE` and
system calls), because writing a register has to make the kernel do
something.

Text output goes through the text device, not through a screen memory: how
the text screen is stored is the video driver's own business.

## Upper half: the kernel

Not reachable by programs, which run in ring 3: these pages are not marked
user-accessible.

| Address | What |
|---|---|
| `0xFFFF800000000000` | All physical memory: physical address + this base. The kernel's only way to reach RAM, the framebuffer and the loader's data |
| `0xFFFFC00000000000` | Device registers (MMIO), mapped uncached by drivers with `paging_map_mmio`, one after another. A device's registers may lie above the physical memory window, so drivers never reach them through it |
| `0xFFFFFFFF80000000` | The kernel image (`KERNAL`), as linked |

## How it is built

1. The loader builds page tables that map physical memory twice: at its own
   address (the identity map, which the loader needs while switching page
   tables) and at `0xFFFF800000000000`. It also maps the kernel image.
2. The kernel uses only the upper-half addresses. Once its page allocator
   runs, `memmap_init` (`src/kernel/memmap.c`) removes the identity map,
   leaving the lower half empty, and maps the public areas above with
   `paging_map` (`src/arch/x86_64/paging.c`).
3. A self-test at every boot checks the result: nothing at address 0, no
   identity map left, the BASIC area exactly 16 MiB of working RAM, the
   framebuffer in place, nothing at the device registers.

The lower-half pages are marked user-accessible; the upper half is not, so
a program that touches kernel memory gets `?ILLEGAL ADDRESS ERROR`.
