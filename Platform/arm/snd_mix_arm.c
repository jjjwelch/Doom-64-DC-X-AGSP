/* snd_mix_arm.c -- the game's sounds and its music, mixed for the console: the effects (22050 Hz, unpacked at the start) by up to 32 voices, the music
 * (Ogg Opus, 48000 Hz) from its file, a second ahead, by a thread of its own. */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#include "opus.h"
#include "arm.h"

/* ------------------------------------------------------------------------------------------------ the effects */
#define SOUNDS 128
#define VOICES 32
static struct { int16_t *d; int n; uint32_t step; } sSound[SOUNDS];     /* step: 16.16 of a sample for one of ours */
static int sSounds = 1;
static struct { int sound, loop; uint32_t age; int at; uint32_t frac; float l, r; } sVoice[VOICES];
static uint32_t sAge;
static pthread_mutex_t sMu = PTHREAD_MUTEX_INITIALIZER;

/* Yamaha's ADPCM, as the Dreamcast's sound chip reads it: 4 bits a sample, the low ones first */
static void unpack(const uint8_t *s, int n, int16_t *d)
{
    static const int16_t scale[8] = { 230, 230, 230, 230, 307, 409, 512, 614 };
    int v = 0, step = 127, i;

    for (i = 0; i < n; i++)
    {
        const int c = i & 1 ? s[i >> 1] >> 4 : s[i >> 1] & 15;
        int e = step * (2 * (c & 7) + 1) >> 3;

        if (e > 32767) e = 32767;
        v += c & 8 ? -e : e;
        if (v > 32767) v = 32767;
        if (v < -32768) v = -32768;
        step = step * scale[c & 7] >> 8;
        if (step < 127) step = 127;
        if (step > 24576) step = 24576;
        d[i] = (int16_t)v;
    }
}

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

int mix_load(const uint8_t *w, int size)
{
    int at = 12, rate = 22050, n;

    if (size < 44 || memcmp(w, "RIFF", 4) || sSounds == SOUNDS) return 0;
    while (at + 8 <= size)
    {
        const int len = (int)le32(w + at + 4);

        if (memcmp(w + at, "fmt ", 4) == 0) rate = (int)le32(w + at + 12);
        else if (memcmp(w + at, "data", 4) == 0) break;
        at += 8 + len + (len & 1);
    }
    if (at + 8 > size) return 0;
    n = (int)le32(w + at + 4);
    if (n > size - at - 8) n = size - at - 8;
    sSound[sSounds].d = malloc((size_t)(n * 2 + 1) * 2);
    unpack(w + at + 8, n * 2, sSound[sSounds].d);
    sSound[sSounds].d[n * 2] = 0;
    sSound[sSounds].n = n * 2;
    sSound[sSounds].step = (uint32_t)(((uint64_t)rate << 16) / MIX_RATE);
    return sSounds++;
}

int mix_play(int sound, float left, float right, int loop)
{
    int i, v = 0;

    if (sound <= 0 || sound >= sSounds) return -1;
    pthread_mutex_lock(&sMu);
    for (i = 0; i < VOICES; i++)        /* a free one, or the one that began first */
    {
        if (!sVoice[i].sound) { v = i; break; }
        if (sVoice[i].loop < 0 && (sVoice[v].loop >= 0 || sVoice[i].age < sVoice[v].age)) v = i;
    }
    sVoice[v].sound = sound; sVoice[v].loop = loop; sVoice[v].age = ++sAge; sVoice[v].at = 0; sVoice[v].frac = 0;
    sVoice[v].l = left; sVoice[v].r = right;
    pthread_mutex_unlock(&sMu);
    return v;
}

void mix_stop(int v)
{
    if (v < 0 || v >= VOICES) return;
    pthread_mutex_lock(&sMu);
    sVoice[v].sound = 0;
    pthread_mutex_unlock(&sMu);
}

void mix_stop_all(void)
{
    int i;

    pthread_mutex_lock(&sMu);
    for (i = 0; i < VOICES; i++) if (sVoice[i].loop < 0) sVoice[i].sound = 0;
    pthread_mutex_unlock(&sMu);
}

