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
 * A partial or torn marker counts as no marker. A valid target version 2
 * record with no valid marker restores PREV.BIN with PU_RESTORED_PREV. A
 * valid marker whose payload SHA-256 differs from the actual target payload
 * hash is a cross-record mismatch (PU_STATE_MISMATCH), not a restore. A valid
 * marker with a missing or invalid target, or a marker present with a legacy
 * version 1 target, is also PU_STATE_MISMATCH. A restored target gets its own
 * verified marker so the next boot does not restore again.
 *
 * Boot log VORAMNIA/STAGING/BOOT.LOG: fixed ring of 8 slots, 512 bytes each,
 * 4096 bytes maximum. Each slot is little-endian:
 *   0..7   magic "VORABLG1"
 *   8..11  slot format version = 1
 *   12..15 sequence number (starts at 1, increases each boot)
 *   16..19 reported persist_update_status code
 *   20..27 first 8 bytes of the payload SHA-256 (zeros if no valid target)
  *   28..31  FNV-1a 32-bit checksum of all 512 bytes with bytes 28..31 zero
 *   32..127 ASCII mismatch detail (zero-filled when not a mismatch slot)
 *   128..131 process boot number for this record (1 for the first boot;
 *           self-check records share the boot number of their boot)
 *   132..511 zero padding
 * The boot path prefers index (sequence-1) % 8 for its one slot per write.
 * Empty slots and valid version 1 slots may be replaced; after 8 valid
 * slots the oldest valid slot is replaced. A complete slot with a higher
 * format version, wrong magic, or another invalid shape is never trusted or
 * overwritten. If the preferred slot is untrusted the write goes to the
 * first empty slot, or else the oldest valid slot; if every slot is
 * untrusted nothing is written and BOOT.LOG stays byte-for-byte unchanged.
 * A partial trailing slot is discarded and healed on the next write. Read
 * skips untrusted slots, sorts valid version 1 records by sequence number,
 * and drops repeated sequence numbers (keeping the first slot occurrence).
 * Read and dump never change storage state.
 *
 * Rollback request VORAMNIA/STAGING/ROLLBACK.REQ (48 bytes, little-endian):
 *   0..7   magic "VORARBQ1"
 *   8..11  request header version = 2
 *   12..15 record format version named by the request = 2
 *   16..47 SHA-256 of the PREV.BIN payload the request expects
 * A request older than the record format it names returns PU_ROLLBACK_OLD_FORMAT.
 * Malformed, torn, or unsupported requests return PU_ROLLBACK_BAD_REQUEST.
 * Missing PREV.BIN returns PU_ROLLBACK_NO_BACKUP. A present backup that does
 * not verify or whose payload SHA-256 differs from the request returns
 * PU_ROLLBACK_BACKUP_MISMATCH. A request naming the current target payload
 * returns PU_ROLLBACK_CURRENT. A valid request restores PREV.BIN, deletes the
 * request and old marker, writes a verified marker for the restored target,
 * and returns PU_ROLLED_BACK. A refused request leaves the target, backup, and
 * marker untouched and is removed by the staging self-check; an unreadable
 * request returns PU_IO_ERROR and is left in place.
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
 * untouched with PU_NO_BACKUP. Before any apply, restore, or rollback decision,
 * boot runs one cross-record consistency check: APPLIED.MKR payload SHA against
 * the actual target payload hash, BOOTX64.EFI.PST payload SHA against the
 * actual staged payload hash, ROLLBACK.REQ payload SHA against the hash it
 * names, and the target record format version against marker presence. On any
 * disagreement boot returns PU_STATE_MISMATCH with no apply, restore, rollback,
 * or delete; the mismatch detail is stored in BOOT.LOG and BOOT.RPT and the
 * staging self-check is skipped. A stale ROLLBACK.REQ for an older SHA stays a
 * rollback refusal and is removed as before.
 *
 * After boot restore/rollback, one staging self-check runs over
 * VORAMNIA/STAGING before the boot status log slot: leftover .TMP files, a
 * refused request, an orphaned .PST when target and marker already match, and
 * an unneeded PREV.BIN when the target is current and complete are removed in
 * that order, each step only when the prior step succeeded. PREV.BIN is never
 * removed when the target is unverified or when this boot restored/rolled back
 * to it or refused a rollback request while protecting it. On a boot that
 * upgrades a format=1 report or preserves an unknown report format, PREV.BIN
 * is also left unchanged for that boot. Unexpected files are left alone and
 * reported. Every removal and refusal is logged to BOOT.LOG with its PU_SC_*
 * code. Self-check is skipped while a mismatch is active, so no file is
 * removed.
 *
 * After the final boot status slot is appended, boot inspects BOOT.RPT, then
 * rewrites it as ASCII lines through BOOT.RPT.TMP and rename. A format=2
 * report is ignored for history and rewritten from the valid BOOT.LOG entries
 * exactly as before. A format=1 report keeps its readable history lines in
 * order and writes format=2 with the current entry added; its old history
 * `boot` value is kept as `record`, and the new entry gets `record` from the
 * log. A damaged format=1 report keeps complete lines read before the damage
 * and writes one truncation detail in the final BOOT.LOG slot. An unknown
 * format value is not parsed: BOOT.RPT is renamed to BOOT.RPT.OLD before any
 * new report write (an existing BOOT.RPT.OLD is first moved to BOOT.RPT.OLD.1,
 * and older copies shift to BOOT.RPT.OLD.2 and so on, up to BOOT.RPT.OLD.8),
 * one detail is logged, and the new report uses BOOT.LOG only. Every report,
 * format=2 or format=1 upgrade, is capped at 512 bytes. The oldest history
 * lines are dropped first and the newest entry is always kept; if the newest
 * entry alone is too large for the remaining budget, its line is shortened
 * with a visible `...` marker so the report stays valid ASCII. A boot that
 * overwrites an existing valid BOOT.LOG slot adds one `log=wrapped` line after
 * `selfcheck=`. Untrusted log notices follow it: `log=unreadable` once when
 * every complete slot is untrusted and no safe slot exists; `log-slot=<n>
 * skipped (bad magic)` once per wrong-magic slot; `log-slot=<n> unread
 * (newer firmware wrote it)` once per higher-version slot; and
 * `log-record=<n> repeated; dropped` once per repeated record number. Slot
 * numbers are 1-based. If the log is unreadable no new slot is written and
 * `history=0`; otherwise `history=N` counts only the trusted log entries
 * kept. Report `boot` numbers are process boot steps; `record` keeps the
 * BOOT.LOG sequence number. A mismatch report has one extra line
 * `mismatch=<record> stale (<reason>)` after the log lines. A report write
 * failure leaves the old report and boot result unchanged and logs
 * `report=BOOT.RPT write failed` on the final boot status slot. A full
 * store returns PU_NO_SPACE with `no-space=<path>` in the report before
 * replacing the target. A read-only staging folder returns
 * PU_STAGING_READ_ONLY once, changes nothing, and leaves the current target
 * bootable. */
