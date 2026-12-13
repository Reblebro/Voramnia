#ifndef VORA_APPEARANCE_H
#define VORA_APPEARANCE_H
#include <stdint.h>
#define VORA_APPEARANCE_CHUNKS 6u
#define VORA_PRESET_COUNT 8u
typedef struct { unsigned palette,wallpaper,icon_size,tile,labels,text_scale; } vora_appearance;
typedef struct { uint32_t bg,bar,panel,edge,ink,accent,dim; } vora_palette;
extern const char *const vora_preset_names[VORA_PRESET_COUNT];
extern const vora_appearance vora_presets[VORA_PRESET_COUNT];
extern const vora_palette vora_palettes[VORA_PRESET_COUNT];
int vora_appearance_valid(vora_appearance);
int vora_appearance_equal(vora_appearance,vora_appearance);
void vora_appearance_chunk(vora_appearance*,unsigned,vora_appearance);
void vora_appearance_cycle(vora_appearance*,unsigned,int);
void vora_appearance_mix(vora_appearance*,unsigned,uint32_t*);
unsigned vora_appearance_match(vora_appearance);
#endif