/* ------------------------------------------------------------------------------------------------ the music */
#define RING 65536                      /* samples of one side: 1.4 s */
static int16_t sRing[RING][2];
static volatile uint32_t sMade, sPlayed;        /* counts, ever */
static volatile float sMusicVol = 1.0f;
static pthread_mutex_t sMusicMu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t sMusicCv = PTHREAD_COND_INITIALIZER;
static char sPath[256];                 /* what is asked for */
static unsigned sAsked;
static int sLoop;
static volatile int sOff;               /* what is in the ring isn't wanted */

typedef struct { FILE *f; uint8_t page[27 + 255 + 255 * 255]; int segs, seg, at; uint8_t pkt[8192]; int len; } Ogg;

static int page(Ogg *o)
{
    int i, n = 0;

    if (fread(o->page, 1, 27, o->f) != 27 || memcmp(o->page, "OggS", 4)) return 0;
    o->segs = o->page[26];
    if (fread(o->page + 27, 1, (size_t)o->segs, o->f) != (size_t)o->segs) return 0;
    for (i = 0; i < o->segs; i++) n += o->page[27 + i];
    if (fread(o->page + 27 + 255, 1, (size_t)n, o->f) != (size_t)n) return 0;
    o->seg = 0;
    o->at = 27 + 255;
    return 1;
}

static int packet(Ogg *o)               /* the next one is in pkt, its length returned; 0 at the end */
{
    o->len = 0;
    for (;;)
    {
        int l;

        if (o->seg == o->segs && !page(o)) return 0;
        if (o->segs == 0) continue;
        l = o->page[27 + o->seg++];
        if (o->len + l <= (int)sizeof(o->pkt)) { memcpy(o->pkt + o->len, o->page + o->at, (size_t)l); o->len += l; }
        o->at += l;
        if (l < 255) return o->len;
    }
}

static void *music_thread(void *arg)
{
    static Ogg o;
    static int16_t pcm[5760 * 2];
    OpusDecoder *dec = NULL;
    unsigned now = 0;
    int skip = 0, loop = 0, err;

    (void)arg;
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), -5);
    dec = opus_decoder_create(MIX_RATE, 2, &err);
    if (!dec) { arm_log("music: no decoder (%d)\n", err); return NULL; }
    for (;;)
    {
        char path[256];
        int n, i, fresh = 0;

        pthread_mutex_lock(&sMusicMu);
        while (now == sAsked && o.f == NULL) pthread_cond_wait(&sMusicCv, &sMusicMu);
        if (now != sAsked) { now = sAsked; snprintf(path, sizeof(path), "%s", sPath); loop = sLoop; fresh = 1; }
        pthread_mutex_unlock(&sMusicMu);
        if (fresh)
        {
            if (o.f) fclose(o.f);
            o.f = NULL;
            pthread_mutex_lock(&sMu);
            if (sOff) { sPlayed = sMade; sOff = 0; }
            pthread_mutex_unlock(&sMu);
            if (!path[0]) continue;
            if ((o.f = fopen(path, "rb")) == NULL) { arm_log("music: no %s\n", path); continue; }
        }
        if (fresh || o.segs < 0)        /* from the beginning */
        {
            rewind(o.f);
            o.segs = o.seg = 0;
            opus_decoder_ctl(dec, OPUS_RESET_STATE);
            if (packet(&o) < 19 || memcmp(o.pkt, "OpusHead", 8) || !packet(&o)) { arm_log("music: %s is not Ogg Opus\n", path); fclose(o.f); o.f = NULL; continue; }
            fseek(o.f, 0, SEEK_SET);
            o.segs = o.seg = 0;
            packet(&o);
            skip = o.pkt[10] | o.pkt[11] << 8;
            packet(&o);
        }
        if (!packet(&o))
        {
            if (loop) o.segs = -1;
            else { fclose(o.f); o.f = NULL; }
            continue;
        }
        n = opus_decode(dec, o.pkt, o.len, pcm, 5760, 0);
        if (n <= 0) continue;
        i = skip < n ? skip : n;
        skip -= i;
        while (i < n)
        {
            uint32_t space = RING - (sMade - __atomic_load_n(&sPlayed, __ATOMIC_ACQUIRE)), at, k;

            if (now != __atomic_load_n(&sAsked, __ATOMIC_ACQUIRE)) break;
            if (space < 2048) { usleep(15000); continue; }
            at = sMade & (RING - 1);
            k = RING - at;
            if (k > space) k = space;
            if (k > (uint32_t)(n - i)) k = (uint32_t)(n - i);
            memcpy(sRing[at], pcm + i * 2, k * 4);
            __atomic_store_n(&sMade, sMade + k, __ATOMIC_RELEASE);
            i += (int)k;
        }
    }
    return NULL;
}

