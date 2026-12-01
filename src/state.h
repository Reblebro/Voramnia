#ifndef VORAMNIA_STATE_H
#define VORAMNIA_STATE_H
#include "desktop.h"
#include <stdint.h>
#define STATE_SECTOR 512u
#define STATE_DISK_SECTORS 2048u
struct state_io {void *ctx; int (*read)(void*,uint64_t,void*); int (*write)(void*,uint64_t,const void*); int (*flush)(void*);};
struct state_layout {uint64_t generation; struct icon icons[ICON_COUNT]; unsigned selected,step;};
/* Result: 1 committed/restored, 0 no valid record, -1 I/O or invalid media. */
int state_load(const struct state_io*,struct state_layout*);
int state_save(const struct state_io*,const struct desktop*,uint64_t*);
void state_apply(struct desktop*,const struct state_layout*);
void state_format_header(unsigned char [STATE_SECTOR]);
#endif
