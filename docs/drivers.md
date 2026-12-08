# Drivers

*Planned. Today every driver is part of the KERNAL image: `kernel.c`
starts them in a fixed order, they find their hardware themselves
(`pci_find_class`), call into the kernel directly (`drives_add`,
`keyboard_push`), and the kernel calls them directly (`drive_t`'s
`read`). They poll; none uses interrupts yet.*

Drivers become files that are loaded at start-up and bound to the
hardware they are for. The design mixes two older systems:

| From | What |
|---|---|
| the Amiga | a header in the driver file that names it and its version (the Amiga's *RomTag*); the kernel reached through a table of entry points, not by linking (the Amiga's `SysBase` and library jump tables); drivers served with request messages that are answered when done (the Amiga's *IORequests*) |
| macOS kexts | binding by matching: every driver lists the hardware it is for, and the kernel gives each device to the best match |

Drivers still run in ring 0. A message can cross a privilege boundary
where a function call cannot, so drivers can later move to ring 3 without
being rewritten (see "Protection" below).

## Built in and loaded

As Kickstart had its ROM modules, the KERNAL keeps what has to work before
any file is loaded, or when loading fails: the interrupt controller, the
timer, the PS/2 keyboard, the GOP display, PCI enumeration, the real-time
clock and the panic screen. With a broken or empty driver folder the
machine still starts and says what is wrong.

Everything else is a file in `\SIXTYFOUR\DRIVERS\` on the boot volume,
with the extension `.KXT` (KERNAL extension, after macOS's kexts):

| File | Is for |
|---|---|
| `NVME.KXT` | NVMe drives |
| `AHCI.KXT` | SATA drives |
| `XHCI.KXT` | USB host controllers |
| `USBHUB.KXT`, `USBKBD.KXT`, `USBMSC.KXT` | USB hubs, keyboards, mass storage |
| `BOCHSVBE.KXT` | QEMU's standard VGA (docs/display.md) |

The UEFI loader reads the folder next to the KERNAL and BASIC, while it
still has the firmware's file access. That way no disk driver is needed
to load the disk drivers.

## The driver file

A driver is an ELF64 shared object built as position-independent code,
without imports: it does not link against the kernel, it gets the kernel's
table of entry points when it starts (below). It links its own copy of
whatever it uses of `src/lib` (`memcpy` and the rest). So the only
relocations are `R_X86_64_RELATIVE`, adding the load address, and loading
a driver takes a short loop. The kernel refuses a file with any other
relocation or with imports.

The ELF entry address points at the driver's **tag**:

```c
typedef struct {
    uint32_t                magic;    /* "S64D" */
    uint16_t                api;      /* the version of the driver API it was built for */
    uint16_t                priority; /* breaks ties between equal matches */
    const char             *name;     /* "NVME" */
    uint16_t                version, revision;
    const driver_match_t   *matches;  /* what it is for, ended by an empty entry */
    bool (*probe)(const driver_api_t *api, const device_t *device);
    bool (*start)(const driver_api_t *api, device_t *device);
    void (*stop)(device_t *device);
    void (*begin_io)(io_request_t *request);
} driver_tag_t;
```

The built-in drivers have tags too, linked into the KERNAL, so the kernel
treats both kinds the same way. A file with the same name and a higher
version replaces the built-in driver, as a newer library in the Amiga's
`LIBS:` replaced the one in ROM.

## Matching

Each entry of `matches` describes hardware, with 0 for "any":

| Bus | Fields |
|---|---|
| PCI | class, subclass, programming interface, vendor, device |
| USB | class, subclass, protocol, vendor, product |

The kernel walks PCI at start-up, and the USB core reports devices as they
are plugged in. Each device is offered to the drivers whose entries match
it, the most specific match first: vendor and device beat class alone.
Between equal matches the higher priority wins, then the higher version.
`probe` may still decline, after looking at the device, and the next match
gets it; `start` takes it over. A device no driver takes stays listed, as
unclaimed.

A device's ID is its unique string where it has one (a serial number),
otherwise where it sits (`PCI 00:1F.2`, `USB 1-3.2`). `SHOW DEVICES` lists each device with
the driver that took it, its name and version.

## The driver API

`start` gets a pointer to the **driver API**, a table of entry points into
the kernel, like the Amiga's `SysBase`. It has a version (`api` in the
tag): entries are only ever added at the end, like the KERNAL jump table,
and the kernel refuses a driver built for a version it does not have.

| Group | Entries |
|---|---|
| memory | allocate and free pages; DMA memory (physically contiguous, its physical address); map device registers uncached |
| PCI | read and write configuration space, a BAR's address, enable a device |
| time | ticks, wait a while, a function to call on every tick (polling) |
| requests | reply to a request (below) |
| subsystems | add or remove a unit: a drive, a keyboard, a display, a USB device |
| messages | write a line to the kernel log (`SHOW LOG`, later) |

Interrupts join the table when drivers stop polling.

## Requests

The kernel never calls into a driver's code except through its tag. To
have it do something, it fills in a **request** and passes it to
`begin_io`:

```c
typedef struct io_request {
    device_t *device;   /* the unit it is for */
    uint32_t  command;  /* CMD_READ, CMD_WRITE, ... */
    int32_t   error;    /* 0, or what went wrong; set by the driver */
    uint64_t  offset;   /* a sector, a mode number: as the command says */
    uint64_t  length;
    void     *data;     /* kernel memory the command reads or fills */
    uint64_t  actual;   /* how much was done; set by the driver */
    volatile bool done;
    void (*reply)(struct io_request *request); /* called when done; may be NULL */
} io_request_t;
```

The driver either does the work at once and replies, or starts it (an NVMe
command, a USB transfer) and replies when it finishes; replying sets
`done` and calls `reply`. A caller that needs the result now uses
`do_io`, which calls `begin_io` and waits for `done`; others go on and
take the reply when it comes. Today's code waits everywhere, which is
`do_io`.

Requests carry everything the driver needs: no pointers into another
driver's or the kernel's data except `data`. A driver never calls another
driver's code: a USB keyboard driver sends its transfers to the host
controller as requests, through the USB core.

Every subsystem has its commands:

| Subsystem | Commands to the driver | What the driver tells the subsystem |
|---|---|---|
| block (`drives.c`) | `CMD_READ`, `CMD_WRITE`, `CMD_FLUSH` | a drive was added or removed, with its size and model |
| input | none yet (later: keyboard lights) | key presses, as `keyboard_push` does now |
| display (docs/display.md) | `CMD_MODES`, `CMD_SETMODE`, `CMD_PALETTE` | where VRAM is and how large |
| USB | `CMD_TRANSFER` (control, bulk, interrupt) to a host controller | a device was plugged in or out |

`drive_t`'s `read`, `write` and `flush` become the block commands; the
rest of the subsystems is new.

## Protection

A driver in ring 0 can do anything; a bad one can crash the machine. The
kernel limits the damage it can do by accident, not by design:

- it loads drivers only from `\SIXTYFOUR\DRIVERS\` on the boot volume;
- it refuses a driver built for another API version;
- it maps a driver's code read-only and executable, its data writable and
  not executable;
- a crash in a driver's code shows the driver's name and version on the
  panic screen.

Moving drivers to ring 3, as macOS did with DriverKit, needs what the
openness design leaves for later: device registers mapped into programs,
interrupts delivered to ring 3, an IOMMU to keep DMA in bounds, and
multitasking. The requests are made for that day: a request can be copied
into another address space and its reply copied back, so a ring-3 driver
would get the same requests through the same `begin_io`.

## Your own driver

The SDK will have a driver template: a tag, a match table and the four
functions, built with the same toolchain as a `.PRG`. A driver is
installed by copying it into `\SIXTYFOUR\DRIVERS\` and restarting; one with
a known name and a higher version replaces the old one. `SHOW DEVICES`
shows whether it took its device.

## Order of work

1. **Requests inside the KERNAL.** The block, input, display and USB
   subsystems with their commands; the drivers serve requests but are
   still linked in and started by `kernel.c`.
2. **Tags and matching.** Built-in drivers get tags; the kernel walks PCI
   and USB and binds by matching instead of the fixed start-up order.
3. **The driver API.** Drivers call the kernel only through the table.
4. **Driver files.** The loader reads `\SIXTYFOUR\DRIVERS\`; the kernel
   relocates and binds the files; the drivers move out one at a time, the
   Bochs VBE driver first as a new one.
5. **Later:** loading a driver while the machine runs, interrupts, and
   ring-3 drivers.

Steps 1 to 3 change no behaviour and tidy the code on their own; they are
worth doing even before any driver is a file.
