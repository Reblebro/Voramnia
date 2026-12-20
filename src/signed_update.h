#ifndef VORAMNIA_SIGNED_UPDATE_H
#define VORAMNIA_SIGNED_UPDATE_H
#include <stddef.h>
#include <stdint.h>

/* The existing VORAUSB1 USB update package, verified inside Voramnia.
 * A caller supplies the filesystem callbacks and the trusted key/layout
 * paths; this module never downloads and never runs at boot by itself. */
#define SIGNED_UPDATE_PAYLOAD_LIMIT (2u*1024u*1024u)
#define SIGNED_UPDATE_WORKSPACE_SIZE (SIGNED_UPDATE_PAYLOAD_LIMIT+1u)
#define SIGNED_UPDATE_MANIFEST_SIZE 48u
#define SIGNED_UPDATE_SIGNATURE_SIZE 64u
#define SIGNED_UPDATE_KEY_SIZE 44u

enum signed_update_status {
 SU_OK=0,
 SU_IO_ERROR,
 SU_BAD_KEY,
 SU_ABSENT,
 SU_UNSIGNED,
 SU_BAD_SIGNATURE,
 SU_INVALID_MANIFEST,
 SU_BAD_SIZE,
 SU_BAD_HASH,
 SU_NOT_PE,
 SU_NOT_NEWER,
 SU_NO_SPACE,
 SU_BAD_RECOVERY,
 SU_UNKNOWN_ACTIVE,
 SU_NOT_STAGED,
 SU_DENIED,
 SU_STAGED,
 SU_APPLIED,
 SU_ROLLED_BACK,
 SU_STAGE_SHORT_WRITE,
 SU_STAGE_READBACK_MISMATCH,
 SU_STAGE_BAD_CHECKSUM,
 SU_STAGE_TOO_LARGE,
 SU_STAGE_TRUNCATED,
 SU_STAGE_BAD_HEADER
};

struct signed_update_io {
 void *ctx;
 /* Returns 1 when the whole file was read, 0 when absent, -2 when larger
  * than cap, and -1 on an I/O error. */
 int (*read_file)(void*,const char*,unsigned char*,size_t,size_t*);
 int (*write_file)(void*,const char*,const unsigned char*,size_t);
 int (*replace_file)(void*,const char*,const unsigned char*,size_t);
 int (*free_bytes)(void*,uint64_t*);
 int (*rename_file)(void*,const char*,const char*);
 int (*delete_file)(void*,const char*);
 /* Calls visit(visit_ctx, name) for each direct child name in dir_path.
  * Returns 1 when the directory was listed (empty is allowed), 0 on error.
  * A missing directory is reported as an empty listing. */
 int (*list_dir)(void*,const char*,void (*visit)(void*,const char*),void*);
 /* Optional. Returns 0 when writable or unknown, 1 when the store has no
  * space, and 2 when the store or folder is read-only. Called before a
  * boot/apply write sequence and after a failed write/rename/delete. */
 int (*store_state)(void*,const char*);
 int (*io_failure_reason)(void*,const char*);
};

struct signed_update_report {
 enum signed_update_status status;
 uint32_t version,active_version,factory_version;
 char sha[65];
};

/* All operations are explicit local actions. inspect is read-only. */
void signed_update_inspect(const struct signed_update_io*,unsigned char*,size_t,struct signed_update_report*);
enum signed_update_status signed_update_stage(const struct signed_update_io*,unsigned char*,size_t,struct signed_update_report*);
enum signed_update_status signed_update_apply(const struct signed_update_io*,const char sha[65],unsigned char*,size_t,struct signed_update_report*);
enum signed_update_status signed_update_rollback(const struct signed_update_io*,unsigned char*,size_t,struct signed_update_report*);
int signed_update_validate_efi(const unsigned char*,size_t);
int signed_update_validate_key(const unsigned char*,size_t);
int signed_update_parse_factory(const unsigned char*,size_t,char sha[65]);
const char *signed_update_status_text(enum signed_update_status);
#endif
