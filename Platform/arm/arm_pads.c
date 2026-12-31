/* arm_pads.c -- the console's pads (SDL) as one with two sticks: Doom has one player, and whichever pad is picked up plays.
 *
 * Which pad button is which of the game's comes from buttons.txt (arm_padmap.h; the AGSP Game Tool's Controls tab writes it), or from the built-in layout,
 * which is the same text. */
#define _GNU_SOURCE
#include <SDL2/SDL.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "arm.h"

#define MAXSRC 8
#define STICK_MAX 127
#define DEAD 7000               /* of the pad's stick's 32767, round the centre */

typedef struct {
    SDL_JoystickID id;
    SDL_GameController *gc;
    SDL_Joystick *js;
    int stock;
    int kind;                   /* K_CONSOLE, K_PS4 or K_PAD: the buttons.txt section */
    int idx;                    /* SDL's device index (for the log) */
    uint32_t prev;
} Src;

static Src sSrc[MAXSRC];
static int sSrcN, sSeen = -1;

#include "arm_padmap.h"

static int is_stock(int idx)
{
    const char *n = SDL_JoystickNameForIndex(idx);

    return (n && (strstr(n, "ShanWan") || strstr(n, "Shanwan") || strstr(n, "SHANWAN"))) || SDL_JoystickGetDeviceVendor(idx) == 0x20bc;
}

static void rescan(void)
{
    int i, pass, n = SDL_NumJoysticks();

    if (!sMapsLoaded) load_maps();
    for (i = 0; i < sSrcN; i++)
    {
        if (sSrc[i].gc) SDL_GameControllerClose(sSrc[i].gc);
        else if (sSrc[i].js) SDL_JoystickClose(sSrc[i].js);
    }
    sSrcN = 0;
    for (pass = 0; pass < 2; pass++)
        for (i = 0; i < n && sSrcN < MAXSRC; i++)
        {
            Src *s = &sSrc[sSrcN];

            if (is_stock(i) != pass) continue;
            memset(s, 0, sizeof(*s));
            s->stock = pass;
            s->idx = i;
            s->kind = pass ? K_CONSOLE : SDL_JoystickGetDeviceVendor(i) == 0x054c ? K_PS4 : K_PAD;
            if (SDL_IsGameController(i)) s->gc = SDL_GameControllerOpen(i);
            /* The built-in layout reads a PlayStation pad by SDL's names, as every other; only a buttons.txt speaks its raw button numbers. */
            if (s->kind == K_PS4 && s->gc && !sHaveButtonsFile) s->kind = K_PAD;
            s->js = s->gc ? SDL_GameControllerGetJoystick(s->gc) : SDL_JoystickOpen(i);
            if (!s->js) continue;
            s->id = SDL_JoystickInstanceID(s->js);
            sSrcN++;
        }
    if (sSeen != n)
    {
        for (i = 0; i < n; i++)
            arm_log("pad: #%d \"%s\" %04x:%04x is a gamecontroller: %d (%s)\n", i, SDL_JoystickNameForIndex(i) ? SDL_JoystickNameForIndex(i) : "?",
                    SDL_JoystickGetDeviceVendor(i), SDL_JoystickGetDeviceProduct(i), SDL_IsGameController(i) ? 1 : 0,
                    is_stock(i) ? "[console]" : SDL_JoystickGetDeviceVendor(i) == 0x054c ? "[ps4]" : "[pad]");
        for (i = 0; i < sSrcN; i++) arm_log("pad: player %d is #%d\n", i + 1, sSrc[i].idx);
        sSeen = n;
    }
}

/* a joystick's state is only current after its event pump: once a millisecond at most, the game asks several times a picture */
static void poll(void)
{
    static uint64_t lastCheck, lastPump;
    const uint64_t now = arm_now_ms();

    if (now != lastPump)
    {
        lastPump = now;
        SDL_PumpEvents();
        SDL_JoystickUpdate();
        SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);         /* the state is read directly; nothing else takes them */
    }
    if (sSeen < 0 || (now - lastCheck > 1000 && SDL_NumJoysticks() != sSeen)) { lastCheck = now; rescan(); }
}

void arm_pads_init(void) { poll(); }

/* -32768..32767 with a dead zone, to -127..127 */
static int axis(int v)
{
    int m = v < 0 ? -v : v;

    if (m <= DEAD) return 0;
    m = (m - DEAD) * STICK_MAX / (32767 - DEAD);
    if (m > STICK_MAX) m = STICK_MAX;
    return v < 0 ? -m : m;
}

static void further(int *a, int b) { if (abs(b) > abs(*a)) *a = b; }

void arm_pad_read(ArmPad *p)
{
    int i, a, x, y;

    memset(p, 0, sizeof(*p));
    poll();
    for (i = 0; i < sSrcN; i++)
    {
        Src *s = &sSrc[i];
        const Map *m = &sMap[s->kind];

        log_presses(s);
        for (a = 0; a < NACT; a++) if (list_down(s, &m->act[a])) p->held |= sActs[a].mask;
        if (s->gc && SDL_GameControllerGetButton(s->gc, SDL_CONTROLLER_BUTTON_GUIDE)) { extern volatile uint64_t arm_pad_guide_ms; arm_pad_guide_ms = arm_now_ms(); }
        src_stick(s, m->stick, &x, &y);
        further(&p->lx, axis(x));
        further(&p->ly, axis(y));
        src_stick(s, m->stick2, &x, &y);
        further(&p->rx, axis(x));
        further(&p->ry, axis(y));
    }
}

void arm_pad_rumble(int strength, int ms)
{
    const Uint16 k = (Uint16)(strength <= 0 ? 0 : strength >= 7 ? 65535 : strength * 9362);
    int i;

    for (i = 0; i < sSrcN; i++) if (sSrc[i].js && !sSrc[i].stock) SDL_JoystickRumble(sSrc[i].js, k, k, (Uint32)ms);
}
