/* What the processor says about itself (CPUID). */
#ifndef C64OS_CPUINFO_H
#define C64OS_CPUINFO_H

#define CPU_NAME_MAX 48

void cpu_name(char out[CPU_NAME_MAX + 1]);

#endif
