/* doom_arm.c -- the console under the game (takes the place of src/i_main.c and of what of KallistiOS that used): its start, the pad, the pictures' pace,
 * its saves, the end of a level melting away, and the files it reads. */
#include "doomdef.h"
#include "p_local.h"
#include "st_main.h"
#include <stdarg.h>
#include <unistd.h>
#include "arm.h"
#include "r_arm.h"

int32_t Pak_Memory = 0;
int32_t Pak_Size = 0;
uint8_t *Pak_Data;
dirent_t FileState[200];
int32_t ControllerPakStatus = 1;
int32_t FilesUsed = -1;

boolean disabledrawing = false;
volatile int32_t vsync = 0;
volatile int32_t drawsync2 = 0;
volatile int32_t drawsync1 = 0;
uint32_t NextFrameIdx = 0;
bool keyb_swap_strafe = false;

/* ---------------------------------------------------------------- the start, and what goes wrong */
void doom_main(void)
{
	global_render_state.quality = q_medium;
	global_render_state.fps_uncap = 1;
	mix_init();
	D_DoomMain();
	arm_exit_now();
}

void I_Init(void) {}

int early_error = 1;

void __attribute__((noreturn)) __I_Error(const char *funcname, char *error, ...)
{
	char fmt[512], text[512];
	va_list args;
	int i;

	snprintf(fmt, sizeof(fmt), "%s: %s", funcname, error);
	va_start(args, error);
	vsnprintf(text, sizeof(text), fmt, args);
	va_end(args);
	arm_log("I_Error: %s\n", text);
	arm_log_flush();
	/* on the screen for ten seconds, if there is a font yet */
	for (i = 0; i < 600 && !early_error; i++) {
		dd_background(0, 0, 0);
		dd_full(DD_RGBA(0, 0, 0, 255), DD_SOLID);
		ST_Message(err_text_x, err_text_y, text, 0xffffffff, ST_ABOVE_OVL);
		I_DrawFrame();
	}
	arm_exit_now();
}

uint8_t *R_LoadFile(const char *name, int *size)
{
	char path[300];
	uint8_t *d;
	FILE *f;
	long n;

	snprintf(path, sizeof(path), "data/%s", name);
	f = fopen(path, "rb");
	if (!f)
		I_Error("%s is missing", path);
	fseek(f, 0, SEEK_END);
	n = ftell(f);
	rewind(f);
	d = malloc(n + 16);
	if (!d || fread(d, 1, n, f) != (size_t)n)
		I_Error("%s cannot be read", path);
	fclose(f);
	memset(d + n, 0, 16);
	if (size)
		*size = (int)n;
	return d;
}

/* ---------------------------------------------------------------- the pictures' pace */
void I_ClearFrame(void) { NextFrameIdx += 1; }

/* A picture is done. The demos were made at 30 pictures a second and go two of the display's 60ths each, always; so does a game whose rate is held to 30.
 * Otherwise the game moves on by as many as went by. */
void I_DrawFrame(void)
{
	const int two = demoplayback || !global_render_state.fps_uncap;
	int went;

	dd_show();
	went = arm_pace(two ? 2 : 1);
	arm_frame_done();
	drawsync1 = demoplayback ? 2 : went;
	vsync += went;
	drawsync2 = vsync;
}

/* ---------------------------------------------------------------- the end of a level */
static unsigned wiped;		/* the picture after the last one of these */

static int wipe_start(void)
{
	if (wiped && wiped == dd_picture())
		return 0;	/* there has been nothing since: it is dark already */
	dd_shot_take();
	return 1;
}

static void wipe_show(uint32_t col, int fields)
{
	dd_background(0, 0, 0);
	dd_shot_draw(col);
	dd_show();
	arm_pace(fields);
	arm_frame_done();
}

static void fade(void)
{
	int i;

	for (i = 248; i >= 0; i -= 8)
		wipe_show(DD_RGBA(i, i, i, 255), 1);
	wiped = dd_picture();
	arm_pace_reset();
}

