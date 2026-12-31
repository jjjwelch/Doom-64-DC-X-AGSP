/* hud_arm.c -- everything flat, for the console: the status bar, the text, the menus' pictures, the cast's sprites and the automap's lines (takes the
 * place of those parts of src/st_main.c, m_main.c, f_main.c and am_main.c). In the game's own 320 x 240; on the wide screen what belongs to a corner
 * goes to the screen's corner. */
#include "doomdef.h"
#include "p_local.h"
#include "r_local.h"
#include "st_main.h"
#include <math.h>
#include "r_arm.h"

extern picture_t st_font, st_status, st_symbols;

static void cell(const picture_t *p, float x, float y, int u, int v, int w, int h, uint32_t col)
{
	const DdMat m = { p->tex, DD_SEE, 0, DD_CLAMP, DD_CLAMP };
	const float iw = 1.0f / p->w, ih = 1.0f / p->h;

	dd_pic(&m, x, y, x + w, y + h, u * iw, v * ih, (u + w) * iw, (v + h) * ih, col, 0);
}

/* ---------------------------------------------------------------- text */
void ST_Message(int x, int y, char *text, uint32_t color, int prio)
{
	const uint32_t col = DD_COLOR(color);
	int at = x;

	(void)prio;
	if (!text)
		return;
	for (; *text; text++) {
		int c = *text;

		if (c == '\n') {
			y += 9;
			at = x;
			continue;
		}
		if (c >= 'a' && c <= 'z')
			c -= 32;
		if (c >= '!' && c <= '_')
			cell(&st_font, at, y, ((c - '!') & 31) * 8, c - '!' < 32 ? 0 : 8, 8, 8, col);
		at += 8;
	}
}

void ST_DrawSymbol(int xpos, int ypos, int index, uint32_t color, int prio)
{
	const symboldata_t *s = &symboldata[index];
	const int over = ypos < 0 ? -ypos : 0;

	(void)prio;
	if (over < s->h)
		cell(&st_symbols, xpos, ypos + over, s->x, s->y + over, s->w, s->h - over, DD_COLOR(color));
}

/* ---------------------------------------------------------------- the status bar */
extern int card_x[6];

static void messages(player_t *p)
{
	const int m = menu_settings.HUDmargin;

	if (!menu_settings.enable_messages || p->messagetic <= 0)
		return;
	if (p->messagetic != p->messagetic1) {	/* a new one: the others go down a line */
		p->message3 = p->message2;
		p->messagetic3 = p->messagetic2;
		p->messagecolor3 = p->messagecolor2;
		p->message2 = p->message1;
		p->messagetic2 = p->messagetic1;
		p->messagecolor2 = p->messagecolor1;
		p->message1 = p->message;
		p->messagetic1 = p->messagetic;
		p->messagecolor1 = p->messagecolor;
	}
	if (p->messagetic1 > 0)
		ST_Message(2 + m, m, p->message1, MIN(p->messagetic1 * 8, 196) | p->messagecolor1, ST_BELOW_OVL);
	if (p->messagetic2 > 0)
		ST_Message(2 + m, 10 + m, p->message2, MIN(p->messagetic2 * 8, 196) | p->messagecolor2, ST_BELOW_OVL);
	if (p->messagetic3 > 0)
		ST_Message(2 + m, 20 + m, p->message3, MIN(p->messagetic3 * 8, 196) | p->messagecolor3, ST_BELOW_OVL);
}

