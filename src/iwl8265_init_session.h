#ifndef VORAMNIA_IWL8265_INIT_SESSION_H
#define VORAMNIA_IWL8265_INIT_SESSION_H
#include "iwl8265_boot_core.h"
#include "iwl8265_cmd_bus.h"
#include "iwl8265_scan.h"

enum { IWL_INIT_REPLY_US=1000000, IWL_INIT_COMMAND_POLLS=6000 };
enum iwl_init_session_result {
 IWL_INIT_REJECTED, IWL_INIT_DMA_UNAVAILABLE, IWL_INIT_START_FAILED,
 IWL_INIT_UPLOAD_FAILED, IWL_INIT_NO_ALIVE, IWL_INIT_INVALID_ALIVE,
 IWL_INIT_COMMAND_FAILED, IWL_INIT_REPLY_TIMEOUT, IWL_INIT_INVALID_BOARD,
 IWL_INIT_BOARD_READY, IWL_INIT_QUARANTINED
};
struct iwl8265_init_windows {
 struct iwl_boot_window rx,stage,tx,byte_count;
};
struct iwl8265_init_memory {
 void *ctx;
 /* One lease covers every window, and any platform-private DMA storage.
  * prepare/expose() must never program the device. Partial reservations
  * must be releasable without accessing the adapter. */
 int (*prepare)(void*,struct iwl8265_init_windows*);
 int (*expose)(void*);
 int (*release)(void*,int);
};
struct iwl8265_init_ops {
 const struct iwl8265_boot_ops *boot;
 const struct iwl8265_cmd_bar *bar;
 uint32_t sram_start,sram_end;
 uint64_t epoch;
 /* Optional stricter platform aperture test, before scheduler setup. */
 int (*sram_allowed)(uint32_t);
};
/* Zero-initialize once per owner epoch; keep outside all DMA windows.
 * The state and the temporary raw NVM are private to the driver. */
struct iwl8265_init_session { unsigned consumed; uint8_t nvm[IWL_NVM_LIMIT]; };

/* Integrated host-verified INIT path. Not a hardware entry point. Exposes
 * only normalized board capabilities after both whole-device stop and
 * successful release. A containment result must never free the lease.
 * The boot wait backend must accept both ALIVE and NVM windows, use a
 * measured monotonic clock, and health-check until full device stop. */
enum iwl_init_session_result iwl8265_init_session_run(
 struct iwl8265_init_session*,const struct iwl8265_init_memory*,
 const struct iwl8265_init_ops*,const void*,size_t,struct iwl8265_scan_board*);
#endif
