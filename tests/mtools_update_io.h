#ifndef VORAMNIA_MTOOLS_UPDATE_IO_H
#define VORAMNIA_MTOOLS_UPDATE_IO_H
#include "signed_update.h"

/* Host-test only signed_update_io backend that runs every file operation
 * through GNU mtools against a real mkfs.vfat image. No mount is needed. */
#define MTOOLS_UPDATE_PATH_CAP 4096u

struct mtools_update_io {
 char image[MTOOLS_UPDATE_PATH_CAP];
 char tempdir[MTOOLS_UPDATE_PATH_CAP];
 struct signed_update_io io;
};

int mtools_update_io_init(struct mtools_update_io*,const char *image,const char *tempdir);
#endif
