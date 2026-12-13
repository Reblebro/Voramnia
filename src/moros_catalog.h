#ifndef MOROS_CATALOG_H
#define MOROS_CATALOG_H
#include "moros_native.h"
/* Caller owns parallel arrays and capacity. Entries never execute code.
 * Upsert keys are (source,id); source adapters supply stable IDs. */
#define MOROS_ID_CAP 129
#define MOROS_TITLE_CAP 257
#define MOROS_PATH_CAP 513
#define MOROS_EXTERNAL_CAP 129
enum moros_platform { MP_OTHER, MP_PC, MP_WII, MP_GAMECUBE_WII, MP_ANDROID, MP_IOS, MP_DISC, MP_RETRO };
enum moros_result { MC_INVALID=-1, MC_FULL=-2, MC_ADDED=1, MC_UPDATED=2 };
typedef struct {
    char id[MOROS_ID_CAP],title[MOROS_TITLE_CAP],path[MOROS_PATH_CAP],external_id[MOROS_EXTERNAL_CAP];
    enum moros_platform platform;
} moros_fields;
typedef struct {
    moros_game *games;
    moros_fields *fields;
    size_t count,capacity;
    unsigned revision;
} moros_catalog;
int moros_catalog_init(moros_catalog*,moros_game*,moros_fields*,size_t);
int moros_catalog_upsert(moros_catalog*,const moros_game*,enum moros_platform);
int moros_catalog_import_archive(moros_catalog*,const char*id,const char*title,const char*path);
int moros_catalog_favorite(moros_catalog*,size_t);
int moros_catalog_remove(moros_catalog*,size_t);
size_t moros_catalog_source_count(const moros_catalog*,enum moros_source);
enum moros_platform moros_archive_platform(const char*);
const char*moros_platform_name(enum moros_platform);
#endif
