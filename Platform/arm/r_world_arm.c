/* r_world_arm.c -- the world, the things in it and the weapon, for the console (takes the place of src/r_phase3.c and src/r_lights.c).
 *
 * The BSP walk (src/r_phase1.c) leaves the subsectors that can be seen, near ones first. Their walls, floors and ceilings are described here as triangles
 * in the world, from the far ones to the near; what is solid is drawn by the graphics chip in the order it likes best, what can be seen through in this
 * one. The projectiles', torches' and gun flashes' light is worked out for every vertex once, on walls and floors that are cut finely enough for it. */
#include "doomdef.h"
#include "r_local.h"
#include "p_local.h"
#include <math.h>
#include "r_arm.h"

render_state_t global_render_state;
extern int lightidx;
extern projectile_light_t projectile_lights[NUM_DYNLIGHT];
extern fvertex_t **split_verts;
extern int Wireframe;
void draw_wire(const DdVtx *v, int n, const uint16_t *idx, int ni);

static int smooth(void) { return menu_settings.VideoFilter != 0; }

/* ---------------------------------------------------------------- light */

/* a sector's flicker and glow: some of its colour over again */
static uint32_t glow(uint32_t c, int level)
{
	unsigned r = c & 255, g = c >> 8 & 255, b = c >> 16 & 255;

	if (level <= 0)
		return 0;
	r = r * level >> 6;
	g = g * level >> 6;
	b = b * level >> 6;
	return DD_RGBA(MIN(r, 255), MIN(g, 255), MIN(b, 255), 0);
}

static void ready_lights(void)
{
	int i;

	for (i = 0; i <= lightidx; i++) {
		projectile_light_t *l = &projectile_lights[i];
		const float y = l->y;

		l->y = l->z;
		l->z = -y;
		l->distance = 1.0f / l->radius;
	}
}

/* what of the lights in the mask reaches a vertex, with its sector's own colour. (The Dreamcast added it to the texture, as a haze over it: its chip
 * can't brighten a texel. Here it lights the texture up.) */
static void shine(DdVtx *v, uint32_t mask)
{
	float r = 0, g = 0, b = 0, m;

	while (mask) {
		const projectile_light_t *l = &projectile_lights[__builtin_ctz(mask)];
		const float dx = l->x - v->x, dy = l->y - v->y, dz = l->z - v->z, d2 = dx * dx + dy * dy + dz * dz;

		mask &= mask - 1;
		if (d2 < l->radius * l->radius) {
			const float k = (l->radius - sqrtf(d2)) * l->distance;

			r += l->r * k;
			g += l->g * k;
			b += l->b * k;
		}
	}
	if (r + g + b <= 0.0f)
		return;
	r += (float)(v->col & 255) * recip255;
	g += (float)(v->col >> 8 & 255) * recip255;
	b += (float)(v->col >> 16 & 255) * recip255;
	m = MAX4(1.0f, r, g, b);
	m = 255.0f / m;		/* too bright: as bright as it goes, in its own colour */
	v->col = DD_RGBA((int)(r * m), (int)(g * m), (int)(b * m), v->col >> 24);
}

/* the subsector's lights (R_LightTest) */
static uint32_t here(void) { return global_render_state.global_lit & 0xFFFF; }

static uint32_t mixed(uint32_t a, uint32_t b, float t)
{
	const int k = (int)(t * 256.0f);
	uint32_t o = 0;
	int i;

	for (i = 0; i < 32; i += 8)
		o |= (uint32_t)(((int)(a >> i & 255) * (256 - k) + (int)(b >> i & 255) * k) >> 8) << i;
	return o;
}

static void put(const DdMat *m, const DdVtx *v, int n, const uint16_t *idx, int ni)
{
	dd_tris(m, v, n, idx, ni);
	if (Wireframe)
		draw_wire(v, n, idx, ni);
}

/* ---------------------------------------------------------------- the subsectors */
void R_WallPrep(seg_t *seg);
static void R_RenderWorld(subsector_t *sub);
static void R_RenderWall(seg_t *seg, int flags, int texture, int topHeight, int bottomHeight, int topOffset, int bottomOffset, int topColor, int bottomColor);
static void R_RenderSwitch(seg_t *seg, int texture, int topOffset, int color);
void R_RenderPlane(leaf_t *leaf, int numverts, float zpos, int texture, int xpos, int ypos, int color, int ceiling, int lightlevel, int alpha);
static void R_RenderThings(subsector_t *sub);
static void R_RenderLaser(mobj_t *thing);

