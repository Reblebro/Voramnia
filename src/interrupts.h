#ifndef VORAMNIA_INTERRUPTS_H
#define VORAMNIA_INTERRUPTS_H
#include <stdint.h>
void idt_install(void);
void fatal_exception(uint64_t vector,uint64_t error,uint64_t rip) __attribute__((noreturn));
#endif
