/*
 * The KERNAL's side of the extension API: the table of entry points every
 * extension gets. Each entry is an api_* function here, in the extension
 * calling convention (KXT_CALL, shared/kxt.h), that calls the kernel's own
 * function: the rest of the kernel keeps the compiler's convention.
 */
#include "kernel/extensions.h"
#include "drivers/kxt.h"
#include "kernel/pages.h"
#include "arch/x86_64/paging.h"
#include "drivers/drives.h"
#include "drivers/keyboard.h"
#include "drivers/mouse.h"
#include "drivers/pci.h"
#include "drivers/sound/sound.h"
#include "drivers/timer.h"
#include "drivers/usb/usb.h"
#include "drivers/video/video.h"
#include "lib/lib.h"

#define MAX_EXTENSION_HOOKS 8 /* tick hooks of all extensions together */

/**
 * Allocates physically contiguous pages, zeroed, for an extension's queues and
 * buffers (the API's page_alloc).
 *
 * @param count  number of pages
 * @return       the physical address of the first, or 0 if memory ran out
 */
static KXT_CALL uint64_t api_page_alloc(uint64_t count) {
    uint64_t pages = page_alloc(count);
    if (pages) {
        memset(phys_to_virt(pages), 0, count * PAGE_SIZE);
    }
    return pages;
}

/**
 * The kernel pointer to physical memory (the API's phys_to_virt).
 *
 * @param phys  a physical address
 * @return      the same memory, through the physical memory window
 */
static KXT_CALL void *api_phys_to_virt(uint64_t phys) {
    return phys_to_virt(phys);
}

/**
 * A PCI device as pci.c knows it: where it is.
 *
 * @param device  a PCI device
 * @return        its bus, device and function
 */
static pci_device_t pci_of(const device_t *device) {
    pci_device_t pci = { .bus = device->pci_bus, .dev = device->pci_dev, .fn = device->pci_fn };
    return pci;
}

/**
 * Reads a 32-bit register of a PCI device's configuration space.
 *
 * @param device  a PCI device
 * @param offset  the register, a multiple of 4
 * @return        its value
 */
static KXT_CALL uint32_t api_pci_read32(const device_t *device, uint8_t offset) {
    return pci_read32(device->pci_bus, device->pci_dev, device->pci_fn, offset);
}

/**
 * Writes a 32-bit register of a PCI device's configuration space.
 *
 * @param device  a PCI device
 * @param offset  the register, a multiple of 4
 * @param value   the value
 */
static KXT_CALL void api_pci_write32(const device_t *device, uint8_t offset, uint32_t value) {
    pci_write32(device->pci_bus, device->pci_dev, device->pci_fn, offset, value);
}

/**
 * The physical address a PCI device's BAR points to.
 *
 * @param device  a PCI device
 * @param index   the BAR, 0-5
 * @return        the address, or 0 for none
 */
static KXT_CALL uint64_t api_pci_bar(const device_t *device, int index) {
    pci_device_t pci = pci_of(device);
    return pci_bar_address(&pci, index);
}

/**
 * Turns on a PCI device's memory access and bus mastering.
 *
 * @param device  a PCI device
 */
static KXT_CALL void api_pci_enable(const device_t *device) {
    pci_device_t pci = pci_of(device);
    pci_enable_device(&pci);
}

/**
 * Serves a read or write request through an extension's bounce buffer, as many
 * sectors per command as it holds, and replies to it (the API's bounce_io).
 *
 * @param request      the request
 * @param drive        the drive it is for
 * @param bounce       the bounce buffer
 * @param bounce_size  its size in bytes: at least one sector
 * @param chunk        moves sectors between the drive and the bounce buffer
 * @return             false if it is neither CMD_READ nor CMD_WRITE: then
 *                     it was not replied to
 */
static KXT_CALL bool api_bounce_io(io_request_t *request, const drive_t *drive, void *bounce,
                                   uint32_t bounce_size, drive_chunk_t chunk) {
    if (request->command != CMD_READ && request->command != CMD_WRITE) {
        return false;
    }

    bool write = request->command == CMD_WRITE;
    bool ok    = drive_bounce_transfer(drive, request->offset, (uint32_t)request->length,
                                       write ? NULL : request->data, write ? request->data : NULL,
                                       bounce, bounce_size, chunk);
    request->error  = ok ? IO_OK : IO_FAILED;
    request->actual = ok ? request->length : 0;
    kxt_reply(request);
    return true;
}

