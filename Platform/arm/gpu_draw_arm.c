/* gpu_draw_arm.c -- draws the pictures doom_draw.c describes, on the Mali-400 (OpenGL ES 2), and shows them.
 *
 * What costs time on this chip, and what is done about it:
 *   pixels   opaque triangles near to far (one behind another costs nothing), the sky after them, by shaders that do only what the draw needs: a colour
 *            that is white in every vertex isn't multiplied, fog that is nowhere isn't mixed in, alpha that is 1 isn't blended
 *   memory   the screen is cleared before it is drawn into (or the chip reads back what it held), the depth buffer isn't written out; the picture goes
 *            straight to the screen
 *   the CPU  the triangles of a material are one draw; vertices and indices are sent once a picture
 *   waiting  a thread of its own (doom64.ini renderthread): the game works on the next step while this picture is drawn */
#define _GNU_SOURCE
#include <math.h>
#include <pthread.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <GLES2/gl2.h>
#include "arm.h"
#include "arm_window.h"
#include "gpu_arm.h"

#ifndef GL_DEPTH_COMPONENT24_OES
#define GL_DEPTH_COMPONENT24_OES 0x81A6
#endif
extern void glDiscardFramebufferEXT(GLenum, GLsizei, const GLenum *);

static int sDispW, sDispH;              /* the screen */
static int sPicLines, sPicWide;         /* doom64.ini renderheight, renderwidth */
static int sDiscard, sSwap;
typedef struct Target { GLuint fbo, tex, depth; int w, h; } Target;
static Target sPic;                     /* the picture, when it isn't drawn straight to the screen */
static Target sShot[2];                 /* the last picture, while it melts or fades (gpu_arm.h GPU_TEX_SHOT), by turns */
static int sShotAt;
static GLuint sBlit, sVbo[8], sIbo[8];
static unsigned sBuf;

/* ------------------------------------------------------------------------------------------------ textures, by the game side's numbers */
static GLuint sTex[GPU_MAX_TEX];
static uint8_t sSampler[GPU_MAX_TEX];           /* what is set on it: 1 | filter << 1 | wrap u << 2 | wrap v << 4 */
static uint8_t sMips[GPU_MAX_TEX];              /* it has its smaller copies */
static GLuint sBound[2];
static int sUnit;

static void bind_tex(int unit, GLuint t)
{
    if (sBound[unit] == t) return;
    if (sUnit != unit) { glActiveTexture(GL_TEXTURE0 + unit); sUnit = unit; }
    glBindTexture(GL_TEXTURE_2D, t);
    sBound[unit] = t;
}

static void use_tex(int unit, int32_t n, int filter, int wu, int wv)
{
    static const GLint wrap[4] = { GL_REPEAT, GL_MIRRORED_REPEAT, GL_CLAMP_TO_EDGE, GL_CLAMP_TO_EDGE };
    const uint8_t want = (uint8_t)(1 | filter << 1 | wu << 2 | wv << 4), have = sSampler[n];

    bind_tex(unit, sTex[n]);
    if (have == want) return;
    if (sUnit != unit) { glActiveTexture(GL_TEXTURE0 + unit); sUnit = unit; }
    if (!have || ((have ^ want) & 2))
    {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, sMips[n] ? (filter ? GL_LINEAR_MIPMAP_NEAREST : GL_NEAREST_MIPMAP_NEAREST) : filter ? GL_LINEAR : GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter ? GL_LINEAR : GL_NEAREST);
    }
    if (!have || ((have ^ want) & 12)) glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap[want >> 2 & 3]);
    if (!have || ((have ^ want) & 48)) glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap[want >> 4 & 3]);
    sSampler[n] = want;
}

/* The smaller copies of a texture, for where it is far away. Without them the chip fetches texels from all over it for neighbouring pixels, and waits for
 * the memory: a wide meadow took twice as long as a room. (They don't shimmer either.) What has holes keeps a little more than half of itself at each step,
 * or a grating would dissolve. The texels are given up for it. */
