/* r_sky_arm.c -- the skies, for the console (takes the place of src/r_phase2.c): clouds, thunder, fire, stars, mountains, and Doom's own for the levels
 * of Knee-Deep in the Dead. The view is wider than the N64's, so each goes on to the screen's sides at the same scale. */
#include "doomdef.h"
#include "r_local.h"
#include "p_local.h"
#include "r_arm.h"

#define FIRESKY_WIDTH 64
#define FIRESKY_HEIGHT 64

enum { SKF_CLOUD = 1, SKF_THUNDER = 2, SKF_MOUNTAIN = 4 };

fixed_t FogNear;
int FogColor;
skyfunc_t R_RenderSKY;
int Skyfadeback;
int add_lightning = 0;

static uint8_t *SkyFireData[2];
static int FireSide, SkyPicSpace, SkyPicMount, SkyFlags;
static int SkyCloudColor;
static uint32_t FireSkyColor1, FireSkyColor2, skycloudv0col, skycloudv2col;
static float CloudX, CloudY, f_ThunderCounter, f_LightningCounter;
static picture_t cloudpic, firepic;

static void R_RenderSpaceSky(void);
static void R_RenderCloudSky(void);
static void R_RenderVoidSky(void);
static void R_RenderEvilSky(void);
static void R_RenderFireSky(void);
static void R_RenderDoomE1Sky(void);

/* grey pictures: a texel is how much of the colour there is */
static void grey(picture_t *p, const uint8_t *px)
{
	static uint32_t pal[256];
	int i;

	if (!pal[255])
		for (i = 0; i < 256; i++)
			pal[i] = DD_RGBA(i, i, i, 255);
	R_PicFromIndexed(p, px, 64, 64, 64, pal, 64, 64, 1);
}

void R_SetupSky(void)
{
	uint8_t *fire;

	if (!cloudpic.tex) {
		uint8_t *data = W_CacheLumpName("CLOUD", PU_STATIC, dec_jag);

		R_UnswapRows(data + 8, 64, 64);
		grey(&cloudpic, data + 8);
		Z_Free(data);
	}

	FogNear = 985;
	FogColor = PACKRGBA(0, 0, 0, 0);
	R_RenderSKY = NULL;
	SkyFlags = 0;
	CloudX = CloudY = 0;
	f_ThunderCounter = 180;
	f_LightningCounter = 0;
	add_lightning = 0;
	FireSide = 0;
	Skyfadeback = 0;
	SkyPicSpace = W_GetNumForName("SPACE");
	dd_background(0, 0, 0);

	switch (skytexture) {
	case 1:
	case 10:
		SkyFlags = SKF_CLOUD | SKF_THUNDER;
		R_RenderSKY = R_RenderCloudSky;
		SkyCloudColor = PACKRGBA(176, 128, 255, 255);
		if (skytexture == 10) {
			SkyPicMount = W_GetNumForName("MOUNTC");
			SkyFlags |= SKF_MOUNTAIN;
		}
		skycloudv0col = PACKRGBA(0, 0, 0, 255);
		skycloudv2col = PACKRGBA(0, 0, 21, 255);
		break;

	case 2:
		SkyFlags = SKF_CLOUD;
		R_RenderSKY = R_RenderCloudSky;
		SkyCloudColor = PACKRGBA(255, 48, 48, 255);
		skycloudv0col = skycloudv2col = PACKRGBA(16, 0, 0, 255);
		break;

	case 3:
	case 5:
		SkyFlags = SKF_CLOUD;
		R_RenderSKY = R_RenderCloudSky;
		SkyCloudColor = PACKRGBA(208, 112, 64, 255);
		if (skytexture == 3) {
			SkyPicMount = W_GetNumForName("MOUNTB");
			SkyFlags |= SKF_MOUNTAIN;
		} else {
			FogNear = 975;
			FogColor = PACKRGBA(48, 16, 8, 0);
		}
		skycloudv0col = PACKRGBA(0, 0, 0, 255);
		skycloudv2col = PACKRGBA(64, 16, 0, 255);
		break;

	case 4:
	case 9:
		R_RenderSKY = R_RenderFireSky;
		fire = W_CacheLumpName("FIRE", PU_LEVEL, dec_jag);
		SkyFireData[0] = fire + 8;
		SkyFireData[1] = Z_Malloc(FIRESKY_WIDTH * FIRESKY_HEIGHT, PU_LEVEL, NULL);
		memcpy(SkyFireData[1], SkyFireData[0], FIRESKY_WIDTH * FIRESKY_HEIGHT);
		grey(&firepic, SkyFireData[1]);
		if (skytexture == 4) {
			FireSkyColor1 = PACKRGBA(255, 0, 0, 255);
			FireSkyColor2 = PACKRGBA(255, 127, 0, 255);
		} else {
			FireSkyColor1 = PACKRGBA(0, 255, 0, 255);
			FireSkyColor2 = PACKRGBA(127, 127, 0, 255);
		}
		break;

	case 6:
		R_RenderSKY = R_RenderSpaceSky;
		break;

	case 7:
		FogNear = 995;
		R_RenderSKY = R_RenderEvilSky;
		break;

	case 8:
		R_RenderSKY = R_RenderVoidSky;
		FogNear = 975;
		FogColor = PACKRGBA(0, 64, 64, 0);
		break;

	case 11:
		R_RenderSKY = R_RenderSpaceSky;
		SkyPicMount = W_GetNumForName("MOUNTA");
		SkyFlags |= SKF_MOUNTAIN;
		break;
	}

	if (gamemap > 40) {
		R_RenderSKY = R_RenderDoomE1Sky;
		SkyCloudColor = 0x24242480;
		FogNear = 990;
		FogColor = 0x262626ff;
		skycloudv2col = 0x50505080;
		skycloudv0col = 0x00000080;
	}
}

