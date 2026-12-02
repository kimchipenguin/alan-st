/*
 * Alan for the Atari - pictures made screen bitmaps (from TxtView and Hugo)
 *
 * The helper IMGLOAD.TTP decodes a picture with a zView codec and writes
 * its rows (grey or RGB, already scaled down) to a file; here they become
 * a bitmap for the screen, row by row as they are read:
 *   - fewer than 16 colours: black and white, error diffusion of the
 *     brightness; a one-plane bitmap drawn with vrt_cpyfm()
 *   - 16 or 256 colours: error diffusion to the nearest colour of the
 *     screen's palette (as it is: the desktop's colours stay); the pens
 *     become a bitmap in standard format and vr_trnfm() makes it the
 *     screen's
 *   - more colours: the pixels in the screen's own packed format, from
 *     vq_scrninfo() (NVDI, fVDI, ...); a Falcon without it has RGB565 in
 *     16 planes; else black and white
 */

#include <gem.h>
#include <mint/cookie.h>
#include <mint/osbind.h>
#include <stdlib.h>
#include <string.h>
#include "pic.h"

/* in GEMlib, but not in its headers */
void vq_scrninfo(short handle, short *work_out);

#define M_MONO  0
#define M_PEN   1
#define M_TRUE  2

/* helper exit codes (imgload.c) */
#define E_MEM   4

struct pic {
	MFDB m;
	short mode;
};

static short vh, planes, mode;
static unsigned char pen_rgb[256][3];
static short npens;
static short lut[4096];                 /* 4-4-4 bit RGB -> pen, -1 = not yet */
static unsigned long ttab[3][256];      /* true colour: component -> bits */
static short bpp;                       /* true colour: bytes per pixel */
static unsigned short lum[3][256];      /* brightness parts * 256 */
static short preg[256];                 /* pen -> colour register */

/* VDI pen -> colour register (the standard mapping) */
static const unsigned char pen_reg16[16] = {
	0, 15, 1, 2, 4, 6, 3, 5, 7, 8, 9, 10, 12, 14, 11, 13
};

static short pen_reg(short pen)
{
	if (planes == 4)
		return pen_reg16[pen & 15];
	if (pen < 16)
		return pen == 1 ? 255 : pen_reg16[pen];
	if (pen == 255)
		return 15;
	return pen;
}

/* the bits of one component (n bits, positions at pos[]) for 0..255 */
static void true_tab(unsigned long *tab, short n, const short *pos)
{
	short v, k, b;

	for (v = 0; v < 256; v++) {
		unsigned long bits = 0;

		for (k = 0; k < n && k < 16; k++) {
			b = 8 - n + k;              /* the bit of v for bit k */
			if (b >= 0 && b < 8 && ((v >> b) & 1) && pos[k] >= 0 && pos[k] < 32)
				bits |= 1UL << pos[k];
		}
		tab[v] = bits;
	}
}

/* EmuTOS and TOS 4 have no vq_scrninfo(): on a Falcon 16 planes are its
   own RGB565 pixels (as in Frotz's canvas.c) */
static void falcon_565(short *out, short p)
{
	long vdo;
	short i;

	if (out[0] == 2 || p != 16 || Getcookie(C__VDO, &vdo) != C_FOUND ||
	    (vdo >> 16) != 3)
		return;
	for (i = 0; i < 16; i++)
		out[16 + i] = out[32 + i] = out[48 + i] = -1;
	for (i = 0; i < 5; i++) {
		out[16 + i] = 11 + i;
		out[48 + i] = i;
	}
	for (i = 0; i < 6; i++)
		out[32 + i] = 5 + i;
	out[0] = 2;
	out[8] = 5;
	out[9] = 6;
	out[10] = 5;
}