static int smaller(uint8_t *t, int w, int h)
{
    int level, x, y, c, holes = 0;

    if (w < 8 || h < 8 || (w & (w - 1)) || (h & (h - 1))) return 0;
    for (x = 0; x < w * h && !holes; x++) holes = t[x * 4 + 3] != 255;
    for (level = 1; w > 1 || h > 1; level++)
    {
        const int nw = w > 1 ? w / 2 : 1, nh = h > 1 ? h / 2 : 1, dx = w > 1 ? 4 : 0, dy = h > 1 ? w * 4 : 0;
        uint8_t *to = t;

        for (y = 0; y < nh; y++)
        {
            const uint8_t *from = t + y * (h > 1 ? 2 : 1) * w * 4;

            for (x = 0; x < nw; x++, from += dx * 2, to += 4)
            {
                for (c = 0; c < 4; c++) to[c] = (uint8_t)((from[c] + from[c + dx] + from[c + dy] + from[c + dx + dy] + 2) >> 2);
                if (holes) { const int a = to[3] + (to[3] >> 2); to[3] = (uint8_t)(a > 255 ? 255 : a); }
            }
        }
        w = nw; h = nh;
        glTexImage2D(GL_TEXTURE_2D, level, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, t);
    }
    return 1;
}

static void uploads(GpuFrame *f)
{
    uint32_t i;

    for (i = 0; i < f->nup; i++)
    {
        GpuUpload *u = &f->up[i];
        int c;

        if (u->data == NULL)
        {
            if (sBound[0] == sTex[u->tex]) sBound[0] = 0;
            if (sBound[1] == sTex[u->tex]) sBound[1] = 0;
            glDeleteTextures(1, &sTex[u->tex]);
            sTex[u->tex] = 0;
            sSampler[u->tex] = 0;
            continue;
        }
        if (sTex[u->tex] == 0) { glGenTextures(1, &sTex[u->tex]); sSampler[u->tex] = 0; }
        bind_tex(0, sTex[u->tex]);
        if (sUnit != 0) { glActiveTexture(GL_TEXTURE0); sUnit = 0; }
        glTexImage2D(GL_TEXTURE_2D, 0, u->format, u->w, u->h, 0, u->format, u->type, u->data);
        c = u->format == GL_RGBA && u->type == GL_UNSIGNED_BYTE && smaller(u->data, u->w, u->h);
        if (c != sMips[u->tex]) { sMips[u->tex] = (uint8_t)c; sSampler[u->tex] = 0; }
        free(u->data);
        u->data = NULL;
    }
    f->nup = 0;
}

/* ------------------------------------------------------------------------------------------------ shaders */
#define P_TEX   1u              /* a texture, times the vertices' colour */
#define P_NOTA  2u              /* the texel's alpha isn't looked at */
#define P_ALPHA 4u              /* alpha comes out (else 1) */
#define P_TEST  8u              /* below the reference: not drawn */
#define P_WHITE 16u             /* the vertices' colour is white */
#define P_SOLID 32u             /* the vertices' alpha is 1 */
#define P_FOG   64u             /* the fog's colour is mixed in, by the offset's alpha */
#define P_OFS   128u            /* the offset's colour is added */
typedef struct Prog { struct Prog *next; uint32_t key; GLuint id; GLint uFog, uRef; uint32_t fog; float ref; } Prog;
static Prog *sProgs, *sCur;
static int sMediump;

static GLuint compile(GLenum type, const char *src)
{
    GLuint s = glCreateShader(type);
    GLint ok = 0;

    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok)
    {
        char log[512] = "";

        glGetShaderInfoLog(s, sizeof(log) - 1, NULL, log);
        arm_log("gpu: shader: %s\n%s\n", log, src);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

static GLuint link(GLuint v, GLuint f)
{
    GLuint p = glCreateProgram();
    GLint ok = 0;

    glAttachShader(p, v);
    glAttachShader(p, f);
    glBindAttribLocation(p, 0, "aPos");
    glBindAttribLocation(p, 1, "aUV");
    glBindAttribLocation(p, 2, "aCol");
    glBindAttribLocation(p, 3, "aOfs");
    glLinkProgram(p);
    glDeleteShader(v);
    glDeleteShader(f);
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) { arm_log("gpu: a shader program did not link\n"); return 0; }
    return p;
}

/* the same picture from fewer steps */
static uint32_t simplest(uint32_t k)
{
    if (!(k & P_TEX)) k &= P_FOG | P_ALPHA | P_SOLID | P_OFS;
    if (!(k & (P_ALPHA | P_TEST))) k = (k & ~P_SOLID) | (k & P_TEX ? P_NOTA : 0);       /* alpha isn't used at all */
    if ((k & P_NOTA) && (k & P_SOLID)) k &= ~P_TEST;
    return k;
}

