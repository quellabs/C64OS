# Plan: from the 8259 PIC to the APIC

Status: plan, not built.

SIXTYFOUR OS takes its interrupts through the two 8259 PICs of the
original PC (`src/arch/x86_64/pic.c`), a choice made when the kernel left
UEFI early. Only two devices use interrupts: the PIT's 60 Hz tick (IRQ 0,
`src/drivers/timer.c`) and the PS/2 keyboard (IRQ 1, `src/drivers/ps2kbd.c`).
Every extension polls, through tick hooks (`docs/extensions.md`): NVMe,
SATA, xHCI and HD Audio.

That works, in QEMU and on today's PCs, which still emulate the 8259. What
it holds back:

- **More than one core.** Starting the other cores and sending interrupts
  between them takes the local APIC.
- **PCIe interrupts.** NVMe, xHCI and HD Audio signal with MSI or MSI-X,
  a write to the local APIC's address. Without it they can only share the
  few legacy lines, so the extensions poll: CPU time spent looking, and up
  to a tick (16.7 ms) before an event is seen.
- **Real hardware later on.** The 8259 and the PIT are leftovers that
  chipsets keep for old software; firmware is less and less bound to keep
  them working well.

The plan replaces the 8259 with the local APIC and the I/O APIC, keeps the
8259 as the fallback, and then lets extensions use MSI. More cores are not
part of it, but it is the groundwork for them.

The work is done on a branch `apic` from master, one commit per step.

## What stays the same

- **`irq_install(irq, handler)`** keeps its meaning: a handler for one of
  the 16 ISA IRQs (0 the timer, 1 the keyboard, ...). Which controller
  carries the IRQ is the controller code's business.
- **The vectors 32 to 47** stay the ISA IRQs', so the IDT stubs and the
  exception handling do not change for them.
- **Acknowledging before the handler** (`interrupt_dispatch` in
  `src/arch/x86_64/interrupts.c`) stays: the tick hooks turn interrupts
  back on for long work, and an edge-triggered IRQ that comes meanwhile
  waits, through the I/O APIC as through the 8259.
- **The 60 Hz tick** stays the C64's rate, and stays on the PIT at first
  (step 4 is about that).

## Step 0: decisions

1. **The 8259 as a fallback.** Recommended: keep `pic.c`. Without an ACPI
   table or without an APIC the machine runs as today. It costs one small
   file and keeps very old or odd machines (and a broken MADT) working.
2. **The timer.** Recommended: keep the PIT, routed through the I/O APIC,
   in this work, and leave the local APIC timer for when more cores come
   (step 4). The PIT is simple and its rate exact; the APIC timer has to be
   measured against another clock first.
3. **MSI for extensions in the same branch, or later.** Recommended: steps
   1 to 3 first, merged on their own (nothing changes for the extensions),
   then step 5 as its own branch, an extension at a time.
4. **Where it shows.** Recommended: one line in the boot banner, beside
   `KEYBOARD PS/2`: `INTERRUPTS APIC` (or `8259`), so a report of a
   problem says which one ran. A `SHOW` command is not needed for now.

## Step 1: reading ACPI's MADT

The loader already finds the RSDP and hands it on (`acpi_rsdp` and
`acpi_revision` in `src/shared/boot_info.h`, `find_acpi` in
`src/boot/loader.c`); nothing reads it yet. The tables lie in ACPI memory,
which the page allocator never hands out (`is_usable` in
`src/kernel/pages.c`), so they can be read after `memmap_init`, through
the physical memory window.

- A new `src/drivers/acpi.c` (built in, like PCI): checks the RSDP's and
  each table's checksum, walks the XSDT (or the RSDT for ACPI 1.0) and
  finds the MADT (signature `APIC`).
- From the MADT it takes:
  - the local APIC's address (the table's field, or entry type 5, the
    64-bit override);
  - the flag `PCAT_COMPAT`: there are 8259s to switch off;
  - each I/O APIC (entry type 1): its id, address and first GSI (global
    system interrupt);
  - the interrupt source overrides (entry type 2): an ISA IRQ that arrives
    on another GSI, or with another polarity or trigger. On nearly every
    PC, QEMU's included, IRQ 0 comes in on GSI 2;
  - the processors' local APIC ids (entry types 0 and 9), only counted for
    now, for the banner and for later.
- Host tests in `tests/` (MinGW, as for `lib`): a MADT made in the test,
  with an override, two I/O APICs, a bad checksum, an RSDT instead of an
  XSDT.

## Step 2: the local APIC and the I/O APIC

A new `src/arch/x86_64/apic.c`, next to `pic.c`.