/**
 * Gives pages back (the API's page_free).
 *
 * @param phys   the physical address of the first
 * @param count  number of pages
 */
static KXT_CALL void api_page_free(uint64_t phys, uint64_t count) {
    page_free(phys, count);
}

/**
 * Maps a device's registers uncached (the API's map_registers).
 *
 * @param phys  their physical address
 * @param size  their size in bytes
 * @return      the kernel pointer to them, or NULL if the MMIO area is full
 */
static KXT_CALL void *api_map_registers(uint64_t phys, uint64_t size) {
    return paging_map_mmio(phys, size);
}

/**
 * Timer ticks since start-up (the API's ticks).
 *
 * @return  the count, KXT_TICKS_HZ a second
 */
static KXT_CALL uint64_t api_ticks(void) {
    return timer_ticks();
}

/**
 * Waits (the API's delay_ms).
 *
 * @param ms  how long, in milliseconds
 */
static KXT_CALL void api_delay_ms(uint32_t ms) {
    timer_delay_ms(ms);
}

/* Extensions' tick hooks. They are called in the extension calling
 * convention (KXT_CALL), so the timer, which calls its hooks in the
 * kernel's own, runs them all through run_extension_hooks. */
static tick_hook_t extension_hooks[MAX_EXTENSION_HOOKS];
static size_t      extension_hook_count;

/**
 * Runs the extensions' tick hooks, in the order they were added: the
 * timer's hook for all of them.
 */
static void run_extension_hooks(void) {
    for (size_t i = 0; i < extension_hook_count; i++) {
        extension_hooks[i]();
    }
}

/**
 * Adds a function an extension wants run on every tick (the API's
 * add_tick_hook). The first one also adds run_extension_hooks to the
 * timer's hooks.
 *
 * @param hook  the function
 * @return      false if there is no room for it
 */
static KXT_CALL bool api_add_tick_hook(tick_hook_t hook) {
    if (extension_hook_count == MAX_EXTENSION_HOOKS) {
        return false;
    }
    if (extension_hook_count == 0 && !timer_add_tick_hook(run_extension_hooks)) {
        return false;
    }
    extension_hooks[extension_hook_count++] = hook;
    return true;
}

/**
 * Sends a request and goes on (the API's begin_io).
 *
 * @param request  the request
 */
static KXT_CALL void api_begin_io(io_request_t *request) {
    kxt_begin_io(request);
}

/**
 * Sends a request and waits until it is done (the API's do_io).
 *
 * @param request  the request
 * @return         its error, IO_*
 */
static KXT_CALL int32_t api_do_io(io_request_t *request) {
    return kxt_do_io(request);
}

/**
 * Replies to a request: marks it done and calls its reply (the API's reply).
 *
 * @param request  the request
 */
static KXT_CALL void api_reply(io_request_t *request) {
    kxt_reply(request);
}

/**
 * Adds a drive an extension found (the API's drive_add).
 *
 * @param device  the device it is on
 * @param drive   the drive, which the extension keeps alive
 * @return        false if the list is full
 */
static KXT_CALL bool api_drive_add(device_t *device, drive_t *drive) {
    return drives_add(device, drive);
}

/**
 * Notes that a keyboard was found (the API's keyboard_add).
 */
static KXT_CALL void api_keyboard_add(void) {
    keyboard_add();
}

/**
 * Notes that a key went down or up (the API's keyboard_hold).
 *
 * @param scancode  the key, in scancode set 1
 * @param down      true if it went down
 */
static KXT_CALL void api_keyboard_hold(uint32_t scancode, bool down) {
    keyboard_hold(scancode, down);
}

/**
 * Notes that a mouse was found (the API's mouse_add).
 */
static KXT_CALL void api_mouse_add(void) {
    mouse_add();
}