void R_RenderAll(void)
{
	ready_lights();
	while (endsubsector--, endsubsector >= solidsubsectors) {
		subsector_t *sub = *endsubsector;

		frontsector = sub->sector;
		R_RenderWorld(sub);
		sub->drawindex = 0x7fff;
	}
}

static float height_now(fixed_t was, fixed_t is)
{
	return menu_settings.Interpolate ? interpolate(was, is, f_gametic - f_lastgametic) * recip64k : (float)(is >> FRACBITS);
}

static void R_RenderWorld(subsector_t *sub)
{
	leaf_t *lf = &leafs[sub->leaf];
	int i;

	global_render_state.global_sub = sub;
	global_render_state.global_lit = sub->lit;
	global_render_state.dont_color = 0;

	for (i = 0; i < sub->numverts; i++)
		if (lf[i].seg && (lf[i].seg->flags & 1))
			R_WallPrep(lf[i].seg);

	if (frontsector->ceilingpic != -1 && viewz < frontsector->ceilingheight) {
		const int scroll = frontsector->flags & MS_SCROLLCEILING;

		R_RenderPlane(lf, sub->numverts, height_now(frontsector->old_ceilingheight, frontsector->ceilingheight), textures[frontsector->ceilingpic],
			scroll ? frontsector->xoffset : 0, scroll ? frontsector->yoffset : 0, lights[frontsector->colors[0]].rgba, 1, frontsector->lightlevel, 255);
	}

	if (frontsector->floorpic != -1 && frontsector->floorheight < viewz) {
		const int scroll = frontsector->flags & MS_SCROLLFLOOR, color = lights[frontsector->colors[1]].rgba;
		const float z = height_now(frontsector->old_floorheight, frontsector->floorheight);

		if (!(frontsector->flags & MS_LIQUIDFLOOR))
			R_RenderPlane(lf, sub->numverts, z, textures[frontsector->floorpic], scroll ? frontsector->xoffset : 0, scroll ? frontsector->yoffset : 0,
				color, 0, frontsector->lightlevel, 255);
		else {
			const fixed_t x = scroll ? frontsector->xoffset : scrollfrac, y = scroll ? frontsector->yoffset : 0;

			R_RenderPlane(lf, sub->numverts, z, textures[frontsector->floorpic + 1], x, y, color, 0, frontsector->lightlevel, 255);
			/* the clear layer over it isn't lit */
			global_render_state.dont_color = 1;
			R_RenderPlane(lf, sub->numverts, z + 4, textures[frontsector->floorpic], -y, x, color, 0, frontsector->lightlevel, 160);
			global_render_state.dont_color = 0;
		}
	}
	R_RenderThings(sub);
}

