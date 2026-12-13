#include "graphics.h"
#include "memory.h"
#include "pci.h"
#include "input.h"
#include "io.h"
#include "interrupts.h"
#include "vm.h"
#include "timer.h"
#include "virtio_state.h"
#ifdef VORA_NVME_FILES
#include "nvme_files.h"
#endif
static void serial_init(void){outb(0x3f9,0);outb(0x3fb,0x80);outb(0x3f8,1);outb(0x3fb,3);outb(0x3fa,0xc7);outb(0x3fc,0x0b);}
static void log(const char*s){for(;*s;s++){unsigned n=10000;while(n--&&!(inb(0x3fd)&0x20)){}if(inb(0x3fd)&0x20)outb(0x3f8,*s);}}
static void hex(uint64_t x){char s[19]="0x0000000000000000";for(int i=17;i>=2;i--){s[i]="0123456789abcdef"[x&15];x>>=4;}log(s);}
static void value(const char*s,uint64_t x){log(s);hex(x);log("\r\n");}
void fatal_exception(uint64_t vector,uint64_t error,uint64_t rip){log("VORAMNIA: FATAL EXCEPTION\r\n");value("VECTOR ",vector);value("ERROR ",error);value("RIP ",rip);if(vector==14){uint64_t cr2;__asm__ volatile("mov %%cr2,%0":"=r"(cr2));value("CR2 ",cr2);}for(;;)__asm__ volatile("cli; hlt");}
static uint32_t pci_port(void*ctx,uint8_t b,uint8_t s,uint8_t f,uint8_t reg){(void)ctx;outl(0xcf8,0x80000000u|((uint32_t)b<<16)|((uint32_t)s<<11)|((uint32_t)f<<8)|(reg&0xfc));return inl(0xcfc);}
static struct desktop d,old;
#if defined(VORA_AMALGAM_FILES)
static va_fs amalgam;
static vf_io native_file_io;
static int am_read(void*c,uint64_t n,void*p){vf_io*i=c;return n<32768u&&i->read(i->ctx,(unsigned)n,p);}
static int am_write(void*c,uint64_t n,const void*p){vf_io*i=c;return n>0&&n<32768u&&i->write(i->ctx,(unsigned)n,p);}
static int am_flush(void*c){vf_io*i=c;return i->flush(i->ctx);}
#elif defined(VORA_VM_FILES)||defined(VORA_NVME_FILES)
static vf_store file_volume,file_scratch;
#endif
#ifdef VORA_VM_FILES
static int file_read(void*c,unsigned n,void*p){struct state_io*io=c;return n<VF_VOLUME_BLOCKS&&io->read(io->ctx,STATE_DISK_SECTORS+n,p);}
static int file_write(void*c,unsigned n,const void*p){struct state_io*io=c;return n>0&&n<VF_VOLUME_BLOCKS&&io->write(io->ctx,STATE_DISK_SECTORS+n,p);}
static int file_flush(void*c){struct state_io*io=c;return io->flush(io->ctx);}
#endif
#ifdef MOROS_VM_PREFS
#include "moros_library_store.h"
#define MOROS_PREF_LBA 1032u
#define MOROS_LIBRARY_LBA 1034u
_Static_assert(MOROS_LIBRARY_LBA+2*MLS_BANK_BLOCKS<=STATE_DISK_SECTORS,"Moros library exceeds state disk");
static moros_catalog moros_scratch;
static moros_game scratch_records[256];
static moros_fields scratch_fields[256];
static unsigned char library_workspace[MLS_PAYLOAD];
static int library_read(void*c,unsigned slot,void*p){struct state_io*io=c;return slot<2*MLS_BANK_BLOCKS&&io->read(io->ctx,MOROS_LIBRARY_LBA+slot,p);}
static int library_write(void*c,unsigned slot,const void*p){struct state_io*io=c;return slot<2*MLS_BANK_BLOCKS&&io->write(io->ctx,MOROS_LIBRARY_LBA+slot,p);}
_Static_assert(MOROS_PREF_LBA>=OFFLINE_PAYLOAD_SECTOR+OFFLINE_PAYLOAD_LIMIT/STATE_SECTOR,"Moros overlaps update payload");
_Static_assert(MOROS_PREF_LBA+1<STATE_DISK_SECTORS,"Moros exceeds VM disk");
static int pref_read(void*c,unsigned slot,void*p){struct state_io*io=c;return slot<2&&io->read(io->ctx,MOROS_PREF_LBA+slot,p);}
static int pref_write(void*c,unsigned slot,const void*p){struct state_io*io=c;return slot<2&&io->write(io->ctx,MOROS_PREF_LBA+slot,p);}
static int pref_flush(void*c){struct state_io*io=c;return io->flush(io->ctx);}
#endif

