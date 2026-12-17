#include "graphics.h"
#include "memory.h"
#include "pci.h"
#include "input.h"
#include "io.h"
#include "interrupts.h"
#include "vm.h"
#include "timer.h"
#include "virtio_state.h"
#ifdef VORAMNIA_8265_INIT_TRIAL
#include "native_init_trial.h"
#endif
#ifdef VORAMNIA_8265_PERSIST_UPDATE_LAB
#include "native_preboot.h"
#endif
#ifdef VORAMNIA_8265_JOIN_LAB
#include "native_join_input.h"
#include "wifi_credentials.h"
#endif
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
#include "native_update_store.h"
#ifndef VORAMNIA_UPDATE_URL
#define VORAMNIA_UPDATE_URL "http://192.168.1.10:8080/voramnia/"
#endif
#endif
#ifdef VORAMNIA_NATIVE_8265_TRIAL
#include "native_wifi_trial.h"
#endif
#ifdef VORAMNIA_8265_DMA_PREFLIGHT
#include "dmar_native_preflight.h"
#endif
static void serial_init(void){outb(0x3f9,0);outb(0x3fb,0x80);outb(0x3f8,1);outb(0x3fb,3);outb(0x3fa,0xc7);outb(0x3fc,0x0b);}
static void log(const char*s){for(;*s;s++){unsigned n=10000;while(n--&&!(inb(0x3fd)&0x20)){}if(inb(0x3fd)&0x20)outb(0x3f8,*s);}}
static void hex(uint64_t x){char s[19]="0x0000000000000000";for(int i=17;i>=2;i--){s[i]="0123456789abcdef"[x&15];x>>=4;}log(s);}
static void value(const char*s,uint64_t x){log(s);hex(x);log("\r\n");}
void fatal_exception(uint64_t vector,uint64_t error,uint64_t rip){log("VORAMNIA: FATAL EXCEPTION\r\n");value("VECTOR ",vector);value("ERROR ",error);value("RIP ",rip);if(vector==14){uint64_t cr2;__asm__ volatile("mov %%cr2,%0":"=r"(cr2));value("CR2 ",cr2);}for(;;)__asm__ volatile("cli; hlt");}
static uint32_t pci_port(void*ctx,uint8_t b,uint8_t s,uint8_t f,uint8_t reg){(void)ctx;outl(0xcf8,0x80000000u|((uint32_t)b<<16)|((uint32_t)s<<11)|((uint32_t)f<<8)|(reg&0xfc));return inl(0xcfc);}
static struct desktop d,old;
static _Alignas(4096) uint64_t tables[512][512];
static struct vm vm;
static void halt(void) __attribute__((noreturn));
static void halt(void){for(;;)__asm__ volatile("cli; hlt");}
static int paging(const struct boot_info*b,uint64_t apic){
 uint64_t cr4;__asm__ volatile("mov %%cr4,%0":"=r"(cr4));
 /* Retain existing mappings rather than switching paging mode or active PCIDs. */
 if(cr4&((1ULL<<12)|(1ULL<<17)))return 0;
 uint32_t a0,b0,c0,d0;__asm__ volatile("cpuid":"=a"(a0),"=b"(b0),"=c"(c0),"=d"(d0):"a"(1),"c"(0));
 if(!(d0&(1u<<16)))return 0; /* PAT support */
 __asm__ volatile("rdmsr":"=a"(a0),"=d"(d0):"c"(0x277));
 if((a0&255)!=6||(a0>>24)!=0)return 0; /* WB RAM, UC device mappings */
 if(!vm_init(&vm,tables,512)||!vm_map(&vm,b->framebuffer,b->framebuffer_size,VM_UC))return 0;
 if(apic&&!vm_map(&vm,apic,4096,VM_UC))return 0;
 if(b->acpi.madt_valid)for(unsigned i=0;i<b->acpi.ioapic_count;i++)if(!vm_map(&vm,b->acpi.ioapic[i],4096,VM_UC))return 0;
 if(!vm_firmware_ram(&vm,b->memory_map,b->map_size,b->descriptor_size))return 0;
 /* Every byte of loader code/data is mapped by firmware descriptors. Check the
    live stack, boot information, code and page-table pool before switching. */
 uintptr_t sp;__asm__ volatile("mov %%rsp,%0":"=r"(sp));
 if(!vm_lookup(&vm,sp,0,0)||!vm_lookup(&vm,(uintptr_t)b,0,0)||!vm_lookup(&vm,(uintptr_t)paging,0,0)||!vm_lookup(&vm,(uintptr_t)tables,0,0)||!vm_lookup(&vm,(uintptr_t)tables+sizeof tables-1,0,0))return 0;
 cr4&=~(1ULL<<7);__asm__ volatile("mov %0,%%cr4"::"r"(cr4):"memory");
 __asm__ volatile("mov %0,%%cr3"::"r"((uintptr_t)tables):"memory");uint64_t active;__asm__ volatile("mov %%cr3,%0":"=r"(active));return (active&VM_ADDR)==(uintptr_t)tables;
}
extern unsigned char kernel_stack[],kernel_stack_end[];
static struct physmem mem;
static struct pci_inventory pci;
static struct keyboard kb;
static struct mouse mouse;
#ifdef VORAMNIA_8265_PERSIST_UPDATE_LAB
/* Run one manual native join/fetch while firmware paging is still available.
 * Interrupts stay off so firmware handlers cannot touch the card or page tables
 * during the run. The stage callback is memory-only; USB persistence happens
 * after this returns and firmware paging/interrupts are restored. */
