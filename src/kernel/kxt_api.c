#include "kernel/extensions.h"
#include "drivers/kxt.h"
#include "kernel/pages.h"
#include "arch/x86_64/paging.h"
#include "drivers/drives.h"
#include "drivers/keyboard.h"
#include "drivers/pci.h"
#include "drivers/timer.h"
#include "drivers/usb/usb.h"
#include "drivers/video/video.h"
#include "lib/lib.h"

/**
 * Allocates physically contiguous pages, zeroed, for an extension's queues and
 * buffers (the API's page_alloc).
 *
 * @param count  number of pages
 * @return       the physical address of the first, or 0 if memory ran out
 */
static uint64_t api_page_alloc(uint64_t count) {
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
static void *api_phys_to_virt(uint64_t phys) {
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
static uint32_t api_pci_read32(const device_t *device, uint8_t offset) {
    return pci_read32(device->pci_bus, device->pci_dev, device->pci_fn, offset);
}

/**
 * Writes a 32-bit register of a PCI device's configuration space.
 *
 * @param device  a PCI device
 * @param offset  the register, a multiple of 4
 * @param value   the value
 */
static void api_pci_write32(const device_t *device, uint8_t offset, uint32_t value) {
    pci_write32(device->pci_bus, device->pci_dev, device->pci_fn, offset, value);
}

/**
 * The physical address a PCI device's BAR points to.
 *
 * @param device  a PCI device
 * @param index   the BAR, 0-5
 * @return        the address, or 0 for none
 */
static uint64_t api_pci_bar(const device_t *device, int index) {
    pci_device_t pci = pci_of(device);
    return pci_bar_address(&pci, index);
}

/**
 * Turns on a PCI device's memory access and bus mastering.
 *
 * @param device  a PCI device
 */
static void api_pci_enable(const device_t *device) {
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
static bool api_bounce_io(io_request_t *request, const drive_t *drive, void *bounce,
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

/* The table every extension gets when it starts. Entries are only ever added
 * at the end (shared/kxt.h). */
const kxt_api_t kxt_api = {
    .version         = KXT_API_VERSION,
    .page_alloc      = api_page_alloc,
    .page_free       = page_free,
    .phys_to_virt    = api_phys_to_virt,
    .map_registers   = paging_map_mmio,
    .pci_read32      = api_pci_read32,
    .pci_write32     = api_pci_write32,
    .pci_bar         = api_pci_bar,
    .pci_enable      = api_pci_enable,
    .ticks           = timer_ticks,
    .delay_ms        = timer_delay_ms,
    .add_tick_hook   = timer_add_tick_hook,
    .begin_io        = kxt_begin_io,
    .do_io           = kxt_do_io,
    .reply           = kxt_reply,
    .drive_add       = drives_add,
    .bounce_io       = api_bounce_io,
    .keyboard_add    = keyboard_add,
    .keyboard_push   = keyboard_push,
    .usb_add         = usb_add,
    .usb_control     = usb_control,
    .usb_request     = usb_request,
    .usb_read_config = usb_read_config,
    .display_add     = video_display_add,
};