/* the screen runs down over itself, redder and redder, and goes dark */
void I_WIPE_MeltScreen(void)
{
	int i;

	P_FlushAllCached();
	if (!wipe_start())
		return;
	for (i = 0; i < 80; i++) {
		if (i < 79)
			dd_shot_melt((8.0f + i) * 0.5f);
		wipe_show(DD_WHITE, 2);
	}
	fade();
}

void I_WIPE_FadeOutScreen(void)
{
	P_FlushAllCached();
	if (wipe_start())
		fade();
}

/* ---------------------------------------------------------------- rumble */
int rumble_patterns[NUM_RUMBLE];

static const int striker_rumble_patterns[NUM_RUMBLE] = {
	0x23084000, 0x3339F010, 0x23083000, 0x0f082000, 0x23083000, 0x04004001, 0x04007001, 0x03003001,
	0x0f082000, 0x19083000, 0x1e085000, 0x0a082000, 0x05001001, 0x23083000, 0x3339c010,
};

int I_GetDamageRumble(int damage)
{
	rumble_fields_t f = { .raw = 0x021A7009 };

	if (menu_settings.Rumble != rumblepak_strikerdc)
		return 0;
	f.fx1_intensity = damage > 50 ? 7 : 7 * damage / 50;
	f.fx2_lintensity = 0;
	f.fx2_uintensity = 0;
	f.fx2_pulse = damage < 25;
	f.special_pulse = damage > 40;
	f.duration = damage;
	return f.raw;
}

void I_InitRumble(i_rumble_pak_t pak)
{
	if (pak == rumblepak_strikerdc)
		memcpy(rumble_patterns, striker_rumble_patterns, sizeof(rumble_patterns));
}

/* the strength is the stronger of the two effects' (0 to 7), the time in hundredths of a second */
void I_Rumble(uint32_t packet)
{
	const rumble_fields_t f = { .raw = packet };

	if (gamemap != 33 && !demoplayback)
		arm_pad_rumble(MAX(f.fx1_intensity, f.fx2_lintensity), f.duration * 10);
}

/* (the Dreamcast's memory card had a screen) */
void I_VMUUpdateFace(uint8_t *image, int force_refresh) {}
void I_VMUFB(int force_refresh) {}

/* ---------------------------------------------------------------- the pad.
 * In the game: the layout below, or the player's own from the Gamepad screen, for the buttons; the left stick walks and strafes, the right one turns. In the
 * menus: the left stick and the D-pad move, A selects, B and BACK go back, START closes the pause menu. On the automap, while Use is held: the left stick
 * moves the map and the triggers zoom. */
int last_joyx, last_joyy, last_Ltrig, last_Rtrig;

static const mapped_buttons_t default_mapping = {
.map_right = { .n64button = PAD_RIGHT, .dcbuttons = {PAD_DREAMCAST_DPAD_RIGHT,0xffffffff}, .dcused = 1 },
.map_left = { .n64button = PAD_LEFT, .dcbuttons = {PAD_DREAMCAST_DPAD_LEFT,0xffffffff}, .dcused = 1 },
.map_up = { .n64button = PAD_UP, .dcbuttons = {PAD_DREAMCAST_DPAD_UP,0xffffffff}, .dcused = 1 },
.map_down = { .n64button = PAD_DOWN, .dcbuttons = {PAD_DREAMCAST_DPAD_DOWN,0xffffffff}, .dcused = 1 },
.map_attack = { .n64button = PAD_Z_TRIG, .dcbuttons = {PAD_DREAMCAST_TRIGGER_R,0xffffffff}, .dcused = 1 },
.map_use = { .n64button = PAD_RIGHT_C, .dcbuttons = {PAD_DREAMCAST_BUTTON_A,PAD_XBOX_THUMB_R}, .dcused = 2 },
.map_automap = { .n64button = PAD_UP_C, .dcbuttons = {PAD_XBOX_BACK,0xffffffff}, .dcused = 1 },
.map_speedonoff = { .n64button = PAD_LEFT_C, .dcbuttons = {PAD_DREAMCAST_TRIGGER_L,0xffffffff}, .dcused = 1 },
.map_strafeonoff = { .n64button = PAD_DOWN_C, .dcbuttons = {0xffffffff,0xffffffff}, .dcused = 0 },
.map_strafeleft = { .n64button = PAD_L_TRIG, .dcbuttons = {0xffffffff,0xffffffff}, .dcused = 0 },
.map_straferight = { .n64button = PAD_R_TRIG, .dcbuttons = {0xffffffff,0xffffffff}, .dcused = 0 },
.map_weaponbackward = { .n64button = PAD_A, .dcbuttons = {PAD_DREAMCAST_BUTTON_X,PAD_XBOX_WHITE}, .dcused = 2 },
.map_weaponforward = { .n64button = PAD_B, .dcbuttons = {PAD_DREAMCAST_BUTTON_Y,PAD_XBOX_BLACK}, .dcused = 2 }
};

