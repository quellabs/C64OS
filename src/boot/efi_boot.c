/*
 * UEFI stage: the only code that talks to the firmware.
 * Gathers what the kernel needs (framebuffer, memory map), calls
 * ExitBootServices, and switches to the kernel's own stack.
 */
#include "boot/efi.h"
#include "arch/x86_64/cpu.h"
#include "kernel/kernel.h"

#define KERNEL_STACK_SIZE (64 * 1024)

static uint8_t kernel_stack[KERNEL_STACK_SIZE] __attribute__((aligned(16)));
static uint8_t memory_map[64 * 1024] __attribute__((aligned(16)));

boot_info_t boot_info;

static void fail(EFI_SYSTEM_TABLE *st, const CHAR16 *message)
{
    st->ConOut->OutputString(st->ConOut, message);
    st->BootServices->Stall(5 * 1000 * 1000);
}

/* Finds the framebuffer of the current graphics mode via GOP. */
static bool find_framebuffer(EFI_SYSTEM_TABLE *st, framebuffer_t *out)
{
    EFI_GUID gop_guid = EFI_GRAPHICS_OUTPUT_PROTOCOL_GUID;
    EFI_GRAPHICS_OUTPUT_PROTOCOL *gop = NULL;

    if (EFI_ERROR(st->BootServices->LocateProtocol(&gop_guid, NULL, (void **)&gop)) || !gop)
        return false;

    const EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *mi = gop->Mode->Info;
    if (mi->PixelFormat == PixelRedGreenBlueReserved8BitPerColor)
        out->format = PIXEL_RGBX;
    else if (mi->PixelFormat == PixelBlueGreenRedReserved8BitPerColor)
        out->format = PIXEL_BGRX;
    else
        return false;   /* bit-mask and Blt-only modes are not supported (yet) */

    out->base   = gop->Mode->FrameBufferBase;
    out->width  = mi->HorizontalResolution;
    out->height = mi->VerticalResolution;
    out->pitch  = mi->PixelsPerScanLine;
    return true;
}

/* Memory that becomes ours once boot services are gone. */
static uint64_t count_free_memory(uint64_t map_size, uint64_t desc_size)
{
    uint64_t pages = 0;
    for (uint64_t off = 0; off + desc_size <= map_size; off += desc_size) {
        const EFI_MEMORY_DESCRIPTOR *d = (const EFI_MEMORY_DESCRIPTOR *)(memory_map + off);
        if (d->Type == EfiConventionalMemory ||
            d->Type == EfiBootServicesCode || d->Type == EfiBootServicesData)
            pages += d->NumberOfPages;
    }
    return pages * 4096;
}

/* Called from efi_main in boot.asm. */
EFI_STATUS kernel_main(EFI_HANDLE image, EFI_SYSTEM_TABLE *st)
{
    /* Disable the firmware's 5-minute watchdog, which would reset the machine. */
    st->BootServices->SetWatchdogTimer(0, 0, 0, NULL);

    if (!find_framebuffer(st, &boot_info.framebuffer)) {
        fail(st, u"C64OS: no usable graphics framebuffer (UEFI GOP) found.\r\n");
        return EFI_UNSUPPORTED;     /* back to the firmware boot manager */
    }

    /* ExitBootServices needs the key of the *current* memory map. If anything
     * allocates memory in between, the key is stale and the call fails: then
     * fetch the map again and retry. No other boot service may be used once
     * the first attempt has been made. */
    uint64_t map_size, map_key, desc_size;
    uint32_t desc_version;
    bool     exited = false;
    for (int attempt = 0; attempt < 8 && !exited; attempt++) {
        map_size = sizeof memory_map;
        if (EFI_ERROR(st->BootServices->GetMemoryMap(&map_size,
                (EFI_MEMORY_DESCRIPTOR *)memory_map, &map_key, &desc_size, &desc_version)))
            break;
        exited = !EFI_ERROR(st->BootServices->ExitBootServices(image, map_key));
    }
    if (!exited) {
        fail(st, u"C64OS: ExitBootServices failed.\r\n");
        return EFI_UNSUPPORTED;
    }

    /* From here on the machine is ours: no more firmware calls. */
    cpu_cli();
    boot_info.free_memory = count_free_memory(map_size, desc_size);
    cpu_switch_stack(kernel_stack + sizeof kernel_stack, kernel_start);
}
