#include "interrupts.h"
struct __attribute__((packed)) gate {uint16_t low,cs;uint8_t ist,type;uint16_t mid;uint32_t high,zero;};
struct __attribute__((packed)) idtr {uint16_t limit;uint64_t base;};
static struct gate idt[256];
extern void (*const exception_stubs[32])(void);
extern void unexpected_interrupt(void);
extern void timer_interrupt(void),spurious_interrupt(void);
_Static_assert(sizeof(struct gate)==16,"IDT ABI");
void idt_install(void){uint16_t cs;__asm__ volatile("mov %%cs,%0":"=r"(cs));for(unsigned i=0;i<256;i++){uintptr_t a=(uintptr_t)(i<32?exception_stubs[i]:i==0x40?timer_interrupt:i==0xff?spurious_interrupt:unexpected_interrupt);idt[i]=(struct gate){a,cs,0,0x8e,a>>16,a>>32,0};}struct idtr p={sizeof(idt)-1,(uintptr_t)idt};__asm__ volatile("lidt %0"::"m"(p):"memory");}
