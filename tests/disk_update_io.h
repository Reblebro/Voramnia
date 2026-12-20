#ifndef VORAMNIA_DISK_UPDATE_IO_H
#define VORAMNIA_DISK_UPDATE_IO_H
#include <stddef.h>
#include "signed_update.h"

/* Host-test only signed_update_io implementation backed by real files under a
 * temp directory. Production builds do not compile this file. */
#define DISK_UPDATE_IO_PATH_CAP 4096u

struct disk_update_io {
 char root[DISK_UPDATE_IO_PATH_CAP];
 const char *kill_before_rename_from;
 const char *kill_before_rename_to;
 /* Test-only crash hooks: raise SIGKILL before creating this exact path,
  * partway through writing it, or after writing it but before fsync. */
 const char *kill_before_write_path;
 const char *kill_partial_write_path;
 size_t kill_partial_write_bytes;
 const char *kill_after_write_before_fsync_path;
 /* Test-only crash hook: raise SIGKILL after this rename completes. */
 const char *kill_after_rename_from;
 const char *kill_after_rename_to;
 struct signed_update_io io;
};

int disk_update_io_init(struct disk_update_io*,const char *root);
#endif