static Prog *program(uint32_t key)
{
    Prog *p;
    char vs[700], fs[900], c[96];
    int n, needCol, ofs, alpha;
    const int tex = key & P_TEX, white = (key & P_WHITE) != 0, solid = (key & P_SOLID) != 0;
    GLuint v, f;
    const char *hp = sMediump ? "mediump" : "highp", *a;

    for (p = sProgs; p; p = p->next) if (p->key == key) return p;
    alpha = (key & (P_ALPHA | P_TEST)) != 0;
    snprintf(c, sizeof(c), "%s%s", !tex ? "vCol.rgb" : white ? "t.rgb" : "t.rgb * vCol.rgb", key & P_OFS ? " + vOfs.rgb" : "");
    a = !tex || (key & P_NOTA) ? (solid ? "1.0" : "vCol.a") : solid ? "t.a" : "vCol.a * t.a";
    needCol = strstr(c, "vCol") != NULL || (alpha && strstr(a, "vCol") != NULL);
    ofs = (key & (P_FOG | P_OFS)) != 0;
    n = snprintf(vs, sizeof(vs), "attribute vec4 aPos;\n");
    if (tex) n += snprintf(vs + n, sizeof(vs) - n, "attribute highp vec2 aUV;\nvarying %s vec2 vUV;\n", hp);
    if (needCol) n += snprintf(vs + n, sizeof(vs) - n, "attribute lowp vec4 aCol;\nvarying lowp vec4 vCol;\n");
    if (ofs) n += snprintf(vs + n, sizeof(vs) - n, "attribute lowp vec4 aOfs;\nvarying lowp vec4 vOfs;\n");
    snprintf(vs + n, sizeof(vs) - n, "void main() {\n gl_Position = aPos;\n%s%s%s}\n", tex ? " vUV = aUV;\n" : "", needCol ? " vCol = aCol;\n" : "", ofs ? " vOfs = aOfs;\n" : "");
    n = snprintf(fs, sizeof(fs), "precision mediump float;\n");
    if (tex) n += snprintf(fs + n, sizeof(fs) - n, "varying %s vec2 vUV;\nuniform sampler2D uTex;\n", hp);
    if (needCol) n += snprintf(fs + n, sizeof(fs) - n, "varying lowp vec4 vCol;\n");
    if (ofs) n += snprintf(fs + n, sizeof(fs) - n, "varying lowp vec4 vOfs;\n");
    if (key & P_FOG) n += snprintf(fs + n, sizeof(fs) - n, "uniform lowp vec3 uFog;\n");
    if (key & P_TEST) n += snprintf(fs + n, sizeof(fs) - n, "uniform mediump float uRef;\n");
    n += snprintf(fs + n, sizeof(fs) - n, "void main() {\n");
    if (tex) n += snprintf(fs + n, sizeof(fs) - n, " vec4 t = texture2D(uTex, vUV);\n");
    if (alpha) n += snprintf(fs + n, sizeof(fs) - n, " float a = %s;\n", a);
    if (key & P_TEST) n += snprintf(fs + n, sizeof(fs) - n, " if (a < uRef) discard;\n");
    if (key & P_FOG) snprintf(fs + n, sizeof(fs) - n, " gl_FragColor = vec4(mix(%s, uFog, vOfs.a), %s);\n}\n", c, key & P_ALPHA ? "a" : "1.0");
    else snprintf(fs + n, sizeof(fs) - n, " gl_FragColor = vec4(%s, %s);\n}\n", c, key & P_ALPHA ? "a" : "1.0");
    v = compile(GL_VERTEX_SHADER, vs);
    f = compile(GL_FRAGMENT_SHADER, fs);
    if ((!v || !f) && !sMediump && tex) { arm_log("gpu: no highp texture coordinates here, mediump then\n"); sMediump = 1; return program(key); }
    p = calloc(1, sizeof(*p));
    p->key = key;
    p->id = v && f ? link(v, f) : 0;
    glUseProgram(p->id);
    sCur = p;
    if (tex) glUniform1i(glGetUniformLocation(p->id, "uTex"), 0);
    p->uFog = glGetUniformLocation(p->id, "uFog");
    p->uRef = glGetUniformLocation(p->id, "uRef");
    p->fog = 0xFFFFFFFFu;
    p->ref = -1.0f;
    p->next = sProgs;
    sProgs = p;
    return p;
}

