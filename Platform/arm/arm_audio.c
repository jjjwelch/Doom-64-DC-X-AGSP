/* arm_audio.c -- the console's sound (ALSA): a thread mixes a piece at a time (snd_mix_arm.c) and waits for the device to take it. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include "arm.h"

#define PACKET 256              /* frames mixed at a time: 5.3 ms */
typedef struct snd_pcm snd_pcm_t;
static int (*p_open)(snd_pcm_t **, const char *, int, int);
static int (*p_set_params)(snd_pcm_t *, int, int, unsigned, unsigned, int, unsigned);
static long (*p_writei)(snd_pcm_t *, const void *, unsigned long);
static int (*p_recover)(snd_pcm_t *, int, int);
static int (*p_get_params)(snd_pcm_t *, unsigned long *, unsigned long *);
static snd_pcm_t *sPcm;
static unsigned sRate, sLatency;
static volatile int sStopped;           /* times the device had run out */
static volatile unsigned sHeld;         /* the longest this thread was kept from it, ms */

void arm_audio_report(char *out, int n)
{
    const int stopped = __sync_fetch_and_and(&sStopped, 0);
    const unsigned held = __sync_fetch_and_and(&sHeld, 0);

    out[0] = 0;
    if (stopped) snprintf(out, (size_t)n, "the device ran out %d times; its thread was held up for %u ms at most", stopped, held);
}

static int pcm_open(void)
{
    static const char *const names[] = { "default", "plughw:0,0", "hw:0,0" };
    static int16_t quiet[2048];
    static void *lib;
    unsigned i;

    if (!lib)
    {
        lib = dlopen("libasound.so.2", RTLD_NOW);
        if (!lib) lib = dlopen("libasound.so", RTLD_NOW);
        if (!lib) return -1;
        *(void **)&p_open = dlsym(lib, "snd_pcm_open");
        *(void **)&p_set_params = dlsym(lib, "snd_pcm_set_params");
        *(void **)&p_writei = dlsym(lib, "snd_pcm_writei");
        *(void **)&p_recover = dlsym(lib, "snd_pcm_recover");
        *(void **)&p_get_params = dlsym(lib, "snd_pcm_get_params");
    }
    if (!p_open || !p_set_params || !p_writei || !p_recover) return -1;
    for (i = 0; i < 3; i++)
    {
        snd_pcm_t *h = NULL;
        unsigned long buffer = 0, period = 0;

        if (p_open(&h, names[i], 0, 0) < 0 || h == NULL) { arm_log("audio: cannot open \"%s\"\n", names[i]); continue; }
        if (p_set_params(h, 2 /* S16_LE */, 3 /* interleaved */, 2, sRate, 1, sLatency) < 0) { arm_log("audio: \"%s\" refused %u Hz stereo\n", names[i], sRate); continue; }
        sPcm = h;
        if (p_get_params) p_get_params(h, &buffer, &period);
        arm_log("audio: opened \"%s\" at %u Hz: it holds %lu ms and takes %lu at a time\n", names[i], sRate, buffer * 1000 / sRate, period * 1000 / sRate);
        p_writei(h, quiet, 1024);
        return 0;
    }
    return -1;
}

static void *audio_thread(void *arg)
{
    static int16_t out[PACKET * 2];
    const struct timespec ts = { 0, (long)(PACKET * 1000000000ll / MIX_RATE) };
    uint64_t next = 0, last = 0;
    const int boost = arm_cfg_int("audioprio", -10);

    (void)arg;
    if (boost) setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), boost);
    for (;;)
    {
        long r;

        mix_take(out, PACKET);
        if (!sPcm)
        {
            const uint64_t now = arm_now_ms();

            if (now >= next) { next = now + 1000; pcm_open(); }
            if (!sPcm) { nanosleep(&ts, NULL); continue; }
        }
        {
            const uint64_t now = arm_now_ms();

            if (last && now - last > sHeld) sHeld = (unsigned)(now - last);
        }
        r = p_writei(sPcm, out, PACKET);
        if (r < 0)
        {
            __sync_fetch_and_add(&sStopped, 1);
            p_recover(sPcm, (int)r, 1);
            r = p_writei(sPcm, out, PACKET);
            if (r < 0) p_recover(sPcm, (int)r, 1);
        }
        last = arm_now_ms();
    }
    return NULL;
}

int arm_audio_init(void)
{
    pthread_t th;
    int k;

    sRate = MIX_RATE;
    sLatency = (unsigned)arm_cfg_int("audiolatency", 60) * 1000;
    for (k = 0; k < 3 && pcm_open() != 0; k++) usleep(100000);
    if (!sPcm) arm_log("audio: no ALSA device, trying again while the game runs\n");
    if (pthread_create(&th, NULL, audio_thread, NULL) != 0) return -1;
    pthread_detach(th);
    return 0;
}
