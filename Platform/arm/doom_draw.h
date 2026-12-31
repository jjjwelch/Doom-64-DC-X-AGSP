/* doom_draw.h -- how the game draws on the console: triangles in the world (transformed, fogged), pictures and text in the game's 320x240, and the sky
 * behind it all, written straight into the picture the drawing thread takes (gpu_arm.h). */
#ifndef DOOM_DRAW_H
#define DOOM_DRAW_H
#include <stdint.h>

/* colours are bytes r g b a, as the graphics chip takes them */
#define DD_RGBA(r, g, b, a) ((uint32_t)(r) | (uint32_t)(g) << 8 | (uint32_t)(b) << 16 | (uint32_t)(a) << 24)
/* from the game's 0xRRGGBBAA, and that with another alpha */
#define DD_COLOR(c) __builtin_bswap32((uint32_t)(c))
#define DD_COLOR_A(c, a) ((__builtin_bswap32((uint32_t)(c)) & 0x00FFFFFFu) | (uint32_t)(a) << 24)
#define DD_WHITE 0xFFFFFFFFu

typedef struct { float x, y, z, u, v; uint32_t col, ofs; } DdVtx;       /* ofs: added to the texel times col */

enum { DD_SOLID, DD_HOLES, DD_SEE, DD_ADD };    /* opaque; opaque with holes; blended by alpha, in order, far ones first; added */
enum { DD_REPEAT, DD_MIRROR, DD_CLAMP };
typedef struct { int tex; uint8_t kind, linear, wu, wv; } DdMat;        /* tex 0: none */

void dd_init(void);
float dd_aspect(void);                  /* the screen's */
float dd_wide(void);                    /* how much wider the view is than the N64's 4:3 */

/* textures: numbers, 0 is none */
int dd_tex_new(int w, int h, uint32_t *rgba);           /* rgba is malloc'd, and the drawing side's from then on */
void dd_tex_put(int tex, int w, int h, uint32_t *rgba); /* other texels in one */
void dd_tex_drop(int tex);                              /* not used in this picture */

/* a picture */
void dd_background(float r, float g, float b);
void dd_camera(float m[4][4]);          /* from the world to clip space, row vectors */
void dd_fog(int start, uint32_t col);   /* the N64's gSPFogPosition(start, 1000); start 0: none */
void dd_tris(const DdMat *m, const DdVtx *v, int n, const uint16_t *idx, int ni);
void dd_sky(const DdMat *m, const float at[4][5], const uint32_t col[4], const uint32_t ofs[4]);       /* x y (320x240) 1/w u v, a strip */
void dd_side(int side);                 /* the pictures that follow keep to the screen's left (-1), middle (0) or right (1) */
void dd_pic(const DdMat *m, float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, uint32_t col, uint32_t ofs);
void dd_box(float x0, float y0, float x1, float y1, uint32_t col, int kind);
void dd_poly(const float (*xy)[2], int n, uint32_t col);                /* flat, convex */
void dd_full(uint32_t col, int kind);   /* over the whole screen */
int dd_project(float x, float y, float z, float out[2]);                /* where a point of the world is in the 320x240; 0: behind */
void dd_show(void);                     /* it is done */
unsigned dd_picture(void);              /* its number */

/* the last picture, as a level's end does away with it */
void dd_shot_take(void);
void dd_shot_melt(float lines);
void dd_shot_draw(uint32_t col);
#endif