/* what the levels and the menus use, built at the start: doom64.log names one that isn't here */
static const uint16_t kProgs[] = {
#include "gpu_programs.inc"
};

/* ------------------------------------------------------------------------------------------------ targets */
static int target(Target *t, int w, int h)
{
    int k;

    if (t->tex && t->w == w && t->h == h) return 0;
    if (!t->tex) { glGenFramebuffers(1, &t->fbo); glGenRenderbuffers(1, &t->depth); glGenTextures(1, &t->tex); }
    bind_tex(0, t->tex);
    if (sUnit != 0) { glActiveTexture(GL_TEXTURE0); sUnit = 0; }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    for (k = 0; k < 2; k++)
    {
        glBindRenderbuffer(GL_RENDERBUFFER, t->depth);
        glRenderbufferStorage(GL_RENDERBUFFER, k ? GL_DEPTH_COMPONENT16 : GL_DEPTH_COMPONENT24_OES, w, h);
        while (glGetError() != GL_NO_ERROR) {}
        glBindFramebuffer(GL_FRAMEBUFFER, t->fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t->tex, 0);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, t->depth);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE)
        {
            t->w = w; t->h = h;
            arm_log("gpu: a %dx%d picture to draw into, %d-bit depth\n", w, h, k ? 16 : 24);
            return 0;
        }
    }
    arm_log("gpu: no %dx%d picture to draw into\n", w, h);
    t->w = 0;
    return -1;
}

/* a texture over all of what is drawn into */
static void whole(GLuint prog, GLuint tex)
{
    static const float quad[16] = { -1, -1, 0, 0, 1, -1, 1, 0, -1, 1, 0, 1, 1, 1, 1, 1 };

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glUseProgram(prog);
    bind_tex(0, tex);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glDisableVertexAttribArray(1);
    glDisableVertexAttribArray(2);
    glDisableVertexAttribArray(3);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 16, quad);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

/* ------------------------------------------------------------------------------------------------ the state */
static struct { int test, write, blend; } sGl;
static int sPicW, sPicH;                /* the picture's size as it is drawn */

static void gl_forget(void)
{
    sGl.test = sGl.write = sGl.blend = -1;
    sCur = NULL;
}

static void set_state(const GpuMat *m, int blend)
{
    if (sGl.test != m->test) { glDepthFunc(m->test ? GL_LEQUAL : GL_ALWAYS); sGl.test = m->test; }
    if (sGl.write != m->write) { glDepthMask(m->write ? GL_TRUE : GL_FALSE); sGl.write = m->write; }
    if (sGl.blend != blend)
    {
        if (blend) { glEnable(GL_BLEND); glBlendFunc(blend == 2 ? GL_ONE : GL_SRC_ALPHA, blend == 2 ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA); }
        else glDisable(GL_BLEND);
        sGl.blend = blend;
    }
}

static void draw(const GpuMat *m, unsigned needs, uint32_t first, uint32_t count)
{
    uint32_t k = 0;
    int blend = m->list == GPU_BLENDED ? 1 : m->list == GPU_ADDED ? 2 : 0;
    Prog *p;

    if (m->textured) k |= P_TEX;
    if (m->nota) k |= P_NOTA;
    if (needs & GPU_FOGGED) k |= P_FOG;
    if (needs & GPU_OFFSET) k |= P_OFS;
    if (m->ref) k |= P_TEST;
    if (!(needs & GPU_TINTED)) k |= P_WHITE;
    if (!(needs & GPU_FAINT)) k |= P_SOLID;
    /* blended with an alpha that is 1 everywhere: just drawn */
    if (blend == 1 && (k & P_SOLID) && (!m->textured || m->nota)) blend = 0;
    if (blend == 1) k |= P_ALPHA;
    k = simplest(k);
    set_state(m, blend);
    p = sCur;
    if (p == NULL || p->key != k)
    {
        for (p = sProgs; p && p->key != k; p = p->next) {}
        if (p == NULL)
        {
            p = program(k);
            arm_log("gpu: shader %u built during play\n", (unsigned)k);
        }
        glUseProgram(p->id);
        sCur = p;
    }
    if ((k & P_FOG) && p->fog != m->fogCol)
    {
        p->fog = m->fogCol;
        glUniform3f(p->uFog, (float)(p->fog & 255) / 255.0f, (float)(p->fog >> 8 & 255) / 255.0f, (float)(p->fog >> 16 & 255) / 255.0f);
    }
    if ((k & P_TEST) && p->ref != m->ref) { p->ref = m->ref; glUniform1f(p->uRef, p->ref / 255.0f); }
    if (m->textured) use_tex(0, m->tex, m->filter, m->wu, m->wv);
    glDrawElements(GL_TRIANGLES, (GLsizei)count, GL_UNSIGNED_SHORT, (const void *)(uintptr_t)(first * 2));
}