mapped_buttons_t ingame_mapping;
static ArmPad pad;		/* as last read, for the Gamepad screen */

static const struct { unsigned code, bit; } codes[] = {
	{ PAD_DREAMCAST_BUTTON_A, AP_A }, { PAD_DREAMCAST_BUTTON_B, AP_B }, { PAD_DREAMCAST_BUTTON_X, AP_X }, { PAD_DREAMCAST_BUTTON_Y, AP_Y },
	{ PAD_DREAMCAST_TRIGGER_L, AP_LT }, { PAD_DREAMCAST_TRIGGER_R, AP_RT }, { PAD_XBOX_WHITE, AP_WHITE }, { PAD_XBOX_BLACK, AP_BLACK },
	{ PAD_XBOX_BACK, AP_BACK }, { PAD_XBOX_THUMB_L, AP_LS }, { PAD_XBOX_THUMB_R, AP_RS }, { PAD_DREAMCAST_DPAD_UP, AP_DU },
	{ PAD_DREAMCAST_DPAD_DOWN, AP_DD }, { PAD_DREAMCAST_DPAD_LEFT, AP_DL }, { PAD_DREAMCAST_DPAD_RIGHT, AP_DR },
};
#define NCODES ((int)(sizeof(codes) / sizeof(codes[0])))

static int held(unsigned code)
{
	int i;

	for (i = 0; i < NCODES; i++)
		if (codes[i].code == code)
			return (pad.held & codes[i].bit) != 0;
	return 0;
}

/* a stick as the N64 pad's: y in the low byte, forward positive, x above it */
static int stick(int x, int y)
{
	last_joyx = x;
	last_joyy = y;
	return (-y & 0xff) | (x & 0xff) << 8;
}