int native_preboot_update_run(const struct boot_info*b,const struct wifi_credentials*creds,
                              const struct wifi_update_request*req,struct native_init_report*out){
 if(!b||!creds||!req||!out)return 0;
 *out=(struct native_init_report){0};
 uint64_t old_cr3=0,old_cr4=0,old_flags=0;
 __asm__ volatile("mov %%cr3,%0":"=r"(old_cr3));
 __asm__ volatile("mov %%cr4,%0":"=r"(old_cr4));
 __asm__ volatile("pushfq; pop %0; cli":"=r"(old_flags)::"memory","cc");
 const uint32_t original=inl(0xcf8);
 const int valid_memory=phys_init(&mem,b->memory_map,b->map_size,b->descriptor_size,b->framebuffer,b->framebuffer_size);
 if(valid_memory){
  uint64_t apic=local_apic_address();
  const int own_paging=paging(b,apic);
  outl(0xcf8,0x80000000u);
  const int pci_cfg_ok=inl(0xcf8)==0x80000000u;
  if(pci_cfg_ok)pci_scan(&pci,pci_port,0);
  outl(0xcf8,original);
  native_init_join_update_run(b,&pci,&vm,&mem,pci_cfg_ok,own_paging,creds,req,out);
 }else{
  native_init_join_update_run(b,0,&vm,&mem,0,0,creds,req,out);
 }
 outl(0xcf8,original);
 __asm__ volatile("mov %0,%%cr3"::"r"(old_cr3):"memory");
 __asm__ volatile("mov %0,%%cr4"::"r"(old_cr4):"memory");
 uint64_t restored_flags=old_flags;
 /* Interrupts stay off after a quarantine so firmware handlers cannot reuse
    device or page state that could not be stopped safely. The caller halts. */
 if(native_init_quarantined(out))restored_flags&=~(1ULL<<9);
 __asm__ volatile("push %0; popfq"::"r"(restored_flags):"memory","cc");
 return 1;
}
#endif
/* Explicit struct copy avoids a freestanding compiler-generated memcpy. */
static void copy_desktop(struct desktop*to,const struct desktop*from){unsigned char*a=(unsigned char*)to;const unsigned char*b=(const unsigned char*)from;for(size_t i=0;i<sizeof(*to);i++)a[i]=b[i];}
void kernel_main(const struct boot_info*b){serial_init();idt_install();log("VORAMNIA: EXIT_BOOT_SERVICES OK\r\nVORAMNIA: IDT READY\r\n");uintptr_t sp;uint16_t cs,ss;__asm__ volatile("mov %%rsp,%0; mov %%cs,%1; mov %%ss,%2":"=r"(sp),"=r"(cs),"=r"(ss));if(sp<(uintptr_t)kernel_stack||sp>=(uintptr_t)kernel_stack_end||cs!=8||ss!=16)halt();log("VORAMNIA: STACK AND SEGMENTS VERIFIED\r\n");
 int valid_memory=phys_init(&mem,b->memory_map,b->map_size,b->descriptor_size,b->framebuffer,b->framebuffer_size);
 uint64_t apic=local_apic_address();int own_paging=valid_memory&&paging(b,apic);log(own_paging?"VORAMNIA: PAGING OWNED\r\n":"VORAMNIA: PAGING FALLBACK\r\n");if(own_paging)value("VORAMNIA: PAGE TABLES ",vm.used);
 if(valid_memory){value("VORAMNIA: FREE PAGES ",mem.free_pages);uint64_t a=phys_alloc(&mem,1,1);value("VORAMNIA: RESERVED TEST PAGE ",a);if(own_paging&&a&&vm_lookup(&vm,a,0,0)){volatile uint64_t*p=(volatile uint64_t*)(uintptr_t)a;*p=0x564f52414d4e4941ULL;if(*p!=0x564f52414d4e4941ULL)halt();*p=0;log("VORAMNIA: PAGE WRITE VERIFIED\r\n");if(!phys_free(&mem,a,1)||phys_free(&mem,a,1)||mem.free_pages!=mem.total_pages)halt();log("VORAMNIA: PAGE RELEASE VERIFIED\r\n");}}else log("VORAMNIA: MEMORY MAP REJECTED\r\n");
 value("VORAMNIA: ACPI RSDP VALID ",b->acpi.rsdp_valid);value("VORAMNIA: ACPI FADT VALID ",b->acpi.fadt_valid);
 uint32_t original=inl(0xcf8);outl(0xcf8,0x80000000u);const int pci_cfg_ok=inl(0xcf8)==0x80000000u;
 if(pci_cfg_ok){pci_scan(&pci,pci_port,0);value("VORAMNIA: PCI DEVICES ",pci.total);for(unsigned i=0;i<pci.count;i++){struct pci_device*p=&pci.devices[i];log("PCI ");hex(((uint64_t)p->bus<<16)|((uint64_t)p->slot<<8)|p->func);log(" ID ");hex(((uint64_t)p->vendor<<16)|p->device);log(" CLASS ");hex(((uint64_t)p->baseclass<<16)|((uint64_t)p->subclass<<8)|p->prog_if);log("\r\n");}}else log("VORAMNIA: PCI LEGACY CONFIG UNAVAILABLE\r\n");outl(0xcf8,original);
#ifdef VORAMNIA_8265_INIT_TRIAL
 log("VORAMNIA: NATIVE INTEL FIRMWARE INIT AFTER EXIT BOOT SERVICES\r\n");
#ifdef VORAMNIA_8265_JOIN_LAB
 /* Credentials exist only in this stack frame until the card stops, then
    the frame is wiped before the single report line is logged. */
 struct wifi_credentials creds;
 const enum wifi_join_input_result entry=native_join_capture(b,&creds);
 struct native_init_report init;
 char report[INIT_REPORT_LEN];
 if(entry==WIFI_INPUT_READY){
  log("VORAMNIA: LOCAL CREDENTIALS ENTERED - PRIVATE RAM ONLY\r\n");
  draw_native_init(b,0);
#if defined(VORAMNIA_8265_NET_UPDATE_LAB) && !defined(VORAMNIA_8265_PERSIST_UPDATE_LAB)
  int fetch=0;
  native_update_action_capture(b,&fetch);
  struct wifi_update_request update_request;
  const struct wifi_update_request *request=0;
  if(fetch){
   update_request.url=b->update_url;
   update_request.local_ip=0;
   update_request.payload=native_update_payload();
   update_request.payload_cap=native_update_payload_cap();
   update_request.stage=native_update_stage_cb;
   update_request.stage_ctx=(void*)b->update_snapshot;
   request=&update_request;
   log("VORAMNIA: MANUAL NETWORK UPDATE REQUESTED\r\n");
  }
  if(request&&(b->update_url_status!=WU_IDLE||!update_request.url[0])){
   init=(struct native_init_report){0};
   init.update_status=b->update_url_status!=WU_IDLE?b->update_url_status:WU_BAD_URL;
   init.update_stage=WU_STAGE_URL;
  }else{
   native_init_join_update_run(b,&pci,&vm,&mem,pci_cfg_ok,own_paging,&creds,request,&init);
  }
#else
  native_init_join_run(b,&pci,&vm,&mem,pci_cfg_ok,own_paging,&creds,&init);
#endif
  wifi_credentials_destroy(&creds);
  native_init_text(&init,report);
  draw_native_init(b,&init);
  log(report);log("\r\nVORAMNIA: NO CREDENTIALS SHOWN, LOGGED OR SAVED\r\n"
#ifdef VORAMNIA_8265_PERSIST_UPDATE_LAB
   "VORAMNIA: JOIN ONLY AFTER BOOT / NO USB WRITE / NO AUTO-UPLOAD\r\n");
#elif defined(VORAMNIA_8265_NET_UPDATE_LAB)
   "VORAMNIA: RAM STAGE / NO USB WRITE / NO AUTO-UPLOAD\r\n");
#elif defined(VORAMNIA_8265_ACTIVE_JOIN_LAB)
   "VORAMNIA: NO DISK WRITES / NO AUTO-UPLOAD\r\n");
