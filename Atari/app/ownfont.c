/*
 * ownfont.c - the built-in font (see ownfont.h), after spareNOTES' lfont.c
 *
 * A run of text is put together in up to three one-plane bitmaps, one for
 * each shade (light, dark, full), and each is copied onto the screen in its
 * colour.  The grey shades fit black text on white; with 256 colours or more
 * any pair of colours is smoothed with the pens nearest to the colours
 * between them (as in spareTIME); else, and with fewer than 16 colours, the
 * letters have one colour.  The
 * widths are the same either way, so a line never moves when its colour
 * changes.  The pieces are cut to the rectangle of ownfont_clip(), as
 * raster copies do not follow the VDI's clipping.
 */

#include <string.h>
#include <gem.h>
#include "ownfont.h"
#include "listfont.h"

#if LF_ROWS != OWNFONT_HEIGHT
#error the font has another line height
#endif

#define WORDS   80                  /* a piece of a run: 1280 pixels */
#define LEAD    4                   /* room for letters leaning left */
#define ROOM    (WORDS * 16 - 40)   /* where a piece is full */

static unsigned short line[3][LF_ROWS][WORDS];
static int deep;                    /* 16 colours or more */
static int blend;                   /* 256 colours or more */
static short clip[4];
static int clipping;

void ownfont_clip(const short *xy)
{
	clipping = xy != NULL;
	if (xy)
		memcpy(clip, xy, sizeof clip);
}

void ownfont_init(short planes)
{
	deep = planes >= 4;
	blend = planes >= 8;
}

/* The two grey-ish shades for the letters' edges in *shade (a third and two
   thirds of the way from the ground to the letter colour): the greys of the
   palette for black on white, else with 256 colours or more the pens whose
   colour comes nearest (found once for each pair of pens); no palette is
   changed.  0: no shades, the letters are drawn in one colour. */
static int shades(short vh, short colour, short ground, short *shade)
{
	static struct { short colour, ground, light, dark; } cache[8];
	static int count, next;
	short t[3], g[3], rgb[3], best[2], p, k, s, i;
	long want[2][3], d, bestd[2];

	if (!deep)
		return 0;
	if (colour == G_BLACK && ground == G_WHITE) {
		shade[0] = G_LWHITE;
		shade[1] = G_LBLACK;
		return 1;
	}
	if (!blend || colour == ground)
		return 0;
	for (i = 0; i < count; i++)
		if (cache[i].colour == colour && cache[i].ground == ground) {
			shade[0] = cache[i].light;
			shade[1] = cache[i].dark;
			return 1;
		}
	vq_color(vh, ground, 1, g);
	vq_color(vh, colour, 1, t);
	for (k = 0; k < 3; k++) {
		want[0][k] = (2L * g[k] + t[k]) / 3;
		want[1][k] = (g[k] + 2L * t[k]) / 3;
	}
	bestd[0] = bestd[1] = 0x7fffffffL;
	best[0] = ground;
	best[1] = colour;
	for (p = 0; p < 256; p++) {
		vq_color(vh, p, 1, rgb);
		for (s = 0; s < 2; s++) {
			d = 0;
			for (k = 0; k < 3; k++)
				d += (rgb[k] - want[s][k]) * (rgb[k] - want[s][k]);
			if (d < bestd[s]) {
				bestd[s] = d;
				best[s] = p;
			}
		}
	}
	i = next++ & 7;
	if (count < 8)
		count++;
	cache[i].colour = colour;
	cache[i].ground = ground;
	shade[0] = cache[i].light = best[0];
	shade[1] = cache[i].dark = best[1];
	return 1;
}

static const LF_GLYPH *glyph(unsigned char c, int bold, int grey)
{
	int i = c - LF_FIRST;

	return &lf_glyph[bold][grey][i > 0 ? i : 0];
}

short ownfont_width(unsigned char c, short effects)
{
	/* the widths of the set that suits the screen */
	return glyph(c, effects & 1, deep)->adv;
}

