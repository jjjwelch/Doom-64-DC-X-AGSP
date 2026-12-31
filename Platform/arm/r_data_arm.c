/* r_data_arm.c -- the game's textures, sprites and pictures for the console's graphics chip (takes the place of src/r_data.c and of the texture cache in
 * src/p_spec.c). Everything becomes 32-bit colour from the game's own palettes. A clear texel gets its neighbours' colour, so that nothing dark creeps in
 * from it where the picture is smoothed; a sprite has a clear border of its own. */
#include "doomdef.h"
#include "r_local.h"
#include "p_local.h"
#include "sheets.h"
#include "st_main.h"
#include "arm.h"
#include "r_arm.h"

int firsttex, lasttex, numtextures, firstswx;
int *textures;
int firstsprite, lastsprite, numsprites;
int skytexture;
extern int D64MONSTER[256][3], D64NONENEMY[256][3], PALTEXCONV[256][3];

static uint32_t pal_monster[256], pal_item[256], pal_flat[256];

/* ---------------------------------------------------------------- the ways the game keeps pictures */

/* the PowerVR's order of a texture's texels: x and y bit by bit, in squares */
static unsigned twiddled(unsigned x, unsigned y, unsigned w, unsigned h)
{
	unsigned m = w < h ? w : h, o = 0, b;
	unsigned sq = (x / m + y / m) * m * m;

	x &= m - 1;
	y &= m - 1;
	for (b = 0; (1u << b) < m; b++)
		o |= (y >> b & 1) << (2 * b) | (x >> b & 1) << (2 * b + 1);
	return sq + o;
}

/* one row's and one column's part of it: they only have to be put together */
static void twiddle_tables(unsigned *tx, unsigned *ty, unsigned w, unsigned h)
{
	unsigned i;

	for (i = 0; i < w; i++) tx[i] = twiddled(i, 0, w, h);
	for (i = 0; i < h; i++) ty[i] = twiddled(0, i, w, h);
}

void R_PaletteN64(uint32_t pal[256], const void *src, int n, int alpha)
{
	const uint8_t *s = src;
	int i;

	for (i = 0; i < n; i++, s += 2) {
		const unsigned v = s[0] << 8 | s[1], r = v >> 11, g = v >> 6 & 31, b = v >> 1 & 31;

		pal[i] = DD_RGBA(r << 3 | r >> 2, g << 3 | g >> 2, b << 3 | b >> 2, !alpha || (v & 1) ? 255 : 0);
	}
}

void R_UnswapRows(void *px, int w, int h)
{
	uint32_t *p = px;
	int i, y;

	for (y = 1; y < h; y += 2)
		for (i = 0; i + 1 < w / 4; i += 2) {
			uint32_t *a = &p[y * (w / 4) + i], t = a[0];

			a[0] = a[1];
			a[1] = t;
		}
}

/* clear texels take the colour of the ones beside them */
static int spread(uint32_t *t, int w, int h, int wrap)
{
	int x, y, dx, dy, holes = 0;

	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++) {
			unsigned r = 0, g = 0, b = 0, n = 0;

			if (t[y * w + x] >> 24)
				continue;
			holes = 1;
			for (dy = -1; dy <= 1; dy++)
				for (dx = -1; dx <= 1; dx++) {
					int nx = x + dx, ny = y + dy;
					uint32_t c;

					if (wrap) {
						nx = (nx + w) % w;
						ny = (ny + h) % h;
					} else if (nx < 0 || ny < 0 || nx >= w || ny >= h)
						continue;
					c = t[ny * w + nx];
					if (c >> 24) {
						r += c & 255;
						g += c >> 8 & 255;
						b += c >> 16 & 255;
						n++;
					}
				}
			t[y * w + x] = n ? DD_RGBA(r / n, g / n, b / n, 0) : 0;
		}
	return holes;
}

/* px (w x h) into a texture of tw x th */
int R_PicFromIndexed(picture_t *p, const uint8_t *px, int w, int h, int stride, const uint32_t pal[256], int tw, int th, int wrap)
{
	uint32_t *t = calloc(tw * th, 4);
	int x, y;

	if (!t)
		I_Error("no memory for a picture");
	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++)
			t[y * tw + x] = pal[px[y * stride + x]];
	p->holes = spread(t, tw, th, wrap);
	p->w = tw;
	p->h = th;
	if (p->tex)
		dd_tex_put(p->tex, tw, th, t);
	else
		p->tex = dd_tex_new(tw, th, t);
	return p->tex;
}