#else
   "VORAMNIA: NO NETWORK OR DISK WRITES\r\n");
#endif
 }else{
  wifi_credentials_destroy(&creds);
  native_init_join_credentials_failed(&init,entry==WIFI_INPUT_UNAVAILABLE);
  native_init_text(&init,report);
  draw_native_init(b,&init);
  log(report);log("\r\nVORAMNIA: LOCAL ENTRY NOT COMPLETED - NO CARD ACCESS\r\n");
 }
 halt();
#else
 draw_native_init(b,0);
 struct native_init_report init;
 native_init_run(b,&pci,&vm,&mem,pci_cfg_ok,own_paging,&init);
 char report[INIT_REPORT_LEN];native_init_text(&init,report);
 draw_native_init(b,&init);
 log(report);log("\r\nVORAMNIA: NO NETWORK OR DISK WRITES\r\n");
 halt();
#endif
#elif defined(VORAMNIA_8265_DMA_PREFLIGHT)
 log("VORAMNIA: NATIVE DMA PREFLIGHT AFTER EXIT BOOT SERVICES\r\n");
 struct dmar_preflight_report dma;
 dmar_native_preflight(b,&vm,&pci,pci_port,pci_cfg_ok,own_paging,&dma);
 outl(0xcf8,original);
 draw_dmar_preflight(b,&dma);
 char stamp[DMAR_REPORT_LEN];dmar_preflight_text(&dma,stamp);
 log(stamp);log("\r\nVORAMNIA: NO DMA OR DEVICE WRITES\r\n");
 halt();