static moros_catalog moros_library;
static moros_game moros_records[256];
static moros_fields moros_record_fields[256];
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
/* Explicit struct copy avoids a freestanding compiler-generated memcpy. */
static void copy_desktop(struct desktop*to,const struct desktop*from){unsigned char*a=(unsigned char*)to;const unsigned char*b=(const unsigned char*)from;for(size_t i=0;i<sizeof(*to);i++)a[i]=b[i];}
void kernel_main(const struct boot_info*b){serial_init();idt_install();log("VORAMNIA: EXIT_BOOT_SERVICES OK\r\nVORAMNIA: IDT READY\r\n");uintptr_t sp;uint16_t cs,ss;__asm__ volatile("mov %%rsp,%0; mov %%cs,%1; mov %%ss,%2":"=r"(sp),"=r"(cs),"=r"(ss));if(sp<(uintptr_t)kernel_stack||sp>=(uintptr_t)kernel_stack_end||cs!=8||ss!=16)halt();log("VORAMNIA: STACK AND SEGMENTS VERIFIED\r\n");
 int valid_memory=phys_init(&mem,b->memory_map,b->map_size,b->descriptor_size,b->framebuffer,b->framebuffer_size);
 uint64_t apic=local_apic_address();int own_paging=valid_memory&&paging(b,apic);log(own_paging?"VORAMNIA: PAGING OWNED\r\n":"VORAMNIA: PAGING FALLBACK\r\n");if(own_paging)value("VORAMNIA: PAGE TABLES ",vm.used);
 if(valid_memory){value("VORAMNIA: FREE PAGES ",mem.free_pages);uint64_t a=phys_alloc(&mem,1,1);value("VORAMNIA: RESERVED TEST PAGE ",a);if(own_paging&&a&&vm_lookup(&vm,a,0,0)){volatile uint64_t*p=(volatile uint64_t*)(uintptr_t)a;*p=0x564f52414d4e4941ULL;if(*p!=0x564f52414d4e4941ULL)halt();*p=0;log("VORAMNIA: PAGE WRITE VERIFIED\r\n");if(!phys_free(&mem,a,1)||phys_free(&mem,a,1)||mem.free_pages!=mem.total_pages)halt();log("VORAMNIA: PAGE RELEASE VERIFIED\r\n");}}else log("VORAMNIA: MEMORY MAP REJECTED\r\n");
 value("VORAMNIA: ACPI RSDP VALID ",b->acpi.rsdp_valid);value("VORAMNIA: ACPI FADT VALID ",b->acpi.fadt_valid);
 uint32_t original=inl(0xcf8);outl(0xcf8,0x80000000u);if(inl(0xcf8)==0x80000000u){pci_scan(&pci,pci_port,0);value("VORAMNIA: PCI DEVICES ",pci.total);for(unsigned i=0;i<pci.count;i++){struct pci_device*p=&pci.devices[i];log("PCI ");hex(((uint64_t)p->bus<<16)|((uint64_t)p->slot<<8)|p->func);log(" ID ");hex(((uint64_t)p->vendor<<16)|p->device);log(" CLASS ");hex(((uint64_t)p->baseclass<<16)|((uint64_t)p->subclass<<8)|p->prog_if);log("\r\n");}}else log("VORAMNIA: PCI LEGACY CONFIG UNAVAILABLE\r\n");outl(0xcf8,original);
 int mouse_ok=b->acpi.has_8042&&ps2_mouse_init();log(mouse_ok?"VORAMNIA: PS2 MOUSE READY\r\n":"VORAMNIA: PS2 MOUSE UNAVAILABLE\r\n");desktop_init(&d,b->width,b->height);
 moros_catalog_init(&moros_library,moros_records,moros_record_fields,256);moros_ui_bind_catalog(&d.moros,&moros_library);
 struct state_io storage;int disk=own_paging&&virtio_state_init(&pci,pci_port,0,&storage);if(disk){struct state_layout layout;int r=state_load(&storage,&layout);if(r>=0)log("VORAMNIA: STATE DISK READY\r\n");if(r==1){state_apply(&d,&layout);value("VORAMNIA: RESTORED GENERATION ",layout.generation);value("VORAMNIA: RESTORED X ",d.preferred[0].x);value("VORAMNIA: RESTORED Y ",d.preferred[0].y);}if(r<0)disk=0;}
 if(disk){uint64_t generation=0;int r=state_note_load(&storage,&d.note,&generation);if(r>=0){d.notes_storage=1;d.notes_status=r?NOTE_SAVED:NOTE_EMPTY;if(r==1){value("VORAMNIA: NOTE RESTORED GENERATION ",generation);value("VORAMNIA: NOTE RESTORED LENGTH ",d.note.length);}}}
#ifndef VORAMNIA_VM_STORAGE
 log("VORAMNIA: HARDWARE PREVIEW STORAGE DISABLED\r\n");
#endif
#ifdef MOROS_VM_PREFS
 moros_pref_io pref_io={&storage,pref_read,pref_write,pref_flush};
 if(disk)moros_ui_load_preferences(&d.moros,&pref_io);
 moros_library_io library_io={&storage,library_read,library_write,pref_flush};
 if(disk){
  uint64_t g=0;moros_catalog_init(&moros_scratch,scratch_records,scratch_fields,256);
  int r=moros_library_load(&library_io,&moros_library,&moros_scratch,library_workspace,sizeof library_workspace,&g);
  moros_ui_refresh_catalog(&d.moros);moros_ui_library_state(&d.moros,r>=0,r<0?MPS_ERROR:r?MPS_SAVED:MPS_READY,g);
 }
#endif
#ifdef VORA_VM_FILES
 vf_io file_io={&storage,file_read,file_write,file_flush};
 if(disk&&vf_mount(&file_volume,&file_scratch,&file_io)==1){fm_bind(&d.files,&file_volume);log("VORAMNIA: FILE VOLUME READY\r\n");}
#elif defined(VORA_AMALGAM_FILES)
 va_io am_io={&native_file_io,32768u,am_read,am_write,am_flush};
 if(own_paging&&nvme_files_init(&pci,pci_port,0,&vm,&native_file_io)&&va_mount(&amalgam,&am_io)){fm_bind_amalgam(&d.files,&amalgam);log("VORAMNIA: NATIVE AMALGAM FILE VOLUME READY\r\n");}
#elif defined(VORA_NVME_FILES)
 vf_io file_io;
 if(own_paging&&nvme_files_init(&pci,pci_port,0,&vm,&file_io)&&vf_mount(&file_volume,&file_scratch,&file_io)==1){fm_bind(&d.files,&file_volume);log("VORAMNIA: NATIVE NVME FILE VOLUME READY\r\nVORAMNIA: FILE VOLUME READY\r\n");}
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
 int clock=own_paging&&timer_start(&b->acpi);if(clock){__asm__ volatile("sti":::"memory");log("VORAMNIA: TIMER ARMED\r\n");for(unsigned tries=0;tries<16;tries++){__asm__ volatile("cli":::"memory");uint64_t before=timer_ticks();__asm__ volatile("sti; hlt; cli":::"memory");uint64_t after=timer_ticks();__asm__ volatile("sti":::"memory");if(after>before){value("VORAMNIA: IDLE TICKS BEFORE ",before);value("VORAMNIA: IDLE TICKS AFTER ",after);log("VORAMNIA: HALT WAKE VERIFIED\r\n");break;}}}else log("VORAMNIA: TIMER FALLBACK\r\n");
 if(b->acpi.fadt_valid&&!b->acpi.has_8042){log("VORAMNIA: NO 8042; HALTING INPUT LOOP\r\n");if(!clock)halt();while(!timer_ticks())__asm__ volatile("hlt");log("VORAMNIA: TIMER IRQ VERIFIED\r\n");for(;;)__asm__ volatile("hlt");}
 unsigned reported=0;for(;;){if(clock&&!reported&&timer_ticks()){reported=1;log("VORAMNIA: TIMER IRQ VERIFIED\r\n");}unsigned st=inb(0x64);if(st==0xff||!(st&1)){if(clock)__asm__ volatile("hlt":::"memory");else __asm__ volatile("pause");continue;}unsigned sc=inb(0x60);if(st&0xc0){if(st&0x20)mouse.count=0;else kb.extended=kb.skip=0;continue;}if(st&0x20){int dx,dy;unsigned buttons;if(!mouse_ok||!mouse_byte(&mouse,sc,&dx,&dy,&buttons))continue;copy_desktop(&old,&d);desktop_mouse(&d,dx,dy,buttons);}else{enum action a=SAVE;unsigned char ch=0;if(d.notes_open||d.moros_open||d.files.open){if(!keyboard_editor_byte(&kb,sc,&a,&ch))continue;}else if(!keyboard_byte(&kb,sc,&a))continue;copy_desktop(&old,&d);
 if(d.files.open){if(ch)fm_char(&d.files,ch);else desktop_action(&d,a);}
 else if(d.moros_open){if(ch)moros_ui_char(&d.moros,ch,d.w,d.h,0,0);
#ifdef MOROS_VM_PREFS
 else if(a==SAVE&&d.moros.view==MV_SETTINGS&&disk)moros_ui_save_preferences(&d.moros,&pref_io);
 else if(a==SAVE&&disk&&!d.moros.modal&&d.moros.library_storage&&(d.moros.view==MV_HOME||d.moros.view==MV_LIBRARY||d.moros.view==MV_EMULATION)){uint64_t g=d.moros.library_generation;int r=moros_library_save(&library_io,&moros_library,&moros_scratch,library_workspace,sizeof library_workspace,&g);moros_ui_library_state(&d.moros,1,r==1?MPS_SAVED:MPS_ERROR,g);}
#endif
 else desktop_action(&d,a);}
 else if(d.appearance_open){desktop_action(&d,a);}
 else if(ch){if(!desktop_note_char(&d,ch))continue;}
 else if(a==SAVE&&d.notes_open){uint64_t g;if(d.notes_storage&&state_note_save(&storage,&d.note,&g)==1){d.notes_status=NOTE_SAVED;value("VORAMNIA: NOTE SAVED GENERATION ",g);value("VORAMNIA: NOTE SAVED LENGTH ",d.note.length);}else d.notes_status=d.notes_storage?NOTE_SAVE_FAILED:NOTE_VOLATILE;}
 else if(a==SAVE){uint64_t g;if(disk&&state_save(&storage,&d,&g)==1){value("VORAMNIA: SAVED GENERATION ",g);value("VORAMNIA: SAVED X ",d.preferred[0].x);value("VORAMNIA: SAVED Y ",d.preferred[0].y);}else log("VORAMNIA: SAVE FAILED\r\n");continue;}else desktop_action(&d,a);}
 if(d.files.save_pending){d.files.save_pending=0;
#if defined(VORA_AMALGAM_FILES)
  d.files.status=fm_commit_amalgam(&d.files)?1u:3u;
#elif defined(VORA_VM_FILES)||defined(VORA_NVME_FILES)
  d.files.status=d.files.store&&vf_save(&file_volume,&file_scratch,&file_io)?1u:3u;
#else
  d.files.status=3;
#endif
  d.files.revision++;
 }
 if(d.update_check_pending){d.update_check_pending=0;
  if(disk){offline_inspect(&storage,(struct update_version){0,0,OWNER_PREVIEW_PATCH},&d.offline);
   if(d.offline.status!=OFFLINE_ABSENT)d.update_check_result=UPDATE_NOT_READY;
  }else d.offline.status=OFFLINE_ABSENT;
 }
 if(d.update_request_pending){
  unsigned op=d.update_request_pending;d.update_request_pending=0;
  int ok=disk&&(op==1?offline_request(&storage,(struct update_version){0,0,OWNER_PREVIEW_PATCH},&d.offline):offline_cancel(&storage));
  d.update_request_result=ok?(op==1?1u:2u):3u;
 }
 redraw_desktop(b,&old,&d);value("VORAMNIA: REDRAW PIXELS ",graphics_writes());value("VORAMNIA: ICON X ",d.icons[0].x);value("VORAMNIA: ICON Y ",d.icons[0].y);value("VORAMNIA: SETTINGS OPEN ",d.settings_open);value("VORAMNIA: SETTINGS PAGE ",d.settings_page);value("VORAMNIA: UPDATE DECISION ",d.update_check_result);value("VORAMNIA: OFFLINE STATUS ",d.offline.status);value("VORAMNIA: UPDATE REQUEST ",d.update_request_result);value("VORAMNIA: NOTES OPEN ",d.notes_open);value("VORAMNIA: NOTES LENGTH ",d.note.length);value("VORAMNIA: MOROS OPEN ",d.moros_open);value("VORAMNIA: MOROS VIEW ",d.moros.view);value("VORAMNIA: MOROS QUERY LENGTH ",d.moros.query_length);value("VORAMNIA: MOROS DENSITY ",d.moros.density);value("VORAMNIA: MOROS PREF STATUS ",d.moros.pref_status);value("VORAMNIA: MOROS PREF GENERATION ",d.moros.pref_generation);value("VORAMNIA: MOROS LIBRARY GENERATION ",d.moros.library_generation);value("VORAMNIA: MOROS LIBRARY COUNT ",d.moros.count);value("VORAMNIA: MOROS LIBRARY STATUS ",d.moros.library_status);value("VORAMNIA: MOROS MODAL ",d.moros.modal);value("VORAMNIA: MOROS PALETTE ",d.moros.palette);value("VORAMNIA: MOROS FINISH ",d.moros.finish);value("VORAMNIA: MOROS PROFILE USED ",d.moros.profiles.slot[0].used);value("VORAMNIA: MOROS PROFILE PALETTE ",d.moros.profiles.slot[0].appearance.palette);value("VORAMNIA: MOROS ACCENT ",d.moros.accent);value("VORAMNIA: MOROS CONTROLS LOW ",(unsigned)d.moros.controls);value("VORAMNIA: MOROS CONTROLS HIGH ",(unsigned)(d.moros.controls>>32));value("VORAMNIA: MOROS PROFILE ACCENT ",d.moros.profiles.slot[0].appearance.accent);value("VORAMNIA: MOROS FIRST FAVORITE ",d.moros.count?d.moros.games[0].favorite:0);value("VORAMNIA: FILES OPEN ",d.files.open);value("VORAMNIA: FILES MODE ",d.files.mode);value("VORAMNIA: FILES STATUS ",d.files.status);value("VORAMNIA: FILES PARENT ",d.files.parent);value("VORAMNIA: FILES LENGTH ",d.files.length);value("VORAMNIA: FILES COUNT ",fm_children(&d.files,d.files.parent));value("VORAMNIA: FILES GENERATION ",fm_generation(&d.files));log("VORAMNIA: INPUT APPLIED\r\n");}}
