/* doom_draw.c -- see doom_draw.h. On the game's thread. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <GLES2/gl2.h>
#include "arm.h"
#include "doom_draw.h"
#include "gpu_arm.h"

static GpuFrame *F;
static int sW, sH;
static float sHalfW;                    /* half the screen's width, in the game's lines */
static float sShift;
static unsigned sPicture;
unsigned gDdTris, gDdLost;

void dd_init(void)
{
    gpu_screen(&sW, &sH);
    sHalfW = 120.0f * (float)sW / (float)sH;
    F = gpu_frame_get();
}

float dd_aspect(void) { return (float)sW / (float)sH; }
float dd_wide(void) { return sHalfW / 160.0f; }
unsigned dd_picture(void) { return sPicture; }

/* ------------------------------------------------------------------------------------------------ textures */
static int sFree[GPU_MAX_TEX], sFreeN, sNext = GPU_TEX_SHOT + 1;

static GpuUpload *upload(void)
{
    if (F->nup == F->upMax)
    {
        F->upMax = F->upMax ? F->upMax * 2 : 64;
        F->up = realloc(F->up, F->upMax * sizeof(GpuUpload));
    }
    return &F->up[F->nup++];
}

void dd_tex_put(int tex, int w, int h, uint32_t *rgba)
{
    GpuUpload *u = upload();

    u->tex = tex; u->w = (uint16_t)w; u->h = (uint16_t)h; u->format = GL_RGBA; u->type = GL_UNSIGNED_BYTE; u->data = rgba;
}

int dd_tex_new(int w, int h, uint32_t *rgba)
{
    int t;

    if (sFreeN) t = sFree[--sFreeN];
    else if (sNext < GPU_MAX_TEX) t = sNext++;
    else { free(rgba); arm_log("draw: no more textures\n"); return 0; }
    dd_tex_put(t, w, h, rgba);
    return t;
}

void dd_tex_drop(int tex)
{
    if (tex <= GPU_TEX_SHOT) return;
    dd_tex_put(tex, 0, 0, NULL);
    sFree[sFreeN++] = tex;
}

/* ------------------------------------------------------------------------------------------------ materials and runs */
static uint32_t sFogCol;

static int material(const DdMat *m, int place, int test, int write)
{
    static uint16_t hash[256];          /* where to look first */
    static unsigned of;
    GpuMat g;
    uint32_t i, h;

    memset(&g, 0, sizeof(g));
    g.list = m->kind == DD_SOLID ? GPU_OPAQUE : m->kind == DD_HOLES ? GPU_CUTOUT : m->kind == DD_SEE ? GPU_BLENDED : GPU_ADDED;
    g.place = (uint8_t)place; g.test = (uint8_t)test; g.write = (uint8_t)write;
    if (m->tex) { g.textured = 1; g.tex = m->tex; g.filter = m->linear; g.wu = m->wu; g.wv = m->wv; }
    g.nota = m->kind == DD_SOLID || !m->tex;
    if (m->kind == DD_HOLES) g.ref = 128;
    g.fogCol = place == GPU_LOOSE || test ? sFogCol : 0;
    if (of != sPicture) { of = sPicture; memset(hash, 0xFF, sizeof(hash)); }
    h = (g.tex * 7u + g.list * 31u + g.place * 61u + g.wu * 3u + g.filter) & 255;
    i = hash[h];
    if (i < F->nmat && memcmp(&F->mat[i], &g, sizeof(g)) == 0) return (int)i;
    for (i = 0; i < F->nmat; i++) if (memcmp(&F->mat[i], &g, sizeof(g)) == 0) { hash[h] = (uint16_t)i; return (int)i; }
    if (F->nmat == GPU_MAX_MATS) return -1;
    F->mat[F->nmat] = g;
    hash[h] = (uint16_t)F->nmat;
    return (int)F->nmat++;
}

static int room(int nv, int ni)
{
    if (F->nv + (uint32_t)nv <= GPU_MAX_VERTS && F->ni + (uint32_t)ni <= GPU_MAX_IDX && F->nrun < GPU_MAX_RUNS) return 1;
    gDdLost++;
    return 0;
}

static void run(int mat, int place, unsigned needs, uint32_t first, uint32_t count, float z)
{
    GpuRun *r = F->nrun ? &F->run[F->nrun - 1] : NULL;

    gDdTris += count / 3;
    if (r && r->mat == mat && r->place == place && r->first + r->count == first && (place != GPU_LOOSE || r->needs == needs))
    {
        r->count += count;
        r->needs |= (uint8_t)needs;
        if (z < r->z) r->z = z;
        return;
    }
    r = &F->run[F->nrun++];
    r->first = first; r->count = count; r->mat = (uint16_t)mat; r->place = (uint8_t)place; r->needs = (uint8_t)needs; r->z = z;
}