void ST_Drawer(void)
{
	player_t *p = &players[0];
	const int m = menu_settings.HUDmargin, a = menu_settings.HUDopacity, fancy = menu_settings.ColoredHUD;
	const int health = p->health;
	uint32_t red = PACKRGBA(224, 0, 0, a), c;
	weapontype_t weapon;
	int i;

	dd_side(-1);
	messages(p);
	if (!a) {
		dd_side(0);
		return;
	}

	/* the words: HEALTH and ARMOR */
	cell(&st_status, 2 + m, 218 - m, 0, 0, 40, 6, DD_RGBA(128, 128, 128, a));
	dd_side(1);
	cell(&st_status, 280 - m, 218 - m, 40, 0, 36, 6, DD_RGBA(128, 128, 128, a));

	dd_side(0);
	for (i = 0; i < NUMCARDS; i++)
		if (p->cards[i] || (flashCards[i].active && flashCards[i].doDraw))
			cell(&st_status, card_x[i] >> 2, 230 - m, i * 9, 6, 9, 10, DD_RGBA(255, 255, 255, a));

	weapon = p->pendingweapon == wp_nochange ? p->readyweapon : p->pendingweapon;
	if (weaponinfo[weapon].ammo != am_noammo) {
		c = red;
		if (fancy)
			switch (weaponinfo[weapon].ammo) {
			case am_clip: c = PACKRGBA(96, 96, 128, a); break;
			case am_shell: c = PACKRGBA(196, 32, 0, a); break;
			case am_cell: c = PACKRGBA(0, 96, 128, a); break;
			default: c = PACKRGBA(164, 96, 0, a); break;
			}
		ST_DrawNumber(160, 227 - m, MAX(p->ammo[weaponinfo[weapon].ammo], 0), 0, c, ST_BELOW_OVL);
	}

	c = red;
	if (fancy) {
		if (health <= 67)
			c = PACKRGBA(224 - 96 * health / 67, 128 * health / 67, 0, a);
		else if (health <= 133)
			c = PACKRGBA(256 - 256 * health / 133, 128, 64 * health / 133 - 32, a);
		else
			c = PACKRGBA(0, 256 - 192 * health / 200, 288 * health / 200 - 160, a);
	}
	dd_side(-1);
	ST_DrawNumber(22 + m, 227 - m, health, 0, c, ST_BELOW_OVL);

	if (fancy && p->armorpoints)
		c = p->armortype == 1 ? PACKRGBA(0, 128, 64, a) : PACKRGBA(0, 64, 128, a);
	else
		c = red;
	dd_side(1);
	ST_DrawNumber(298 - m, 227 - m, p->armorpoints, 0, c, ST_BELOW_OVL);
	dd_side(0);
}

/* ---------------------------------------------------------------- the menus' pictures */
static const picture_t *background(d64_bg_enum_t bg, int *w, int *h)
{
	static const char *const name[NUM_BG] = { "USLEGAL", "IDCRED1", "IDCRED2", "WMSCRED1", "WMSCRED2", "EVIL", "FINAL", "TITLE" };
	static struct { picture_t pic; int w, h; } have[NUM_BG];

	if (!have[bg].pic.tex) {
		uint8_t *data = W_CacheLumpName((char *)name[bg], PU_STATIC, dec_jag);
		const int pw = SwapShort(((gfxN64_t *)data)->width), ph = SwapShort(((gfxN64_t *)data)->height);
		uint32_t pal[256];

		R_PaletteN64(pal, data + sizeof(gfxN64_t) + ((pw * ph + 7) & ~7), 256, 0);
		if ((pal[0] & 0xFFFFFF) == 0)
			pal[0] = 0;
		R_PicFromIndexed(&have[bg].pic, data + sizeof(gfxN64_t), pw, ph, pw, pal, pw, ph, 0);
		have[bg].w = pw;
		have[bg].h = ph;
		Z_Free(data);
	}
	*w = have[bg].w;
	*h = have[bg].h;
	return &have[bg].pic;
}

static const short bg_at[NUM_BG][2] = { { 27, 74 }, { 68, 21 }, { 32, 41 }, { 22, 82 }, { 29, 28 }, { 63, 25 }, { 0, 0 }, { 56, 57 } };

void M_DrawBackground(d64_bg_enum_t bg, int alpha)
{
	int w, h;
	const picture_t *p = background(bg, &w, &h);

	cell(p, bg_at[bg][0], bg_at[bg][1], 0, 0, w, h, DD_RGBA(255, 255, 255, alpha));
}

/* in the sky, behind the world */
void M_DrawBackdrop(d64_bg_enum_t bg, int alpha)
{
	int w, h;
	const picture_t *p = background(bg, &w, &h);
	const float x = bg_at[bg][0], y = bg_at[bg][1];
	const float at[4][5] = { { x, y, 0.001f, 0, 0 }, { x + w, y, 0.001f, 1, 0 }, { x, y + h, 0.001f, 0, 1 }, { x + w, y + h, 0.001f, 1, 1 } };
	const uint32_t c = DD_RGBA(255, 255, 255, alpha), col[4] = { c, c, c, c };
	const DdMat m = { p->tex, DD_SEE, 0, DD_CLAMP, DD_CLAMP };

	dd_sky(&m, at, col, NULL);
}

