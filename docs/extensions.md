# KERNAL extensions

A KERNAL extension (a `.KXT` file, after macOS's kexts) is code that the
KERNAL loads at start-up and runs as part of itself, in ring 0. So far
every extension serves hardware: it lists the hardware it is for, is
bound to it and serves it. Extensions of other kinds can come later (a
filesystem, for one) through the same file format, tag and API.

The design mixes two older systems:

| From | What |
|---|---|
| the Amiga | a header in the file that names it and its version (the Amiga's *RomTag*); the kernel reached through a table of entry points, not by linking (the Amiga's `SysBase` and library jump tables); extensions served with request messages that are answered when done (the Amiga's *IORequests*) |
| macOS kexts | binding by matching: every extension lists the hardware it is for, and the kernel gives each device to the best match |

Extensions run in ring 0. A message can cross a privilege boundary where
a function call cannot, so extensions can later move to ring 3 without being
rewritten (see "Protection" below). They poll; none uses interrupts yet.

The interface is one header, `src/shared/kxt.h`: the tag, the devices, the
requests and the extension API. The KERNAL's side is `src/drivers/kxt.c`
(devices, matching, requests), `src/kernel/kxt_api.c` (the API table) and
`src/kernel/kxt_load.c` (loading the files); the extensions are in
`src/kxt`, one folder each.

## Built in and loaded

As Kickstart had its ROM modules, the KERNAL keeps what has to work before
any file is loaded, or when loading fails: the interrupt controller, the
timer, the PS/2 keyboard, the GOP display, PCI enumeration, the real-time
clock and the panic screen. They are part of the KERNAL, not extensions
with tags. With a broken or empty extensions folder the machine still starts and
says what is wrong: `?NO EXTENSIONS IN \EXTENSIONS`, or `?CANNOT LOAD BAD.KXT:
NO TAG` for each file it refuses, above the banner.

Everything else is a file in `\EXTENSIONS\` on the boot volume, with the
extension `.KXT`. Today they all serve hardware:

| File | Is for |
|---|---|
| `NVME.KXT` | NVMe drives |
| `AHCI.KXT` | SATA drives |
| `XHCI.KXT` | USB host controllers |
| `USBHUB.KXT`, `USBKBD.KXT`, `USBMOUSE.KXT`, `USBMSC.KXT` | USB hubs, keyboards, mice, mass storage |
| `BOCHSVBE.KXT` | QEMU's standard VGA: real video modes (docs/display.md) |
| `HDAUDIO.KXT` | Intel HD Audio: sound |

The UEFI loader reads the folder next to the KERNAL and BASIC, while it
still has the firmware's file access, and passes the files on in the boot
information (`boot_extension_t`, `src/shared/boot_info.h`). That way no disk
extension is needed to load the disk extensions. `build.ps1` builds every folder
of `src/kxt` into one file there.

## The extension file

An extension is a position-independent ELF image (`ET_DYN`), built with
the same toolchain as the KERNAL (clang, `-fpie`, linked by `ld.lld -pie`).
It has no imports: it does not link against the kernel, it gets the
kernel's table of entry points when it starts (below). It links its own
copy of whatever it uses of `src/lib` (`memcpy` and the rest). Its
relocations are all `R_X86_64_RELATIVE`, link-time addresses, so loading an
extension takes a short loop: lay the segments out, write each listed
address as its link-time value plus the load address minus the link
address. The kernel refuses a file with another kind of relocation, with
imports (`DT_NEEDED`), or with segments that do not start on a page of their
own (`ld.lld -z separate-loadable-segments` starts each on one).

Each file is put in the extension area, at `0xFFFFFFFFC0000000` and up, in
the kernel's half of the address space. The ELF entry point is not code: it
points at the extension's **tag**, `kxt_tag`:

```c
struct kxt_tag {
    uint32_t              magic;    /* KXT_MAGIC, "S64X" */
    uint16_t              api;      /* the KXT_API_VERSION it was built for */
    uint16_t              priority; /* breaks ties between equal matches */
    const char           *name;     /* "NVME" */
    uint16_t              version, revision;
    const kxt_match_t *matches;  /* what it is for, ended by an empty entry */
    bool (KXT_CALL *probe)(const kxt_api_t *api, const device_t *device);
    bool (KXT_CALL *start)(const kxt_api_t *api, device_t *device);
    void (KXT_CALL *stop)(device_t *device);
    void (KXT_CALL *begin_io)(io_request_t *request);
};
```

`probe` may be `NULL` (the extension takes every device it matches), and so
may `begin_io`, for an extension no one sends requests to, such as the hub's.
`stop` is not called yet: nothing is unplugged or unloaded.

Two files with the same name in the tag are one extension: the higher
version is kept, as a newer library in the Amiga's `LIBS:` replaced the
one in ROM.

## Matching

Each entry of `matches` describes hardware, with 0 for "any":

| Bus | Fields |
|---|---|
| PCI | class, subclass, programming interface, vendor, device |
| USB | class, subclass, protocol, vendor, product |

A USB device matches on its own class or on any of its interfaces', so a
keyboard that is the second interface of a device is found. The kernel
walks PCI at start-up; a host controller's extension adds the devices it
finds (`api->usb_add`), and the USB core (`src/drivers/usb/usb.c`) reads
what they are and offers them the same way. Devices are found once, at
start-up: nothing is plugged in later yet. Each device is offered to the extensions whose entries match
it, the most specific match first: vendor and device beat class alone.
Between equal matches the higher priority wins, then the higher version.
`probe` may still decline, after looking at the device, and the next match
gets it; `start` takes it over. A device no extension takes stays listed, as
unclaimed.

A device's ID is its unique string where it has one (a USB serial
number), otherwise where it sits (`PCI 00:1F.2`, `USB 1-3.2`). A planned
`SHOW DEVICES` will list each device with its ID and the extension that took
it, its name and version.

## The extension API

`start` gets a pointer to the **extension API**, a table of entry points into
the kernel, like the Amiga's `SysBase`. It has a version (`api` in the
tag): entries are only ever added at the end, like the KERNAL jump table,
and the kernel refuses an extension built for a version it does not have.
Version 6 has:

| Group | Entries |
|---|---|
| memory | `page_alloc` (zeroed, physically contiguous: DMA memory), `page_free`, `phys_to_virt`, `map_registers` (uncached) |
| PCI | `pci_read32`, `pci_write32`, `pci_bar`, `pci_enable` (memory access and bus mastering) |
| time | `ticks` (60 a second), `delay_ms`, `add_tick_hook` (polling) |
| requests | `begin_io`, `do_io`, `reply` (below) |
| block | `drive_add`; `bounce_io`, which serves a read or write through the extension's bounce buffer, chunk by chunk |
| input | `keyboard_add`, `keyboard_push`; `keyboard_hold` (version 5): a key, by its number in scancode set 1, went down or up; `mouse_add`, `mouse_event` (version 6) |
| USB | `usb_add` (for host controller extensions); `usb_control`, `usb_request`, `usb_read_config` (control transfers, for class extensions) |
| display (version 2) | `display_add`: the KERNAL shows its screen on the card from then on |
| display (version 3) | `display_t` also has the card's `model`, its `depths` and the `sizes` it calls its modes, for `SHOW DISPLAY` and `SCREENLIST`; the KERNAL lists those that fit in its memory |
| sound (version 4) | `sound_add`: hardware that plays a buffer round and round, 48 kHz 16-bit stereo; the KERNAL writes its sound into it, 64 ms ahead of where the hardware says it is, on every tick (`src/drivers/sound/sound.c`) |

Writing to the kernel log (`SHOW LOG`) and interrupts join the table later.

## Calling convention

Every function the KERNAL and an extension call in each other is called in
the Microsoft x64 convention, whatever compiler built either side: the
entries of the tag and of the extension API, and the functions handed
over in them (a request's `reply`, a tick hook, `bounce_io`'s chunk
function). They are all marked `KXT_CALL` in `src/shared/kxt.h`, and so is
every function stored in one: `static KXT_CALL bool start(...)`. clang's
own convention for an ELF target is System V: without the mark it would
pass the arguments in other registers, and an extension built by one
compiler would crash on a KERNAL built by another.

On the KERNAL's side each entry of the table is a small `api_*` function in
`src/kernel/kxt_api.c` that calls the kernel's own, so the rest of the kernel
keeps the compiler's convention. Extensions' tick hooks run through one
timer hook there.

The compiler checks the marks: storing a function without `KXT_CALL` in
such a pointer is an error. The assembly files have the same kind of
boundary, marked `ASM_CALL` (`src/shared/abi.h`), and so does the KERNAL
jump table for programs, `KERNAL_CALL` (docs/programs.md).

## Requests

The kernel never calls into an extension's code except through its tag. To
have it do something, it fills in a **request** and passes it to
`begin_io`:

```c
struct io_request {
    device_t *device;  /* the device it is for */
    void     *unit;    /* the extension's own: which drive, which USB device */
    uint32_t  command; /* CMD_READ, CMD_WRITE, ... */
    int32_t   error;   /* IO_OK, or what went wrong; set by the extension */
    uint64_t  offset;  /* a sector, a SETUP packet: as the command says */
    uint64_t  length;
    void     *data;    /* kernel memory the command reads or fills */
    uint64_t  actual;  /* how much was done; set by the extension */
    volatile bool done;
    void (*reply)(io_request_t *request); /* called when done; may be NULL */
    void *user;                           /* the sender's own */
};
```

A device can hold several units: an NVMe controller's namespaces, an AHCI
controller's ports. The `unit` says which; the extension set it when it added
the drive.

The extension either does the work at once and replies, or starts it (an NVMe
command, a USB transfer) and replies when it finishes; replying sets
`done` and calls `reply`. A caller that needs the result now uses
`do_io`, which calls `begin_io` and waits for `done`; others go on and
take the reply when it comes. Since the extensions poll, nearly every
request is done before `begin_io` returns. The one that waits is a USB
keyboard's or mouse's: it keeps a `CMD_USB_INTERRUPT_IN` waiting at the host
controller, which replies to it with each report that comes in, and the
reply sends it again.

Requests carry everything the extension needs: no pointers into another
extension's or the kernel's data except `data`. An extension never calls another
extension's code: a USB class extension sends its transfers to its own device,
and the kernel passes every USB command for a USB device on to the host
controller the device is on, with the host's handle for it as the unit.

Every subsystem has its commands:

| Subsystem | Commands to the extension | What the extension tells the subsystem |
|---|---|---|
| block (`drives.c`) | `CMD_READ`, `CMD_WRITE`, `CMD_FLUSH` | a drive was added, with its size and model |
| input | none yet (later: keyboard lights) | a keyboard was found; key presses; which keys are down; a mouse was found, how it moves and its buttons |
| sound (`src/drivers/sound`) | none: the KERNAL writes into the extension's buffer | sound hardware was found: its buffer, and the frame it plays now |
| USB, to a host controller | `CMD_USB_CONTROL`, `CMD_USB_BULK_OPEN`, `CMD_USB_BULK_IN`, `CMD_USB_BULK_OUT`, `CMD_USB_INTERRUPT_OPEN`, `CMD_USB_INTERRUPT_IN`; from a hub's extension `CMD_USB_SET_HUB`, `CMD_USB_ATTACH` (set up the device on a hub port) | a device was given an address |
| display (docs/display.md) | `CMD_DISPLAY_SET_MODE`, `CMD_DISPLAY_PALETTE` | a card was found: where VRAM is, how large, the largest mode |

Drives are numbered NVMe first, then SATA, then USB, each kind in the
order found, so a disk of a later kind does not move the device numbers
of the others' partitions.

## Protection

An extension in ring 0 can do anything; a bad one can crash the machine. The
kernel limits the damage it can do by accident, not by design:

- it loads extensions only from `\EXTENSIONS\` on the boot volume;
- it refuses one built for a newer API version;
- it maps code read-only and executable, data writable and not executable
  (read-only holds in ring 0 too, CR0.WP; not executable needs NX, which
  all recent processors have);
- a crash in an extension shows its name, version and offset in its image
  on the panic screen: `IN NVME 1.0 AT +00001234`.

Moving extensions to ring 3, as macOS did with DriverKit, needs what the
openness design leaves for later: device registers mapped into programs,
interrupts delivered to ring 3, and an IOMMU to keep DMA in bounds
(multitasking, also needed, is there since milestone 5). The requests are made for that day: a request can be copied
into another address space and its reply copied back, so a ring-3 extension
would get the same requests through the same `begin_io`.

## Your own extension

An extension is a folder in `src/kxt` with a tag, a match table and the
functions, built with the same toolchain as a `.PRG`; the extensions
there are the examples, `usbhub` and `bochsvbe` the smallest. (The SDK will get a
template.) An extension is installed by copying it into `\EXTENSIONS\` and
restarting; one with a known name and a higher version replaces the old
one.

## Order of work

1. **Requests**: done. Block and USB subsystems with their commands.
2. **Tags and matching**: done. The kernel walks PCI and USB and binds by
   matching, not a fixed start-up order.
3. **The extension API**: done. Extensions reach the kernel only through
   the table.
4. **Extension files**: done, nine so far: the first six, then
   `BOCHSVBE.KXT` (docs/display.md), `HDAUDIO.KXT` and `USBMOUSE.KXT`.
5. **Later:** `SHOW DEVICES`, devices plugged in while running (and loading
   an extension then), interrupts, the kernel log, ring-3 extensions,
   extensions that serve no hardware.
