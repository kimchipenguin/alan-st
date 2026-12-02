/*
 * mkfont - the note list's bitmap font from two TrueType files (on the Mac,
 * needs FreeType): "make font".  Writes src/listfont.h with the Atari
 * characters 32..255, once hinted for mono screens and once with four
 * shades for 16 colours and more.
 *
 *     mkfont regular.ttf bold.ttf listfont.h
 */

#include <ft2build.h>
#include FT_FREETYPE_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "charset.h"

#define PIXELS  13
#define ROWS    18              /* of a line of the list */
#define BASE    14              /* the baseline in it */
#define FIRST   32
#define COUNT   (256 - FIRST)

typedef struct {
	int off, left, adv, top, rows;
} GLYPH;

static unsigned long data[2][100000];   /* mono, grey */
static int used[2];
static GLYPH glyph[2][2][COUNT];        /* style, mono/grey */

static unsigned unicode(int c)
{
	unsigned char u[4];
	uint32_t cp = '?';

	tl_utf8_seq(u, tl_to_utf8(c, u), &cp);
	return cp;
}

static void render(FT_Face f, int c, int grey, GLYPH *g)
{
	unsigned long line[ROWS];
	unsigned cp = c == 127 ? 0x0394 : unicode(c);   /* Atari: Delta */
	FT_Bitmap *b;
	int r, k, y, top = ROWS, bottom = 0, left, cut = 0;

	if (!FT_Get_Char_Index(f, cp)) {
		if (!grey)
			fprintf(stderr, "  no glyph for %02X (U+%04X)\n", c, cp);
		cp = '?';
	}
	if (FT_Load_Char(f, cp, FT_LOAD_RENDER |
	                 (grey ? FT_LOAD_TARGET_LIGHT : FT_LOAD_TARGET_MONO)))
		exit(1);
	b = &f->glyph->bitmap;
	left = f->glyph->bitmap_left;
	g->adv = (int)((f->glyph->advance.x + 32) >> 6);
	g->left = left;
	memset(line, 0, sizeof line);
	for (r = 0; r < (int)b->rows; r++)
		for (k = 0; k < (int)b->width; k++) {
			int v;

			if (b->pixel_mode == FT_PIXEL_MODE_MONO)
				v = b->buffer[r * b->pitch + k / 8] & (0x80 >> (k & 7)) ? 3 : 0;
			else
				v = (b->buffer[r * b->pitch + k] * 3 + 127) / 255;
			if (!v)
				continue;
			y = BASE - f->glyph->bitmap_top + r;
			if (y < 0 || y >= ROWS || k >= 16) {
				cut = 1;
				continue;
			}
			/* mono: a bit a dot, grey: two */
			line[y] |= grey ? (unsigned long)v << (30 - 2 * k)
			                : 0x8000ul >> k;
			if (y < top)
				top = y;
			if (y >= bottom)
				bottom = y + 1;
		}
	if (cut && !grey)
		fprintf(stderr, "  %02X (U+%04X) is cut\n", c, cp);
	if (bottom <= top)
		top = bottom = 0;
	g->off = used[grey];
	g->top = top;
	g->rows = bottom - top;
	for (y = top; y < bottom; y++)
		data[grey][used[grey]++] = line[y];
}

int main(int argc, char **argv)
{
	static const char *const style[2] = { "regular", "bold" };
	FT_Library lib;
	FILE *o;
	int s, m, c, i;

	if (argc != 4 || FT_Init_FreeType(&lib))
		return 1;
	for (s = 0; s < 2; s++) {
		FT_Face f;

		if (FT_New_Face(lib, argv[1 + s], 0, &f)) {
			fprintf(stderr, "cannot read %s\n", argv[1 + s]);
			return 1;
		}
		FT_Set_Pixel_Sizes(f, 0, PIXELS);
		fprintf(stderr, "%s:\n", style[s]);
		for (m = 0; m < 2; m++)
			for (c = 0; c < COUNT; c++)
				render(f, FIRST + c, m, &glyph[s][m][c]);
		FT_Done_Face(f);
	}
	o = fopen(argv[3], "w");
	if (!o)
		return 1;
	fprintf(o,
	    "/*\n * listfont.h - made by tools/mkfont.c, do not edit\n *\n"
	    " * A bitmap version of a font under the SIL Open Font License 1.1:\n"
	    " * see fonts/FONTLIC.TXT, which goes with the program.\n */\n\n"
	    "#define LF_ROWS     %d\n#define LF_FIRST    %d\n\n"
	    "typedef struct {\n\tunsigned short off;\n\tsigned char left;\n"
	    "\tunsigned char adv, top, rows;\n} LF_GLYPH;\n\n", ROWS, FIRST);
	fprintf(o, "/* [regular, bold][mono, grey][character - LF_FIRST] */\n"
	        "static const LF_GLYPH lf_glyph[2][2][%d] = {\n", COUNT);
	for (s = 0; s < 2; s++) {
		fprintf(o, "{\n");
		for (m = 0; m < 2; m++) {
			fprintf(o, "{");
			for (c = 0; c < COUNT; c++) {
				GLYPH *g = &glyph[s][m][c];

				fprintf(o, "%s{%d,%d,%d,%d,%d},", c % 4 ? "" : "\n\t",
				        g->off, g->left, g->adv, g->top, g->rows);
			}
			fprintf(o, "\n},\n");
		}
		fprintf(o, "},\n");
	}
	fprintf(o, "};\n");
	for (m = 0; m < 2; m++) {
		fprintf(o, "\nstatic const unsigned %s lf_%s[%d] = {",
		        m ? "long" : "short", m ? "grey" : "mono", used[m]);
		for (i = 0; i < used[m]; i++)
			fprintf(o, "%s0x%0*lX,", i % 6 ? "" : "\n\t", m ? 8 : 4,
			        data[m][i]);
		fprintf(o, "\n};\n");
	}
	fclose(o);
	fprintf(stderr, "%d mono rows, %d grey rows: %d bytes\n", used[0], used[1],
	        used[0] * 2 + used[1] * 4 + 4 * COUNT * 6);
	return 0;
}
