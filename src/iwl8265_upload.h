#ifndef VORAMNIA_IWL8265_UPLOAD_H
#define VORAMNIA_IWL8265_UPLOAD_H
#include "iwl8265_fw.h"
enum { IWL8265_CHUNK_MAX=0x20000, IWL8265_FH_WRITES=6 };
struct iwl8265_chunk {
 uint32_t source,destination,length,ticket;
 unsigned cpu,section_done,extended;
};
/* Private upload sequence state. Keep the authenticated source unchanged and
 * alive until the sequence is done. Device boot, DMA isolation, timeout,
 * interrupt acknowledgment and queue setup belong to the transport. */
struct iwl8265_upload {
 struct iwl8265_image image;
 unsigned phase,cursor,offset,max_chunk,pending,failed;
 uint32_t serial;
 struct iwl8265_chunk current;
};
struct iwl8265_fh_write { uint32_t reg,value; };
int iwl8265_firmware_matches(const void*,size_t);
int iwl8265_upload_begin(struct iwl8265_upload*,const void*,size_t,unsigned phase,unsigned chunk_limit);
/* Returns 1 for a chunk, 0 for complete or -1 for a failed/pending sequence. */
int iwl8265_upload_next(struct iwl8265_upload*,struct iwl8265_chunk*);
/* A transport must not report success until this exact transfer completes.
 * Failure is sticky: a timed-out buffer must not be reused under a new ticket. */
int iwl8265_upload_complete(struct iwl8265_upload*,uint32_t ticket,int success);
/* Build, but do not execute, the six ordered FH service channel register
 * writes for an already mapped DMA address. CPU finish, SRAM-window mode
 * and device interrupt configuration are required outside this function. */
int iwl8265_upload_fh(const struct iwl8265_chunk*,uint64_t dma,struct iwl8265_fh_write*);
enum iwl8265_alive_state { IWL8265_ALIVE_INVALID=0, IWL8265_ALIVE_OK=1,
                           IWL8265_ALIVE_RADIO_BLOCKED=2, IWL8265_ALIVE_ERROR=3 };
/* Decode only a legacy ALIVE notification. A transport must hand us a
 * newly completed RX buffer, after the boot attempt began. */
enum iwl8265_alive_state iwl8265_rx_alive(const void*,size_t);
#endif
