/* CPU-level helpers: implemented in cpu.asm, plus inline port I/O. */
#ifndef SIXTYFOUR_CPU_H
#define SIXTYFOUR_CPU_H

#include "shared/abi.h"
#include <stdint.h>

ASM_CALL void gdt_init(void);

/**
 * Writes a byte to an I/O port.
 *
 * @param port   I/O port number
 * @param value  the byte to write
 */
static inline void outb(uint16_t port, uint8_t value) {
    __asm__ volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}

/**
 * Reads a byte from an I/O port.
 *
 * @param port  I/O port number
 * @return      the byte read
 */
static inline uint8_t inb(uint16_t port) {
    uint8_t value;
    __asm__ volatile("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

/**
 * Writes 32 bits to an I/O port.
 *
 * @param port   I/O port number
 * @param value  the value to write
 */
static inline void outl(uint16_t port, uint32_t value) {
    __asm__ volatile("outl %0, %1" : : "a"(value), "Nd"(port));
}

/**
 * Reads 32 bits from an I/O port.
 *
 * @param port  I/O port number
 * @return      the value read
 */
static inline uint32_t inl(uint16_t port) {
    uint32_t value;
    __asm__ volatile("inl %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

/**
 * A short delay for slow legacy devices, by writing to port 0x80 (the POST
 * diagnostic port, which nothing else uses).
 */
static inline void io_wait(void) {
    outb(0x80, 0);
}

/**
 * Disables interrupts.
 */
static inline void cpu_cli(void) {
    __asm__ volatile("cli" ::: "memory");
}

/**
 * Enables interrupts.
 */
static inline void cpu_sti(void) {
    __asm__ volatile("sti" ::: "memory");
}

/**
 * Disables interrupts and says whether they were enabled, for
 * cpu_irq_restore: a section that must not be interrupted, callable both
 * with interrupts on and from an interrupt handler.
 *
 * @return  the RFLAGS value before
 */
static inline uint64_t cpu_irq_save(void) {
    uint64_t flags;
    __asm__ volatile("pushfq; pop %0; cli" : "=r"(flags)::"memory");
    return flags;
}

/**
 * Enables interrupts again if cpu_irq_save found them enabled.
 *
 * @param flags  what cpu_irq_save returned
 */
static inline void cpu_irq_restore(uint64_t flags) {
    if (flags & 0x200) { /* RFLAGS.IF */
        cpu_sti();
    }
}

/**
 * Sleeps until the next interrupt (forever if interrupts are disabled).
 */
static inline void cpu_halt(void) {
    __asm__ volatile("hlt" ::: "memory");
}

/**
 * Reads CR2, which holds the address of the last page fault.
 *
 * @return  the faulting address
 */
static inline uint64_t cpu_read_cr2(void) {
    uint64_t value;
    __asm__ volatile("mov %%cr2, %0" : "=r"(value));
    return value;
}

/**
 * Reads CR4, the register of CPU feature switches.
 *
 * @return  its value
 */
static inline uint64_t cpu_read_cr4(void) {
    uint64_t value;
    __asm__ volatile("mov %%cr4, %0" : "=r"(value));
    return value;
}

/**
 * Writes CR4.
 *
 * @param value  the new value
 */
static inline void cpu_write_cr4(uint64_t value) {
    __asm__ volatile("mov %0, %%cr4" : : "r"(value) : "memory");
}

/**
 * Reads a model-specific register.
 *
 * @param msr  the register's number
 * @return     its value
 */
static inline uint64_t cpu_read_msr(uint32_t msr) {
    uint32_t low, high;
    __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(msr));
    return (uint64_t)high << 32 | low;
}

/**
 * Writes a model-specific register.
 *
 * @param msr    the register's number
 * @param value  the new value
 */
static inline void cpu_write_msr(uint32_t msr, uint64_t value) {
    __asm__ volatile("wrmsr" : : "c"(msr), "a"((uint32_t)value), "d"((uint32_t)(value >> 32)));
}

#endif
