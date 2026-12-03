/* What the processor says about itself (CPUID). */
#ifndef C64OS_CPUINFO_H
#define C64OS_CPUINFO_H

#define CPU_NAME_MAX 48

/* Copies the processor's name into out (NUL-terminated, at most CPU_NAME_MAX
 * characters), as the CPU reports it: the brand string, such as
 * "AMD Ryzen 7 5800X 8-Core Processor", or else the vendor, such as
 * "GenuineIntel". Leading and repeated spaces are removed. */
void cpu_name(char out[CPU_NAME_MAX + 1]);

#endif