/* ---------------------------------------------------------------- walls, floors and ceilings */
#define MAXPALS 9
static picture_t (*wallpics)[MAXPALS];

static void wall_load(int i)
{
	static unsigned tx[256], ty[256];
	uint8_t *data = W_CacheLumpNum(i + firsttex, PU_CACHE, dec_d64);
	const int pals = SwapShort(((textureN64_t *)data)->numpal);
	const int w = 1 << SwapShort(((textureN64_t *)data)->wshift), h = 1 << SwapShort(((textureN64_t *)data)->hshift);
	uint8_t *src = data + sizeof(textureN64_t);
	const char *name = W_GetNameForNum(i + firsttex);
	/* SLIMEA and SLIMEB: their first colour isn't clear */
	const int slime = i + firsttex == 1325 || i + firsttex == 1326;
	int x, y, k;

	if (pals == 1 && name[0] != '?' && !(name[0] == 'B' && name[2] == 'A')) {
		/* 8 bits a texel, in the PowerVR's order, all with one palette (wadtool) */
		uint32_t *t = malloc(w * h * 4);
		picture_t *p = &wallpics[i][0];

		twiddle_tables(tx, ty, w, h);
		for (y = 0; y < h; y++)
			for (x = 0; x < w; x++) {
				int c = src[tx[x] + ty[y]];

				t[y * w + x] = pal_flat[c == 0 && slime ? 30 : c];
			}
		p->w = w;
		p->h = h;
		p->holes = spread(t, w, h, 1);
		p->tex = dd_tex_new(w, h, t);
	} else {
		/* 4 bits a texel, as on the N64, with a palette or several */
		uint8_t *px = malloc(w * h / 2), *wide = malloc(w * h);

		memcpy(px, src, w * h / 2);
		R_UnswapRows(px, w / 2, h);
		for (k = 0; k < w * h; k++)
			wide[k] = k & 1 ? px[k >> 1] & 15 : px[k >> 1] >> 4;
		for (k = 0; k < pals && k < MAXPALS; k++) {
			uint32_t pal[256] = { 0 };

			R_PaletteN64(pal, src + w * h / 2 + k * 32, 16, 0);
			if (!slime && (pal[0] & 0xFFFFFF) == 0)
				pal[0] = 0;
			R_PicFromIndexed(&wallpics[i][k], wide, w, h, w, pal, w, h, 1);
		}
		free(px);
		free(wide);
	}
}

const picture_t *R_WallPic(int texnum, int pal)
{
	if (texnum < 0 || texnum >= numtextures)
		return NULL;
	if (!wallpics[texnum][0].tex)
		wall_load(texnum);
	if (pal >= MAXPALS || !wallpics[texnum][pal].tex)
		pal = 0;
	return &wallpics[texnum][pal];
}

/* ---------------------------------------------------------------- sprites */
static spritepic_t sprites_made[ALL_SPRITES_COUNT + 512];
static uint8_t *sheet;
static int spritebytes;
#define SPRITE_BYTES (24 * 1024 * 1024)

static int is_item(int lump) { return lump <= 348 || (lump >= 924 && lump <= 965); }

static void sprite_forget(spritepic_t *s)
{
	if (!s->pic.tex)
		return;
	dd_tex_drop(s->pic.tex);
	spritebytes -= s->pic.w * s->pic.h * 4;
	s->pic.tex = 0;
}

/* w x h of a picture kept as the PowerVR has it, sw x sh, from x0, y0 on, with a clear border */
static void sprite_make(spritepic_t *s, const uint8_t *src, int x0, int y0, int w, int h, int sw, int sh, const uint32_t *pal)
{
	static unsigned tx[1024], ty[1024];
	uint32_t *t = calloc((w + 2) * (h + 2), 4);
	int x, y;

	if (!t)
		I_Error("no memory for a sprite");
	twiddle_tables(tx, ty, sw, sh);
	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++)
			t[(y + 1) * (w + 2) + x + 1] = pal[src[tx[x + x0] + ty[y + y0]]];
	spread(t, w + 2, h + 2, 0);
	s->pic.w = w + 2;
	s->pic.h = h + 2;
	s->pic.holes = 1;
	s->pic.tex = dd_tex_new(w + 2, h + 2, t);
	spritebytes += (w + 2) * (h + 2) * 4;
	if (spritebytes > SPRITE_BYTES) {	/* the ones not seen for the longest go */
		unsigned i, now = dd_picture(), age;

		for (age = 600; age >= 2 && spritebytes > SPRITE_BYTES * 3 / 4; age /= 2)
			for (i = 0; i < sizeof(sprites_made) / sizeof(sprites_made[0]); i++)
				if (&sprites_made[i] != s && sprites_made[i].pic.tex && now - sprites_made[i].seen > age)
					sprite_forget(&sprites_made[i]);
	}
}

