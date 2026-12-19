#ifndef VORAMNIA_PERSIST_UPDATE_H
#define VORAMNIA_PERSIST_UPDATE_H
#include <stddef.h>
#include <stdint.h>
#include "signed_update.h"

/* Persistent downloaded-update staging record.
 *
 * Header (48 bytes, little-endian):
 *   0..7   magic "VORASTG1"
 *   8..11  format version = 1
 *   12..15 payload length in bytes (1..SIGNED_UPDATE_PAYLOAD_LIMIT)
 *   16..47 SHA-256 of the payload
 *   48..   payload bytes
 * The file must be exactly header + payload length bytes. Extra trailing
 * bytes, a short read, a bad checksum, or a length over the limit are refused.
 *
 * write replaces the staging path from the start (never appends), reads it
 * back and compares it before returning PU_OK. apply verifies the staging
 * record before replacing the target path; a refused record never changes the
 * old target blob and never returns PU_APPLIED. */
#define PERSIST_UPDATE_HEADER_SIZE 48u
#define PERSIST_UPDATE_MAGIC "VORASTG1"
#define PERSIST_UPDATE_VERSION 1u
#define PERSIST_UPDATE_WORKSPACE_SIZE (SIGNED_UPDATE_PAYLOAD_LIMIT + PERSIST_UPDATE_HEADER_SIZE)
#define PERSIST_UPDATE_STAGING_PATH "VORAMNIA/STAGING/BOOTX64.EFI.PST"

enum persist_update_status {
 PU_OK=0,
 PU_IO_ERROR,
 PU_TOO_LARGE,
 PU_SHORT_WRITE,
 PU_READBACK_MISMATCH,
 PU_BAD_CHECKSUM,
 PU_TRUNCATED,
 PU_BAD_HEADER,
 PU_NOT_STAGED,
 PU_APPLIED
};

enum persist_update_status persist_update_write(const struct signed_update_io*,const char *staging_path,
 const unsigned char *payload,size_t len,unsigned char *workspace,size_t cap);
enum persist_update_status persist_update_verify(const struct signed_update_io*,const char *staging_path,
 unsigned char *workspace,size_t cap,size_t *payload_len);
enum persist_update_status persist_update_apply(const struct signed_update_io*,const char *staging_path,
 const char *target_path,unsigned char *workspace,size_t cap,size_t *applied_len);
const char *persist_update_status_text(enum persist_update_status);
#endif