void pic_init(short h, short p)
{
	short i, rgb[3], out[273];

	vh = h;
	planes = p;
	mode = M_MONO;
	/* all in 16 bits below: a 68000 has no 32-bit multiply */
	for (i = 0; i < 256; i++) {
		lum[0][i] = (unsigned short)(i * 77);
		lum[1][i] = (unsigned short)(i * 151);
		lum[2][i] = (unsigned short)(i * 28);
	}
	if (planes == 4 || planes == 8) {
		mode = M_PEN;
		npens = 1 << planes;
		for (i = 0; i < npens; i++) {
			vq_color(vh, i, 1, rgb);
			pen_rgb[i][0] = (unsigned char)((long)rgb[0] * 255 / 1000);
			pen_rgb[i][1] = (unsigned char)((long)rgb[1] * 255 / 1000);
			pen_rgb[i][2] = (unsigned char)((long)rgb[2] * 255 / 1000);
		}
		for (i = 0; i < 4096; i++)
			lut[i] = -1;
		for (i = 0; i < npens; i++)
			preg[i] = pen_reg(i);
	} else if (planes > 8) {
		memset(out, 0, sizeof out);
		out[0] = -1;
		vq_scrninfo(vh, out);
		falcon_565(out, planes);
		if (out[0] == 2 && (planes == 15 || planes == 16 || planes == 24 || planes == 32)) {
			mode = M_TRUE;
			bpp = (planes + 7) / 8;
			true_tab(ttab[0], out[8], out + 16);
			true_tab(ttab[1], out[9], out + 32);
			true_tab(ttab[2], out[10], out + 48);
		}
	}
}

short pic_w(const PIC *p)
{
	return p->m.fd_w;
}

short pic_h(const PIC *p)
{
	return p->m.fd_h;
}

void pic_free(PIC *p)
{
	if (p) {
		free(p->m.fd_addr);
		free(p);
	}
}

static short nearest(short r, short g, short b)
{
	short i = (short)(((r >> 4) << 8) | ((g >> 4) << 4) | (b >> 4)), j, best = 0;
	long d, bd = 0x7FFFFFFFL;

	if (lut[i] >= 0)
		return lut[i];
	r = (r & 0xF0) | 8;
	g = (g & 0xF0) | 8;
	b = (b & 0xF0) | 8;
	for (j = 0; j < npens; j++) {
		long dr = r - pen_rgb[j][0], dg = g - pen_rgb[j][1], db = b - pen_rgb[j][2];

		d = dr * dr * 3 + dg * dg * 4 + db * db * 2;
		if (d < bd) {
			bd = d;
			best = j;
		}
	}
	lut[i] = best;
	return best;
}

static short clamp(short v)
{
	return v < 0 ? 0 : v > 255 ? 255 : v;
}

/* ---- the result of the helper ---- */

static long read_all(short fh, long n, void *buf)
{
	return Fread(fh, n, buf) == n;
}