void R_WallPrep(seg_t *seg)
{
	sector_t *backsector;
	line_t *li;
	side_t *side;
	fixed_t f_ceilingheight;
	fixed_t f_floorheight;
	fixed_t b_ceilingheight;
	fixed_t b_floorheight;
	fixed_t m_top;
	fixed_t m_bottom;
	fixed_t rowoffs;
	fixed_t height;
	int frontheight;
	int sideheight;
	int pic;

	unsigned int r1, g1, b1;
	unsigned int r2, g2, b2;
	float rn, gn, bn;
	float scale;
	unsigned int thingcolor;
	unsigned int upcolor;
	unsigned int lowcolor;
	unsigned int topcolor;
	unsigned int bottomcolor;
	unsigned int tmp_upcolor;
	unsigned int tmp_lowcolor;
	int curRowoffset;

	// [Striker] Lerp stuff
	float t = f_gametic - f_lastgametic;

	r1 = g1 = b1 = 0;
	r2 = g2 = b2 = 0;

	topcolor = tmp_upcolor = bottomcolor = tmp_lowcolor = 0;

	li = seg->linedef;
	side = seg->sidedef;

	// [GEC] Prevents errors in textures in T coordinates, but is not applied to switches
	curRowoffset = (side->rowoffset & (127 << FRACBITS)) >> FRACBITS;

	thingcolor = lights[frontsector->colors[2]].rgba;
	upcolor = lights[frontsector->colors[3]].rgba;
	lowcolor = lights[frontsector->colors[4]].rgba;

	// get front side top and bottom
	if (menu_settings.Interpolate) {
		f_ceilingheight = (fixed_t)interpolate(frontsector->old_ceilingheight, frontsector->ceilingheight, t) >> FRACBITS;
		f_floorheight = (fixed_t)interpolate(frontsector->old_floorheight, frontsector->floorheight, t) >> FRACBITS;
	} else {
		f_ceilingheight = frontsector->ceilingheight >> FRACBITS;
		f_floorheight = frontsector->floorheight >> FRACBITS;
	}

	frontheight = f_ceilingheight - f_floorheight;

	if (li->flags & ML_BLENDING) {
		r1 = ((upcolor >> 24) & 0xff);
		g1 = ((upcolor >> 16) & 0xff);
		b1 = ((upcolor >> 8) & 0xff);
		r2 = ((lowcolor >> 24) & 0xff);
		g2 = ((lowcolor >> 16) & 0xff);
		b2 = ((lowcolor >> 8) & 0xff);
		tmp_upcolor = upcolor;
		tmp_lowcolor = lowcolor;
	} else {
		topcolor = thingcolor;
		bottomcolor = thingcolor;
	}

	m_bottom = f_floorheight; // set middle bottom
	m_top = f_ceilingheight;  // set middle top

	backsector = seg->backsector;
	if (backsector) {
		if (menu_settings.Interpolate) {
			b_floorheight = (fixed_t)interpolate(backsector->old_floorheight, backsector->floorheight, t) >> FRACBITS;
			b_ceilingheight = (fixed_t)interpolate(backsector->old_ceilingheight, backsector->ceilingheight, t) >> FRACBITS;
		} else {
			b_floorheight = backsector->floorheight >> FRACBITS;
			b_ceilingheight = backsector->ceilingheight >> FRACBITS;
		}

		if ((b_ceilingheight < f_ceilingheight) && (backsector->ceilingpic != -1)) {
			height = f_ceilingheight - b_ceilingheight;

			if (li->flags & ML_DONTPEGTOP)
				rowoffs = curRowoffset + height;
			else
				rowoffs = ((height + 127) & ~127) + curRowoffset;

			if (li->flags & ML_BLENDING) {
				if (frontheight && !(li->flags & ML_BLENDFULLTOP)) {
					sideheight = b_ceilingheight - f_ceilingheight;

					scale = (float)sideheight * (1.0f / (float)frontheight);

					rn = ((float)r1 - (float)r2) * scale + (float)r1;
					gn = ((float)g1 - (float)g2) * scale + (float)g1;
					bn = ((float)b1 - (float)b2) * scale + (float)b1;
					float maxc = MAX4(255.0f, rn, gn, bn);
					maxc = 255.0f * (1.0f / maxc);
					rn *= maxc;
					gn *= maxc;
					bn *= maxc;

					tmp_lowcolor = ((int)rn << 24) | ((int)gn << 16) | ((int)bn << 8) | 0xff;
				}

				if (li->flags & ML_INVERSEBLEND) {
					bottomcolor = tmp_upcolor;
					topcolor = tmp_lowcolor;
				} else {
					topcolor = tmp_upcolor;
					bottomcolor = tmp_lowcolor;
				}

				// clip middle color upper
				upcolor = tmp_lowcolor;
			}

			R_RenderWall(seg, li->flags, textures[side->toptexture],
						f_ceilingheight, b_ceilingheight,
						rowoffs - height, rowoffs,
						topcolor, bottomcolor);

			m_top = b_ceilingheight; // clip middle top height

			if ((li->flags & (ML_CHECKFLOORHEIGHT | ML_SWITCHX08)) == ML_SWITCHX08) {
				if (SWITCHMASK(li->flags) == ML_SWITCHX04) {
					pic = side->bottomtexture;
					rowoffs = side->rowoffset >> FRACBITS;
				} else {
					pic = side->midtexture;
					rowoffs = side->rowoffset >> FRACBITS;
				}
				R_RenderSwitch(seg, pic, b_ceilingheight + rowoffs + 48, thingcolor);
			}
		}

		if (f_floorheight < b_floorheight) {
			height = f_ceilingheight - b_floorheight;

			if ((li->flags & ML_DONTPEGBOTTOM) == 0)
				rowoffs = curRowoffset;
			else
				rowoffs = height + curRowoffset;

			if (li->flags & ML_BLENDING) {
				if (frontheight && !(li->flags & ML_BLENDFULLBOTTOM)) {
					sideheight = b_floorheight - f_ceilingheight;

					scale = (float)sideheight * (1.0f / (float)frontheight);

					rn = ((float)r1 - (float)r2) * scale + (float)r1;
					gn = ((float)g1 - (float)g2) * scale + (float)g1;
					bn = ((float)b1 - (float)b2) * scale + (float)b1;

					float maxc = MAX4(255.0f, rn, gn, bn);
					maxc = 255.0f * (1.0f / maxc);
					rn *= maxc;
					gn *= maxc;
					bn *= maxc;

					tmp_upcolor = ((int)rn << 24) | ((int)gn << 16) | ((int)bn << 8) | 0xff;
				}

				topcolor = tmp_upcolor;
				bottomcolor = lowcolor;

				// clip middle color lower
				lowcolor = tmp_upcolor;
			}

			R_RenderWall(seg, li->flags, textures[side->bottomtexture],
						b_floorheight, f_floorheight,
						rowoffs, rowoffs + (b_floorheight - f_floorheight),
						topcolor, bottomcolor);

			m_bottom = b_floorheight; // clip middle bottom height
			if ((li->flags & (ML_CHECKFLOORHEIGHT | ML_SWITCHX08)) == ML_CHECKFLOORHEIGHT) {
				if (SWITCHMASK(li->flags) == ML_SWITCHX02) {
					pic = side->toptexture;
					rowoffs = side->rowoffset >> FRACBITS;
				} else {
					pic = side->midtexture;
					rowoffs = side->rowoffset >> FRACBITS;
				}
				R_RenderSwitch(seg, pic, b_floorheight + rowoffs - 16, thingcolor);
			}
		}

		if (!(li->flags & ML_DRAWMASKED))
			return;
	}

	height = m_top - m_bottom;

	if (li->flags & ML_DONTPEGBOTTOM)
		rowoffs = ((height + 127) & ~127) + curRowoffset;
	else if (li->flags & ML_DONTPEGTOP)
		rowoffs = curRowoffset - m_bottom;
	else
		rowoffs = curRowoffset + height;

	if (li->flags & ML_BLENDING) {
		topcolor = upcolor;
		bottomcolor = lowcolor;
	}

	R_RenderWall(seg, li->flags, textures[side->midtexture], m_top,
				 m_bottom, rowoffs - height, rowoffs, topcolor,
				 bottomcolor);

	if ((li->flags & (ML_CHECKFLOORHEIGHT | ML_SWITCHX08)) == (ML_CHECKFLOORHEIGHT | ML_SWITCHX08)) {
		if (SWITCHMASK(li->flags) == ML_SWITCHX02) {
			pic = side->toptexture;
			rowoffs = side->rowoffset >> FRACBITS;
		} else {
			pic = side->bottomtexture;
			rowoffs = side->rowoffset >> FRACBITS;
		}
		R_RenderSwitch(seg, pic, m_bottom + rowoffs + 48, thingcolor);
	}
}