- **Local APIC:** its registers are mapped uncached (`paging_map_mmio`).
  `IA32_APIC_BASE` (MSR 0x1B) says whether the firmware left it in x2APIC
  mode (bit 10). Then the registers are MSRs and the memory-mapped ones
  fault, so all access goes through two functions, `lapic_read` and
  `lapic_write`, that use one or the other. Firmware turns x2APIC on with
  more than 255 cores or with interrupt remapping, so on big machines it
  happens.
- Turned on through the spurious interrupt register, with vector 255 for
  spurious interrupts (a new IDT stub that only returns, no EOI).
  The task priority is 0, so every vector gets through.
- **I/O APIC:** the redirection table entries for ISA IRQ n go to vector
  32 + n, to this CPU, masked until `irq_install`; GSI, polarity and
  trigger come from the overrides (ISA's default is edge, active high).
- **EOI:** a write to the local APIC's EOI register in place of the
  8259's command port.
- **The 8259s** are remapped as now (to vectors 32 to 47) and then fully
  masked: a stray interrupt from them (their spurious IRQ 7 or 15) can
  still come, so `interrupt_dispatch` still ignores those the 8259 calls
  spurious.

## Step 3: switching over at start-up

`init_cpu` in `src/kernel/kernel.c` sets up the 8259, the timer and the
keyboard before memory management, so a crash early on shows the panic
screen. That stays: the machine starts on the 8259 as now.

- After `memmap_init` (the MMIO mapping needs it), `interrupts_use_apic`
  runs with interrupts off: it reads the MADT (step 1), sets up the local
  APIC and the I/O APIC, routes every IRQ that has a handler (0 and 1) the
  same way, masks the 8259s, and turns interrupts on again.
- Without an RSDP, a MADT or an I/O APIC, it does nothing and the 8259
  stays (step 0, decision 1).
- The controller in use is a small table of four functions (unmask, mask,
  EOI, is spurious) that `interrupt_dispatch` and `irq_install` call, one
  for each kind; nothing else knows which is in use.
- `docs/memory-map.md` lists the local APIC's and I/O APIC's registers in
  the MMIO area; the banner shows which controller runs (decision 4).
- Tests in QEMU: boots on `-machine q35` (the default here) and
  `-machine pc`; the 60 Hz tick keeps its rate (a `TIMER` loop over ten
  seconds); keyboard, USB keyboard and mouse, sound and the disks work as
  before; `-machine q35,acpi=off` falls back to the 8259.

## Step 4: the local APIC timer (later, with more cores)

Each core has its own timer in its local APIC; the PIT is one for the whole
machine. Worth doing together with more cores, not before.

- Its rate is measured against the PIT (or the HPET, or the ACPI PM timer)
  at start-up, or taken from CPUID leaf 0x15 where the CPU gives it.
- Periodic mode at 60 Hz, or TSC deadline mode where CPUID says the CPU
  has it.
- The PIT is then left off, which also helps on machines that gate it to
  save power.

## Step 5: MSI for extensions (its own branch)

- **Vectors:** 48 to 254 are for MSI; vector 48 onwards needs IDT stubs
  (`%rep 48` in `src/arch/x86_64/cpu.asm` and `STUB_COUNT` grow to 255).
- **The extension API** (version 7 in `src/shared/kxt.h`, added at the end
  of the table as always): `irq_alloc` gives a vector and installs the
  extension's handler; `pci_enable_msi` finds the device's MSI (capability
  0x05) or MSI-X (capability 0x11) structure through `pci_read32` and
  writes the address (`0xFEE00000` with the local APIC id) and data (the
  vector). A device without MSI keeps polling.
- **Extensions, one at a time, each its own commit:**
  1. `XHCI.KXT`: the event ring's interrupter. USB keys and mouse moves are
     seen at once instead of on the next tick.
  2. `NVME.KXT`: completion queue interrupts; a read waits in `tasks_wait`
     instead of polling the queue.
  3. `AHCI.KXT`: the same for SATA.
  4. `HDAUDIO.KXT`: probably not. The KERNAL writes the sound on every tick
     anyway (`src/drivers/sound/sound.c`); an interrupt would add little.
- The tick hook stays as a fallback in each, for a device or machine
  without MSI.
- `docs/extensions.md` loses "They poll; none uses interrupts yet" and
  describes `irq_alloc` and `pci_enable_msi`.

## Risks

- **A wrong override** sends IRQ 0 to the wrong pin, and the machine has
  no tick: it hangs early with no message. Step 3 therefore checks, after
  switching, that ticks still come (waiting two ticks' time, measured by
  reading the PIT's counter) and goes back to the 8259 if not, with a line
  in the banner saying so.
- **x2APIC already on** cannot be seen in QEMU with OVMF's defaults; it
  needs a test with `-cpu ...,+x2apic` and a firmware that turns it on, or
  real hardware.
- **Edge against level:** ISA IRQs are edge-triggered, and MSI is too.
  Level-triggered PCI lines (INTx) are not used; if they ever are, the
  EOI must come after the handler, not before.