/* ------------------------------------------------------------------------------------------------ a picture */
typedef struct Group { uint16_t mat; uint8_t place, list, needs; float z; uint32_t count, first, no; } Group;
static Group *sGroup;
static uint32_t *sOf;           /* the group a run is in */
static uint16_t *sIdx;

static int group_cmp(const void *pa, const void *pb)
{
    const Group *a = pa, *b = pb;

    if (a->place != b->place) return a->place < b->place ? -1 : 1;
    if (a->place != GPU_LOOSE) return a->no < b->no ? -1 : 1;
    if (a->list != b->list) return a->list < b->list ? -1 : 1;
    if (a->z != b->z) return a->z < b->z ? -1 : 1;          /* near before far */
    return a->no < b->no ? -1 : 1;
}

/* all of a picture's triangles, into one place */
static void pass(const GpuFrame *f, GLuint fbo, uint32_t ng)
{
    uint32_t i;

    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glDepthMask(GL_TRUE);
    glClearDepthf(1.0f);
    glViewport(0, 0, sPicW, sPicH);
    glClearColor(f->bg[0], f->bg[1], f->bg[2], 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    gl_forget();
    glEnable(GL_DEPTH_TEST);
    for (i = 0; i < ng; i++) if (sGroup[i].count) draw(&f->mat[sGroup[i].mat], sGroup[i].needs, sGroup[i].first, sGroup[i].count);
    if (sDiscard && fbo)                /* the depth isn't needed again: it needn't be written to memory */
    {
        static const GLenum what = GL_DEPTH_ATTACHMENT;

        glDiscardFramebufferEXT(GL_FRAMEBUFFER, 1, &what);
    }
}

/* the triangles of a picture, sorted and sent; the number of groups */
static uint32_t gather(const GpuFrame *f)
{
    static uint16_t last[GPU_MAX_MATS][16];
    uint32_t i, ng = 0, ni = 0;

    /* the runs of a material together, where the order doesn't matter; the others only when they follow each other */
    memset(last, 0xFF, f->nmat * sizeof(last[0]));
    for (i = 0; i < f->nrun; i++)
    {
        const GpuRun *r = &f->run[i];
        uint16_t *const had = &last[r->mat][r->place == GPU_LOOSE ? r->needs & 15 : 0];
        uint32_t g = *had;

        if (g == 0xFFFF || sGroup[g].place != r->place || (r->place != GPU_LOOSE && g != ng - 1))
        {
            g = ng++;
            *had = (uint16_t)g;
            sGroup[g].mat = r->mat; sGroup[g].place = r->place; sGroup[g].list = f->mat[r->mat].list;
            sGroup[g].count = 0; sGroup[g].no = g; sGroup[g].needs = 0;
        }
        sGroup[g].z = -(float)i;                /* the levels come from the far end to the near one, exactly so: the later, the nearer */
        sGroup[g].count += r->count;
        sGroup[g].needs |= r->needs;
        sOf[i] = g;
    }
    if (ng > 1) qsort(sGroup, ng, sizeof(Group), group_cmp);
    {
        static uint32_t at[GPU_MAX_RUNS];

        for (i = 0; i < ng; i++) { at[sGroup[i].no] = ni; sGroup[i].first = ni; ni += sGroup[i].count; }
        for (i = f->nrun; i-- > 0;)             /* the near ones of a material first, too */
        {
            const GpuRun *r = &f->run[i];
            const uint16_t *from = &f->idx[r->first];
            uint16_t *to = &sIdx[at[sOf[i]]];
            uint32_t k;

            if (r->place != GPU_LOOSE) continue;
            for (k = r->count; k >= 3; to += 3) { k -= 3; to[0] = from[k]; to[1] = from[k + 1]; to[2] = from[k + 2]; }
            at[sOf[i]] += r->count;
        }
        for (i = 0; i < f->nrun; i++)
        {
            if (f->run[i].place == GPU_LOOSE) continue;
            memcpy(&sIdx[at[sOf[i]]], &f->idx[f->run[i].first], f->run[i].count * 2);
            at[sOf[i]] += f->run[i].count;
        }
    }

    if (ni > 0)
    {
        sBuf = (sBuf + 1) & 7;
        glBindBuffer(GL_ARRAY_BUFFER, sVbo[sBuf]);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(f->nv * sizeof(GpuVtx)), f->v, GL_STREAM_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, sIbo[sBuf]);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)(ni * 2), sIdx, GL_STREAM_DRAW);
        glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, sizeof(GpuVtx), (const void *)offsetof(GpuVtx, x));
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(GpuVtx), (const void *)offsetof(GpuVtx, u));
        glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(GpuVtx), (const void *)offsetof(GpuVtx, col));
        glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(GpuVtx), (const void *)offsetof(GpuVtx, ofs));
        glEnableVertexAttribArray(1);
        glEnableVertexAttribArray(2);
        glEnableVertexAttribArray(3);
    }
    return ng;
}