static unsigned needs_of(uint32_t col, uint32_t ofs)
{
    return ((col & 0xFFFFFF) != 0xFFFFFF ? GPU_TINTED : 0) | (col >> 24 != 255 ? GPU_FAINT : 0) | ((ofs & 0xFFFFFF) ? GPU_OFFSET : 0) | (ofs >> 24 ? GPU_FOGGED : 0);
}

/* ------------------------------------------------------------------------------------------------ the world */
static float sM[4][4];
/* The N64's fog goes by the depth it draws with: of a vertex w away, a - b / w (its near plane is at 8, its far one at 3808), none before NEAR.
 * A long wall has it wrong between its ends, so triangles are cut where the curve bends; where the fog is black it only darkens the colours. */
#define ZONES 4
static float sFogA, sFogB, sFogAt[ZONES];
static int sFogOn;

void dd_camera(float m[4][4]) { memcpy(sM, m, sizeof(sM)); }

void dd_fog(int start, uint32_t col)
{
    static const float at[ZONES] = { 0.0f, 0.3f, 0.55f, 0.75f };
    int i;

    sFogOn = start > 0 && start < 1000;
    sFogCol = 0;
    if (!sFogOn) return;
    sFogCol = col & 0xFFFFFF;
    sFogA = (1002.105f - (float)start) / (float)(1000 - start);
    sFogB = 8016.84f / (float)(1000 - start);
    for (i = 0; i < ZONES; i++) sFogAt[i] = sFogA > at[i] ? sFogB / (sFogA - at[i]) : 1e9f;
}

static inline uint32_t darker(uint32_t c, uint32_t k)   /* k: 0..256 */
{
    const uint32_t rb = ((c & 0xFF00FF) * k >> 8) & 0xFF00FF, g = ((c & 0xFF00) * k >> 8) & 0xFF00;

    return (c & 0xFF000000u) | rb | g;
}

static inline void fogged(GpuVtx *v)
{
    float f = sFogA - sFogB / v->w;
    int k;

    if (v->w <= sFogAt[0] || f <= 0.0f) return;
    k = (int)(f * 256.0f);
    if (k > 256) k = 256;
    if (sFogCol == 0) { v->col = darker(v->col, 256 - (uint32_t)k); v->ofs = darker(v->ofs, 256 - (uint32_t)k); }
    else v->ofs = (v->ofs & 0xFFFFFF) | (uint32_t)(k > 255 ? 255 : k) << 24;
}

static inline uint32_t between(uint32_t a, uint32_t b, float t)
{
    const uint32_t k = (uint32_t)(t * 256.0f), l = 256 - k;
    const uint32_t rb = ((a & 0xFF00FF) * l + (b & 0xFF00FF) * k) >> 8 & 0xFF00FF, ga = ((a >> 8 & 0xFF00FF) * l + (b >> 8 & 0xFF00FF) * k) & 0xFF00FF00u;

    return rb | ga;
}

static void cut(GpuVtx *o, const GpuVtx *a, const GpuVtx *b, float w)
{
    float t;

    if (a->w > b->w) { const GpuVtx *c = a; a = b; b = c; }     /* the same place from either side */
    t = (w - a->w) / (b->w - a->w);
    o->x = a->x + (b->x - a->x) * t; o->y = a->y + (b->y - a->y) * t; o->z = a->z + (b->z - a->z) * t; o->w = w;
    o->u = a->u + (b->u - a->u) * t; o->v = a->v + (b->v - a->v) * t;
    o->col = between(a->col, b->col, t); o->ofs = between(a->ofs, b->ofs, t);
}