void M_DrawOverlay(void) { dd_full(DD_RGBA(0, 0, 0, 96), DD_SEE); }

/* ---------------------------------------------------------------- the cast at the end, and the automap's artifacts */
void BufferedDrawSprite(int type, state_t *state, int rotframe, int color, int xpos, int ypos)
{
	const spriteframe_t *f = &sprites[state->sprite].spriteframes[state->frame & FF_FRAMEMASK];
	const spritepic_t *p = R_SpritePic(f->lump[rotframe], mobjinfo[type].palette);
	const int flip = f->flip[rotframe];
	const DdMat m = { p->pic.tex, DD_SEE, 0, DD_CLAMP, DD_CLAMP };
	const float x = flip ? xpos + p->xoffs - p->width : xpos - p->xoffs, y = ypos - p->yoffs;

	dd_pic(&m, x - 1, y - 1, x + p->width + 1, y + p->height + 1, flip, 0, !flip, 1, DD_COLOR(color), 0);
}

/* ---------------------------------------------------------------- the automap */
#define LINEHALF 0.5f

static void line(const float a[2], const float b[2], uint32_t col)
{
	const float dx = b[0] - a[0], dy = b[1] - a[1], l = sqrtf(dx * dx + dy * dy);
	float nx, ny, q[4][2];

	if (l < 0.01f)
		return;
	nx = -dy / l * LINEHALF;
	ny = dx / l * LINEHALF;
	q[0][0] = a[0] + nx; q[0][1] = a[1] + ny;
	q[1][0] = b[0] + nx; q[1][1] = b[1] + ny;
	q[2][0] = b[0] - nx; q[2][1] = b[1] - ny;
	q[3][0] = a[0] - nx; q[3][1] = a[1] - ny;
	dd_poly((const float (*)[2])q, 4, col);
}

/* the wireframe cheat: the triangles' edges, as they are given */
void draw_wire(const DdVtx *v, int n, const uint16_t *idx, int ni)
{
	float at[64][2];
	uint8_t ok[64];
	int i, k;

	for (i = 0; i < n && i < 64; i++)
		ok[i] = dd_project(v[i].x, v[i].y, v[i].z, at[i]);
	for (i = 0; i < ni; i += 3)
		for (k = 0; k < 3; k++) {
			const int a = idx[i + k], b = idx[i + (k + 1) % 3];

			if (ok[a] && ok[b])
				line(at[a], at[b], v[a].col | 0xFF000000u);
		}
}

static void arrow(fixed_t x, fixed_t y, angle_t angle, float q[3][2])
{
	static const angle_t turn[3] = { 0, 0xA0000000, 0x60000000 };
	int i;

	for (i = 0; i < 3; i++) {
		const angle_t a = (angle + turn[i]) >> ANGLETOFINESHIFT;

		if (!dd_project((float)(((finecosine[a] << 5) + x) >> FRACBITS), 0.0f, (float)(-((finesine[a] << 5) + y) >> FRACBITS), q[i]))
			q[i][0] = q[i][1] = -100.0f;
	}
}

void AM_DrawThings(fixed_t x, fixed_t y, angle_t angle, uint32_t color)
{
	float q[3][2];

	arrow(x, y, angle, q);
	dd_poly((const float (*)[2])q, 3, DD_COLOR(color));
}

void AM_DrawLineThings(fixed_t x, fixed_t y, angle_t angle, uint32_t color)
{
	float q[3][2];

	arrow(x, y, angle, q);
	line(q[0], q[1], DD_COLOR(color));
	line(q[1], q[2], DD_COLOR(color));
	line(q[2], q[0], DD_COLOR(color));
}

void AM_MapLine(const line_t *l, uint32_t color)
{
	float a[2], b[2];

	if (dd_project((float)(l->v1->x >> FRACBITS), 0, -(float)(l->v1->y >> FRACBITS), a) && dd_project((float)(l->v2->x >> FRACBITS), 0, -(float)(l->v2->y >> FRACBITS), b))
		line(a, b, DD_COLOR(color));
}