/* ---------------------------------------------------------------- pictures that go round once in four screens' width */
typedef struct { picture_t pic; int lump, height; } skypic_t;
#define DOOM1MN (-2)

static const skypic_t *skypic(int lump)
{
	static skypic_t have[8];
	skypic_t *s;
	const uint8_t *data;
	uint8_t *own = NULL, *px;
	uint32_t pal[256];
	int w, h;

	for (s = have; s < have + 8 && s->pic.tex; s++)
		if (s->lump == lump)
			return s;
	if (s == have + 8)
		s = have;
	if (lump == DOOM1MN) {
		data = own = R_LoadFile("doom1mn.lmp", NULL);
		w = 256;
		h = 128;
	} else {
		data = W_CacheLumpNum(lump, PU_STATIC, dec_jag);
		w = (SwapShort(((spriteN64_t *)data)->width) + 7) & ~7;
		h = SwapShort(((spriteN64_t *)data)->height);
	}
	R_PaletteN64(pal, data + sizeof(spriteN64_t) + w * h, 256, 0);
	if (lump == DOOM1MN)
		pal[49] = 0;
	if ((pal[0] & 0xFFFFFF) == 0)
		pal[0] = 0;
	px = malloc(w * h);
	memcpy(px, data + sizeof(spriteN64_t), w * h);
	R_UnswapRows(px, w, h);
	R_PicFromIndexed(&s->pic, px, w, MIN(h, 128), w, pal, 256, 128, 0);
	free(px);
	s->lump = lump;
	s->height = MIN(h, 128);
	if (own)
		free(own);
	else
		Z_Free((void *)data);
	return s;
}

static float left(void) { return 160.0f - 160.0f * dd_wide(); }
static float right(void) { return 160.0f + 160.0f * dd_wide(); }