#define PERSIST_UPDATE_HEADER_SIZE 48u
#define PERSIST_UPDATE_MAGIC "VORASTG1"
#define PERSIST_UPDATE_VERSION 2u
#define PERSIST_UPDATE_LEGACY_VERSION 1u
#define PERSIST_UPDATE_WORKSPACE_SIZE (SIGNED_UPDATE_PAYLOAD_LIMIT + PERSIST_UPDATE_HEADER_SIZE)
#define PERSIST_UPDATE_STAGING_DIR "VORAMNIA/STAGING"
#define PERSIST_UPDATE_STAGING_PATH "VORAMNIA/STAGING/BOOTX64.EFI.PST"
#define PERSIST_UPDATE_PREV_PATH "VORAMNIA/STAGING/PREV.BIN"
#define PERSIST_UPDATE_MARKER_PATH "VORAMNIA/STAGING/APPLIED.MKR"
#define PERSIST_UPDATE_MARKER_MAGIC "VORAMRK1"
#define PERSIST_UPDATE_MARKER_VERSION 1u
#define PERSIST_UPDATE_MARKER_SIZE 44u
#define PERSIST_UPDATE_ROLLBACK_PATH "VORAMNIA/STAGING/ROLLBACK.REQ"
#define PERSIST_UPDATE_ROLLBACK_MAGIC "VORARBQ1"
#define PERSIST_UPDATE_ROLLBACK_VERSION 2u
#define PERSIST_UPDATE_ROLLBACK_HEADER_SIZE 48u
#define PERSIST_UPDATE_BOOT_LOG_PATH "VORAMNIA/STAGING/BOOT.LOG"
#define PERSIST_UPDATE_BOOT_LOG_TEMP_PATH "VORAMNIA/STAGING/BOOT.LOG.TMP"
#define PERSIST_UPDATE_BOOT_LOG_MAGIC "VORABLG1"
#define PERSIST_UPDATE_BOOT_LOG_VERSION 1u
#define PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE 512u
#define PERSIST_UPDATE_BOOT_LOG_DETAIL_OFFSET 32u
#define PERSIST_UPDATE_BOOT_LOG_DETAIL_CAP 96u
#define PERSIST_UPDATE_BOOT_LOG_STEP_OFFSET 128u
#define PERSIST_UPDATE_BOOT_LOG_SLOTS 8u
#define PERSIST_UPDATE_BOOT_LOG_CAP (PERSIST_UPDATE_BOOT_LOG_SLOT_SIZE * PERSIST_UPDATE_BOOT_LOG_SLOTS)
#define PERSIST_UPDATE_BOOT_REPORT_PATH "VORAMNIA/STAGING/BOOT.RPT"
#define PERSIST_UPDATE_BOOT_REPORT_TEMP_PATH "VORAMNIA/STAGING/BOOT.RPT.TMP"
#define PERSIST_UPDATE_BOOT_REPORT_OLD_PATH "VORAMNIA/STAGING/BOOT.RPT.OLD"
#define PERSIST_UPDATE_BOOT_REPORT_OLD_MAX 8u
#define PERSIST_UPDATE_BOOT_REPORT_FORMAT 2u
#define PERSIST_UPDATE_BOOT_REPORT_CAP 512u
#define PERSIST_UPDATE_BOOT_REPORT_MAX_HISTORY 8u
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
 PU_NO_BACKUP,
 PU_ROLLED_BACK,
 PU_ROLLBACK_NO_BACKUP,
 PU_ROLLBACK_BACKUP_MISMATCH,
 PU_ROLLBACK_BAD_REQUEST,
 PU_ROLLBACK_OLD_FORMAT,
 PU_ROLLBACK_CURRENT,
 PU_SC_CLEAN,
 PU_SC_REMOVED_TMP,
 PU_SC_REMOVED_REQUEST,
 PU_SC_REMOVED_ORPHAN_PST,
 PU_SC_REMOVED_PREV,
 PU_SC_UNEXPECTED_FILE,
 PU_SC_KEPT_PREV_UNVERIFIED,
 PU_SC_KEPT_PREV_IN_USE,
 PU_SC_DELETE_FAILED,
 PU_SC_SCAN_FAILED,
 PU_STATE_MISMATCH,
 PU_NO_SPACE,
 PU_STAGING_READ_ONLY
};