/* a convex piece, cut at the fog's places from k on */
static uint32_t pieces(GpuVtx *p, int n, int k, unsigned *needs)
{
    uint32_t made = 0;
    int i;

    for (; k < ZONES; k++)
    {
        const float w = sFogAt[k];
        int near = 0, far = 0;

        for (i = 0; i < n; i++) { near += p[i].w < w; far += p[i].w > w; }
        if (near && far)
        {
            GpuVtx a[10], b[10];
            int na = 0, nb = 0;

            for (i = 0; i < n; i++)
            {
                const GpuVtx *c = &p[i], *d = &p[i + 1 == n ? 0 : i + 1];

                if (c->w <= w) a[na++] = *c;
                if (c->w >= w) b[nb++] = *c;
                if ((c->w < w && d->w > w) || (c->w > w && d->w < w)) { cut(&a[na], c, d, w); b[nb++] = a[na++]; }
            }
            made = na >= 3 ? pieces(a, na, ZONES, needs) : 0;
            return made + (nb >= 3 ? pieces(b, nb, k + 1, needs) : 0);
        }
        if (!far) break;
    }
    if (F->nv + (uint32_t)n > GPU_MAX_VERTS || F->ni + (uint32_t)(n - 2) * 3 > GPU_MAX_IDX) { gDdLost++; return 0; }
    for (i = 0; i < n; i++)
    {
        GpuVtx *o = &F->v[F->nv + (uint32_t)i];

        *o = p[i];
        fogged(o);
        *needs |= needs_of(o->col, o->ofs);
    }
    for (i = 2; i < n; i++)
    {
        uint16_t *d = &F->idx[F->ni];

        d[0] = (uint16_t)F->nv; d[1] = (uint16_t)(F->nv + (uint32_t)i - 1); d[2] = (uint16_t)(F->nv + (uint32_t)i);
        F->ni += 3;
    }
    F->nv += (uint32_t)n;
    return (uint32_t)(n - 2) * 3;
}

void dd_tris(const DdMat *m, const DdVtx *v, int n, const uint16_t *idx, int ni)
{
    GpuVtx t[64];
    const int place = m->kind <= DD_HOLES ? GPU_LOOSE : GPU_ORDER;
    float zn = 1e9f, zf = -1e9f;
    unsigned needs = 0, out = 15;
    uint32_t first;
    int i, k, mat;

    if (n > 64 || !room(n, ni)) return;
    for (i = 0; i < n; i++)
    {
        GpuVtx *o = &t[i];
        const float x = v[i].x, y = v[i].y, z = v[i].z;

        o->x = x * sM[0][0] + y * sM[1][0] + z * sM[2][0] + sM[3][0];
        o->y = x * sM[0][1] + y * sM[1][1] + z * sM[2][1] + sM[3][1];
        o->z = x * sM[0][2] + y * sM[1][2] + z * sM[2][2] + sM[3][2];
        o->w = x * sM[0][3] + y * sM[1][3] + z * sM[2][3] + sM[3][3];
        o->u = v[i].u; o->v = v[i].v; o->col = v[i].col; o->ofs = v[i].ofs & 0xFFFFFF;
        if (o->w < zn) zn = o->w;
        if (o->w > zf) zf = o->w;
        out &= (unsigned)((o->x > o->w) | (o->x < -o->w) << 1 | (o->y > o->w) << 2 | (o->y < -o->w) << 3);
    }
    if (out || zf < 8.0f) return;       /* off the screen, or behind */
    if ((mat = material(m, place, 1, place == GPU_LOOSE)) < 0) return;
    first = F->ni;
    if (sFogOn && zf > sFogAt[0])
    {
        for (k = 0; k < ZONES; k++) if (zn < sFogAt[k] && zf > sFogAt[k]) break;
        if (k < ZONES)
        {
            uint32_t made = 0;

            for (i = 0; i < ni; i += 3)
            {
                GpuVtx p[3] = { t[idx[i]], t[idx[i + 1]], t[idx[i + 2]] };

                made += pieces(p, 3, 0, &needs);
            }
            if (made) run(mat, place, needs, first, made, zn);
            return;
        }
        for (i = 0; i < n; i++) fogged(&t[i]);
    }
    for (i = 0; i < n; i++) needs |= needs_of(t[i].col, t[i].ofs);
    memcpy(&F->v[F->nv], t, (size_t)n * sizeof(GpuVtx));
    for (i = 0; i < ni; i++) F->idx[F->ni + (uint32_t)i] = (uint16_t)(F->nv + idx[i]);
    F->nv += (uint32_t)n;
    F->ni += (uint32_t)ni;
    run(mat, place, needs, first, (uint32_t)ni, zn);
}

int dd_project(float x, float y, float z, float out[2])
{
    const float cx = x * sM[0][0] + y * sM[1][0] + z * sM[2][0] + sM[3][0], cy = x * sM[0][1] + y * sM[1][1] + z * sM[2][1] + sM[3][1];
    const float cw = x * sM[0][3] + y * sM[1][3] + z * sM[2][3] + sM[3][3];

    if (cw < 1.0f) return 0;
    out[0] = 160.0f + cx / cw * sHalfW;
    out[1] = 120.0f - cy / cw * 120.0f;
    return 1;
}

/* ------------------------------------------------------------------------------------------------ the sky, and pictures */
static float sBg[3];

void dd_background(float r, float g, float b) { sBg[0] = r; sBg[1] = g; sBg[2] = b; }

