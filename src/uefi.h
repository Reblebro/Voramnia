#ifndef VORAMNIA_UEFI_H
#define VORAMNIA_UEFI_H
#include <stdint.h>
#include <stddef.h>
#include "acpi.h"
#ifdef VORAMNIA_NATIVE_8265_LAB
#include "iwl8265_native.h"
#endif
typedef uint64_t status; typedef void* handle;
#define EFI_ERROR(x) ((x)>>63)
#define EFI_INVALID_PARAMETER 0x8000000000000002ULL
struct guid { uint32_t a; uint16_t b,c; uint8_t d[8]; };
struct header { uint64_t signature; uint32_t revision,size,crc,reserved; };
struct boot_services { struct header hdr; void *fn[44]; };
struct text_out { void* reset; status (*output)(struct text_out*,const uint16_t*); };
struct system_table { struct header hdr; uint16_t *vendor; uint32_t revision; handle cin; void* conin; handle cout; struct text_out* conout; handle err; void* stderr; void* runtime; struct boot_services* boot; size_t entries; void* config; };
struct mode_info {uint32_t version,width,height,format;uint32_t red,green,blue,reserved;uint32_t stride;};
struct gop_mode {uint32_t max_mode,mode;struct mode_info*info;size_t info_size;uint64_t base;size_t size;};
struct gop {void* query;void* set;void* blt;struct gop_mode*mode;};
typedef status (*locate_fn)(struct guid*,void*,void**);
typedef status (*map_fn)(size_t*,void*,size_t*,size_t*,uint32_t*);
typedef status (*exit_fn)(handle,size_t);
typedef status (*watchdog_fn)(size_t,uint64_t,size_t,uint16_t*);
struct boot_info {uint64_t framebuffer,framebuffer_size;uint32_t width,height,stride,format,red,green,blue;const void* memory_map;size_t map_size,descriptor_size;uint32_t descriptor_version;struct acpi_info acpi;unsigned firmware_keyboard,firmware_pointer;
#ifdef VORAMNIA_NATIVE_8265_LAB
 struct iwl_native_seed wlan;
#endif
#ifdef VORAMNIA_8265_INIT_TRIAL
 const unsigned char* wlan_firmware;
#endif
#ifdef VORAMNIA_8265_NET_UPDATE_LAB
 const struct update_snapshot* update_snapshot;
 char update_url[256];
 uint8_t update_url_status;
#endif
};
_Static_assert(offsetof(struct system_table,boot)==96,"UEFI system table ABI");
_Static_assert(offsetof(struct boot_services,fn)==24,"UEFI boot services ABI");
_Static_assert(offsetof(struct gop_mode,base)==24,"UEFI GOP ABI");
_Static_assert(sizeof(struct mode_info)==36,"UEFI GOP info ABI");
void kernel_main(const struct boot_info*) __attribute__((noreturn));
void kernel_enter(const struct boot_info*) __attribute__((noreturn));
#endif
