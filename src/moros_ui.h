#ifndef MOROS_UI_H
#define MOROS_UI_H
#include "moros_catalog.h"
#include "moros_prefs.h"
#include "moros_art.h"
/* Built-in Voramnia surface, no toolkit, heap, filesystem or OS calls.
 * Catalog memory is owned by the host and must remain valid until rebound. */
enum moros_view { MV_HOME, MV_LIBRARY, MV_ACCOUNTS, MV_EMULATION, MV_SETTINGS, MV_DOWNLOADS, MV_COUNT };
enum moros_key { MK_NEXT, MK_PREV, MK_UP, MK_DOWN, MK_LEFT, MK_RIGHT, MK_ENTER, MK_ESCAPE, MK_FAVORITE, MK_IMPORT, MK_DETAILS };
enum moros_status { MS_IDLE, MS_NO_GAME, MS_RUNTIME_UNAVAILABLE, MS_REQUEST_REJECTED, MS_REQUEST_ACCEPTED, MS_IMPORT_OK, MS_IMPORT_FAILED, MS_REMOVED };
enum moros_pref_status { MPS_VOLATILE, MPS_READY, MPS_DIRTY, MPS_SAVED, MPS_ERROR };
enum moros_modal { MM_NONE, MM_IMPORT, MM_DETAILS, MM_REMOVE, MM_STUDIO, MM_STUDIO_CONFIRM, MM_PROFILES, MM_PROFILE_NAME, MM_PROFILE_DELETE, MM_ACCENT, MM_CARD_SIZE, MM_CONTROL_CENTER, MM_CONTROL_CONFIRM };
/* Immutable provider-owned snapshot of local regular-file candidates.
 * confirm must revalidate the selected file against the current native file
 * service. Entries are metadata only, never executable authorization. */
typedef struct {const char *id,*title,*path;} moros_import_entry;
typedef int (*moros_import_confirm)(void*,const moros_import_entry*);
/* Nonblocking cache lookup. Provider chooses the closest available source size. */
typedef int (*moros_art_lookup)(void*,const moros_game*,unsigned,unsigned,moros_image*);
typedef struct {
    moros_catalog *catalog;
    moros_art_lookup artwork;
    void *artwork_ctx;
    const moros_import_entry *imports;
    size_t import_count,import_selected,detail_index;
    unsigned modal,modal_status;
    moros_import_confirm import_confirm;
    void *import_ctx;
    const moros_game *games;
    size_t count, selected;
    unsigned view, filter, revision, density, status;
    unsigned selection_damage;
    unsigned columns, art, expansive, palette, finish, type;
    uint32_t accent;
    uint64_t controls,control_draft;
    unsigned control_category,control_row;
    unsigned card_width,art_height,size_field,size_width,size_height;
    unsigned size_typing;
    unsigned accent_length;
    char accent_hex[7];
    moros_preferences studio_original;
    moros_profiles profiles;
    unsigned profile_selected,profile_length;
    char profile_name[MOROS_PROFILE_NAME];
    unsigned studio_row, studio_preset, studio_locks, studio_shuffle;
    unsigned pref_status, pref_storage;
    uint64_t pref_generation, library_generation;
    unsigned library_storage, library_status;
    size_t launch_attempts, launch_accepted;
    int source;
    unsigned query_length;
    char query[49];
} moros_ui;
typedef struct {
    void (*rect)(int,int,int,int,uint32_t);
    void (*text)(int,int,const char*,int,uint32_t);
    moros_art_row row;
    int (*visible)(int,int,int,int);
} moros_painter;
/* A host callback may accept a typed request only if the runtime actually exists.
 * No callback is installed by the current Voramnia review adapter. */
typedef int (*moros_dispatch)(void*,const moros_game*,const moros_launch_request*);
void moros_ui_init(moros_ui*);
void moros_ui_load_preferences(moros_ui*,const moros_pref_io*);
void moros_ui_save_preferences(moros_ui*,const moros_pref_io*);
int moros_ui_request_close(moros_ui*);
void moros_ui_bind(moros_ui*,const moros_game*,size_t);
void moros_ui_bind_catalog(moros_ui*,moros_catalog*);
void moros_ui_refresh_catalog(moros_ui*);
void moros_ui_bind_artwork(moros_ui*,moros_art_lookup,void*);
void moros_ui_bind_imports(moros_ui*,const moros_import_entry*,size_t,moros_import_confirm,void*);
void moros_ui_library_state(moros_ui*,unsigned,unsigned,uint64_t);
typedef struct {int x,y,w,h;} moros_damage_rect;
int moros_ui_selection_damage(const moros_ui*,const moros_ui*,int,int,moros_damage_rect[2]);
void moros_ui_bounds(const moros_ui*,int,int,int*,int*,int*,int*);
void moros_ui_draw(const moros_ui*,int,int,const moros_painter*);
int moros_ui_key(moros_ui*,enum moros_key,int,int,moros_dispatch,void*);
void moros_ui_char(moros_ui*,unsigned char,int,int,moros_dispatch,void*);
int moros_ui_click(moros_ui*,int,int,int,int,moros_dispatch,void*);
#endif