/* the helper's file -> a bitmap; NULL = no memory or a bad file */
static PIC *convert(short fh, short *why)
{
	unsigned char hdr[16], *row = NULL;
	short w, h, ch, bu, wdw, x, y, i, k;
	long len, rowlen, plane, size;
	short *err = NULL, *e0, *e1;
	unsigned short *std = NULL;
	PIC *p;
	short m = mode;

	*why = 3;
	if (!read_all(fh, 16, hdr) || memcmp(hdr, "TVIM", 4))
		return NULL;
	w = (short)((hdr[4] << 8) | hdr[5]);
	h = (short)((hdr[6] << 8) | hdr[7]);
	bu = hdr[8];
	ch = hdr[9];
	if (w <= 0 || h <= 0 || (ch != 1 && ch != 3))
		return NULL;
	rowlen = (long)w * ch;
	len = Fseek(0, fh, 2);
	if (len != 16 + rowlen * h)
		return NULL;
	Fseek(16, fh, 0);

	*why = 2;
	p = calloc(1, sizeof *p);
	if (!p)
		return NULL;
	wdw = (w + 15) / 16;
	p->m.fd_w = w;
	p->m.fd_h = h;
	p->m.fd_wdwidth = wdw;
	p->m.fd_stand = 0;
	if (m == M_MONO)
		p->m.fd_nplanes = 1;
	else
		p->m.fd_nplanes = planes;
	plane = (long)wdw * h;              /* words of one plane */
	if (m == M_TRUE)
		size = (long)wdw * 16 * bpp * h;
	else
		size = plane * 2 * p->m.fd_nplanes;
	p->m.fd_addr = calloc(1, size);
	row = malloc(rowlen);
	err = calloc(2 * 3 * (w + 2), sizeof(short));
	if (m == M_PEN)
		std = calloc(1, size);
	if (!p->m.fd_addr || !row || !err || (m == M_PEN && !std))
		goto fail;
	p->mode = m;

	e0 = err;
	e1 = err + 3 * (w + 2);
	for (i = 0; i < h; i++) {
		unsigned char *s = row;

		if (!read_all(fh, rowlen, row)) {
			*why = 3;
			goto fail;
		}
		y = bu ? h - 1 - i : i;
		memset(e1, 0, 3 * (w + 2) * sizeof(short));
		if (m == M_MONO) {
			unsigned short *d = (unsigned short *)p->m.fd_addr + (long)y * wdw;
			unsigned short bit = 0x8000, acc = 0;
			short *a = e0 + 1, *bl = e1;

			/* Floyd-Steinberg; errors in 16 bits, /16 as a shift */
			for (x = 0; x < w; x++, s += ch, a++, bl++) {
				short v, e;

				v = ch == 1 ? s[0] : (short)((unsigned short)(lum[0][s[0]] + lum[1][s[1]] + lum[2][s[2]]) >> 8);
				v += a[0];
				if (v < 128) {
					acc |= bit;
					e = v;
				} else
					e = v - 255;
				a[1] += ((e << 3) - e) >> 4;
				bl[0] += ((e << 1) + e) >> 4;
				bl[1] += ((e << 2) + e) >> 4;
				bl[2] += e >> 4;
				if (!(bit >>= 1)) {
					*d++ = acc;
					acc = 0;
					bit = 0x8000;
				}
			}
			if (bit != 0x8000)
				*d = acc;
		} else if (m == M_PEN) {
			long word = (long)y * wdw;
			unsigned short bit = 0x8000;
			short *a = e0 + 3, *bl = e1;

			for (x = 0; x < w; x++, s += ch, a += 3, bl += 3) {
				short c[3], pen, reg, e;
				const unsigned char *pr;

				for (k = 0; k < 3; k++)
					c[k] = clamp((ch == 1 ? s[0] : s[k]) + a[k]);
				pen = nearest(c[0], c[1], c[2]);
				reg = preg[pen];
				for (k = 0; reg; k++, reg >>= 1)
					if (reg & 1)
						std[k * plane + word] |= bit;
				pr = pen_rgb[pen];
				for (k = 0; k < 3; k++) {
					e = c[k] - pr[k];
					a[k + 3] += ((e << 3) - e) >> 4;
					bl[k] += ((e << 1) + e) >> 4;
					bl[k + 3] += ((e << 2) + e) >> 4;
					bl[k + 6] += e >> 4;
				}
				if (!(bit >>= 1)) {
					bit = 0x8000;
					word++;
				}
			}
		} else {
			unsigned char *d = (unsigned char *)p->m.fd_addr + (long)y * wdw * 16 * bpp;

			for (x = 0; x < w; x++, s += ch) {
				unsigned long v = ch == 1
				    ? ttab[0][s[0]] | ttab[1][s[0]] | ttab[2][s[0]]
				    : ttab[0][s[0]] | ttab[1][s[1]] | ttab[2][s[2]];

				for (k = bpp - 1; k >= 0; k--) {
					d[k] = (unsigned char)v;
					v >>= 8;
				}
				d += bpp;
			}
		}
		e0 = e1;
		e1 = e0 == err ? err + 3 * (w + 2) : err;
	}
	if (m == M_PEN) {
		MFDB s;

		s = p->m;
		s.fd_addr = std;
		s.fd_stand = 1;
		vr_trnfm(vh, &s, &p->m);
		free(std);
	}
	free(row);
	free(err);
	return p;

fail:
	free(std);
	free(row);
	free(err);
	pic_free(p);
	return NULL;
}