#elif defined(VORAMNIA_NATIVE_8265_TRIAL)
 /* Dedicated opt-in child of the signed USB chooser. Never enter a desktop
    in this session, even on success; reboot returns to the exact stable EFI. */
 log("VORAMNIA: NATIVE 8265 ONE-BOOT TEST\r\n");
 draw_native_wifi(b,0);
 struct native_wifi_status wifi;
 native_wifi_run(b,&pci,&vm,pci_cfg_ok,own_paging,&wifi);
 draw_native_wifi(b,&wifi);
 char report[31];native_wifi_text(&wifi,report);
 log(report);log("\r\n");
 halt();
#elif defined(VORAMNIA_NATIVE_8265_LAB)
 /* Called only on the optional post-ExitBootServices path. This milestone
    qualifies and maps a control page, but performs no accesses inside it. */
 log("VORAMNIA: NATIVE 8265 POST EXIT BOOT SERVICES\r\n");
 enum iwl_native_result wlan=iwl_native_validate(&b->wlan,&pci,pci_port,0);
 outl(0xcf8,original);
 if(wlan==IWL_NATIVE_WINDOW_READY&&(!own_paging||
    !iwl_native_map_clock_page(&b->wlan,&vm,b->memory_map,b->map_size,b->descriptor_size)))
  wlan=IWL_NATIVE_BAD_MAPPING;
 value("VORAMNIA: NATIVE 8265 PREFLIGHT ",wlan);
 log("VORAMNIA: NATIVE 8265 NO DEVICE WRITES\r\n");
#endif
#ifdef VORAMNIA_USB_TRIAL
 if(b->acpi.has_8042){
  int enabled=ps2_keyboard_enable();
  log(enabled?"VORAMNIA: PS2 KEYBOARD SCANNING ACK\r\n":"VORAMNIA: PS2 KEYBOARD SCANNING UNCONFIRMED\r\n");
 }
#endif
 int mouse_ok=b->acpi.has_8042&&ps2_mouse_init();log(mouse_ok?"VORAMNIA: PS2 MOUSE READY\r\n":"VORAMNIA: PS2 MOUSE UNAVAILABLE\r\n");desktop_init(&d,b->width,b->height);
 struct state_io storage;int disk=own_paging&&virtio_state_init(&pci,pci_port,0,&storage);if(disk){struct state_layout layout;int r=state_load(&storage,&layout);if(r>=0)log("VORAMNIA: STATE DISK READY\r\n");if(r==1){state_apply(&d,&layout);value("VORAMNIA: RESTORED GENERATION ",layout.generation);value("VORAMNIA: RESTORED X ",d.preferred[0].x);value("VORAMNIA: RESTORED Y ",d.preferred[0].y);}if(r<0)disk=0;}
 if(disk){uint64_t generation=0;int r=state_note_load(&storage,&d.note,&generation);if(r>=0){d.notes_storage=1;d.notes_status=r?NOTE_SAVED:NOTE_EMPTY;if(r==1){value("VORAMNIA: NOTE RESTORED GENERATION ",generation);value("VORAMNIA: NOTE RESTORED LENGTH ",d.note.length);}}}
