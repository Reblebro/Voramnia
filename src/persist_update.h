#ifndef VORAMNIA_PERSIST_UPDATE_H
#define VORAMNIA_PERSIST_UPDATE_H
#include <stddef.h>
#include <stdint.h>
#include "signed_update.h"

/* Persistent downloaded-update staging and crash-safe apply records.
 *
 * Header (48 bytes, little-endian):
 *   0..7   magic "VORASTG1"
 *   8..11  format version = 2 (new records) or 1 (legacy records)
 *   12..15 payload length in bytes (1..SIGNED_UPDATE_PAYLOAD_LIMIT)
 *   16..47 SHA-256 of the payload
 *   48..   payload bytes
 * The file must be exactly header + payload length bytes. Extra trailing
 * bytes, a short read, a bad checksum, or a length over the limit are refused.
 * Version 1 records were written before the completion marker existed and are
 * treated as finished at boot. Version 2 records require the marker below.
 *
 * Completion marker VORAMNIA/STAGING/APPLIED.MKR (44 bytes, little-endian):
 *   0..7   magic "VORAMRK1"
 *   8..11  marker format version = 1
 *   12..43 SHA-256 of the target payload
 * The marker is written only after the new target passes its read-back verify.
 * A partial, torn, or mismatched marker counts as no marker. A valid target
 * version 2 record with no matching marker restores PREV.BIN with
 * PU_RESTORED_PREV. A restored target gets its own verified marker so the next
 * boot does not restore again.
 *
 * write replaces the record path from the start (never appends), reads it
 * back and compares it before returning PU_OK. apply first saves the current
 * valid target payload to VORAMNIA/STAGING/PREV.BIN with its own header and
 * verifies that copy. It then writes the verified new target record to
 * target_path + ".TMP", renames it over the target only after the temp write
 * verifies, verifies the target again, and finally writes the completion
 * marker. A refused record never changes the old target blob and never
 * returns PU_APPLIED. boot verifies the target record; if it is missing, bad,
 * or an unfinished version 2 record with no matching marker, boot restores
 * PREV.BIN when that backup verifies (PU_RESTORED_PREV) or leaves the target
 * untouched with PU_NO_BACKUP. PREV.BIN is deleted only when the target
 * verifies clean with its completion marker, or when it is a version 1 legacy
 * record. */
#define PERSIST_UPDATE_HEADER_SIZE 48u
#define PERSIST_UPDATE_MAGIC "VORASTG1"
#define PERSIST_UPDATE_VERSION 2u
#define PERSIST_UPDATE_LEGACY_VERSION 1u
#define PERSIST_UPDATE_WORKSPACE_SIZE (SIGNED_UPDATE_PAYLOAD_LIMIT + PERSIST_UPDATE_HEADER_SIZE)
#define PERSIST_UPDATE_STAGING_PATH "VORAMNIA/STAGING/BOOTX64.EFI.PST"
#define PERSIST_UPDATE_PREV_PATH "VORAMNIA/STAGING/PREV.BIN"
#define PERSIST_UPDATE_MARKER_PATH "VORAMNIA/STAGING/APPLIED.MKR"
#define PERSIST_UPDATE_MARKER_MAGIC "VORAMRK1"
#define PERSIST_UPDATE_MARKER_VERSION 1u
#define PERSIST_UPDATE_MARKER_SIZE 44u
#define PERSIST_UPDATE_TEMP_SUFFIX ".TMP"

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
 PU_APPLIED,
 PU_RESTORED_PREV,
 PU_NO_BACKUP
};

enum persist_update_status persist_update_write(const struct signed_update_io*,const char *staging_path,
 const unsigned char *payload,size_t len,unsigned char *workspace,size_t cap);
enum persist_update_status persist_update_verify(const struct signed_update_io*,const char *staging_path,
 unsigned char *workspace,size_t cap,size_t *payload_len);
enum persist_update_status persist_update_apply(const struct signed_update_io*,const char *staging_path,
 const char *target_path,unsigned char *workspace,size_t cap,size_t *applied_len);
enum persist_update_status persist_update_boot(const struct signed_update_io*,const char *target_path,
 unsigned char *workspace,size_t cap,size_t *payload_len);
const char *persist_update_status_text(enum persist_update_status);
#endif