/* how many pieces a wall is cut into for the light on it */
static int cuts(float d) { return d > 256.0f ? 4 : d > 128.0f ? 3 : d > 96.0f ? 2 : 1; }

static void R_RenderWall(seg_t *seg, int flags, int texture, int topHeight, int bottomHeight, int topOffset, int bottomOffset, int topColor, int bottomColor)
{
	const picture_t *t;
	const uint32_t tcol = DD_COLOR(topColor), bcol = DD_COLOR(bottomColor);
	const uint32_t tofs = glow(tcol, frontsector->lightlevel), bofs = glow(bcol, frontsector->lightlevel);
	const int off = ((seg->sidedef->textureoffset + seg->offset) & (127 << FRACBITS)) >> FRACBITS;
	const float x1 = seg->v1->x >> FRACBITS, z1 = -(seg->v1->y >> FRACBITS), x2 = seg->v2->x >> FRACBITS, z2 = -(seg->v2->y >> FRACBITS);
	uint32_t mask = here();
	int nx = 1, ny = 1, i, j, n = 0, ni = 0;
	DdVtx v[25];
	uint16_t idx[96];
	DdMat m;

	if (texture == 16 || (t = R_WallPic((texture >> 4) - firsttex, texture & 15)) == NULL)
		return;
	m.tex = t->tex;
	m.kind = (tcol >> 24) < 255 || (bcol >> 24) < 255 ? DD_SEE : t->holes ? DD_HOLES : DD_SOLID;
	m.linear = smooth();
	m.wu = flags & ML_HMIRROR ? DD_MIRROR : DD_REPEAT;
	m.wv = flags & ML_VMIRROR ? DD_MIRROR : DD_REPEAT;

	if (mask) {	/* only the lights that are in front of it */
		uint32_t k = mask, on = 0;

		for (; k; k &= k - 1) {
			const projectile_light_t *l = &projectile_lights[__builtin_ctz(k)];

			if ((l->x - x1) * seg->nx + (l->z - z1) * seg->nz > 0.0f)
				on |= k & -k;
		}
		mask = on;
	}
	if (mask && gamemap != 28 && quickDistCheck(D_abs(seg->v1->x - viewx), D_abs(seg->v1->y - viewy), 512 << FRACBITS)) {
		nx = MAX(cuts(fabsf(x2 - x1)), cuts(fabsf(z2 - z1)));
		ny = cuts((float)abs(topHeight - bottomHeight));
	}
	{
		const float u1 = (float)off / (float)t->w, u2 = (float)(off + (seg->length >> 4)) / (float)t->w;
		const float v1 = (float)topOffset / (float)t->h, v2 = (float)bottomOffset / (float)t->h;

		for (i = 0; i <= ny; i++) {
			const float b = (float)i / (float)ny;
			const uint32_t col = i == 0 ? tcol : i == ny ? bcol : mixed(tcol, bcol, b), ofs = i == 0 ? tofs : i == ny ? bofs : mixed(tofs, bofs, b);

			for (j = 0; j <= nx; j++, n++) {
				const float a = (float)j / (float)nx;

				v[n].x = x1 + (x2 - x1) * a;
				v[n].y = (float)topHeight + (float)(bottomHeight - topHeight) * b;
				v[n].z = z1 + (z2 - z1) * a;
				v[n].u = u1 + (u2 - u1) * a;
				v[n].v = v1 + (v2 - v1) * b;
				v[n].col = col;
				v[n].ofs = ofs;
				if (mask)
					shine(&v[n], mask);
				if (i < ny && j < nx) {
					const uint16_t q = (uint16_t)n, r = (uint16_t)(n + nx + 1);

					idx[ni++] = q; idx[ni++] = q + 1; idx[ni++] = r;
					idx[ni++] = r; idx[ni++] = q + 1; idx[ni++] = r + 1;
				}
			}
		}
	}
	put(&m, v, n, idx, ni);
}