/**
 * Hands on what a mouse says (the API's mouse_event).
 *
 * @param event  what it says
 */
static KXT_CALL void api_mouse_event(const mouse_event_t *event) {
    mouse_event(event);
}

/**
 * Hands a key press to the keyboard buffer (the API's keyboard_push).
 *
 * @param key  ASCII or KEY_*
 */
static KXT_CALL void api_keyboard_push(int key) {
    keyboard_push(key);
}

/**
 * Adds a USB device a host controller extension gave an address (the API's
 * usb_add).
 *
 * @param host   the host controller
 * @param place  where the device is plugged in
 * @param unit   the host controller extension's handle for it
 * @return       the new device, or NULL if it could not be added
 */
static KXT_CALL device_t *api_usb_add(device_t *host, const usb_place_t *place, void *unit) {
    return usb_add(host, place, unit);
}

/**
 * Runs a control transfer that reads, or moves no data (the API's usb_control).
 *
 * @param device  the device
 * @param setup   the SETUP packet
 * @param data    receives what came in, at most setup->length bytes; may be
 *                NULL when that is 0
 * @return        false if the device refused or did not answer
 */
static KXT_CALL bool api_usb_control(device_t *device, const usb_setup_t *setup, void *data) {
    return usb_control(device, setup, data);
}

/**
 * Sends a USB request without data (the API's usb_request).
 *
 * @param device   the device
 * @param type     bmRequestType
 * @param request  bRequest
 * @param value    wValue
 * @param index    wIndex
 * @return         false if the device refused or did not answer
 */
static KXT_CALL bool api_usb_request(device_t *device, uint8_t type, uint8_t request,
                                     uint16_t value, uint16_t index) {
    return usb_request(device, type, request, value, index);
}

/**
 * Reads a USB device's configuration descriptor (the API's usb_read_config).
 *
 * @param device  the device
 * @param buf     receives it, USB_CONFIG_MAX bytes at most
 * @param total   receives how many bytes were read
 * @return        false if it could not be read
 */
static KXT_CALL bool api_usb_read_config(device_t *device, uint8_t *buf, uint16_t *total) {
    return usb_read_config(device, buf, total);
}

/**
 * Adds a graphics card an extension found (the API's display_add).
 *
 * @param device   the device
 * @param display  the card, which the extension keeps alive
 * @return         false if the KERNAL keeps the firmware's screen
 */
static KXT_CALL bool api_display_add(device_t *device, display_t *display) {
    return video_display_add(device, display);
}

/**
 * Adds sound hardware an extension found (the API's sound_add).
 *
 * @param device  the device
 * @param sound   the hardware, which the extension keeps alive
 * @return        false if the KERNAL has some already
 */
static KXT_CALL bool api_sound_add(device_t *device, sound_t *sound) {
    return sound_card_add(device, sound);
}

/* The table every extension gets when it starts. Entries are only ever added
 * at the end (shared/kxt.h). */
const kxt_api_t kxt_api = {
    .version         = KXT_API_VERSION,
    .page_alloc      = api_page_alloc,
    .page_free       = api_page_free,
    .phys_to_virt    = api_phys_to_virt,
    .map_registers   = api_map_registers,
    .pci_read32      = api_pci_read32,
    .pci_write32     = api_pci_write32,
    .pci_bar         = api_pci_bar,
    .pci_enable      = api_pci_enable,
    .ticks           = api_ticks,
    .delay_ms        = api_delay_ms,
    .add_tick_hook   = api_add_tick_hook,
    .begin_io        = api_begin_io,
    .do_io           = api_do_io,
    .reply           = api_reply,
    .drive_add       = api_drive_add,
    .bounce_io       = api_bounce_io,
    .keyboard_add    = api_keyboard_add,
    .keyboard_push   = api_keyboard_push,
    .usb_add         = api_usb_add,
    .usb_control     = api_usb_control,
    .usb_request     = api_usb_request,
    .usb_read_config = api_usb_read_config,
    .display_add     = api_display_add,
    .sound_add       = api_sound_add,
    .keyboard_hold   = api_keyboard_hold,
    .mouse_add       = api_mouse_add,
    .mouse_event     = api_mouse_event,
};
