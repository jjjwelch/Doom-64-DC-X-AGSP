/* gpu_arm.h -- the console's renderer. The game describes a picture into a GpuFrame (doom_draw.c, on the game's thread): vertices in clip space, each once,
 * the triangles that use them, and what each is drawn with. gpu_draw_arm.c draws it with OpenGL ES 2 and shows it, on a thread of its own. */
#ifndef GPU_ARM_H
#define GPU_ARM_H
#include <stddef.h>
#include <stdint.h>

typedef struct GpuVtx {
    float x, y, z, w;                   /* clip space */
    float u, v;
    uint32_t col, ofs;                  /* bytes r g b a: what a texel is multiplied by; what is added, and in its a how much of the fog's colour is */
} GpuVtx;                               /* 32 bytes, sent as they are */

enum { GPU_OPAQUE, GPU_CUTOUT, GPU_BLENDED, GPU_ADDED };
/* where a run of triangles goes among the others */
enum {
    GPU_LOOSE,                          /* anywhere: nearer wins, depth written, nothing blended. Drawn first, by material, near ones first */
    GPU_BACK,                           /* the backdrop: drawn where nothing else is, after the loose ones, in order */
    GPU_ORDER                           /* in its order, after both */
};

/* what triangles are drawn with */
typedef struct GpuMat {
    uint8_t list, place;
    uint8_t test, write;                /* depth: nearer or equal only; written */
    uint8_t textured, nota;             /* nota: the texel's alpha isn't used */
    uint8_t filter, wu, wv;             /* filter 1 linear; wrap 0 repeat, 1 mirror, 2 clamp */
    uint8_t ref;                        /* below this alpha: not drawn */
    int32_t tex;                        /* the texture's number */
    uint32_t fogCol;                    /* r g b */
} GpuMat;

/* what the vertices of a run need: each costs every pixel something */
#define GPU_FOGGED 1                    /* some of the fog's colour */
#define GPU_TINTED 2                    /* a colour that isn't white */
#define GPU_FAINT  4                    /* an alpha that isn't 1 */
#define GPU_OFFSET 8                    /* a colour that is added */
typedef struct GpuRun { uint32_t first, count; uint16_t mat; uint8_t place, needs; float z; } GpuRun;
typedef struct GpuUpload { int32_t tex; uint16_t w, h; uint32_t format, type; void *data; } GpuUpload;        /* no data: away with it */

#define GPU_MAX_VERTS 40000
#define GPU_MAX_IDX   (3 * 40000)
#define GPU_MAX_RUNS  16384
#define GPU_MAX_MATS  2048
#define GPU_MAX_TEX   4096
#define GPU_TEX_SHOT  1                 /* the last picture before a level's end melts or fades away */

typedef struct GpuFrame {
    GpuVtx *v;
    uint16_t *idx;
    GpuRun *run;
    GpuMat *mat;
    GpuUpload *up;
    uint32_t nv, ni, nrun, nmat, nup, upMax;
    float bg[3];
    int take;                           /* the picture before this one is kept as GPU_TEX_SHOT */
    float melt;                         /* and melts one step further: how far down it is laid over itself, of the screen's height */
} GpuFrame;

/* ---- the drawing side (gpu_draw_arm.c) */
int gpu_draw_start(void);               /* the window is there and the picture's size set */
GpuFrame *gpu_frame_get(void);          /* the next one to fill in, empty; waits for it */
void gpu_frame_put(GpuFrame *f);        /* filled in: drawn and shown when its turn comes */
void gpu_frame_wait(void);              /* until there is room for another */
void gpu_screen(int *w, int *h);
void gpu_perf(double *draw, double *swap, double *wait, unsigned *pics);
#endif