static void R_RenderSkyPic(int lump, int bottom, uint32_t col)
{
	const skypic_t *s = skypic(lump);
	const float l = left(), r = right(), u = (float)(-(int)(viewangle >> 22 & 255)) * recip256;
	const float ul = u + l / 320.0f, ur = u + r / 320.0f, v0 = recip256, v1 = (float)s->height * recip128;
	const float at[4][5] = { { l, bottom - s->height, 0.001f, ul, v0 }, { r, bottom - s->height, 0.001f, ur, v0 }, { l, bottom, 0.001f, ul, v1 }, { r, bottom, 0.001f, ur, v1 } };
	const uint32_t c[4] = { col, col, col, col };
	const DdMat m = { s->pic.tex, DD_SEE, 1, DD_REPEAT, DD_CLAMP };

	dd_sky(&m, at, c, NULL);
}

static void R_RenderSpaceSky(void)
{
	R_RenderSkyPic(SkyPicSpace, 128, DD_WHITE);
	if (SkyFlags & SKF_MOUNTAIN)
		R_RenderSkyPic(SkyPicMount, 170, DD_WHITE);
}

/* ---------------------------------------------------------------- clouds and thunder */
static void R_RenderClouds(void)
{
	/* a ceiling of them, from the top of the screen to its middle (after Doom 64 EX) */
	const float pos = TRUEANGLES(viewangle) * 0.0055555555f, k = dd_wide();
	const float wn = 0.00625f, wf = 0.003333f;
	const uint32_t c = DD_COLOR(SkyCloudColor) | 0xFF000000u;
	const uint32_t col[4] = { c, c, c, c }, ofs[4] = { DD_COLOR(skycloudv0col), DD_COLOR(skycloudv0col), DD_COLOR(skycloudv2col), DD_COLOR(skycloudv2col) };
	const DdMat m = { cloudpic.tex, DD_SOLID, 1, DD_REPEAT, DD_REPEAT };
	float u0, u1, v0, uc, uh;

	if (!gamepaused) {
		CloudX -= (float)(finecosine[viewangle >> ANGLETOFINESHIFT] >> 10) * (f_vblsinframe[0] * 0.5f) * recip64k;
		CloudY += (float)(finesine[viewangle >> ANGLETOFINESHIFT] >> 9) * (f_vblsinframe[0] * 0.5f) * recip64k;
		CloudX -= floorf(CloudX);
		CloudY -= floorf(CloudY);
	}
	v0 = CloudY;
	uc = CloudX - pos + 0.75f;
	uh = 0.75f * k;
	u0 = uc - uh;
	u1 = uc + uh;
	{
		const float at[4][5] = {
			{ 160.0f - 300.0f * k, 0, wn, u0, v0 }, { 160.0f + 300.0f * k, 0, wn, u1, v0 },
			{ 160.0f - 160.0f * k, 120, wf, u0, v0 + 2.0f }, { 160.0f + 160.0f * k, 120, wf, u1, v0 + 2.0f } };

		dd_sky(&m, at, col, ofs);
	}
}

static void R_CloudThunder(void)
{
	if (gamepaused)
		return;
	f_ThunderCounter -= f_vblsinframe[0];
	if (f_ThunderCounter > 0.0f)
		return;
	if (f_LightningCounter == 0) {
		S_StartSound(NULL, sfx_thndrlow + (M_Random() & 1));
		if (menu_settings.Rumble)
			I_Rumble(rumble_patterns[rumble_thunder]);
	} else if (!(f_LightningCounter < 6)) {
		/* over, after six flickers */
		const int rand = M_Random() & 7;

		f_ThunderCounter = (float)(((((rand << 4) - rand) << 2) + 60) << 1);
		f_LightningCounter = 0;
		return;
	}
	if (!add_lightning && ((int)f_LightningCounter & 1) == 0) {
		skycloudv0col += 0x11111100;
		skycloudv2col += 0x11111100;
		add_lightning = 1;
	} else if (add_lightning && ((int)f_LightningCounter & 1) != 0) {
		skycloudv0col -= 0x11111100;
		skycloudv2col -= 0x11111100;
		add_lightning = 0;
	}
	f_ThunderCounter = (float)(((M_Random() & 7) + 1) << 1);
	f_LightningCounter += 1.0f;
}

