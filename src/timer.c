#include "timer.h"
#include "io.h"
static volatile uint64_t ticks;
static uint64_t base;
static unsigned x2;
static uint64_t rdmsr(uint32_t m){uint32_t a,d;__asm__ volatile("rdmsr":"=a"(a),"=d"(d):"c"(m));return (uint64_t)d<<32|a;}
static void wrmsr(uint32_t m,uint64_t v){__asm__ volatile("wrmsr"::"c"(m),"a"((uint32_t)v),"d"((uint32_t)(v>>32)):"memory");}
uint64_t local_apic_address(void){uint32_t a,b,c,d;__asm__ volatile("cpuid":"=a"(a),"=b"(b),"=c"(c),"=d"(d):"a"(1),"c"(0));if(!(d&(1u<<9)))return 0;uint64_t v=rdmsr(0x1b);if(!(v&(1<<11)))return 0;x2=!!(v&(1<<10));base=v&0x000ffffffffff000ULL;return base;}
static uint32_t apic_read(unsigned r){return x2?(uint32_t)rdmsr(0x800+r/16):*(volatile uint32_t*)(uintptr_t)(base+r);}
static void apic_write(unsigned r,uint32_t v){if(x2)wrmsr(0x800+r/16,v);else *(volatile uint32_t*)(uintptr_t)(base+r)=v;}
static uint32_t io_read(uint64_t a,unsigned r){volatile uint32_t*p=(volatile uint32_t*)(uintptr_t)a;p[0]=r;return p[4];}
static void io_write(uint64_t a,unsigned r,uint32_t v){volatile uint32_t*p=(volatile uint32_t*)(uintptr_t)a;p[0]=r;p[4]=v;}
int timer_start(const struct acpi_info*i){if(!base||!i->madt_valid||!i->ioapic_count)return 0;/* Do not enable interrupts until all advertised external routes are masked. */
 for(unsigned n=0;n<i->ioapic_count;n++){uint32_t v=io_read(i->ioapic[n],1);if(v==0xffffffff||((v>>16)&255)>119)return 0;}
 unsigned max=(apic_read(0x30)>>16)&255;if(max<3||max>6)return 0;
 if(i->has_pic){outb(0x21,255);outb(0xa1,255);}
 for(unsigned n=0;n<i->ioapic_count;n++){uint64_t a=i->ioapic[n];unsigned maxpin=(io_read(a,1)>>16)&255;for(unsigned j=0;j<=maxpin;j++){unsigned r=0x10+2*j;io_write(a,r,io_read(a,r)|(1u<<16));}}
 apic_write(0x320,1u<<16);apic_write(0x350,1u<<16);apic_write(0x360,1u<<16);apic_write(0x370,(1u<<16)|0xfe);if(max>=4)apic_write(0x340,1u<<16);if(max>=5)apic_write(0x330,1u<<16);if(max>=6)apic_write(0x2f0,1u<<16);
 apic_write(0x80,0);apic_write(0xf0,0x1ff);apic_write(0x3e0,3); /* divide by 16 */
 apic_write(0x320,(1u<<17)|0x40);apic_write(0x380,1000000);return 1;}
void timer_irq(void){ticks++;apic_write(0xb0,0);}
uint64_t timer_ticks(void){return ticks;}
