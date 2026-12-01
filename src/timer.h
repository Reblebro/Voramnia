#ifndef VORAMNIA_TIMER_H
#define VORAMNIA_TIMER_H
#include "uefi.h"
#include "vm.h"
uint64_t local_apic_address(void);
int timer_start(const struct acpi_info*);
void timer_irq(void);
uint64_t timer_ticks(void);
#endif
