/* r_arm.h -- the renderer's files on the console among themselves (r_data_arm.c: the textures; r_world_arm.c; r_sky_arm.c). */
#ifndef R_ARM_H
#define R_ARM_H
#include "doom_draw.h"

typedef struct { int tex; short w, h; uint8_t holes; } picture_t;
typedef struct { picture_t pic; short width, height, xoffs, yoffs; unsigned seen; } spritepic_t;        /* pic has a clear texel all round it */

const picture_t *R_WallPic(int texnum, int pal);
const spritepic_t *R_SpritePic(int lump, int palette);  /* palette: mobjinfo's, for the monsters that have another */
const picture_t *R_FlashPic(void);                      /* the muzzle flashes: 64 x 64 */
int R_PicFromIndexed(picture_t *p, const uint8_t *px, int w, int h, int stride, const uint32_t pal[256], int tw, int th, int wrap);
void R_PaletteN64(uint32_t pal[256], const void *src, int n, int alpha);        /* 5 5 5 1, big-endian; alpha: the last bit is it */
void R_UnswapRows(void *px, int w, int h);              /* the N64 keeps every other row's 32-bit words in pairs the other way round */
uint8_t *R_LoadFile(const char *name, int *size);       /* of the data folder; malloc'd */
extern uint32_t r_wide_mul;                             /* 65536 / dd_wide(): the BSP's idea of the view */
#endif
