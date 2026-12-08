#ifndef VORAMNIA_OFFLINE_UPDATE_H
#define VORAMNIA_OFFLINE_UPDATE_H
#include "update_manifest.h"
#define OFFLINE_MANIFEST_SECTOR 5u
#define OFFLINE_PAYLOAD_SECTOR 8u
#define OFFLINE_PAYLOAD_LIMIT (512u*1024u)
#define OWNER_PREVIEW_PATCH 19u
#define OFFLINE_REQUEST_SECTOR 6u
enum offline_status { OFFLINE_UNCHECKED, OFFLINE_ABSENT, OFFLINE_IO_ERROR, OFFLINE_INVALID, OFFLINE_WRONG_ARCH, OFFLINE_NOT_NEWER, OFFLINE_BAD_DIGEST, OFFLINE_UNAUTHENTICATED };
struct offline_report { enum offline_status status; struct update_version version; unsigned char manifest_digest[32]; };
struct state_io;
/* Read-only inspection of the VM update mailbox, never authorization. */
void offline_inspect(const struct state_io*,struct update_version,struct offline_report*);
/* Record a request, not permission to execute or install. */
int offline_request(const struct state_io*,struct update_version,const struct offline_report*);
int offline_cancel(const struct state_io*);
#endif
