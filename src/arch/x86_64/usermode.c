#include "arch/x86_64/usermode.h"
#include "arch/x86_64/cpu.h"
#include "lib/lib.h"
#include <stddef.h>

#define TSS_SELECTOR 0x28
#define TSS_TYPE     0x89 /* present, 64-bit TSS, available */

#define MSR_EFER   0xC0000080
#define MSR_STAR   0xC0000081
#define MSR_LSTAR  0xC0000082
#define MSR_SFMASK 0xC0000084
#define EFER_SCE   0x001 /* syscall/sysret enabled */

/* RFLAGS bits cleared on syscall entry: trap, interrupts, direction, alignment. */
#define SFMASK_BITS (0x100 | 0x200 | 0x400 | 0x40000)

/* STAR: kernel CS (SS = CS + 8) for syscall; for sysret, user SS = base + 8
 * and user CS = base + 16 (see the GDT in cpu.asm). */
#define STAR_KERNEL    0x08ULL
#define STAR_USER_BASE 0x10ULL

#define CR4_SMAP (1ULL << 21) /* would stop the kernel touching user pages */

/* The task state segment: in 64-bit mode only the stacks matter. */
typedef struct __attribute__((packed)) {
    uint32_t reserved0;
    uint64_t rsp0; /* stack for interrupts from ring 3 */
    uint64_t rsp1, rsp2;
    uint64_t reserved1;
    uint64_t ist[7];
    uint64_t reserved2;
    uint16_t reserved3;
    uint16_t iomap_base; /* = sizeof: no I/O bitmap, no port access */
} tss_t;

/* Used by cpu.asm. */
tss_t             usermode_tss;
syscall_handler_t syscall_handler;

extern uint64_t gdt_tss[2];          /* cpu.asm */
extern void     syscall_entry(void); /* cpu.asm */
extern void     usermode_task_entry(void);

/* What usermode_switch (cpu.asm) leaves on the stack of a task that does not
 * run, lowest address first. */
typedef struct {
    uint64_t rsp0;       /* the TSS's */
    uint64_t resume_rsp; /* where usermode_return goes back to */
    uint8_t  fxsave[520];
    uint64_t r15, r14, r13, r12, rsi, rdi, rbp, rbx;
    uint64_t rip;
} switch_frame_t;

/* It lies just below a 16-byte aligned top, and fxsave wants that too. */
_Static_assert(sizeof(switch_frame_t) % 16 == 0 && offsetof(switch_frame_t, fxsave) % 16 == 0,
               "usermode_switch's frame is not aligned");

/**
 * Prepares ring 3: installs the TSS and turns on the syscall instruction,
 * with handler as the kernel's dispatcher. Call after gdt_init.
 *
 * @param handler  handles every system call
 */
void usermode_init(syscall_handler_t handler) {
    uint64_t base           = (uint64_t)(uintptr_t)&usermode_tss;
    uint64_t limit          = sizeof usermode_tss - 1;
    usermode_tss.iomap_base = sizeof usermode_tss;

    /* The TSS descriptor takes two GDT slots: base and limit scattered over
     * the first, the base's high half in the second. The limit (103) fits
     * in the low 16 limit bits. */
    gdt_tss[0] =
        limit | (base & 0xFFFFFF) << 16 | (uint64_t)TSS_TYPE << 40 | ((base >> 24) & 0xFF) << 56;
    gdt_tss[1] = base >> 32;
    __asm__ volatile("ltr %w0" : : "r"(TSS_SELECTOR));

    /* syscall: which segments, where to enter, which flags to clear. */
    syscall_handler = handler;
    cpu_write_msr(MSR_STAR, STAR_USER_BASE << 48 | STAR_KERNEL << 32);
    cpu_write_msr(MSR_LSTAR, (uint64_t)(uintptr_t)syscall_entry);
    cpu_write_msr(MSR_SFMASK, SFMASK_BITS);
    cpu_write_msr(MSR_EFER, cpu_read_msr(MSR_EFER) | EFER_SCE);

    /* The kernel reads and writes programs' memory directly (loading them,
     * system call arguments), so supervisor access to user pages must stay
     * allowed; the firmware may have turned SMAP on. */
    cpu_write_cr4(cpu_read_cr4() & ~CR4_SMAP);
}

/**
 * Prepares the kernel stack of a new task, so that the first
 * usermode_switch to it starts a function, with interrupts on.
 *
 * @param top  the stack's end, 16-byte aligned
 * @param run  the function; it must not return
 * @return     the stack pointer to give usermode_switch
 */
uint64_t usermode_new_stack(void *top, task_main_t run) {
    switch_frame_t *frame = (switch_frame_t *)top - 1;

    /* The registers start at 0, the floating-point state as it is now. */
    uint8_t state[512] __attribute__((aligned(16)));
    __asm__ volatile("fxsave64 %0" : "=m"(state));
    memset(frame, 0, sizeof *frame);
    memcpy(frame->fxsave, state, sizeof state);

    frame->rbx = (uint64_t)(uintptr_t)run;
    frame->rip = (uint64_t)(uintptr_t)usermode_task_entry;
    return (uint64_t)(uintptr_t)frame;
}