/* bits (the leftmost in bit 31) into a row of a plane at pixel x */
static void put(unsigned short *row, int x, unsigned long bits)
{
	int word = x >> 4, shift = x & 15;
	unsigned long high = bits >> shift;

	row[word] |= (unsigned short)(high >> 16);
	row[word + 1] |= (unsigned short)high;
	if (shift)
		row[word + 2] |= (unsigned short)((bits << (32 - shift)) >> 16);
}

/* put the piece of width pixels, which starts at x, on the screen */
static void copy(short vh, short x, short y, short width, int grey, short colour,
                 const short *shade)
{
	MFDB screen, form;
	short xy[8], index[2], k;

	memset(&screen, 0, sizeof screen);
	memset(&form, 0, sizeof form);
	form.fd_w = WORDS * 16;
	form.fd_h = LF_ROWS;
	form.fd_wdwidth = WORDS;
	form.fd_nplanes = 1;
	xy[0] = xy[1] = 0;
	xy[2] = width < WORDS * 16 ? width - 1 : WORDS * 16 - 1;
	xy[3] = LF_ROWS - 1;
	xy[4] = x - LEAD;
	xy[5] = y;
	xy[6] = x - LEAD + xy[2];
	xy[7] = y + LF_ROWS - 1;
	if (clipping) {
		/* cut the target to the clip rectangle, the source with it */
		short d;

		if ((d = clip[0] - xy[4]) > 0) { xy[0] += d; xy[4] += d; }
		if ((d = clip[1] - xy[5]) > 0) { xy[1] += d; xy[5] += d; }
		if ((d = xy[6] - clip[2]) > 0) { xy[2] -= d; xy[6] -= d; }
		if ((d = xy[7] - clip[3]) > 0) { xy[3] -= d; xy[7] -= d; }
		if (xy[0] > xy[2] || xy[1] > xy[3])
			return;
	}
	for (k = grey ? 0 : 2; k < 3; k++) {
		form.fd_addr = line[k];
		index[0] = k < 2 ? shade[k] : colour;
		index[1] = G_WHITE;
		vrt_cpyfm(vh, MD_TRANS, xy, &form, &screen, index);
	}
}

void ownfont_draw(short vh, short x, short y, const char *s, short n,
                  short effects, short colour, short ground)
{
	const int bold = effects & 1, italic = (effects & 4) != 0;
	short shade[2];
	const int grey = shades(vh, colour, ground, shade);
	short i = 0;

	while (i < n) {
		short pen = LEAD, r, k;

		memset(line, 0, sizeof line);
		for (; i < n && pen < ROOM; i++) {
			const LF_GLYPH *g = glyph((unsigned char)s[i], bold, grey);

			for (r = 0; r < g->rows; r++) {
				short row = g->top + r;
				/* italics: higher rows further right */
				short at = pen + g->left
				           + (italic ? (OWNFONT_BASE - row) >> 2 : 0);

				if (at < 0)
					at = 0;
				if (!grey) {
					/* the mono letters, whose width may differ a
					   little from the one that spaces them */
					put(line[2][row], at,
					    (unsigned long)lf_mono[g->off + r] << 16);
					continue;
				}
				{
					/* two bits a dot: apart into the shades */
					unsigned long two = lf_grey[g->off + r];
					unsigned long dots[3] = { 0, 0, 0 };

					for (k = 0; two; k++, two <<= 2)
						if (two >> 30)
							dots[(two >> 30) - 1] |= 0x80000000ul >> k;
					for (k = 0; k < 3; k++)
						if (dots[k])
							put(line[k][row], at, dots[k]);
				}
			}
			pen += ownfont_width((unsigned char)s[i], effects);
		}
		if (effects & 8)
			for (r = LEAD; r < pen; r++)
				line[2][OWNFONT_BASE + 2][r >> 4] |= 0x8000u >> (r & 15);
		copy(vh, x, y, pen + 8, grey, colour, shade);
		x += pen - LEAD;
	}
}