enum persist_update_status persist_update_write(const struct signed_update_io*,const char *staging_path,
 const unsigned char *payload,size_t len,unsigned char *workspace,size_t cap);
enum persist_update_status persist_update_verify(const struct signed_update_io*,const char *staging_path,
 unsigned char *workspace,size_t cap,size_t *payload_len);
enum persist_update_status persist_update_apply(const struct signed_update_io*,const char *staging_path,
 const char *target_path,unsigned char *workspace,size_t cap,size_t *applied_len);
/* Read-only preflight for the apply path. Checks staging read-only state,
 * target record, backup path/space, staged record, cross-record consistency
 * and free space, emits ordered ASCII steps when emit is non-null, and
 * performs no write, rename, delete, or BOOT.LOG/BOOT.RPT update. Returns
 * PU_OK when ready, or the blocking status (PU_STAGING_READ_ONLY,
 * PU_NOT_STAGED, PU_BAD_CHECKSUM, PU_SHORT_WRITE for an unwritable backup,
 * PU_NO_SPACE, or another verify status). */
enum persist_update_status persist_update_dry_run(const struct signed_update_io*,const char *staging_path,
 const char *target_path,unsigned char *workspace,size_t cap,
 void (*emit)(void*,const char*),void *emit_ctx);
struct persist_update_boot_entry {
 uint32_t sequence;
 uint32_t boot_step;
 enum persist_update_status code;
 unsigned char payload_hash[8];
 char detail[PERSIST_UPDATE_BOOT_LOG_DETAIL_CAP];
};

enum persist_update_status persist_update_boot(const struct signed_update_io*,const char *target_path,
 unsigned char *workspace,size_t cap,size_t *payload_len);
enum persist_update_status persist_update_boot_report(const struct signed_update_io*,const char *target_path,
 unsigned char *workspace,size_t cap,size_t *payload_len,enum persist_update_status *selfcheck_code);
enum persist_update_status persist_update_staging_selfcheck(const struct signed_update_io*,const char *target_path,
 unsigned char *workspace,size_t cap);
size_t persist_update_boot_log_read(const struct signed_update_io*,struct persist_update_boot_entry *out,
 size_t max_entries,unsigned char *workspace,size_t cap);
void persist_update_boot_log_dump(const struct signed_update_io*,void (*emit)(void*,const char*),void *emit_ctx,
 unsigned char *workspace,size_t cap);
const char *persist_update_status_code_name(enum persist_update_status);
const char *persist_update_status_text(enum persist_update_status);
#ifdef VORAMNIA_TEST_REPORT_LIMITS
/* Host process-harness only: lower the per-entry display budget so the
 * single-entry shortening path can be tested without a 512-byte entry.
 * Default 0 (off) uses the remaining report cap. */
void persist_update_test_set_report_entry_max(size_t max);
#endif
#endif