int I_GetControllerData(void)
{
	int ret = 0, i, j;

	arm_pad_read(&pad);
	last_Ltrig = last_Rtrig = 0;

	if (in_menu || gamemap == 33) {
		ret = stick(pad.lx, pad.ly);
		if ((pad.held & (AP_B | AP_BACK)) || ((pad.held & AP_START) && M_XboxStartRole()))
			ret |= PAD_START;
		if (pad.held & AP_A)
			ret |= PAD_Z_TRIG | (pad.held & AP_Y ? PAD_B : 0);	/* Y and A: delete a save */
		if ((pad.held & AP_X) && MenuCall == M_PasswordDrawer)
			ret |= PAD_RIGHT_C;					/* X: rub out a letter */
		ret |= (pad.held & AP_DR ? PAD_RIGHT : 0) | (pad.held & AP_DL ? PAD_LEFT : 0) | (pad.held & AP_DD ? PAD_DOWN : 0) | (pad.held & AP_DU ? PAD_UP : 0);
		return ret;
	}

	ret = pad.held & AP_START ? PAD_START : 0;
	for (i = 0; i < MAP_COUNT; i++) {
		const dc_n64_map_t *m = &((dc_n64_map_t *)&ingame_mapping)[i];

		for (j = 0; j < m->dcused && j < 2; j++)
			if (held(m->dcbuttons[j])) {
				ret |= m->n64button;
				if (i == STRAFE_LEFT_INDEX)
					last_Ltrig = 255;
				if (i == STRAFE_RIGHT_INDEX)
					last_Rtrig = 255;
			}
	}

	if ((players[0].automapflags & (AF_LINES | AF_SUBSEC)) && (ret & BT_DATA[0]->BT_USE)) {
		ret &= PAD_START | BT_DATA[0]->BT_USE | BT_DATA[0]->BT_MAP;
		return ret | stick(pad.lx, pad.ly) | (pad.held & AP_LT ? PAD_L_TRIG : 0) | (pad.held & AP_RT ? PAD_R_TRIG : 0);
	}

	ret |= stick(pad.rx, pad.ly);
	if (pad.lx > 10) {
		last_Rtrig = MAX(last_Rtrig, MIN(255, pad.lx * 2));
		ret |= PAD_R_TRIG;
	} else if (pad.lx < -10) {
		last_Ltrig = MAX(last_Ltrig, MIN(255, -pad.lx * 2));
		ret |= PAD_L_TRIG;
	}
	return ret;
}

/* the Gamepad screen (src/m_main.c) */
int I_XboxPadHeld(unsigned int code) { return held(code); }

int I_XboxPadButton(void)	/* the first one held, 0 for none, -1 while START is */
{
	int i;

	if (pad.held & AP_START)
		return -1;
	for (i = 0; i < NCODES; i++)
		if (pad.held & codes[i].bit)
			return (int)codes[i].code;
	return 0;
}

static void unbind(dc_n64_map_t *m, unsigned int code)
{
	if (m->dcused == 2 && m->dcbuttons[1] == code) {
		m->dcused = 1;
		m->dcbuttons[1] = 0xffffffff;
	}
	if (m->dcused >= 1 && m->dcbuttons[0] == code) {
		m->dcbuttons[0] = m->dcused == 2 ? m->dcbuttons[1] : 0xffffffff;
		m->dcbuttons[1] = 0xffffffff;
		m->dcused -= 1;
	}
}

/* `code` on `action`: as its only button, or with `add` as a second one (either acts); a button does one thing, so it leaves any other action first */
void I_XboxBind(int action, int add, unsigned int code)
{
	dc_n64_map_t *maps = (dc_n64_map_t *)&ingame_mapping, *m;
	int i;

	if (action < 0 || action >= MAP_COUNT)
		return;
	for (i = 0; i < MAP_COUNT; i++)
		unbind(&maps[i], code);
	m = &maps[action];
	if (!add || m->dcused == 0) {
		m->dcbuttons[0] = code;
		m->dcbuttons[1] = 0xffffffff;
		m->dcused = 1;
	} else {
		m->dcbuttons[1] = code;
		m->dcused = 2;
	}
}

void I_XboxClear(int action)
{
	dc_n64_map_t *m = &((dc_n64_map_t *)&ingame_mapping)[action];

	if (action < 0 || action >= MAP_COUNT)
		return;
	m->dcused = 0;
	m->dcbuttons[0] = m->dcbuttons[1] = 0xffffffff;
}

/* ---------------------------------------------------------------- what is kept (Platform/arm/arm_save.c) */
static const char *const save_name[SAVE_SLOTS] = { "DOOM64", "DOOM64STG", "DOOM64CTL" };

#define CONTROLS_MAGIC 0x43343644 // "D64C"
typedef struct { uint32_t magic, size; mapped_buttons_t mapping; } controls_t;

void I_XboxResetControls(void)
{
	memcpy(&ingame_mapping, &default_mapping, sizeof(mapped_buttons_t));
	arm_save_delete(SAVE_BUTTONS);
}

