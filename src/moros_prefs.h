#ifndef MOROS_PREFS_H
#define MOROS_PREFS_H
#include <stdint.h>
#define MOROS_PREF_BLOCK 512u
#define MOPT_KEEP_SEARCH (UINT64_C(1)<<0)
#define MOPT_KEEP_SELECTION (UINT64_C(1)<<1)
#define MOPT_HOME_FAVORITES (UINT64_C(1)<<2)
#define MOPT_HIDE_REMOTE (UINT64_C(1)<<3)
#define MOPT_HIDE_COUNT (UINT64_C(1)<<4)
#define MOPT_HIDE_SOURCE_PICKER (UINT64_C(1)<<5)
#define MOPT_HIDE_SEARCH (UINT64_C(1)<<6)
#define MOPT_HIDE_PAGE_BUTTONS (UINT64_C(1)<<7)
#define MOPT_NO_HEADER_ART (UINT64_C(1)<<8)
#define MOPT_NO_EMPTY_ART (UINT64_C(1)<<9)
#define MOPT_HIDE_SOURCE_BADGE (UINT64_C(1)<<10)
#define MOPT_HIDE_PLATFORM (UINT64_C(1)<<11)
#define MOPT_HIDE_INSTALL (UINT64_C(1)<<12)
#define MOPT_HIDE_FAVORITE (UINT64_C(1)<<13)
#define MOPT_HIDE_SUBTITLE (UINT64_C(1)<<14)
#define MOPT_HIDE_STATUS (UINT64_C(1)<<15)
#define MOPT_NO_ENTER_LAUNCH (UINT64_C(1)<<16)
#define MOPT_NO_MOUSE_LAUNCH (UINT64_C(1)<<17)
#define MOPT_WRAP_NAV (UINT64_C(1)<<18)
#define MOPT_KEEP_FILTER (UINT64_C(1)<<19)
#define MOPT_BLOCK_IMPORT (UINT64_C(1)<<20)
#define MOPT_BLOCK_LAUNCH (UINT64_C(1)<<21)
#define MOPT_HIDE_PATH (UINT64_C(1)<<22)
#define MOPT_NO_COVER_LOOKUP (UINT64_C(1)<<23)
#define MOPT_NO_FALLBACK (UINT64_C(1)<<24)
#define MOPT_LOW_DETAIL (UINT64_C(1)<<25)
#define MOPT_NO_RINGS (UINT64_C(1)<<26)
#define MOPT_FLAT_ART (UINT64_C(1)<<27)
#define MOPT_HIDE_ACTIVITY (UINT64_C(1)<<28)
#define MOPT_HIDE_ACCOUNT_COUNTS (UINT64_C(1)<<29)
#define MOPT_START_SHIFT 32u
#define MOPT_FILTER_SHIFT 35u
#define MOPT_SOURCE_SHIFT 37u
#define MOPT_ROWS_SHIFT 40u
#define MOPT_ART_SHIFT 42u
#define MOPT_MASK ((UINT64_C(1)<<44)-1)
int moros_controls_valid(uint64_t);
static inline unsigned moros_choice(uint64_t bits,unsigned shift,unsigned mask){return (unsigned)(bits>>shift)&mask;}
typedef struct {unsigned density,columns,art,expansive,palette,finish,type;uint32_t accent;unsigned card_width,art_height;uint64_t controls;} moros_preferences;
#define MOROS_PROFILE_COUNT 6u
#define MOROS_PROFILE_NAME 24u
typedef struct {unsigned used;char name[MOROS_PROFILE_NAME];moros_preferences appearance;} moros_profile;
typedef struct {moros_profile slot[MOROS_PROFILE_COUNT];} moros_profiles;
void moros_profiles_init(moros_profiles*);
int moros_profile_set(moros_profiles*,unsigned,const char*,const moros_preferences*);
int moros_profile_remove(moros_profiles*,unsigned);
typedef struct {
    void *ctx;
    int (*read)(void*,unsigned,void*);
    int (*write)(void*,unsigned,const void*);
    int (*flush)(void*);
} moros_pref_io;
/* Host supplies two logical blocks. 1 restored/saved, 0 empty, -1 invalid/I/O.
   Never allocates, touches a device directly, or assumes a filesystem. */
int moros_prefs_load(const moros_pref_io*,moros_preferences*,uint64_t*);
int moros_prefs_save(const moros_pref_io*,const moros_preferences*,uint64_t*);
/* The full journal commits active settings and personal profiles atomically. */
int moros_prefs_load_all(const moros_pref_io*,moros_preferences*,moros_profiles*,uint64_t*);
int moros_prefs_save_all(const moros_pref_io*,const moros_preferences*,const moros_profiles*,uint64_t*);
#endif