static const uint16_t kQuad[6] = { 0, 1, 2, 2, 1, 3 };

static void R_RenderSwitch(seg_t *seg, int texture, int topOffset, int color)
{
	const picture_t *t;
	const uint32_t col = DD_COLOR(color), ofs = glow(col, frontsector->lightlevel);
	const angle_t a = seg->angle >> ANGLETOFINESHIFT;
	const fixed_t c = finecosine[a] << 1, s = finesine[a] << 1;
	const fixed_t x = (seg->linedef->v1->x + seg->linedef->v2->x) / 2, y = (seg->linedef->v1->y + seg->linedef->v2->y) / 2;
	DdVtx v[4];
	DdMat m;
	int i;

	if (texture <= 1 || (t = R_WallPic(texture, 0)) == NULL)
		return;
	m.tex = t->tex;
	m.kind = t->holes ? DD_HOLES : DD_SOLID;
	m.linear = smooth();
	m.wu = m.wv = DD_CLAMP;
	for (i = 0; i < 4; i++) {
		const int right = i & 1, low = i >> 1;

		v[i].x = (float)((right ? x + (c << 3) + s : x - (c << 3) + s) >> FRACBITS);
		v[i].z = (float)((right ? -y - (s << 3) + c : -y + (s << 3) + c) >> FRACBITS);
		v[i].y = (float)topOffset - (low ? 32.0f : 0.0f);
		v[i].u = right;
		v[i].v = low;
		v[i].col = col;
		v[i].ofs = ofs;
		shine(&v[i], here());
	}
	put(&m, v, 4, kQuad, 6);
}