/* one step of the melting: the picture, and itself a little further down over it, faintly and redder */
static void melt(float down)
{
    static GLuint prog;
    static GLint uCol;
    const Target *from = &sShot[sShotAt], *to = &sShot[sShotAt ^ 1];
    const float d = down * 2.0f;
    const float q[2][16] = { { -1, -1, 0, 0, 1, -1, 1, 0, -1, 1, 0, 1, 1, 1, 1, 1 }, { -1, -1 - d, 0, 0, 1, -1 - d, 1, 0, -1, 1 - d, 0, 1, 1, 1 - d, 1, 1 } };
    int k;

    if (!prog)
    {
        prog = link(compile(GL_VERTEX_SHADER, "attribute vec4 aPos; varying mediump vec2 vUV;\nvoid main() { gl_Position = vec4(aPos.xy, 0.0, 1.0); vUV = aPos.zw; }\n"),
                    compile(GL_FRAGMENT_SHADER, "precision mediump float; varying mediump vec2 vUV; uniform sampler2D uTex; uniform vec4 uCol;\nvoid main() { gl_FragColor = vec4(texture2D(uTex, vUV).rgb + vec3(uCol.r, 0.0, 0.0), uCol.a); }\n"));
        glUseProgram(prog);
        glUniform1i(glGetUniformLocation(prog, "uTex"), 0);
        uCol = glGetUniformLocation(prog, "uCol");
    }
    glBindFramebuffer(GL_FRAMEBUFFER, to->fbo);
    glViewport(0, 0, to->w, to->h);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glDisable(GL_DEPTH_TEST);
    glUseProgram(prog);
    bind_tex(0, from->tex);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glDisableVertexAttribArray(1);
    glDisableVertexAttribArray(2);
    glDisableVertexAttribArray(3);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    for (k = 0; k < 2; k++)
    {
        if (k) glEnable(GL_BLEND); else glDisable(GL_BLEND);
        glUniform4f(uCol, k ? 15.0f / 255.0f : 0.0f, 0.0f, 0.0f, k ? 54.0f / 255.0f : 1.0f);
        glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 16, q[k]);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    sShotAt ^= 1;
}

static const GpuFrame *sBefore;         /* the last picture: its triangles are still there */