PIC *pic_load(const char *helper, const char *tmp, const char *image,
              const char *appdir, short maxw, short maxh, short aspw,
              short asph, short *why)
{
	char cmd[128], num[48];
	long fh, r;
	short n;
	PIC *p;

	*why = 1;
	n = (short)strlen(tmp);
	if (n > 124 || maxw < 1 || maxh < 1)
		return NULL;

	/* the request: picture, our folder, the size */
	fh = Fcreate(tmp, 0);
	if (fh < 0)
		return NULL;
	Fwrite((short)fh, strlen(image), (void *)image);
	Fwrite((short)fh, 2, "\r\n");
	Fwrite((short)fh, strlen(appdir), (void *)appdir);
	Fwrite((short)fh, 2, "\r\n");
	{
		/* no sprintf for two numbers */
		char *q = num + sizeof num;
		short v, part;

		*--q = 0;
		*--q = '\n';
		*--q = '\r';
		for (part = 0; part < 4; part++) {
			v = part == 0 ? asph : part == 1 ? aspw : part == 2 ? maxh : maxw;
			do {
				*--q = (char)('0' + v % 10);
				v /= 10;
			} while (v);
			if (part < 3)
				*--q = ' ';
		}
		Fwrite((short)fh, strlen(q), q);
	}
	Fclose((short)fh);

	cmd[0] = (char)n;
	memcpy(cmd + 1, tmp, n);
	cmd[n + 1] = 0;
	r = Pexec(0, helper, cmd, NULL);
#ifdef TESTFILE
	{
		/* test build: what the helper did, into C:\PICS.LOG */
		long lf = Fopen("C:\\PICS.LOG", 1);
		char t[80], *q = t + sizeof t;
		long v;
		int part;

		if (lf < 0)
			lf = Fcreate("C:\\PICS.LOG", 0);
		if (lf >= 0) {
			Fseek(0, (short)lf, 2);
			*--q = 0;
			*--q = '\n';
			for (part = 0; part < 2; part++) {
				v = part ? r : (long)Malloc(-1);
				if (v < 0) v = -v;
				do { *--q = (char)('0' + v % 10); v /= 10; } while (v);
				*--q = part ? (r < 0 ? '-' : ' ') : ' ';
			}
			Fwrite((short)lf, strlen(image), (void *)image);
			Fwrite((short)lf, strlen(q), q);
			Fclose((short)lf);
		}
	}
#endif

	fh = Fopen(tmp, 0);
	if (fh < 0) {
		/* no result: a known failure, or the helper is not there; any
		   other end (bombs) may have left marks on the screen */
		*why = r == E_MEM ? 2 : (r >= 1 && r <= 5) || r == -33 || r == -34 ? 1 : 3;
		return NULL;
	}
	p = convert((short)fh, why);
	Fclose((short)fh);
	Fdelete(tmp);
	if (!p && *why == 3 && r >= 1 && r <= 5)
		*why = 1;
	return p;
}

void pic_draw(const PIC *p, short x, short y, const GRECT *clip)
{
	short pxy[8], col[2];
	short x1 = x, y1 = y, x2 = x + p->m.fd_w, y2 = y + p->m.fd_h;
	MFDB scr;

	if (x1 < clip->g_x) x1 = clip->g_x;
	if (y1 < clip->g_y) y1 = clip->g_y;
	if (x2 > clip->g_x + clip->g_w) x2 = clip->g_x + clip->g_w;
	if (y2 > clip->g_y + clip->g_h) y2 = clip->g_y + clip->g_h;
	if (x1 >= x2 || y1 >= y2)
		return;
	memset(&scr, 0, sizeof scr);
	pxy[0] = x1 - x;
	pxy[1] = y1 - y;
	pxy[2] = x2 - 1 - x;
	pxy[3] = y2 - 1 - y;
	pxy[4] = x1;
	pxy[5] = y1;
	pxy[6] = x2 - 1;
	pxy[7] = y2 - 1;
	if (p->mode == M_MONO) {
		col[0] = G_BLACK;
		col[1] = G_WHITE;
		vrt_cpyfm(vh, MD_REPLACE, pxy, (MFDB *)&p->m, &scr, col);
	} else
		vro_cpyfm(vh, S_ONLY, pxy, (MFDB *)&p->m, &scr);
}