#ifndef VORAMNIA_VM_STORAGE
 log("VORAMNIA: HARDWARE PREVIEW STORAGE DISABLED\r\n");
#ifdef VORAMNIA_USB_TRIAL
#ifdef VORAMNIA_SIGNED_USB_UPDATE
 log("VORAMNIA: THINKPAD USB UPDATE 1\r\n");
#elif defined(VORAMNIA_FIRMWARE_DESKTOP)
 log("VORAMNIA: THINKPAD USB TRIAL 6\r\n");
#else
 log("VORAMNIA: THINKPAD USB TRIAL 5\r\n");
#endif
#ifdef VORAMNIA_LAB_CANDIDATE
 log("VORAMNIA: SIGNED HANDOFF CANDIDATE ACTIVE\r\n");
#endif
#endif
#endif
 d.hardware.valid=1;d.hardware.ram_mib=valid_memory?(unsigned)(mem.free_pages/256>UINT32_MAX?UINT32_MAX:mem.free_pages/256):0;
 d.hardware.paging=own_paging;d.hardware.acpi=b->acpi.rsdp_valid;d.hardware.ps2_advertised=b->acpi.has_8042;d.hardware.mouse_ready=mouse_ok;d.hardware.layout_storage=disk;
 d.hardware.pci_total=pci.total;d.hardware.pci_count=pci.count;
 for(unsigned i=0;i<pci.count;i++){const struct pci_device*p=&pci.devices[i];
  if(p->baseclass==1&&p->subclass==8&&p->prog_if==2)d.hardware.nvme++;
  if(p->baseclass==1&&p->subclass==6)d.hardware.sata++;
  if(p->baseclass==0x0c&&p->subclass==3)d.hardware.usb++;
  if(p->baseclass==2)d.hardware.network++;
  if(p->baseclass==3)d.hardware.display++;
 }
 draw_desktop(b,&d);log("VORAMNIA: DESKTOP READY\r\n");
#ifdef VORAMNIA_USB_TRIAL
 /* This short hardware diagnostic deliberately does not start or sleep on
    the unverified local APIC timer. IRQ and VM timer behavior is unchanged. */
 const int clock=0;
 unsigned trial_status=TRIAL_LOOP|(b->acpi.has_8042?TRIAL_8042:0), iterations=0, last=0, pulse_reported=0;
 draw_trial_status(b,&d,trial_status);
 log(b->acpi.has_8042?"VORAMNIA: INPUT LOOP READY\r\n":"VORAMNIA: INPUT LOOP READY WITHOUT 8042\r\n");
 uint32_t ca,cb,cc,cd;
 __asm__ volatile("cpuid":"=a"(ca),"=b"(cb),"=c"(cc),"=d"(cd):"a"(1),"c"(0));
 const int has_tsc=(cd&(1u<<4))!=0;
 if(has_tsc){uint32_t lo,hi;__asm__ volatile("rdtsc":"=a"(lo),"=d"(hi));last=hi;}
#else
 int clock=own_paging&&timer_start(&b->acpi);if(clock){__asm__ volatile("sti":::"memory");log("VORAMNIA: TIMER ARMED\r\n");for(unsigned tries=0;tries<16;tries++){__asm__ volatile("cli":::"memory");uint64_t before=timer_ticks();__asm__ volatile("sti; hlt; cli":::"memory");uint64_t after=timer_ticks();__asm__ volatile("sti":::"memory");if(after>before){value("VORAMNIA: IDLE TICKS BEFORE ",before);value("VORAMNIA: IDLE TICKS AFTER ",after);log("VORAMNIA: HALT WAKE VERIFIED\r\n");break;}}}else log("VORAMNIA: TIMER FALLBACK\r\n");
 if(b->acpi.fadt_valid&&!b->acpi.has_8042){log("VORAMNIA: NO 8042; HALTING INPUT LOOP\r\n");if(!clock)halt();while(!timer_ticks())__asm__ volatile("hlt");log("VORAMNIA: TIMER IRQ VERIFIED\r\n");for(;;)__asm__ volatile("hlt");}