static void draw_frame(GpuFrame *f)
{
    uint32_t ng;
    GLuint fbo = 0;
    int direct;

    sPicH = sPicLines > 0 && sPicLines < sDispH ? sPicLines : sDispH;
    sPicW = sPicWide > 0 && sPicWide < sDispW ? sPicWide : sPicH == sDispH ? sDispW : (int)((long)sDispW * sPicH / sDispH) & ~1;
    if (f->take && sBefore && target(&sShot[0], sPicW, sPicH) == 0 && target(&sShot[1], sPicW, sPicH) == 0)
    {
        sShotAt = 0;
        pass(sBefore, sShot[0].fbo, gather(sBefore));
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    uploads(f);
    if (f->melt > 0 && sShot[0].w && sShot[1].w) melt(f->melt);
    sTex[GPU_TEX_SHOT] = sShot[sShotAt].tex;
    sSampler[GPU_TEX_SHOT] = 0;
    sBound[0] = 0;
    direct = sPicW == sDispW && sPicH == sDispH;
    if (!direct)
    {
        if (target(&sPic, sPicW, sPicH) == 0) fbo = sPic.fbo;
        else { direct = 1; sPicW = sDispW; sPicH = sDispH; }
    }
    ng = gather(f);
    pass(f, fbo, ng);
    sBefore = f;
    if (!direct)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, sDispW, sDispH);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);     /* (or the chip reads back what the screen's buffer held) */
        whole(sBlit, sPic.tex);
    }
}

/* ------------------------------------------------------------------------------------------------ start, and the frames' way round */
#define FRAMES 3
static GpuFrame sFrame[FRAMES];
static int sThreaded;
static pthread_mutex_t sMu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t sCv = PTHREAD_COND_INITIALIZER;
static uint32_t sPut, sTaken, sDone;            /* pictures handed in / begun / finished with */
static double sDrawMs, sSwapMs, sWaitMs;
static uint32_t sPicN;