void mix_music(const char *path, int loop)
{
    pthread_mutex_lock(&sMusicMu);
    snprintf(sPath, sizeof(sPath), "%s", path ? path : "");
    sLoop = loop;
    pthread_mutex_lock(&sMu);
    sOff = 1;
    pthread_mutex_unlock(&sMu);
    __atomic_store_n(&sAsked, sAsked + 1, __ATOMIC_RELEASE);
    pthread_cond_signal(&sMusicCv);
    pthread_mutex_unlock(&sMusicMu);
}

void mix_music_volume(float v) { sMusicVol = v; }

void mix_init(void)
{
    pthread_t th;
    pthread_attr_t a;

    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 512 * 1024);
    if (pthread_create(&th, &a, music_thread, NULL) == 0) pthread_detach(th);
}

/* ------------------------------------------------------------------------------------------------ the mix: by the thread that plays it */
void mix_take(int16_t *out, int frames)
{
    static float acc[1024][2];
    static float vol;
    int i, v, c;

    if (frames > 1024) frames = 1024;
    pthread_mutex_lock(&sMu);
    {
        uint32_t have = __atomic_load_n(&sMade, __ATOMIC_ACQUIRE) - sPlayed;
        const float to = sMusicVol, d = (to - vol) / (float)frames;
        const int n = sOff ? 0 : have < (uint32_t)frames ? (int)have : frames;

        for (i = 0; i < n; i++)
        {
            const int16_t *s = sRing[(sPlayed + (uint32_t)i) & (RING - 1)];

            vol += d;
            acc[i][0] = s[0] * vol;
            acc[i][1] = s[1] * vol;
        }
        vol = to;
        for (; i < frames; i++) acc[i][0] = acc[i][1] = 0;
        __atomic_store_n(&sPlayed, sPlayed + (uint32_t)n, __ATOMIC_RELEASE);
    }
    for (v = 0; v < VOICES; v++)
    {
        const int16_t *d;
        int n, at;
        uint32_t f, step;
        float l, r;

        if (!sVoice[v].sound) continue;
        d = sSound[sVoice[v].sound].d; n = sSound[sVoice[v].sound].n; step = sSound[sVoice[v].sound].step;
        at = sVoice[v].at; f = sVoice[v].frac; l = sVoice[v].l; r = sVoice[v].r;
        for (i = 0; i < frames; i++)
        {
            const float s = (float)d[at] + (float)(d[at + 1] - d[at]) * ((float)f * (1.0f / 65536.0f));

            acc[i][0] += s * l;
            acc[i][1] += s * r;
            f += step;
            at += (int)(f >> 16);
            f &= 65535;
            if (at >= n)
            {
                if (sVoice[v].loop < 0) { sVoice[v].sound = 0; break; }
                at = sVoice[v].loop + (at - n);
            }
        }
        sVoice[v].at = at; sVoice[v].frac = f;
    }
    pthread_mutex_unlock(&sMu);
    for (i = 0; i < frames; i++)
        for (c = 0; c < 2; c++)
        {
            const float s = acc[i][c];

            out[i * 2 + c] = (int16_t)(s > 32767.0f ? 32767.0f : s < -32768.0f ? -32768.0f : s);
        }
}