/* ---------------------------------------------------------------- floors and ceilings */
void R_RenderPlane(leaf_t *lf, int numverts, float zpos, int texture, int xpos, int ypos, int color, int ceiling, int lightlevel, int alpha)
{
	const picture_t *t = R_WallPic((texture >> 4) - firsttex, texture & 15);
	const uint32_t col = DD_COLOR_A(color, alpha), ofs = glow(col, lightlevel);
	const vertex_t *v0 = lf[0].vertex;
	/* the texture's place, kept small: near the first corner */
	const int bx = ((v0->x + xpos) >> FRACBITS) & -64, by = ((v0->y + ypos) >> FRACBITS) & -64;
	const float ox = (float)((xpos >> FRACBITS) - bx), oy = (float)((ypos >> FRACBITS) - by);
	const fvertex_t *split = NULL;
	uint32_t mask = global_render_state.dont_color ? 0 : here(), k, on = 0;
	DdVtx v[64];
	uint16_t idx[192];
	DdMat m;
	int n = 0, ni = 0, i;

	if (t == NULL)
		return;
	if (numverts > 32)
		numverts = 32;
	m.tex = t->tex;
	m.kind = alpha != 255 ? DD_SEE : t->holes ? DD_HOLES : DD_SOLID;
	m.linear = smooth();
	m.wu = m.wv = DD_REPEAT;

	for (k = mask; k; k &= k - 1) {	/* only the lights over the floor, or under the ceiling */
		const float dy = projectile_lights[__builtin_ctz(k)].y - zpos;

		if (ceiling ? dy < 0.0f : dy > 0.0f)
			on |= k & -k;
	}
	mask = on;
	if (mask && global_render_state.global_sub->is_split && !global_render_state.floor_split_override && !global_render_state.dont_bump) {
		const int dx = (players[0].mo->x >> FRACBITS) - (v0->x >> FRACBITS), dz = (v0->y >> FRACBITS) - (players[0].mo->y >> FRACBITS);

		if (quickDistCheck(dx, dz, 640))
			split = split_verts[global_render_state.global_sub->index];
	}

#define CORNER(px, py) do { DdVtx *o = &v[n++]; const float cx = (px), cy = (py); \
		o->x = cx; o->y = zpos; o->z = -cy; o->u = (cx + ox) * recip64; o->v = -(cy + oy) * recip64; o->col = col; o->ofs = ofs; } while (0)
#define LEAF(j) CORNER((float)(lf[j].vertex->x >> FRACBITS), (float)(lf[j].vertex->y >> FRACBITS))
#define FACE(a, b, c) (idx[ni++] = (uint16_t)(a), idx[ni++] = (uint16_t)(b), idx[ni++] = (uint16_t)(c))
	if (!split) {
		for (i = 0; i < numverts; i++)
			LEAF(i);
		for (i = 2; i < numverts; i++)
			FACE(0, i - 1, i);
		if (mask)
			for (i = 0; i < n; i++)
				shine(&v[i], mask);
		put(&m, v, n, idx, ni);
		return;
	}
	/* every edge halved (src/p_setup.c): four triangles for the odd one, eight for each pair after it */
	{
		const int odd = numverts & 1;
		int at;

		if (odd) {
			for (i = 0; i < 3; i++)
				LEAF(i);
			for (i = 0; i < 3; i++)
				CORNER(split[i].x, split[i].y);		/* 3: 0-1, 4: 1-2, 5: 2-0 */
			FACE(0, 3, 5); FACE(1, 4, 3); FACE(2, 5, 4); FACE(3, 4, 5);
		}
		for (at = odd ? 2 : 1; at + 1 < numverts; at += 2) {
			const fvertex_t *s = &split[(5 * (odd ? at : at - 1)) >> 1];
			const int b = n;

			if (n + 9 > 64 || ni + 24 > 192) {
				if (mask)
					for (i = 0; i < n; i++)
						shine(&v[i], mask);
				put(&m, v, n, idx, ni);
				n = ni = 0;
				at -= 2;
				continue;
			}
			LEAF(at); LEAF(at + 1); LEAF(at + 2 < numverts ? at + 2 : 0); LEAF(0);
			for (i = 0; i < 5; i++)
				CORNER(s[i].x, s[i].y);		/* 4: 1-2, 5: 2-3, 6: 3-1, 7: 3-0, 8: 1-0 */
			FACE(b, b + 4, b + 6); FACE(b + 4, b + 1, b + 5); FACE(b + 5, b + 2, b + 6); FACE(b + 4, b + 5, b + 6);
			FACE(b + 2, b + 7, b + 6); FACE(b + 7, b + 3, b + 8); FACE(b + 8, b, b + 6); FACE(b + 6, b + 7, b + 8);
		}
	}
	for (i = 0; i < n; i++)
		shine(&v[i], mask);
	put(&m, v, n, idx, ni);