#endif
 unsigned reported=0;for(;;){if(clock&&!reported&&timer_ticks()){reported=1;log("VORAMNIA: TIMER IRQ VERIFIED\r\n");}
#ifdef VORAMNIA_USB_TRIAL
 if((++iterations&4095u)==0 && has_tsc){
  uint32_t lo,hi;__asm__ volatile("rdtsc":"=a"(lo),"=d"(hi));
  if(hi!=last){
   last=hi;
   trial_status^=TRIAL_PULSE;
   draw_trial_status(b,&d,trial_status);
   if(!pulse_reported){pulse_reported=1;log("VORAMNIA: INPUT LOOP HEARTBEAT\r\n");}
  }
 }
 if(!b->acpi.has_8042){__asm__ volatile("pause");continue;}
#endif
 unsigned st=inb(0x64);if(st==0xff||!(st&1)){if(clock)__asm__ volatile("hlt":::"memory");else __asm__ volatile("pause");continue;}unsigned sc=inb(0x60);if(st&0xc0){if(st&0x20)mouse.count=0;else kb.extended=kb.skip=0;continue;}if(st&0x20){int dx,dy;unsigned buttons;if(!mouse_ok||!mouse_byte(&mouse,sc,&dx,&dy,&buttons))continue;
#ifdef VORAMNIA_USB_TRIAL
 if((dx||dy)&&!(trial_status&TRIAL_MOUSE)){
  trial_status|=TRIAL_MOUSE;draw_trial_status(b,&d,trial_status);
  log("VORAMNIA: DESKTOP POINTER MOVED\r\n");
 }
#endif
 copy_desktop(&old,&d);desktop_mouse(&d,dx,dy,buttons);}else{enum action a=SAVE;unsigned char ch=0;if(d.notes_open){if(!keyboard_editor_byte(&kb,sc,&a,&ch))continue;}else if(!keyboard_byte(&kb,sc,&a))continue;
#ifdef VORAMNIA_USB_TRIAL
 if(!(trial_status&TRIAL_KEY)){
  trial_status|=TRIAL_KEY;draw_trial_status(b,&d,trial_status);
  log("VORAMNIA: DESKTOP KEY ACCEPTED\r\n");
 }
#endif
 copy_desktop(&old,&d);
 if(ch){if(!desktop_note_char(&d,ch))continue;}
 else if(a==SAVE&&d.notes_open){uint64_t g;if(d.notes_storage&&state_note_save(&storage,&d.note,&g)==1){d.notes_status=NOTE_SAVED;value("VORAMNIA: NOTE SAVED GENERATION ",g);value("VORAMNIA: NOTE SAVED LENGTH ",d.note.length);}else d.notes_status=d.notes_storage?NOTE_SAVE_FAILED:NOTE_VOLATILE;}
 else if(a==SAVE){uint64_t g;if(disk&&state_save(&storage,&d,&g)==1){value("VORAMNIA: SAVED GENERATION ",g);value("VORAMNIA: SAVED X ",d.preferred[0].x);value("VORAMNIA: SAVED Y ",d.preferred[0].y);}else log("VORAMNIA: SAVE FAILED\r\n");continue;}else desktop_action(&d,a);}
 if(d.update_check_pending){d.update_check_pending=0;
  if(disk){offline_inspect(&storage,(struct update_version){0,0,OWNER_PREVIEW_PATCH},&d.offline);
   if(d.offline.status!=OFFLINE_ABSENT)d.update_check_result=UPDATE_NOT_READY;
  }else d.offline.status=OFFLINE_ABSENT;
 }
 redraw_desktop(b,&old,&d);value("VORAMNIA: REDRAW PIXELS ",graphics_writes());value("VORAMNIA: ICON X ",d.icons[0].x);value("VORAMNIA: ICON Y ",d.icons[0].y);value("VORAMNIA: SETTINGS OPEN ",d.settings_open);value("VORAMNIA: SETTINGS PAGE ",d.settings_page);value("VORAMNIA: UPDATE DECISION ",d.update_check_result);value("VORAMNIA: OFFLINE STATUS ",d.offline.status);value("VORAMNIA: NOTES OPEN ",d.notes_open);value("VORAMNIA: NOTES LENGTH ",d.note.length);log("VORAMNIA: INPUT APPLIED\r\n");}}