/* the other palettes' monsters are lumps of alt.wad with names of their own */
static int other_name(int lump, int palette)
{
	char *n = W_GetNameForNum(lump);

	switch (n[0]) {
	case 'B': memcpy(n, "BARO", 4); break;
	case 'P':
		if (n[1] == 'O') memcpy(n, "ZOMB", 4);
		else { memcpy(n, "PLY0", 4); n[3] += palette; }
		break;
	case 'S': memcpy(n, "SPEC", 4); break;
	case 'T': memcpy(n, "NITE", 4); break;
	}
	return W_S2_GetNumForName(n);
}

const spritepic_t *R_SpritePic(int lump, int palette)
{
	spritepic_t *s;
	const spriteDC_t *d;
	int other = -1;

	if (palette && external_pal(lump)) {
		static short known[ALL_SPRITES_COUNT + 512];	/* 1 + its number */
		const int k = lump - 349 + (palette > 1 ? 575 : 0);

		if (k >= 0 && k < (int)(sizeof(known) / sizeof(known[0]))) {
			if (!known[k])
				known[k] = 1 + other_name(lump, palette);
			other = known[k] - 1;
		}
	}
	s = &sprites_made[other >= 0 ? 966 + other : lump];
	s->seen = dd_picture();
	if (s->pic.tex)
		return s;
	d = other >= 0 ? W_S2_CacheLumpNum(other, PU_CACHE) : W_CacheLumpNum(lump, PU_CACHE, dec_jag);
	s->width = d->width;
	s->height = d->height;
	s->xoffs = d->xoffs;
	s->yoffs = d->yoffs;
	if (other < 0 && is_item(lump)) {
		int w = d->width, h = d->height, x = (int)(all_u[lump] * 1024.0f + 0.5f), y = (int)(all_v[lump] * 1024.0f + 0.5f);

		if (lump >= 924)
			w = (w + 7) & ~7;
		if (x + w > 1024) w = 1024 - x;
		if (y + h > 1024) h = 1024 - y;
		sprite_make(s, sheet, x, y, w, h, 1024, 1024, pal_item);
	} else
		sprite_make(s, d->data, 0, 0, d->width, d->height, np2(d->width), np2(d->height), pal_monster);
	return s;
}

static picture_t flashpic;
const picture_t *R_FlashPic(void) { return &flashpic; }

/* ---------------------------------------------------------------- when the game forgets what it had */
void P_FlushSprites(void) {}

void P_FlushAllCached(void)
{
	int i, k;

	for (i = 0; i < numtextures; i++)
		for (k = 0; k < MAXPALS; k++)
			if (wallpics[i][k].tex) {
				dd_tex_drop(wallpics[i][k].tex);
				wallpics[i][k].tex = 0;
			}
	for (i = 0; i < (int)(sizeof(sprites_made) / sizeof(sprites_made[0])); i++)
		sprite_forget(&sprites_made[i]);
	Z_Defragment(mainzone);
}

void P_Init(void)
{
	int i;

	P_FlushAllCached();
	for (i = 0; i < numsides; i++) {
		R_WallPic(sides[i].toptexture, 0);
		R_WallPic(sides[i].bottomtexture, 0);
		R_WallPic(sides[i].midtexture, 0);
	}
	for (i = 0; i < numsectors; i++) {
		if (sectors[i].ceilingpic >= 0)
			R_WallPic(sectors[i].ceilingpic, 0);
		if (sectors[i].floorpic >= 0)
			R_WallPic(sectors[i].floorpic, 0);
		if (sectors[i].flags & MS_LIQUIDFLOOR)
			R_WallPic(sectors[i].floorpic + 1, 0);
	}
}

/* ---------------------------------------------------------------- the start */
picture_t st_font, st_status, st_symbols;

static void palettes(void)
{
	int i;

	for (i = 1; i < 256; i++) {
		pal_monster[i] = DD_RGBA(D64MONSTER[i][0], D64MONSTER[i][1], D64MONSTER[i][2], 255);
		pal_item[i] = DD_RGBA(D64NONENEMY[i][0], D64NONENEMY[i][1], D64NONENEMY[i][2], 255);
		pal_flat[i] = DD_RGBA(PALTEXCONV[i][0], PALTEXCONV[i][1], PALTEXCONV[i][2], 255);
	}
}