#undef CORNER
#undef LEAF
#undef FACE
}

/* ---------------------------------------------------------------- the things */
static void R_RenderThings(subsector_t *sub)
{
	const float t = f_gametic - f_lastgametic;
	vissprite_t *s;

	for (s = sub->vissprite; s; s = s->next) {
		mobj_t *thing = s->thing;
		const spritepic_t *p;
		fixed_t x = thing->x, y = thing->y, z = thing->z, xx, yy;
		uint32_t col, ofs;
		float x1, z1, x2, z2, top, dx, dz, u1 = 0, u2 = 1;
		DdVtx v[4];
		DdMat m;
		int i, w, h;

		if (thing->flags & MF_RENDERLASER) {
			R_RenderLaser(thing);
			continue;
		}
		p = R_SpritePic(s->lump, thing->info->palette);
		w = p->width;
		h = p->height;
		col = DD_COLOR_A(thing->frame & FF_FULLBRIGHT ? 0xffffffff : (unsigned)lights[s->sector->colors[2]].rgba, thing->alpha);
		ofs = glow(col, s->sector->lightlevel);
		if (menu_settings.Interpolate) {
			x = interpolate(thing->old_x, thing->x, t);
			y = interpolate(thing->old_y, thing->y, t);
			z = interpolate(thing->old_z, thing->z, t);
		}
		if (s->flip) {
			xx = x + p->xoffs * viewsin;
			yy = y - p->xoffs * viewcos;
			x2 = xx >> FRACBITS;
			x1 = (xx - w * viewsin) >> FRACBITS;
			z2 = -yy >> FRACBITS;
			z1 = -(yy + w * viewcos) >> FRACBITS;
			u1 = 1;
			u2 = 0;
		} else {
			xx = x - p->xoffs * viewsin;
			yy = y + p->xoffs * viewcos;
			x2 = (xx + w * viewsin) >> FRACBITS;
			x1 = xx >> FRACBITS;
			z2 = -(yy - w * viewcos) >> FRACBITS;
			z1 = -yy >> FRACBITS;
		}
		top = (float)((z >> FRACBITS) + p->yoffs);
		/* its picture has a clear border, a texel wide: so has it */
		dx = viewsin * recip64k;
		dz = viewcos * recip64k;
		m.tex = p->pic.tex;
		m.kind = DD_SEE;	/* (soft edges; they come far ones first) */
		m.linear = smooth();
		m.wu = m.wv = DD_CLAMP;
		for (i = 0; i < 4; i++) {
			v[i].x = i & 1 ? x2 + dx : x1 - dx;
			v[i].z = i & 1 ? z2 + dz : z1 - dz;
			v[i].y = i & 2 ? top - (float)h - 1.0f : top + 1.0f;
			v[i].u = i & 1 ? u2 : u1;
			v[i].v = i >> 1;
			v[i].col = col;
			v[i].ofs = ofs;
			shine(&v[i], here());
		}
		put(&m, v, 4, kQuad, 6);
	}
}

