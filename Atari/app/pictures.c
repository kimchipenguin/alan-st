/*
 * Alan for the Atari - the picture at the top of the text window
 *
 * An Alan 3 game with a resource file (game.a3r, a Blorb) shows pictures.
 * The engine passes the place of the picture's chunk; here its data (JPEG
 * or PNG) goes into a file of its own, the helper IMGLOAD.TTP decodes it
 * with a zView codec, scaled down to the window, and pic.c makes it a
 * bitmap for the screen.  The picture stays above the text until the game
 * shows another one.
 *
 * Copyright (C) 2026.  GPL version 2 or later.
 */

#include <gem.h>
#include <mint/cookie.h>
#include <mint/osbind.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app.h"
#include "pic.h"
#include "pictures.h"
#include "textwin.h"

#ifdef __mcoldfire__
#define HELPER  "IMGLDV4E.TTP"
#else
#define HELPER  "IMGLOAD.TTP"
#endif

#define GAP     2                       /* above and below the picture */

static PIC *shown;
static char source[MAX_PATH + 64];      /* the Blorb of the picture ... */
static long source_at;                  /* ... and its chunk; < 0: none */
static short room_w, room_h;            /* what it was scaled to */
static short pix_w = 1, pix_h = 1;      /* the screen's pixel (microns) */
static int setting = -1;
static int loading;

void pictures_init(short planes, short pixel_w, short pixel_h)
{
	pic_init(vh, planes);
	if (pixel_w > 0 && pixel_h > 0) {
		pix_w = pixel_w;
		pix_h = pixel_h;
	}
	source_at = -1;
}

/* unless the player chose, not on a 68000 or 68010: decoding a JPEG
   there takes most of a minute */
int pictures_on(void)
{
#ifndef __mcoldfire__
	long cpu;

	if (setting < 0)
		return Getcookie(C__CPU, &cpu) == C_FOUND && cpu >= 20;
#endif
	return setting != 0;
}

int pictures_setting(void)
{
	return setting;
}

static void drop(void)
{
	if (shown)
		pic_free(shown);
	shown = NULL;
}

/* a file in $TMP, else in the program's folder */
static void tmp_path(char *out, size_t size, const char *name)
{
	char *env = NULL;

	shel_envrn(&env, "TMP=");
	if (env && *env && strlen(env) < 200)
		snprintf(out, size, "%s%s%s", env,
		         env[strlen(env) - 1] == '\\' ? "" : "\\", name);
	else
		snprintf(out, size, "%s%s", ui_engine_folder(), name);
}

/* the chunk's data into a file for the helper; the codec is found by the
   name's extension */
static int extract(char *img, size_t size)
{
	static char buf[4096];
	unsigned char head[8];
	FILE *in, *out = NULL;
	long len, n;
	int ok = 0;

	in = fopen(source, "rb");
	if (!in)
		return 0;
	if (fseek(in, source_at, SEEK_SET) || fread(head, 1, 8, in) != 8)
		goto done;
	len = (long)head[4] << 24 | (long)head[5] << 16 |
	      (long)head[6] << 8 | head[7];
	if (len <= 0)
		goto done;
	if (!memcmp(head, "JPEG", 4))
		tmp_path(img, size, "ALANPIC.JPG");
	else if (!memcmp(head, "PNG ", 4))
		tmp_path(img, size, "ALANPIC.PNG");
	else
		goto done;
	out = fopen(img, "wb");
	if (!out)
		goto done;
	for (; len > 0; len -= n) {
		n = len < (long)sizeof buf ? len : (long)sizeof buf;
		if (fread(buf, 1, n, in) != (size_t)n ||
		    fwrite(buf, 1, n, out) != (size_t)n)
			break;
	}
	ok = len == 0;
done:
	if (out) {
		if (fclose(out))
			ok = 0;
		if (!ok)
			remove(img);
	}
	fclose(in);
	return ok;
}

/* the room for a picture: the window's width, half of its height */
static int room(short *w, short *h)
{
	if (!tw_pic_room(w, h))
		return 0;
	*h = *h / 2 - 2 * GAP;
	return *w >= 32 && *h >= 24;
}

static void load(void)
{
	char helper[MAX_PATH + 16], req[300], img[300];
	short w, h, why;
	PIC *p;

	if (loading || source_at < 0 || !pictures_on() || !room(&w, &h))
		return;
	snprintf(helper, sizeof helper, "%s%s", ui_engine_folder(), HELPER);
	if (Fattrib(helper, 0, 0) < 0)
		return;
	loading = 1;
	room_w = w;
	room_h = h;
	graf_mouse(BUSYBEE, NULL);
	p = NULL;
	why = 1;
	if (extract(img, sizeof img)) {
		tmp_path(req, sizeof req, "ALANIMG.TMP");
		p = pic_load(helper, req, img, ui_engine_folder(), w, h,
		             pix_w, pix_h, &why);
		remove(img);
	}
	graf_mouse(ARROW, NULL);
	/* a helper that crashed may have left bombs on the screen */
	if (!p && why == 3)
		form_dial(FMD_FINISH, 0, 0, 0, 0, desk.x, desk.y, desk.w, desk.h);
	drop();
	shown = p;
	loading = 0;
	tw_pic_changed();
}

void pictures_show(const char *file, long offset)
{
	if (offset == source_at && !strcmp(file, source) && shown)
		return;                         /* it is there already */
	snprintf(source, sizeof source, "%s", file);
	source_at = offset;
	load();
}

void pictures_clear(void)
{
	source_at = -1;
	if (shown) {
		drop();
		tw_pic_changed();
	}
}

void pictures_set(int s)
{
	setting = s;
	if (!pictures_on()) {
		if (shown) {
			drop();
			tw_pic_changed();
		}
	} else if (!shown)
		load();
}

void pictures_check(void)
{
	short w, h;

	if (shown && room(&w, &h) && (w != room_w || h != room_h))
		load();
}

short pictures_height(short w, short h)
{
	short ph, most = h * 2 / 3;

	(void)w;
	if (!shown)
		return 0;
	ph = pic_h(shown) + 2 * GAP;
	return ph < most ? ph : most;
}

void pictures_draw(const RECT *area, const RECT *clip)
{
	short pxy[4], f, b, x;
	RECT c = *clip;

	if (!shown || !rc_clip(&c, area))
		return;
	pxy[0] = c.x;
	pxy[1] = c.y;
	pxy[2] = c.x + c.w - 1;
	pxy[3] = c.y + c.h - 1;
	vs_clip(vh, 1, pxy);
	tw_get_colours(&f, &b);
	vswr_mode(vh, MD_REPLACE);
	vsf_interior(vh, FIS_SOLID);
	vsf_perimeter(vh, 0);
	vsf_color(vh, b);
	vr_recfl(vh, pxy);
	vs_clip(vh, 0, pxy);
	x = area->x + (area->w - pic_w(shown)) / 2;
	pic_draw(shown, x, area->y + GAP, (const GRECT *)&c);
}