static void R_RenderCloudSky(void)
{
	if (SkyFlags & SKF_CLOUD)
		R_RenderClouds();
	if (SkyFlags & SKF_THUNDER)
		R_CloudThunder();
	if (SkyFlags & SKF_MOUNTAIN)
		R_RenderSkyPic(SkyPicMount, 170, DD_WHITE);
}

static void R_RenderDoomE1Sky(void)
{
	R_RenderClouds();
	R_RenderSkyPic(DOOM1MN, 176, 0xFF808080u);
}

/* ---------------------------------------------------------------- the void, and what is in it */
static void R_RenderVoidSky(void) { dd_background(0.0f, 0.22f, 0.22f); }

static void R_RenderEvilSky(void)
{
	int color = 0;

	if (Skyfadeback) {
		Skyfadeback = MIN(Skyfadeback + 4, 255);
		color = MIN(Skyfadeback, 128);
	}
	if (Skyfadeback < 255) {
		R_RenderSkyPic(SkyPicSpace, 128, DD_WHITE);
		R_RenderSkyPic(SkyPicSpace, 240, DD_WHITE);
	}
	if (Skyfadeback) {
		extern void M_DrawBackdrop(d64_bg_enum_t bg, int alpha);

		M_DrawBackdrop(EVIL, color);
	}
}

/* ---------------------------------------------------------------- fire (Doom 64 Ultra's way of it) */
static int R_SpreadFire(uint8_t *src, uint8_t *srcoffset, int x, int rand)
{
	const int pixel = *srcoffset;

	if (pixel != 0) {
		const int r = rndtable[rand];
		uint8_t *to = &src[(x - (r & 3) + 1) & (FIRESKY_WIDTH - 1)];

		rand = (rand + 2) & 0xff;
		*(to - FIRESKY_WIDTH) = pixel - ((r & 1) << 4);
	} else
		*(srcoffset - FIRESKY_WIDTH) = 0;
	return rand;
}

static void R_RenderFireSky(void)
{
	static int last_f_gametic = 0;
	const float l = left(), r = right(), u = (float)(-(int)(viewangle >> 22 & 255)) * recip256;
	const float ul = u + 5.0f * l / 320.0f, ur = u + 5.0f * r / 320.0f;
	const uint32_t hot = DD_COLOR(FireSkyColor2), cool = DD_COLOR(FireSkyColor1);
	const float at[4][5] = { { l, 0, 0.001f, ul, 0 }, { r, 0, 0.001f, ur, 0 }, { l, 120, 0.001f, ul, 1 }, { r, 120, 0.001f, ur, 1 } };
	const uint32_t col[4] = { cool, cool, hot, hot };
	DdMat m = { 0, DD_SOLID, 1, DD_REPEAT, DD_CLAMP };

	if ((int)f_gametic > (int)f_gamevbls && ((int)f_gametic & 1) && !gamepaused && last_f_gametic != (int)f_gametic) {
		uint8_t *buff = SkyFireData[FireSide], *src;
		int x, y, rand;

		last_f_gametic = (int)f_gametic;
		memcpy(buff, SkyFireData[FireSide ^ 1], FIRESKY_WIDTH * FIRESKY_HEIGHT);
		rand = M_Random() & 0xff;
		for (x = 0; x < FIRESKY_WIDTH; x++)
			for (src = buff + FIRESKY_WIDTH, y = 1; y < FIRESKY_HEIGHT; y++, src += FIRESKY_WIDTH)
				rand = R_SpreadFire(src, src + x, x, rand);
		FireSide ^= 1;
		grey(&firepic, buff);
	}
	m.tex = firepic.tex;
	dd_sky(&m, at, col, NULL);
}
