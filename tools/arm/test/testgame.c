/* testgame.c -- the game's side of the test build (see testsdl.c):
 *   SB_MAP=n        straight into that level (1-33, 41-49), SB_SKILL (0-4); again and again, SB_MAPS=n: that many levels, one after another
 *   SB_POS="x y a"  the player is put there (map units, degrees) at picture SB_AT (default 10), and SB_HOLD=1: kept there
 *   SB_GOD=1        nothing hurts; SB_ARMS=1: every weapon, SB_GUN=n: that one in hand; SB_WALK=1: walks about by itself, firing
 *   SB_DEMO=n       that demo (1-4)
 *   SB_TOUR=n       the player is put at one thing of the level after another, n pictures each
 *   SB_DO=n:WHAT    at that picture: done (the level's end), toN (on to level N), map / lines (the automap), flash, die
 *   SB_PCM=file     no device; the sound that belongs to each picture goes there (48000 Hz, stereo, 16 bits) */
#include "doomdef.h"
#include "p_local.h"
#include "r_local.h"
#include "st_main.h"
#include "arm.h"
extern int gTestSwaps;
static int env(const char *n, int def) { const char *p = getenv(n); return p ? (int)strtol(p, 0, 0) : def; }
int T_audio_init(void) { return getenv("SB_PCM") ? 0 : arm_audio_init(); }
extern int D_RunDemo(char *name, skill_t skill, int map);
extern void R_ShowNotice(const uint8_t *px, int pictures);
extern void D_SplashScreen(void);
void T_notice(const uint8_t *px, int n) { R_ShowNotice(px, env("SB_NOTICE", 3)); }
static int first;
void T_splash(void)
{
	static const int demoskill[5] = { 0, sk_medium, sk_medium, sk_medium, sk_medium }, demomap[5] = { 0, 3, 9, 17, 32 };
	int i, d = env("SB_DEMO", 0);

	if (!getenv("SB_MAP") && !d) { first = 1; D_SplashScreen(); return; }
	M_ResetSettings(&menu_settings);
	menu_settings.Quality = global_render_state.quality = env("SB_QUALITY", 1);
	menu_settings.Interpolate = env("SB_LERP", menu_settings.Interpolate);
	P_RefreshBrightness();
	first = gTestSwaps;
	if (d) { char n[16]; sprintf(n, "DEMO%dLMP", d); if (env("SB_KEYS", 0)) { static int b[8192]; int k; W_ReadLump(W_GetNumForName(n), b, dec_d64); for (k = 0; k < 4000; k++) b[k] = __builtin_bswap32(b[k]); for (k = 0; k < 14; k++) printf("KEYS config %d: %08x\n", k, b[k]); for (k = 14; k < 4000 && !(b[k] & PAD_START); k++) ; printf("KEYS start at %d\n", k - 14); } D_RunDemo(n, demoskill[d], demomap[d]); arm_exit_now(); }
	for (i = 0; i < env("SB_MAPS", 1); i++) { in_menu = 0; startmap = env("SB_MAP", 1) + i; G_InitNew(env("SB_SKILL", 2), startmap, gt_single); G_RunGame(); }
	arm_exit_now();
}
static void act(void)
{
	const char *p = getenv("SB_POS"), *w; int at = gTestSwaps - first, x, y, a, n; player_t *pl = &players[0];
	if (!pl->mo || !first) return;
	if (env("SB_GOD", 0)) pl->cheats |= CF_GODMODE;
	if (env("SB_ARMS", 0) && at >= 5 && at < 9) { for (n = 0; n < NUMWEAPONS; n++) pl->weaponowned[n] = 1; for (n = 0; n < NUMAMMO; n++) pl->ammo[n] = pl->maxammo[n]; }
	if (getenv("SB_GUN") && at >= 6 && at < 10) pl->pendingweapon = env("SB_GUN", 2);
	if (p && (at == env("SB_AT", 10) || (env("SB_HOLD", 0) && at > env("SB_AT", 10))) && sscanf(p, "%d %d %d", &x, &y, &a) == 3) {
		mobj_t *m = pl->mo;
		P_UnsetThingPosition(m);
		m->x = m->old_x = x << 16; m->y = m->old_y = y << 16; m->angle = (unsigned)((long long)a * 4294967296ll / 360);
		P_SetThingPosition(m);
		m->floorz = m->subsector->sector->floorheight; m->ceilingz = m->subsector->sector->ceilingheight; m->z = m->old_z = m->floorz; pl->viewz = m->z + pl->viewheight;
	}
	if (env("SB_TOUR", 0) && at > 10 && at % env("SB_TOUR", 30) == 0) {
		static mobj_t *t; mobj_t *m = pl->mo, *o;
		for (o = mobjhead.next; o != &mobjhead && o != t; o = o->next) ;	/* (gone in between: from the start again) */
		t = o == &mobjhead ? mobjhead.next : o->next; if (t == &mobjhead) t = mobjhead.next;
		if (t != m) {
			P_UnsetThingPosition(m); m->x = m->old_x = t->x; m->y = m->old_y = t->y; m->angle = (unsigned)at * 987654321u; m->momx = m->momy = 0; P_SetThingPosition(m);
			m->floorz = m->subsector->sector->floorheight; m->ceilingz = m->subsector->sector->ceilingheight; m->z = m->old_z = m->floorz; pl->viewz = m->z + pl->viewheight;
		}
	}
	for (w = getenv("SB_DO"); w && *w; w = strchr(w, ' ') ? strchr(w, ' ') + 1 : 0) {
		char what[16] = "";
		static int done; if (sscanf(w, "%d:%15s", &n, what) != 2 || n > at || n <= done) continue;	/* (the drawing counts: a number may be passed over) */
		done = n;
		if (!strcmp(what, "done")) { extern void P_ExitLevel(void); P_ExitLevel(); }
		if (!strncmp(what, "to", 2)) { extern void P_SecretExitLevel(int); P_SecretExitLevel(atoi(what + 2)); }
		if (!strcmp(what, "off")) pl->automapflags = 0;
		if (!strcmp(what, "map")) pl->automapflags = AF_SUBSEC;
		if (!strcmp(what, "lines")) pl->automapflags = AF_LINES;
		if (!strcmp(what, "flash")) pl->f_bonuscount = 30;
		if (!strcmp(what, "hurt")) pl->f_damagecount = 60;
		if (!strcmp(what, "die")) P_DamageMobj(pl->mo, NULL, NULL, 10000);
	}
	if (env("SB_KEYS", 0)) { static int was; if (ticbuttons[0] != was) printf("KEYS %d: %08x\n", at, was = ticbuttons[0]); }
	if (env("SB_SAY", 0) && at % env("SB_SAY", 60) == 0) { printf("SAY %d: map %d at %d %d %d angle %u health %d subsectors %d\n", at, gamemap, pl->mo->x >> 16, pl->mo->y >> 16, pl->mo->z >> 16, (unsigned)(pl->mo->angle / 11930464), pl->health, numdrawsubsectors); fflush(stdout); }
}
void T_frame_done(void)
{
	static FILE *f; static int was; static short b[2048]; int n = 800 * (vsync - was);
	arm_frame_done();
	act();
	if (!getenv("SB_PCM")) return;
	if (!f) f = fopen(getenv("SB_PCM"), "wb");
	if (n <= 0) n = 800;
	was = vsync;
	for (; n > 0; n -= 400) { mix_take(b, 400); fwrite(b, 4, 400, f); }
	usleep(3000);	/* (the music's thread) */
}
/* walks by itself */
void T_pad(ArmPad *p)
{
	int at = gTestSwaps - first;
	arm_pad_read(p);
	if (!env("SB_WALK", 0) || !first) return;
	p->ly = -110; p->rx = (at / 90) % 3 == 1 ? 70 : (at / 90) % 5 == 2 ? -60 : 0;
	if (at % 40 < 20) p->held |= AP_RT;
	if (at % 50 < 5) p->held |= AP_A;
}