/* a beam: red along its middle, nothing at its edges */
static void R_RenderLaser(mobj_t *thing)
{
	static const uint16_t idx[12] = { 0, 1, 2, 0, 2, 3, 0, 3, 5, 3, 4, 5 };
	const laserdata_t *l = (laserdata_t *)thing->extradata;
	const DdMat m = { 0, DD_ADD, 0, 0, 0 };
	DdVtx v[6];
	int i;

	for (i = 0; i < 6; i++) {
		static const int8_t end[6] = { 0, 0, 1, 1, 1, 0 }, off[6] = { 0, -1, -1, 0, 1, 1 };
		const fixed_t x = end[i] ? l->x2 : l->x1, y = end[i] ? l->y2 : l->y1, z = end[i] ? l->z2 : l->z1;

		v[i].x = (float)((x + off[i] * l->slopey) >> FRACBITS);
		v[i].y = (float)(z >> FRACBITS);
		v[i].z = (float)(-(y - off[i] * l->slopex) >> FRACBITS);
		v[i].u = v[i].v = 0;
		v[i].col = off[i] ? DD_RGBA(0, 0, 0, 255) : DD_RGBA(255, 0, 0, 255);
		v[i].ofs = 0;
	}
	put(&m, v, 6, idx, 12);
}

/* ---------------------------------------------------------------- the weapon */
void R_RenderPSprites(void)
{
	const angle_t a = viewangle >> ANGLETOFINESHIFT;
	DdVtx eye;
	pspdef_t *psp = &viewplayer->psprites[0];
	int i;

	if (gamemap == 33)
		return;
	eye.x = (float)((8 * finecosine[a] + players[0].mo->x) >> FRACBITS);
	eye.y = (float)(players[0].mo->z >> FRACBITS);
	eye.z = -(float)((8 * finesine[a] + players[0].mo->y) >> FRACBITS);

	for (i = 0; i < NUMPSPRITES; i++, psp++) {
		const state_t *state = psp->state;
		const spritepic_t *p;
		uint32_t col, ofs = 0;
		int lump, x, y, w, alpha;
		DdMat m = { 0, DD_SEE, (uint8_t)smooth(), DD_CLAMP, DD_CLAMP };

		if (!state)
			continue;
		lump = sprites[state->sprite].spriteframes[state->frame & FF_FRAMEMASK].lump[0];
		p = R_SpritePic(lump, 0);
		alpha = viewplayer->mo->flags & MF_SHADOW ? 144 : psp->alpha;
		if (state->frame & FF_FULLBRIGHT)
			col = DD_COLOR_A(0xffffffffu, alpha);
		else {
			col = DD_COLOR_A(lights[frontsector->colors[2]].rgba, alpha);
			ofs = glow(col, frontsector->lightlevel);
		}
		/* the muzzle flashes and what glows are not lit */
		if (global_render_state.quality && lightidx > -1 &&
			!(lump == 935 || lump == 939 || lump == 943 || lump == 946 || lump == 947 || (lump >= 950 && lump <= 953) ||
			  (lump >= 955 && lump <= 957) || (lump >= 961 && lump <= 963) || lump == 965)) {
			eye.col = col;
			shine(&eye, (2u << lightidx) - 1);
			col = eye.col;
		}
		x = ((psp->sx >> FRACBITS) - p->xoffs) + 160;
		y = ((psp->sy >> FRACBITS) - p->yoffs) + 239;
		if (viewplayer->onground) {
			x += quakeviewx >> 22;
			y += quakeviewy >> 16;
		}
		w = (p->width + 7) & ~7;
		if (lump == 935 || lump == 939 || lump == 943) {	/* three pictures of their own in one */
			static const uint8_t at[3][4] = { { 0, 0, 24, 30 }, { 24, 0, 48, 34 }, { 0, 30, 40, 62 } };
			const uint8_t *r = at[(lump - 935) / 4];

			m.tex = R_FlashPic()->tex;
			dd_pic(&m, x, y, x + w, y + p->height, (r[0] + 0.5f) * recip64, (r[1] + 0.5f) * recip64, (r[2] - 0.5f) * recip64, (r[3] - 0.5f) * recip64, col, ofs);
		} else {
			m.tex = p->pic.tex;
			dd_pic(&m, x - 1, y - 1, x - 1 + p->pic.w, y - 1 + p->pic.h, 0, 0, 1, 1, col, ofs);
		}
	}
}
