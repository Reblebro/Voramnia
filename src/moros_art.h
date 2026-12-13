#ifndef MOROS_ART_H
#define MOROS_ART_H
#include <stdint.h>
#include <stddef.h>
/* Provider-owned opaque RGB888-in-u32 source, valid until the draw returns.
 * Stride/count are in pixels, not bytes. Never decode or perform I/O in draw. */
typedef struct {const uint32_t*pixels;unsigned width,height,stride;size_t count;} moros_image;
typedef void (*moros_art_row)(int,int,const uint32_t*,int);
/* Fit within bounds without stretching/cropping. Exact box filtering for
 * shrink axes; bilinear for enlargement; bounded scratch, no allocation. */
int moros_art_fit(const moros_image*,int,int,int,int,int*,int*,int*,int*);
int moros_art_draw(const moros_image*,int,int,int,int,moros_art_row);
#endif