static void init_status(void)
{
	uint8_t *data = W_CacheLumpName("STATUS", PU_STATIC, dec_jag);
	const int w = (SwapShort(((spriteN64_t *)data)->width) + 7) & ~7, h = SwapShort(((spriteN64_t *)data)->height);
	uint32_t pal[256];

	R_PaletteN64(pal, data + sizeof(spriteN64_t) + SwapShort(((spriteN64_t *)data)->cmpsize), 256, 0);
	pal[0] = 0;
	R_UnswapRows(data + sizeof(spriteN64_t), w, h);
	R_PicFromIndexed(&st_status, data + sizeof(spriteN64_t), w, h, w, pal, 128, 16, 0);
	Z_Free(data);
}

static void init_font(void)
{
	uint8_t *data = W_CacheLumpName("SFONT", PU_STATIC, dec_jag), *src = data + sizeof(spriteN64_t), *px;
	const int w = SwapShort(((spriteN64_t *)data)->width), h = SwapShort(((spriteN64_t *)data)->height);
	uint32_t pal[256] = { 0 };
	int k;

	R_PaletteN64(pal, src + 0x800, 16, 0);
	pal[0] = 0;
	R_UnswapRows(src, w / 2, h);
	px = malloc(w * h);
	for (k = 0; k < w * h; k++)
		px[k] = k & 1 ? src[k >> 1] & 15 : src[k >> 1] >> 4;
	R_PicFromIndexed(&st_font, px, w, h, w, pal, 256, 16, 0);
	free(px);
	Z_Free(data);
}

static void init_symbols(void)
{
	uint8_t *data = R_LoadFile("symbols.raw", NULL);
	const int w = SwapShort(((gfxN64_t *)data)->width), h = SwapShort(((gfxN64_t *)data)->height);
	uint32_t pal[256];

	R_PaletteN64(pal, data + sizeof(gfxN64_t) + ((w * h + 7) & ~7), 256, 1);
	pal[0] = 0;
	/* (it is 259 wide; there is nothing in the last three) */
	R_PicFromIndexed(&st_symbols, data + sizeof(gfxN64_t), 256, h, w, pal, 256, np2(h), 0);
	free(data);
}

void R_InitData(void)
{
	uint8_t *d;
	int i;

	palettes();
	init_status();
	init_font();
	init_symbols();

	firsttex = W_GetNumForName("T_START") + 1;
	lasttex = W_GetNumForName("T_END") - 1;
	numtextures = lasttex - firsttex + 1;
	wallpics = calloc(numtextures, sizeof(*wallpics));
	textures = Z_Malloc(numtextures * sizeof(int), PU_STATIC, NULL);
	for (i = 0; i < numtextures; i++)
		textures[i] = (i + firsttex) << 4;
	firstswx = 1300 - firsttex;	/* SWX.. */

	firstsprite = W_GetNumForName("S_START") + 1;
	lastsprite = W_GetNumForName("S_END") - 1;
	numsprites = lastsprite - firstsprite + 1;
	setup_sprite_headers();
	sheet = R_LoadFile("tex/non_enemy.tex", NULL);
	d = R_LoadFile("tex/wepn_decs.raw", NULL);
	R_PicFromIndexed(&flashpic, d, 64, 64, 64, pal_item, 64, 64, 0);
	free(d);
}

/* the port's own notice as it starts: 512 x 512, 16 bits, in the PowerVR's order, over a 4:3 screen */
void R_ShowNotice(const uint8_t *px, int pictures)
{
	static unsigned tx[512], ty[512];
	const uint16_t *s = (const uint16_t *)px;
	uint32_t *t = malloc(512 * 512 * 4);
	int x, y, tex;

	twiddle_tables(tx, ty, 512, 512);
	for (y = 0; y < 512; y++)
		for (x = 0; x < 512; x++) {
			const unsigned c = s[tx[x] + ty[y]], r = c >> 11, g = c >> 5 & 63, b = c & 31;

			t[y * 512 + x] = DD_RGBA(r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2, 255);
		}
	tex = dd_tex_new(512, 512, t);
	arm_pace_reset();
	for (; pictures > 0; pictures--) {
		const DdMat m = { tex, DD_SOLID, 1, DD_CLAMP, DD_CLAMP };

		dd_background(0, 0, 0);
		dd_pic(&m, 0, 0, 320, 240, 0, 0, 1, 1, DD_WHITE, 0);
		I_DrawFrame();
	}
	dd_tex_drop(tex);
}