static double now_ms(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

static int gl_start(void)
{
    const char *e;
    unsigned i;
    double t0 = now_ms();

    sGroup = malloc(sizeof(Group) * GPU_MAX_RUNS);
    sOf = malloc(4 * GPU_MAX_RUNS);
    sIdx = malloc(2 * GPU_MAX_IDX);
    if (!sGroup || !sOf || !sIdx) return -1;
    arm_log("gpu: %s | %s\n", (const char *)glGetString(GL_VERSION), (const char *)glGetString(GL_RENDERER));
    e = (const char *)glGetString(GL_EXTENSIONS);
    sDiscard = e && strstr(e, "GL_EXT_discard_framebuffer") && arm_cfg_int("discard", 1);
    glDisable(GL_DITHER);
    glDisable(GL_CULL_FACE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnableVertexAttribArray(0);
    glGenBuffers(8, sVbo);
    glGenBuffers(8, sIbo);
    {
        static const char *vs = "attribute vec4 aPos; varying mediump vec2 vUV;\nvoid main() { gl_Position = vec4(aPos.xy, 0.0, 1.0); vUV = aPos.zw; }\n";
        GLuint f = compile(GL_FRAGMENT_SHADER, "precision mediump float; varying mediump vec2 vUV; uniform sampler2D uTex;\nvoid main() { gl_FragColor = vec4(texture2D(uTex, vUV).rgb, 1.0); }\n");

        if (!f) return -1;
        sBlit = link(compile(GL_VERTEX_SHADER, vs), f);
        glUseProgram(sBlit);
        glUniform1i(glGetUniformLocation(sBlit, "uTex"), 0);
    }
    for (i = 0; i < sizeof(kProgs) / sizeof(kProgs[0]); i++) if (kProgs[i] != 0xFFFF) program(kProgs[i]);
    arm_log("gpu: %d lines (0: the screen's) on %dx%d, %u shaders built in %.0f ms%s\n", sPicLines, sDispW, sDispH, (unsigned)i, now_ms() - t0, sThreaded ? ", on a thread of its own" : "");
    return 0;
}

static void show(GpuFrame *f)
{
    double t0 = now_ms(), t1, t2;

    draw_frame(f);
    t1 = now_ms();
    arm_window_swap();
    t2 = now_ms();
    if (sSwap && t2 - t1 > 1.0) arm_display_beat(t2 * 1e3);     /* it waited for the display: this is one of its beats */
    pthread_mutex_lock(&sMu);
    sDrawMs += t1 - t0; sSwapMs += t2 - t1; sPicN++;
    pthread_mutex_unlock(&sMu);
}

static void *draw_thread(void *arg)
{
    (void)arg;
    arm_window_own();
    if (gl_start() != 0) { arm_log("gpu: the renderer did not start\n"); arm_exit_now(); }
    for (;;)
    {
        GpuFrame *f;

        pthread_mutex_lock(&sMu);
        while (sTaken == sPut)
        {
            struct timespec ts;

            clock_gettime(CLOCK_REALTIME, &ts);
            ts.tv_nsec += 50000000;
            if (ts.tv_nsec >= 1000000000) { ts.tv_nsec -= 1000000000; ts.tv_sec++; }
            pthread_cond_timedwait(&sCv, &sMu, &ts);
            if (sTaken == sPut) { pthread_mutex_unlock(&sMu); arm_window_quit_check(); pthread_mutex_lock(&sMu); }
        }
        f = &sFrame[sTaken % FRAMES];
        sTaken++;
        pthread_mutex_unlock(&sMu);
        arm_window_quit_check();
        show(f);
        pthread_mutex_lock(&sMu);
        sDone++;
        pthread_cond_broadcast(&sCv);
        pthread_mutex_unlock(&sMu);
    }
    return NULL;
}

int gpu_draw_start(void)
{
    int k;

    for (k = 0; k < FRAMES; k++)
    {
        GpuFrame *f = &sFrame[k];

        f->v = malloc(sizeof(GpuVtx) * GPU_MAX_VERTS);
        f->idx = malloc(2 * GPU_MAX_IDX);
        f->run = malloc(sizeof(GpuRun) * GPU_MAX_RUNS);
        f->mat = malloc(sizeof(GpuMat) * GPU_MAX_MATS);
        if (!f->v || !f->idx || !f->run || !f->mat) return -1;
    }
    if (arm_window_open(&sDispW, &sDispH) != 0) return -1;
    sPicLines = arm_cfg_int("renderheight", 720);
    if (sPicLines < 120 || sPicLines > sDispH) sPicLines = 0;
    sPicWide = arm_cfg_int("renderwidth", 0);
    if (sPicWide < 160) sPicWide = 0;
    sSwap = !arm_cfg_int("novsync", 0);
    sThreaded = arm_cfg_int("renderthread", 1);
    arm_window_loading();
    if (sThreaded)
    {
        pthread_t th;
        pthread_attr_t a;

        pthread_attr_init(&a);
        pthread_attr_setstacksize(&a, 512 * 1024);
        arm_window_release();
        if (pthread_create(&th, &a, draw_thread, NULL) == 0) { pthread_detach(th); return 0; }
        sThreaded = 0;
    }
    arm_window_own();
    return gl_start();
}

GpuFrame *gpu_frame_get(void)
{
    GpuFrame *f = &sFrame[sPut % FRAMES];

    if (sThreaded)
    {
        pthread_mutex_lock(&sMu);
        while (sPut - sDone >= FRAMES) pthread_cond_wait(&sCv, &sMu);
        pthread_mutex_unlock(&sMu);
    }
    f->nv = f->ni = f->nrun = f->nmat = 0;
    f->take = 0;
    f->melt = 0;
    return f;
}

void gpu_frame_put(GpuFrame *f)
{
    if (!sThreaded) { arm_window_quit_check(); show(f); sPut++; return; }
    pthread_mutex_lock(&sMu);
    sPut++;
    pthread_cond_broadcast(&sCv);
    pthread_mutex_unlock(&sMu);
}

/* One picture may be waiting or being drawn while the game makes the next: no more, or what the pad does would show later */
void gpu_frame_wait(void)
{
    double t0;

    if (!sThreaded) return;
    t0 = now_ms();
    pthread_mutex_lock(&sMu);
    while (sPut - sDone >= 2) pthread_cond_wait(&sCv, &sMu);
    pthread_mutex_unlock(&sMu);
    sWaitMs += now_ms() - t0;
}

void gpu_screen(int *w, int *h) { *w = sDispW; *h = sDispH; }

/* for the log, every ten seconds: per picture, drawing it / showing it / the game waiting */
void gpu_perf(double *draw, double *swap, double *wait, unsigned *pics)
{
    pthread_mutex_lock(&sMu);
    {
        const double n = sPicN ? sPicN : 1;

        *draw = sDrawMs / n; *swap = sSwapMs / n; *wait = sWaitMs / n; *pics = sPicN;
        sDrawMs = sSwapMs = sWaitMs = 0;
        sPicN = 0;
    }
    pthread_mutex_unlock(&sMu);
}