static void quad(int mat, int place, const GpuVtx q[4])         /* a strip */
{
    uint16_t *d = &F->idx[F->ni];
    const uint32_t b = F->nv;
    unsigned needs = 0;
    int i;

    for (i = 0; i < 4; i++) needs |= needs_of(q[i].col, q[i].ofs);
    memcpy(&F->v[b], q, 4 * sizeof(GpuVtx));
    d[0] = (uint16_t)b; d[1] = d[4] = (uint16_t)(b + 1); d[2] = d[3] = (uint16_t)(b + 2); d[5] = (uint16_t)(b + 3);
    F->nv += 4;
    F->ni += 6;
    run(mat, place, needs, F->ni - 6, 6, 0);
}

void dd_sky(const DdMat *m, const float at[4][5], const uint32_t col[4], const uint32_t ofs[4])
{
    GpuVtx q[4];
    int i, mat;

    if (!room(4, 6) || (mat = material(m, GPU_BACK, 1, 0)) < 0) return;
    for (i = 0; i < 4; i++)
    {
        const float w = 1.0f / at[i][2];

        q[i].x = (at[i][0] - 160.0f) / sHalfW * w; q[i].y = (1.0f - at[i][1] / 120.0f) * w; q[i].z = 0.99999f * w; q[i].w = w;
        q[i].u = at[i][3]; q[i].v = at[i][4]; q[i].col = col[i]; q[i].ofs = ofs ? ofs[i] & 0xFFFFFF : 0;
    }
    quad(mat, GPU_BACK, q);
}

void dd_side(int side) { sShift = (float)side * (sHalfW - 160.0f); }

static void flat(GpuVtx *v, float x, float y, float u, float tv, uint32_t col, uint32_t ofs)
{
    v->x = (x + sShift - 160.0f) / sHalfW; v->y = 1.0f - y / 120.0f; v->z = 0; v->w = 1;
    v->u = u; v->v = tv; v->col = col; v->ofs = ofs & 0xFFFFFF;
}

void dd_pic(const DdMat *m, float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, uint32_t col, uint32_t ofs)
{
    GpuVtx q[4];
    int mat;

    if (!room(4, 6) || (mat = material(m, GPU_ORDER, 0, 0)) < 0) return;
    flat(&q[0], x0, y0, u0, v0, col, ofs);
    flat(&q[1], x1, y0, u1, v0, col, ofs);
    flat(&q[2], x0, y1, u0, v1, col, ofs);
    flat(&q[3], x1, y1, u1, v1, col, ofs);
    quad(mat, GPU_ORDER, q);
}

void dd_box(float x0, float y0, float x1, float y1, uint32_t col, int kind)
{
    const DdMat m = { 0, (uint8_t)kind, 0, 0, 0 };

    dd_pic(&m, x0, y0, x1, y1, 0, 0, 0, 0, col, 0);
}

void dd_poly(const float (*xy)[2], int n, uint32_t col)
{
    const DdMat m = { 0, DD_SEE, 0, 0, 0 };
    const uint32_t b = F->nv, first = F->ni;
    int i, mat;

    if (n < 3 || !room(n, (n - 2) * 3) || (mat = material(&m, GPU_ORDER, 0, 0)) < 0) return;
    for (i = 0; i < n; i++) flat(&F->v[b + (uint32_t)i], xy[i][0], xy[i][1], 0, 0, col, 0);
    for (i = 2; i < n; i++)
    {
        F->idx[F->ni++] = (uint16_t)b; F->idx[F->ni++] = (uint16_t)(b + (uint32_t)i - 1); F->idx[F->ni++] = (uint16_t)(b + (uint32_t)i);
    }
    F->nv += (uint32_t)n;
    run(mat, GPU_ORDER, needs_of(col, 0), first, F->ni - first, 0);
}

void dd_full(uint32_t col, int kind)
{
    const float s = sShift;

    sShift = 0;
    dd_box(160.0f - sHalfW, 0, 160.0f + sHalfW, 240.0f, col, kind);
    sShift = s;
}

/* ------------------------------------------------------------------------------------------------ the end of one */
void dd_show(void)
{
    sPicture++;
    sShift = 0;
    memcpy(F->bg, sBg, sizeof(sBg));
    gpu_frame_put(F);
    gpu_frame_wait();
    F = gpu_frame_get();
}

void dd_shot_take(void) { F->take = 1; }
void dd_shot_melt(float lines) { F->melt = lines / 240.0f; }

void dd_shot_draw(uint32_t col)
{
    const DdMat m = { GPU_TEX_SHOT, DD_SOLID, 0, DD_CLAMP, DD_CLAMP };

    /* (a picture that was drawn into has its first line at the bottom) */
    dd_pic(&m, 160.0f - sHalfW, 0, 160.0f + sHalfW, 240.0f, 0, 1, 1, 0, col, 0);
}