int I_SavePakControls(void)
{
	controls_t c = { CONTROLS_MAGIC, sizeof(mapped_buttons_t) };

	memcpy(&c.mapping, &ingame_mapping, sizeof(mapped_buttons_t));
	arm_save_write(SAVE_BUTTONS, &c, sizeof(c));
	return 0;
}

int I_ReadPakControls(void)
{
	controls_t c;
	dc_n64_map_t *in = (dc_n64_map_t *)&c.mapping, *out = (dc_n64_map_t *)&ingame_mapping;
	int i;

	memcpy(&ingame_mapping, &default_mapping, sizeof(mapped_buttons_t));
	if (!arm_save_read(SAVE_BUTTONS, &c, sizeof(c)) || c.magic != CONTROLS_MAGIC || c.size != sizeof(mapped_buttons_t))
		return PFS_ERR_ID_FATAL;
	for (i = 0; i < MAP_COUNT; i++)
		if (in[i].dcused < 0 || in[i].dcused > 2)
			return PFS_ERR_ID_FATAL;
	for (i = 0; i < MAP_COUNT; i++) {	/* only which buttons: what they do is the game's */
		out[i].dcused = in[i].dcused;
		out[i].dcbuttons[0] = in[i].dcbuttons[0];
		out[i].dcbuttons[1] = in[i].dcbuttons[1];
	}
	return 0;
}

int I_CheckControllerPak(void)
{
	int i;

	memset(FileState, 0, sizeof(FileState));
	Pak_Memory = 200;
	FilesUsed = 0;
	for (i = 0; i < SAVE_SLOTS; i++)
		if (arm_save_size(i)) {
			dirent_t *f = &FileState[FilesUsed++];

			strcpy(f->name, save_name[i]);
			f->size = (arm_save_size(i) + 511) & ~511;
			Pak_Memory -= f->size / 512;
		}
	ControllerPakStatus = 1;
	return 0;
}

int I_DeletePakFile(dirent_t *de)
{
	int i;

	for (i = 0; i < SAVE_SLOTS; i++)
		if (strcmp(de->name, save_name[i]) == 0) {
			arm_save_delete(i);
			FilesUsed -= 1;
			Pak_Memory += de->size / 512;
			return 0;
		}
	return PFS_ERR_ID_FATAL;
}

int I_SavePakSettings(doom64_settings_t *s)
{
	arm_save_write(SAVE_SETTINGS, s, sizeof(*s));
	return 0;
}

int I_ReadPakSettings(doom64_settings_t *s)
{
	doom64_settings_t r;

	if (!arm_save_read(SAVE_SETTINGS, &r, sizeof(r)) || r.version < 1 || r.version > 20)
		return PFS_ERR_ID_FATAL;
	if (r.version < 2)
		r.Interpolate = 0;
	if (r.version < 3)
		r.VmuDisplay = 0;
	*s = r;
	s->runintroduction = false;
	if (s->Quality > q_medium)
		s->Quality = q_medium;
	return 0;
}

int I_SavePakFile(void)
{
	if (!Pak_Data)
		return PFS_ERR_ID_FATAL;
	arm_save_write(SAVE_GAMES, Pak_Data, 512);
	return 0;
}

static void pak_room(void)
{
	Pak_Size = 512;
	Pak_Data = Z_Malloc(Pak_Size, PU_STATIC, NULL);
	memset(Pak_Data, 0, Pak_Size);
}

int I_ReadPakFile(void)
{
	Pak_Data = NULL;
	Pak_Size = 0;
	if (!arm_save_size(SAVE_GAMES))
		return PFS_ERR_ID_FATAL;
	pak_room();
	arm_save_read(SAVE_GAMES, Pak_Data, 512);
	return 0;
}

int I_CreatePakFile(void)
{
	pak_room();
	return I_SavePakFile();
}
