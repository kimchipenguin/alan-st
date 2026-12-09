/*
 * Alan for the Atari (from the Level 9 port) - the text window
 *
 * The game writes paragraphs without line breaks; they go into one text
 * buffer (paragraphs end with '\n'), and the window breaks them into rows
 * at the spaces, for its width in pixels (wrap.c).  Resizing the window
 * breaks all of the text again.  The oldest paragraphs are dropped when
 * the buffer is full, so the window keeps a long scroll-back.
 *
 * The line the player types is part of the last paragraph (behind the
 * prompt of the game), so it wraps like the rest; it is edited in place,
 * from input_start to the end of the buffer.
 *
 * The text is drawn in the system font of the resolution, or in a font
 * set with the Font protocol or the Settings dialog (main.c), which may
 * be a proportional or a vector font; the prompt and the commands typed
 * may have a font and size of their own.  The width of every character
 * in every style is measured when a font is set (as in TxtView), and the
 * rows are made and drawn with those widths.  Fonts whose letters are all
 * as wide (the system font among them) are drawn in cells as before.
 * Both fonts are set on the one VDI workstation vh, only when the other
 * one is needed (under fVDI only the first of several workstations drew
 * text).
 *
 * Every character has an attribute byte: 1 for the prompt and the
 * commands typed (Settings > Prompt: bold, italics, a colour, a font),
 * 2 for [More] (bold).  Black on white or in the colours dropped on the
 * window (main.c).  New text at the bottom moves the window contents up
 * with vro_cpyfm() when the window is on top and not covered; otherwise
 * the AES rectangle list is used.
 *
 * With View > Picture in the text window, the top of the work area
 * (pic_h pixels, picwin.c says how many) shows the picture and the text
 * is below it.  The ST full-screen split (fullscr.c) draws with the
 * Line-A 8 x 8 font, every character 8 pixels wide.
 */

#include <gem.h>
#include <gemx.h>                       /* vst_arbpt */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "textwin.h"
#include "nopic.h"
#include "pictures.h"
#include "ownfont.h"
#include "wrap.h"

#define MIN_COLS    20
#define MIN_ROWS    3
#define HISTORY     16
#define HIST_LEN    256

/* the styles of the width tables */
#define FW_BOLD     1
#define FW_ITALIC   2
#define FW_STYLES   4
#define FW_STYLE(fx) ((((fx) & 1) ? FW_BOLD : 0) | (((fx) & 4) ? FW_ITALIC : 0))

/* a font of the text: tf[0] the main one, tf[1] that of the prompt (if
   it has one of its own) */
typedef struct {
	short id, size;                     /* size: points > 0, pixels < 0,
	                                       0 the standard size */
	short vector;                       /* a vector font (vst_arbpt) */
	short mono;                         /* all letters as wide: drawn in
	                                       cells, every style that wide */
	short cw;                           /* that width; else the average
	                                       of the small letters */
	short lh;                           /* cell height */
	short base;                         /* top of the cell to the baseline */
	short ital_off;                     /* italic runs start this far right */
	unsigned short w[FW_STYLES][256];   /* character widths, 1/16 pixel */
	short var[FW_STYLES];               /* the VDI font of each style: a
	                                       Bold, Italic ... font of the
	                                       family, else id */
	short vfx[FW_STYLES];               /* the effects the VDI adds to it */
} TFONT;

static char *buf;
static unsigned char *attr;             /* kind and style: wrap.h */
static unsigned char *look;             /* bits 0-2 colour, 3-4 alignment */
static unsigned char cur_style;         /* of the game's text that comes */
static unsigned char cur_look;
static short game_pen[TW_COLOURS] = { -1, -1, -1, -1, -1, -1, -1, -1 };
static char info_left[100], info_right[50];
static char info[200];                  /* WF_INFO keeps the pointer */
static long len, cap;
static short fg = G_BLACK, bg = G_WHITE;    /* text colours */
static short prompt_fx;                 /* VDI effects of the prompt and
                                           the commands: 1 bold, 4 italics */
static short prompt_col = -1;           /* their colour; -1: the text's */
static short text_fx;                   /* of the game's text, added to
                                           the game's own styles */
static short (*variant_of)(short id, short st);  /* tw_font_variants() */
static short pfont_id, pfont_size;      /* their font; 0: the main one;
                                           size 0: that of the main one */
static short pic_h;                     /* picture at the top */

static WRAP wr;                         /* the rows */
#define rows     wr.rows
#define nrows    wr.nrows
#define para_row wr.para_row

static short win = -1, kind, iconified;
static RECT work;
static short mx = 4;                    /* the margin left and right */
static int fs;                          /* Options > Fullscreen */
static int split;                       /* the ST split of the full screen */
static int fs_icon;                     /* iconified before it */
static short cw;                        /* letter width */
static short ch, base_m;                /* height and baseline of a row of
                                           text (the main font) */
static short ch_p, base_p;              /* of a row with prompt or command
                                           letters: room for both fonts */
static short font_id = 1, font_size;    /* tw_font(); size 0: standard */
static TFONT tf[2];
static TFONT spare;                     /* a font being tried */
static short cur_font = -1;             /* the font vh has: slot (0, 1)
                                           * FW_STYLES + style; -1 none */
static short nfonts = 1;                /* fonts of the workstation */
static unsigned short split_w[256];     /* every character 8 pixels */
static int rewrap_due;                  /* the widths changed */
static short avail;                     /* pixels for the rows */
static short shown = 10;                /* rows of text that fit ([More],
                                           a page) */
static long top;                        /* first row in the window */
static int follow = 1;                  /* keep the end in view */

static long drawn_top = -1;             /* top at the last drawing */
static long drawn_shown;                /* rows drawn then */
static short drawn_used;                /* their height */
static long dirty = 0;                  /* first row changed since then */
static long slid_rows = -1, slid_top = -1;

static char title[80];

/* the selection: offsets in buf, from sel_a to sel_b (either way round) */
static long sel_a, sel_b;
#define SEL_INVERT  10                  /* VDI write mode: not destination */
static void sel_paint(const RECT *c, long s, long e);
static void sel_set(long a, long b);
static void sel_over_input(void);

/* input */
static int in_input;
static long input_start, cursor;
static short input_max;
static char history[HISTORY][HIST_LEN];
static short hist_count, hist_pos;
static char hist_saved[HIST_LEN];      /* the line before Up */

/* [More] */
static void (*more_fn)(void);
static long more_rows;
static int more_shown;                  /* "[More]" is at the end */
static long more_len;                   /* the text without it */
static char more_frag[MAX_COLS + 1];    /* the last row it replaced */
static unsigned char more_attr[MAX_COLS + 1], more_look[MAX_COLS + 1];
static short run_pen = G_BLACK, run_ground = G_WHITE;  /* of draw_run() */
static short clip_now[4];               /* what draw_area() clips to */
static short more_nfrag;

/* ---------------------------------------------------------------- */
/* rows                                                              */
/* ---------------------------------------------------------------- */

static void rewrap_from(long row)
{
	wrap_from(&wr, row, len);
	if (row < dirty)
		dirty = row;
}

static void rewrap_all(void)
{
	wrap_reset(&wr);
	rewrap_from(0);
}

/* the last paragraph again (after an edit of the input line) */
static void rewrap_last(void)
{
	rewrap_from(para_row);
}

/* the last row that starts at or before offset k */
static long row_of(long k)
{
	return wrap_row_of(&wr, k);
}

/* make room for n more characters: the oldest paragraphs go */
static void make_room(long n)
{
	long cut, keep_from;

	if (len + n < cap)
		return;
	/* the typed line stays (it is short, so this is near the end) */
	keep_from = in_input ? input_start : len;
	for (cut = cap / 4; cut < keep_from && buf[cut] != '\n'; cut++)
		;
	if (cut < keep_from)
		cut++;                          /* behind the '\n' */
	else
		cut = cap / 4;                  /* one huge paragraph */
	if (cut <= 0 || cut > keep_from)
		return;
	sel_a = sel_b = 0;                  /* the offsets move */
	memmove(buf, buf + cut, len - cut);
	memmove(attr, attr + cut, len - cut);
	memmove(look, look + cut, len - cut);
	len -= cut;
	input_start -= cut;
	cursor -= cut;
	if (input_start < 0) input_start = 0;
	if (cursor < input_start) cursor = input_start;
	rewrap_all();
	top = 0;
	drawn_top = -1;                     /* everything again */
}

/* ---------------------------------------------------------------- */
/* fonts                                                             */
/* ---------------------------------------------------------------- */

/* the advance width of c in the current font; -1 if it has none */
static short char_width(short c)
{
	short adv, l, r;

	if (vqt_width(vh, c, &adv, &l, &r) < 0)
		return -1;
	return adv;
}

/* font id a vector font (Speedo, TrueType, ...)?  vqt_name() gives the
   format in name[32] under NVDI, SpeedoGDOS and fVDI */
static int is_vector(short id)
{
	char name[34];
	short i;

	for (i = 1; i <= nfonts; i++) {
		memset(name, 0, sizeof name);
		if (vqt_name(vh, i, name) == id)
			return name[32] != 0;
	}
	return 0;
}

/* t's font (or the variant vid of it) and size on vh; its cell width and
   height into *w, *h */
static void font_apply_id(const TFONT *t, short vid, short *w, short *h)
{
	short d, wchar, hchar;

	if (t->id == OWNFONT_ID) {          /* not the VDI's: it draws itself */
		vst_font(vh, 1);
		graf_handle(&wchar, &hchar, &d, &d);
		vst_height(vh, hchar >= 16 ? 13 : 6, &d, &d, w, h);
		vst_alignment(vh, 0, 5, &d, &d);
		return;
	}
	vst_font(vh, vid);
	if (t->size > 0) {
		if (t->vector)
			vst_arbpt(vh, t->size, &d, &d, w, h);
		else
			vst_point(vh, t->size, &d, &d, w, h);
	} else if (t->size < 0) {
		vst_height(vh, -t->size, &d, &d, w, h);
	} else {
		graf_handle(&wchar, &hchar, &d, &d);
		vst_height(vh, hchar >= 16 ? 13 : 6, &d, &d, w, h);
	}
	vst_alignment(vh, 0, 5, &d, &d);    /* left, top */
}

static void font_apply(const TFONT *t, short *w, short *h)
{
	font_apply_id(t, t->id, w, h);
}

/* vh in font k (0 the main one, 1 that of the prompt), the VDI font of
   style st (FW_...) of it */
static void use_style(short k, short st)
{
	short d;

	if (cur_font == k * FW_STYLES + st)
		return;
	font_apply_id(&tf[k], tf[k].var[st], &d, &d);
	cur_font = k * FW_STYLES + st;
}

static void use_font(short k)
{
	use_style(k, 0);
}

/* the effects given to the VDI for t: its italics of a bitmap font cut the
   letters off at the sides (fVDI, ARAnyM), so those are drawn here */
static short vdi_effects(const TFONT *t, short fx)
{
	return t->vector ? fx : fx & ~4;
}

/* the effects fx in font k: the font of the style on vh; the effects the
   VDI still has to add (not the ones a variant font has) */
static short style_fx(short k, short fx)
{
	short st = FW_STYLE(fx);

	use_style(k, st);
	return tf[k].vfx[st] | (fx & ~5);
}

/* the fonts of t's styles: Bold, Italic and Bold Italic fonts of its
   family (main.c knows them), else the VDI's effects on it */
static void find_variants(TFONT *t)
{
	short st, v[FW_STYLES];

	for (st = 0; st < FW_STYLES; st++)
		v[st] = st && variant_of && t->id != 1 && t->id != OWNFONT_ID
		        ? variant_of(t->id, st) : 0;
	t->var[0] = t->id;
	t->vfx[0] = 0;
	t->var[FW_BOLD] = v[FW_BOLD] ? v[FW_BOLD] : t->id;
	t->vfx[FW_BOLD] = v[FW_BOLD] ? 0 : 1;
	t->var[FW_ITALIC] = v[FW_ITALIC] ? v[FW_ITALIC] : t->id;
	t->vfx[FW_ITALIC] = v[FW_ITALIC] ? 0 : 4;
	st = FW_BOLD | FW_ITALIC;
	if (v[st]) {
		t->var[st] = v[st];
		t->vfx[st] = 0;
	} else if (v[FW_ITALIC]) {
		t->var[st] = v[FW_ITALIC];
		t->vfx[st] = 1;
	} else if (v[FW_BOLD]) {
		t->var[st] = v[FW_BOLD];
		t->vfx[st] = 4;
	} else {
		t->var[st] = t->id;
		t->vfx[st] = 5;
	}
}

/* how far a character c moves on, in 1/16 pixel: what WRAP_ONE more of
   it make a string longer.  What the extent holds once per string (the
   slant of italics, letters reaching out of their place, which differs
   from letter to letter) drops out, and so do rounded fractions of a
   vector font's widths */
static unsigned short step_of(short c)
{
	char s[WRAP_ONE + 2];
	short ext[8], one;
	long x;

	memset(s, c, WRAP_ONE + 1);
	s[1] = 0;
	vqt_extent(vh, s, ext);
	one = ext[2] - ext[0];
	s[1] = (char)c;
	s[WRAP_ONE + 1] = 0;
	vqt_extent(vh, s, ext);
	x = (long)(ext[2] - ext[0]) - one;
	return x > 0 ? (unsigned short)x : 0;
}

/* the widths of all characters in all styles, and how far italic runs
   start further right: half of what italics add once per string
   (measured with "M" and "MM"), as slanted glyphs reach left out of
   their place (bitmap fonts); real italic ones (vector fonts) do not.
   (From TxtView.) */
static void measure(TFONT *t)
{
	short st, c, ext[8], e1, e2, extra;
	long sum = 0;

	t->ital_off = 0;
	for (st = 0; st < FW_STYLES; st++) {
		short d;

		if (t->var[st] != t->id)
			font_apply_id(t, t->var[st], &d, &d);
		vst_effects(vh, vdi_effects(t, t->vfx[st]));
		if (st == FW_ITALIC) {
			vqt_extent(vh, "M", ext);
			e1 = ext[2] - ext[0];
			vqt_extent(vh, "MM", ext);
			e2 = ext[2] - ext[0];
			extra = 2 * e1 - e2;
			t->ital_off = extra > 0 ? extra / 2 : 0;
		}
		for (c = 0; c < 256; c++)
			t->w[st][c] = c == 0 || c == '\n' ? 0 : step_of(c);
		if (t->var[st] != t->id)
			font_apply_id(t, t->id, &d, &d);
	}
	vst_effects(vh, 0);
	/* bitmap fonts are slanted by the VDI: about a quarter of the
	   height looks right (TxtView, the system font on TOS 2.06) */
	if (!t->vector && (t->vfx[FW_ITALIC] & 4) && t->ital_off == 0)
		t->ital_off = t->lh / 4;
	for (c = 'a'; c <= 'z'; c++)
		sum += t->w[0][c];
	t->cw = (short)WRAP_PX(sum / 26);
	if (t->cw < 1)
		t->cw = 1;
}

/* all letters as wide as an M (as the fonts version 1.0 took)? */
static int fixed_width(void)
{
	static const char probe[] = "iMW.m 1|";
	short w = char_width('M'), c;

	for (c = 0; probe[c]; c++)
		if (w <= 0 || char_width(probe[c]) != w)
			return 0;
	return 1;
}

/* font id at size into t, measured; 0 if the VDI has no such font
   (t is unchanged then, vh may have another font) */
static int font_load(TFONT *t, short id, short size)
{
	short attrs[10], dist[5], eff[3], d, cellw = 0, cellh = 0, c, st;

	cur_font = -1;
	if (id == OWNFONT_ID) {             /* one size only */
		long sum = 0;

		t->id = id;
		t->size = size;
		find_variants(t);
		t->vector = t->mono = t->ital_off = 0;
		t->lh = OWNFONT_HEIGHT;
		t->base = OWNFONT_BASE;
		for (st = 0; st < FW_STYLES; st++)
			for (c = 0; c < 256; c++)
				t->w[st][c] = c == 0 || c == '\n' ? 0
				    : ownfont_width((unsigned char)c, st & FW_BOLD ? 1 : 0)
				      * WRAP_ONE;
		for (c = 'a'; c <= 'z'; c++)
			sum += t->w[0][c];
		t->cw = (short)WRAP_PX(sum / 26);
		return 1;
	}
	if (vst_font(vh, id) != id)
		return 0;
	t->id = id;
	t->size = size;
	t->vector = id != 1 && is_vector(id);
	find_variants(t);
	font_apply(t, &cellw, &cellh);
	vst_rotation(vh, 0);
	vst_effects(vh, 0);
	vqt_attributes(vh, attrs);
	t->lh = cellh > 0 ? cellh : attrs[9] > 0 ? attrs[9] : 16;
	vqt_fontinfo(vh, &d, &d, dist, &d, eff);
	t->base = dist[4] > 0 && dist[4] < t->lh ? dist[4] : t->lh * 3 / 4;

	/* the system font and fixed-width ones: cells, as before */
	t->mono = id == 1 || fixed_width();
	if (t->mono) {
		/* the cell of vst_point() is the widest character's; the
		   advance width is what the text needs */
		t->cw = id == 1 ? cellw : char_width('M');
		if (t->cw < 1)
			t->cw = cellw > 0 ? cellw : 8;
		d = t->cw * WRAP_ONE;
		if (t->vector && (c = step_of('M')) > 0) {
			d = c;                      /* maybe not whole pixels */
			t->cw = WRAP_PX(c);
		}
		t->ital_off = 0;
		for (st = 0; st < FW_STYLES; st++)
			for (c = 0; c < 256; c++)
				t->w[st][c] = c == 0 || c == '\n' ? 0 : d;
	} else
		measure(t);
	return 1;
}

/* the prompt has a font or size of its own */
static int prompt_differs(void)
{
	return pfont_id > 0 &&
	       (pfont_id != font_id || (pfont_size != 0 && pfont_size != font_size));
}

/* and it is drawn in it (not in the ST split) */
static int own_prompt(void)
{
	return !split && prompt_differs();
}

/* the slot of the prompt's font */
static short pslot(void)
{
	return own_prompt() ? 1 : 0;
}

/* the width tables of the attributes, the letter width and the row
   height, after a font, the prompt style or the split changed */
static void layout_fonts(void)
{
	const TFONT *m = &tf[0], *p = &tf[pslot()];
	short below, pb;

	if (split) {
		for (below = 0; below < WRAP_ATTRS; below++)
			wr.wt[below] = split_w;
		cw = ch = ch_p = 8;
		base_m = base_p = 0;
		return;
	}
	for (below = 0; below < WRAP_ATTRS; below++) {
		short fx = ((below & A_BOLD) ? 1 : 0) | ((below & A_ITALIC) ? 4 : 0);

		if ((below & A_KIND) == 1)
			wr.wt[below] = p->w[p->mono ? 0 : FW_STYLE(prompt_fx)];
		else if ((below & A_KIND) == 2)
			wr.wt[below] = m->w[m->mono ? 0 : FW_STYLE(text_fx | 1)];
		else
			wr.wt[below] = m->w[m->mono ? 0 : FW_STYLE(fx | text_fx)];
	}
	cw = m->cw;
	ch = m->lh;
	base_m = m->base;
	/* rows with the prompt font: both fonts on one baseline */
	pb = p->base;
	base_p = m->base > pb ? m->base : pb;
	below = m->lh - m->base;
	if (p->lh - pb > below)
		below = p->lh - pb;
	ch_p = base_p + below;
	if (cw < 1)
		cw = 1;
	if (ch < 1)
		ch = 1;
	if (ch_p < ch)
		ch_p = ch;
}

/* tf[1] for the prompt, if it differs from the main font and is not
   loaded yet (its size may be that of the main font); without it the
   prompt has the main font */
static void load_prompt(void)
{
	short size = pfont_size ? pfont_size : font_size;

	if (!prompt_differs() || (tf[1].id == pfont_id && tf[1].size == size))
		return;
	if (!font_load(&tf[1], pfont_id, size)) {
		pfont_id = pfont_size = 0;
		tf[1].id = 0;
	}
}

/* the main font (font_id, font_size), else the system font; and that of
   the prompt */
static void load_fonts(void)
{
	if (!font_load(&tf[0], font_id, font_size)) {
		font_id = 1;                    /* gone (GDOS fonts unloaded) */
		font_size = 0;
		font_load(&tf[0], 1, 0);
	}
	tf[1].id = 0;
	load_prompt();
	layout_fonts();
}

/* vh ready for the text: the main font, the text colour */
static void set_font(void)
{
	short d;

	if (split)
		return;                         /* 8 x 8, drawn by fullscr.c */
	cur_font = -1;
	use_font(0);
	vst_rotation(vh, 0);
	vst_color(vh, fg);
	vst_effects(vh, 0);
	vst_alignment(vh, 0, 5, &d, &d);    /* left, top */
}

/* the colour of the prompt; on the ground's colour it would vanish */
static short pcolour(void)
{
	return prompt_col < 0 || prompt_col == bg ? fg : prompt_col;
}

/* ---------------------------------------------------------------- */
/* geometry                                                          */
/* ---------------------------------------------------------------- */

/* the picture at the top: in the text window (View), or in the full
   screen (in ST Low lines when split) */
static short pic_height(void)
{
	if (split)
		return pictures_height(work.w, work.h) > 0 ? fs_pic_height() : 0;
	return pictures_height(work.w, work.h);
}

/* rows with prompt or command letters are higher (a prompt font of its
   own); the others as high as the main font */
#define TALL (1 << 1)

static short row_h(long r)
{
	return rows[r].attrs & TALL ? ch_p : ch;
}

static short row_b(long r)
{
	return rows[r].attrs & TALL ? base_p : base_m;
}

/* how many rows from t fit in the window (one at least) */
static long fit_from(long t)
{
	long n = 0;
	short h = 0;

	while (t + n < nrows && (n == 0 || h + row_h(t + n) <= avail))
		h += row_h(t + n++);
	return n > 0 ? n : 1;
}

/* the first row when the end is in view */
static long max_top(void)
{
	long t = nrows;
	short h = 0;

	while (t > 0 && h + row_h(t - 1) <= avail)
		h += row_h(--t);
	if (t >= nrows)
		t = nrows - 1;
	return t > 0 ? t : 0;
}

static void update_work(void)
{
	short ow = wr.width, w;
	int sp = fs && fs_split();

	if (sp != split) {
		split = sp;
		layout_fonts();
		rewrap_due = 1;
	}
	if (fs) {
		work.x = work.y = 0;
		if (split) {
			work.w = 640;               /* ST Medium */
			work.h = 200;
			mx = 8;
		} else {
			work.w = scr_w;
			work.h = scr_h;
			mx = cw / 2;
		}
	} else {
		wind_get(win, WF_WORKXYWH, &work.x, &work.y, &work.w, &work.h);
		mx = cw / 2;
	}
	if (iconified)
		return;
	/* the row width: for fonts in cells as many whole cells as fit */
	w = work.w - 2 * mx;
	if (w < MIN_COLS * cw)
		w = MIN_COLS * cw;
	wr.width = w;
	pic_h = pic_height();
	if (split)
		fs_set_split(pic_h);
	avail = work.h - pic_h - ch / 2;
	shown = avail / ch;
	if (shown < 1) shown = 1;
	if (wr.width != ow || rewrap_due) {
		rewrap_due = 0;
		rewrap_all();
	}
	if (follow || top > max_top())
		top = max_top();
	drawn_top = -1;
}

static void set_sliders(void)
{
	short size, pos;

	if (win < 0 || iconified || fs || (nrows == slid_rows && top == slid_top))
		return;
	slid_rows = nrows;
	slid_top = top;
	if (max_top() == 0) {
		size = 1000;
		pos = 0;
	} else {
		size = (short)(fit_from(top) * 1000 / nrows);
		pos = (short)(top * 1000 / max_top());
		if (pos > 1000)
			pos = 1000;
	}
	wind_set(win, WF_VSLSIZE, size, 0, 0, 0);
	wind_set(win, WF_VSLIDE, pos, 0, 0, 0);
}

/* ---------------------------------------------------------------- */
/* drawing                                                           */
/* ---------------------------------------------------------------- */

static short row_y(long r)
{
	short y = work.y + pic_h + ch / 2;
	long k;

	for (k = top; k < r; k++)
		y += row_h(k);
	return y;
}

/* the window shows what is in the rows now */
static void mark_drawn(void)
{
	long k;

	drawn_top = top;
	drawn_shown = fit_from(top);
	drawn_used = 0;
	for (k = top; k < top + drawn_shown && k < nrows; k++)
		drawn_used += row_h(k);
	dirty = nrows;
}

/* the part of the work area with the text */
static RECT text_area(void)
{
	RECT r = work;

	r.y += pic_h;
	r.h -= pic_h;
	return r;
}

static void fill(const RECT *r, short colour)
{
	short pxy[4];

	if (split) {
		fs_fill(r->x, r->y, r->w, r->h, colour == fg && fg != bg);
		return;
	}
	pxy[0] = r->x;
	pxy[1] = r->y;
	pxy[2] = r->x + r->w - 1;
	pxy[3] = r->y + r->h - 1;
	vswr_mode(vh, MD_REPLACE);
	vsf_interior(vh, FIS_SOLID);
	vsf_color(vh, colour);
	vr_recfl(vh, pxy);
}

/* VDI effects of attribute a */
static short effects(unsigned char a)
{
	if ((a & A_KIND) == 2)
		return text_fx | 1;
	if ((a & A_KIND) == 1)
		return prompt_fx;
	return text_fx | ((a & A_BOLD) ? 1 : 0) | ((a & A_ITALIC) ? 4 : 0) |
	       ((a & A_UNDER) ? 8 : 0);
}

/* how far right of the margin row r starts */
static short row_indent(long r)
{
	short align = rows[r].len > 0 ? (look[rows[r].start] >> 3) & 3 : 0;
	short room = wr.width - rows[r].w;

	if (align == 0 || room <= 0)
		return 0;
	return align == 1 ? room / 2 : room;
}

/* the colour of text with attribute a and look l */
static short run_colour(unsigned char a, unsigned char l)
{
	short c;

	if ((a & A_KIND) == 1)
		return pcolour();
	c = (a & A_KIND) ? -1 : game_pen[l & 7];
	return c < 0 || c == bg ? fg : c;
}

/* upright text in bands of rows, each a pixel further left than the one
   above: italics of a bitmap font (as TEXTLIB draws them) */
static void draw_slanted(short x, short y, short lh, char *s)
{
	short slant = (lh + 2) / 5, k, xy[4];

	if (slant < 1)
		slant = 1;
	for (k = 0; k <= slant; k++) {
		short y1 = y + k * lh / (slant + 1);
		short y2 = y + (k + 1) * lh / (slant + 1) - 1;

		xy[0] = clip_now[0];
		xy[2] = clip_now[2];
		xy[1] = y1 > clip_now[1] ? y1 : clip_now[1];
		xy[3] = y2 < clip_now[3] ? y2 : clip_now[3];
		if (xy[1] > xy[3])
			continue;
		vs_clip(vh, 1, xy);
		v_gtext(vh, x + slant - slant / 2 - k, y, s);
	}
	vs_clip(vh, 1, clip_now);
}

/* n characters of attribute a at x, y (the top of the row): in the font
   of a, on the row's baseline (base below y) */
static void draw_run(short x, short y, const char *s, short n, unsigned char a,
                     short base)
{
	char seg[MAX_COLS + 1];
	short k = (a & A_KIND) == 1 ? pslot() : 0, fx = effects(a);
	const TFONT *t = &tf[k];

	if (n > MAX_COLS)
		n = MAX_COLS;
	memcpy(seg, s, n);
	seg[n] = 0;
	if (t->id == OWNFONT_ID) {
		ownfont_draw(vh, x, y + base - t->base, seg, n, fx, run_pen, run_ground);
		/* back to what the VDI text around it expects */
		vswr_mode(vh, MD_TRANS);
		return;
	}
	fx = style_fx(k, fx);               /* what the VDI adds */
	vst_effects(vh, vdi_effects(t, fx));
	if ((fx & 4) && !t->vector)
		draw_slanted(x, y + base - t->base, t->lh, seg);
	else
		v_gtext(vh, (fx & 4) ? x + t->ital_off : x, y + base - t->base, seg);
}

/* how far v_gtext() moves on for the first n characters of s in the
   font and style set now: the extent of s + "M" less that of "M", so the
   slant of italics, which the VDI adds once per string, drops out */
static short advance(const char *s, short n)
{
	char t[MAX_COLS + 2];
	short ext[8], m;

	if (n <= 0)
		return 0;
	if (n > MAX_COLS)
		n = MAX_COLS;
	vqt_extent(vh, "M", ext);
	m = ext[2] - ext[0];
	memcpy(t, s, n);
	t[n] = 'M';
	t[n + 1] = 0;
	vqt_extent(vh, t, ext);
	return ext[2] - ext[0] - m;
}

/* where the cursor (offset off in row r) is drawn and how wide: the runs
   before its one as draw_row() places them, then the letters before it
   in its run as v_gtext() places them (with vector fonts and bold or
   italics that is not the sum of the measured widths) */
static void cursor_place(long r, long off, int letter, short *x, short *w)
{
	long start = rows[r].start;
	short n = rows[r].len, i = 0, j, p, k;
	unsigned char a;

	*x = work.x + mx + row_indent(r);
	if (off > n)
		off = n;
	/* the run the cursor is in; at the end of the row the last one */
	while (i < n) {
		a = attr[start + i];
		for (j = i; j < n && attr[start + j] == a; j++)
			;
		if (off < j || j == n)
			break;
		*x += wrap_width(&wr, start + i, j - i);
		i = j;
	}
	if (i >= n || split ||
	    tf[(attr[start + i] & A_KIND) == 1 ? pslot() : 0].id == OWNFONT_ID) {
		/* an empty row, or cells of 8 pixels */
		*x += wrap_width(&wr, start + i, off - i);
		*w = letter ? wrap_cw(&wr, start + off) : WRAP_PX(wr.wt[1]['n']);
		return;
	}
	a = attr[start + i];
	k = (a & A_KIND) == 1 ? pslot() : 0;
	vst_effects(vh, vdi_effects(&tf[k], style_fx(k, effects(a))));
	p = (short)(off - i);
	*x += advance(buf + start + i, p);
	if (letter)
		*w = advance(buf + start + i, p + 1) - advance(buf + start + i, p);
	else {
		vst_effects(vh, vdi_effects(&tf[pslot()], style_fx(pslot(), effects(1))));
		*w = advance("n", 1);
	}
	vst_effects(vh, 0);
}

/* a row in runs of equal attributes, each where the widths before it
   end */
static void draw_row(long r, short y)
{
	long start = rows[r].start;
	short n = rows[r].len, i = 0, j, x = work.x + mx + row_indent(r);

	if (n > MAX_COLS)
		n = MAX_COLS;
	while (i < n) {
		unsigned char a = attr[start + i], l = look[start + i];

		for (j = i; j < n && attr[start + j] == a && look[start + j] == l; j++)
			;
		if (split) {
			/* the split has bold only */
			fs_text(x, y, buf + start + i, j - i,
			        a == 2 || (a && (prompt_fx & 1)), 1);
		} else {
			run_pen = run_colour(a, l);
			run_ground = bg;
			vst_color(vh, run_pen);
			draw_run(x, y, buf + start + i, j - i, a, row_b(r));
			vst_color(vh, fg);
		}
		x += wrap_width(&wr, start + i, j - i);
		i = j;
	}
	vst_effects(vh, 0);
}

static void draw_area(const RECT *clip)
{
	short pxy[4];
	long r;
	RECT t = text_area(), c = *clip;

	set_font();
	if (iconified) {
		const char *s = rs_str(FS_ICON);
		short x = work.x + (work.w - (short)strlen(s) * cw) / 2;

		pxy[0] = clip->x;
		pxy[1] = clip->y;
		pxy[2] = clip->x + clip->w - 1;
		pxy[3] = clip->y + clip->h - 1;
		vs_clip(vh, 1, pxy);
		fill(clip, bg);
		vswr_mode(vh, MD_TRANS);
		v_gtext(vh, x < work.x ? work.x : x, work.y + (work.h - ch) / 2, (char *)s);
		vs_clip(vh, 0, pxy);
		return;
	}

	/* the picture at the top */
	if (pic_h > 0) {
		RECT p = work, pc = *clip;

		p.h = pic_h;
		if (rc_clip(&pc, &p)) {
			if (split)
				fs_picture(pic_h);
			else
				pictures_draw(&p, &pc);
		}
	}
	if (!rc_clip(&c, &t))
		return;
	pxy[0] = c.x;
	pxy[1] = c.y;
	pxy[2] = c.x + c.w - 1;
	pxy[3] = c.y + c.h - 1;
	vs_clip(vh, 1, pxy);
	memcpy(clip_now, pxy, sizeof clip_now);
	ownfont_clip(clip_now);         /* its raster copies ignore vs_clip */
	fill(&c, bg);
	set_font();

	vswr_mode(vh, MD_TRANS);
	{
		long vis = fit_from(top);
		short y = row_y(top), h;

		for (r = top; r < nrows && r < top + vis; r++, y += h) {
			h = row_h(r);
			if (y >= c.y + c.h)
				break;
			if (y + h <= c.y || rows[r].len <= 0)
				continue;
			draw_row(r, y);
		}
	}

	/* the cursor: a cell in the text colour, the letter in it in the
	   colour of the ground */
	if (in_input) {
		long cr = row_of(cursor);

		if (cr >= top && cr < top + fit_from(top)) {
			long off = cursor - rows[cr].start;
			int letter = cursor < len && buf[cursor] != '\n';
			RECT k;

			/* at the end of the line as wide as an n of a command */
			cursor_place(cr, off, letter, &k.x, &k.w);
			k.y = row_y(cr);
			if (k.w < 1)
				k.w = cw;
			k.h = row_h(cr);
			fill(&k, fg);
			if (letter) {
				char one[2];

				one[0] = buf[cursor];
				one[1] = 0;
				if (split) {
					fs_text(k.x, k.y, one, 1, attr[cursor] && (prompt_fx & 1), 0);
					return;
				}
				vswr_mode(vh, MD_TRANS);
				run_pen = bg;
				run_ground = fg;
				vst_color(vh, bg);
				draw_run(k.x, k.y, one, 1, attr[cursor], row_b(cr));
				vst_effects(vh, 0);
				vst_color(vh, fg);
			}
		}
	}
	if (!split && sel_a != sel_b)
		sel_paint(&c, sel_a < sel_b ? sel_a : sel_b,
		          sel_a < sel_b ? sel_b : sel_a);
	vswr_mode(vh, MD_REPLACE);
	vs_clip(vh, 0, pxy);
	ownfont_clip(NULL);
}

static void redraw(const RECT *area)
{
	RECT t, d = *area, scr;

	if (win < 0)
		return;
	if (fs) {                           /* the screen is ours */
		if (rc_clip(&d, &work))
			draw_area(&d);
		return;
	}
	scr.x = 0;
	scr.y = 0;
	scr.w = scr_w;
	scr.h = scr_h;
	if (!rc_clip(&d, &scr))
		return;
	wind_update(BEG_UPDATE);
	graf_mouse(M_OFF, NULL);
	wind_get(win, WF_FIRSTXYWH, &t.x, &t.y, &t.w, &t.h);
	while (t.w > 0 && t.h > 0) {
		if (rc_clip(&t, &d))
			draw_area(&t);
		wind_get(win, WF_NEXTXYWH, &t.x, &t.y, &t.w, &t.h);
	}
	graf_mouse(M_ON, NULL);
	wind_update(END_UPDATE);
}

/* is all of the work area visible (on top, nothing over it, on the
   screen)?  Then it can be moved with the blitter/VDI */
static int unobstructed(void)
{
	RECT t, scr;
	short d, topwin;

	if (fs)
		return 1;
	wind_get(0, WF_TOP, &topwin, &d, &d, &d);
	if (topwin != win)
		return 0;
	scr.x = 0;
	scr.y = 0;
	scr.w = scr_w;
	scr.h = scr_h;
	t = work;
	if (!rc_clip(&t, &scr) || t.x != work.x || t.y != work.y ||
	    t.w != work.w || t.h != work.h)
		return 0;
	wind_get(win, WF_FIRSTXYWH, &t.x, &t.y, &t.w, &t.h);
	if (t.x != work.x || t.y != work.y || t.w != work.w || t.h != work.h)
		return 0;
	wind_get(win, WF_NEXTXYWH, &t.x, &t.y, &t.w, &t.h);
	return t.w <= 0 || t.h <= 0;
}

/* move the rows of the window up by d pixels; used pixels had rows */
static void blit_up(short d, short used)
{
	MFDB scr;
	short pxy[8];
	short y0 = work.y + pic_h + ch / 2;

	if (used - d <= 0)
		return;
	if (split) {
		fs_move_up(y0, y0 + d, used - d);
		return;
	}
	memset(&scr, 0, sizeof scr);
	pxy[0] = work.x;
	pxy[1] = y0 + d;
	pxy[2] = work.x + work.w - 1;
	pxy[3] = y0 + used - 1;
	pxy[4] = work.x;
	pxy[5] = y0;
	pxy[6] = pxy[2];
	pxy[7] = y0 + used - d - 1;
	if (fs) {
		vro_cpyfm(vh, S_ONLY, pxy, &scr, &scr);
		return;
	}
	wind_update(BEG_UPDATE);
	graf_mouse(M_OFF, NULL);
	vro_cpyfm(vh, S_ONLY, pxy, &scr, &scr);
	graf_mouse(M_ON, NULL);
	wind_update(END_UPDATE);
}

void tw_flush(void)
{
	RECT r;
	long from;

	if (win < 0)
		return;
	if (follow || top > max_top())
		top = max_top();
	if (iconified) {
		drawn_top = -1;
		dirty = nrows;
		return;
	}
	set_sliders();

	if (drawn_top < 0 || top < drawn_top || top >= drawn_top + drawn_shown ||
	    (top != drawn_top && !unobstructed())) {
		from = top;                     /* all of it */
	} else {
		from = dirty;
		if (top > drawn_top) {
			short d = 0;
			long k;

			for (k = drawn_top; k < top; k++)
				d += row_h(k);
			blit_up(d, drawn_used);
			if (from > drawn_top + drawn_shown)
				from = drawn_top + drawn_shown;
		}
	}
	mark_drawn();
	if (from >= top + drawn_shown)
		return;
	if (from < top)
		from = top;
	r = text_area();
	if (from > top) {
		r.y = row_y(from);
		r.h = work.y + work.h - r.y;
	}
	redraw(&r);
}

/* ---------------------------------------------------------------- */
/* output                                                            */
/* ---------------------------------------------------------------- */

static void add_char(char c, unsigned char a);

static void add_raw(char c, unsigned char a, unsigned char l)
{
	long before = nrows;

	make_room(1);
	if (len + 1 >= cap)
		return;
	attr[len] = a;
	look[len] = l;
	buf[len++] = c;
	if (nrows - 1 < dirty)
		dirty = nrows - 1;
	wrap_char(&wr, len - 1);
	if (nrows > before && more_fn && !in_input && !more_shown) {
		more_rows += nrows - before;
		if (more_rows >= shown - 1) {
			more_rows = 0;
			more_fn();
		}
	}
}

/* a character of kind a: the game's text (0) has its style */
static void add_char(char c, unsigned char a)
{
	if (a)
		add_raw(c, a, 0);
	else
		add_raw(c, cur_style, cur_look);
}

void tw_style(short fx)
{
	cur_style = ((fx & 1) ? A_BOLD : 0) | ((fx & 4) ? A_ITALIC : 0) |
	            ((fx & 8) ? A_UNDER : 0);
}

void tw_look(short colour, short align)
{
	cur_look = (colour & 7) | ((align & 3) << 3);
}

void tw_game_pens(const short *pen)
{
	memcpy(game_pen, pen, sizeof game_pen);
	if (win >= 0)
		redraw(&work);
}

void tw_putc(char c)
{
	add_char(c, 0);
}

void tw_puts(const char *s)
{
	while (*s)
		add_char(*s++, 0);
}

int tw_at_line_start(void)
{
	return len == 0 || buf[len - 1] == '\n';
}

void tw_clear(void)
{
	sel_a = sel_b = 0;
	len = 0;
	in_input = 0;
	input_start = cursor = 0;
	rewrap_all();
	top = 0;
	follow = 1;
	drawn_top = -1;
	more_rows = 0;
	more_shown = 0;
	tw_flush();
}

void tw_more_hook(void (*fn)(void))
{
	more_fn = fn;
}

void tw_more_reset(void)
{
	more_rows = 0;
}

/* the text back to n characters; its last paragraph is wrapped again */
static void cut_to(long n)
{
	long r;

	len = n;
	r = row_of(n);
	while (r > 0 && buf[rows[r].start - 1] != '\n')
		r--;
	rewrap_from(r);
}

/* "[More]" (bold) in place of the last row, which has only the start of
   a word; tw_more_end() puts the row back */
void tw_more_begin(void)
{
	const char *s = "[More]";
	long start;

	if (more_shown)
		return;
	make_room(16);                      /* nothing moves from now on */
	start = rows[nrows - 1].start;
	more_nfrag = (short)(len - start);
	if (more_nfrag > (short)sizeof more_frag)
		more_nfrag = 0;                 /* cannot happen: rows < 256 */
	else
	{
		memcpy(more_frag, buf + start, more_nfrag);
		memcpy(more_attr, attr + start, more_nfrag);
		memcpy(more_look, look + start, more_nfrag);
	}
	more_shown = 1;
	cut_to(len - more_nfrag);
	more_len = len;
	if (rows[nrows - 1].len > 0)
		add_char('\n', 0);
	while (*s)
		add_char(*s++, 2);
	tw_flush();
}

void tw_more_end(void)
{
	short i;

	if (!more_shown)
		return;
	cut_to(more_len);
	for (i = 0; i < more_nfrag; i++)
		add_raw(more_frag[i], more_attr[i], more_look[i]);
	more_shown = 0;
	more_rows = 0;
	tw_flush();
}

/* ---------------------------------------------------------------- */
/* input                                                             */
/* ---------------------------------------------------------------- */

void tw_input_begin(short max)
{
	if (max > HIST_LEN - 1)
		max = HIST_LEN - 1;
	input_max = max;
	in_input = 1;
	input_start = cursor = len;
	/* the prompt: the last paragraph so far */
	memset(attr + rows[para_row].start, 1, len - rows[para_row].start);
	memset(look + rows[para_row].start, 0, cap - rows[para_row].start);
	if (wr.wt[1] != wr.wt[0])
		rewrap_last();                  /* in the prompt's widths */
	hist_pos = hist_count;
	more_rows = 0;
	follow = 1;
	dirty = row_of(cursor) < dirty ? row_of(cursor) : dirty;
}

void tw_input_text(char *out, short size)
{
	long n = len - input_start;

	if (n > size - 1)
		n = size - 1;
	memcpy(out, buf + input_start, n);
	out[n] = 0;
}

static void cursor_moved(long old)
{
	long a = row_of(old), b = row_of(cursor);

	if (a < dirty) dirty = a;
	if (b < dirty) dirty = b;
}

void tw_input_set(const char *s)
{
	long n = strlen(s);

	sel_over_input();
	if (n > input_max)
		n = input_max;
	make_room(n + 1);
	if (input_start + n + 1 >= cap)
		return;
	memcpy(buf + input_start, s, n);
	memset(attr + input_start, 1, n);
	len = input_start + n;
	cursor = len;
	rewrap_last();
}

static void insert(char c)
{
	if (len - input_start >= input_max)
		return;
	sel_over_input();
	make_room(1);
	if (len + 1 >= cap)
		return;
	memmove(buf + cursor + 1, buf + cursor, len - cursor);
	memmove(attr + cursor + 1, attr + cursor, len - cursor);
	attr[cursor] = 1;
	buf[cursor++] = c;
	len++;
	rewrap_last();
}

static void delete_at(long k)
{
	if (k < input_start || k >= len)
		return;
	sel_over_input();
	memmove(buf + k, buf + k + 1, len - k - 1);
	memmove(attr + k, attr + k + 1, len - k - 1);
	len--;
	if (cursor > k)
		cursor--;
	rewrap_last();
}

static void history_add(void)
{
	char line[HIST_LEN];

	tw_input_text(line, sizeof line);
	if (!line[0])
		return;
	if (hist_count > 0 && strcmp(history[hist_count - 1], line) == 0)
		return;
	if (hist_count == HISTORY) {
		memmove(history[0], history[1], (HISTORY - 1) * HIST_LEN);
		hist_count--;
	}
	strcpy(history[hist_count++], line);
}

static void history_step(short d)
{
	short p = hist_pos + d;

	if (p < 0 || p > hist_count)
		return;
	if (hist_pos == hist_count)
		tw_input_text(hist_saved, sizeof hist_saved);
	hist_pos = p;
	tw_input_set(p == hist_count ? hist_saved : history[p]);
}

int tw_input_key(short kstate, short key)
{
	short ascii = key & 0xFF, scan = (key >> 8) & 0xFF;
	int shift = (kstate & (K_LSHIFT | K_RSHIFT)) != 0;
	long old = cursor;

	if (!in_input)
		return 0;
	if (!follow || top != max_top()) {
		follow = 1;                     /* back to the end */
		drawn_top = -1;
	}
	switch (scan) {
	case 0x1C:                          /* Return */
	case 0x72:                          /* Enter */
		history_add();
		return 1;
	case 0x0E:                          /* Backspace */
		if (cursor > input_start)
			delete_at(cursor - 1);
		return 0;
	case 0x53:                          /* Delete */
		delete_at(cursor);
		return 0;
	case 0x01:                          /* Esc: the line goes */
		tw_input_set("");
		return 0;
	case 0x4B:                          /* left */
		cursor = shift ? input_start : cursor > input_start ? cursor - 1 : cursor;
		cursor_moved(old);
		return 0;
	case 0x4D:                          /* right */
		cursor = shift ? len : cursor < len ? cursor + 1 : cursor;
		cursor_moved(old);
		return 0;
	case 0x47:                          /* Clr Home */
		cursor = input_start;
		cursor_moved(old);
		return 0;
	case 0x48:                          /* up */
		history_step(-1);
		return 0;
	case 0x50:                          /* down */
		history_step(1);
		return 0;
	}
	if (ascii >= 32 && ascii != 127)
		insert((char)ascii);
	return 0;
}

void tw_input_end(void)
{
	long r = row_of(cursor);

	in_input = 0;
	if (r < dirty)
		dirty = r;                      /* the cursor goes */
	cursor = len;
	add_char('\n', 0);
}

int tw_scroll_key(short kstate, short key)
{
	short scan = (key >> 8) & 0xFF;
	int shift = (kstate & (K_LSHIFT | K_RSHIFT)) != 0;
	long t = top;

	if (win < 0 || iconified)
		return 0;
	if (scan == 0x48 && shift)
		t -= shown - 1;
	else if (scan == 0x50 && shift)
		t += shown - 1;
	else if (scan == 0x47 && shift)
		t = max_top();
	else
		return 0;
	if (t > max_top()) t = max_top();
	if (t < 0) t = 0;
	if (t != top) {
		top = t;
		follow = top == max_top();
		drawn_top = -1;
		tw_flush();
	}
	return 1;
}

/* ---------------------------------------------------------------- */
/* the window                                                        */
/* ---------------------------------------------------------------- */

int tw_init(long size)
{
	short i;

	cap = size;
	buf = malloc(cap);
	attr = malloc(cap);
	look = calloc(cap, 1);
	if (!buf || !attr || !look)
		return 0;
	wr.buf = buf;
	wr.attr = attr;
	if (!wrap_init(&wr))
		return 0;
	for (i = 0; i < 256; i++)
		split_w[i] = i == 0 || i == '\n' ? 0 : 8 * WRAP_ONE;
	load_fonts();
	wr.width = 40 * cw;                 /* until the window opens */
	set_font();
	rewrap_all();
	return 1;
}

void tw_font_count(short n)
{
	nfonts = n > 0 ? n : 1;
}

static void limit_size(RECT *r)
{
	short wx, wy, ww, wh;

	wind_calc(WC_WORK, kind, r->x, r->y, r->w, r->h, &wx, &wy, &ww, &wh);
	if (ww < (MIN_COLS + 1) * cw) ww = (MIN_COLS + 1) * cw;
	if (wh < MIN_ROWS * ch_p + ch / 2) wh = MIN_ROWS * ch_p + ch / 2;
	wind_calc(WC_BORDER, kind, wx, wy, ww, wh, &r->x, &r->y, &r->w, &r->h);
}

int tw_open(const RECT *place)
{
	RECT outer;
	short wx, wy, ww, wh;

	set_font();
	kind = NAME | INFO | CLOSER | FULLER | MOVER | SIZER | UPARROW | DNARROW | VSLIDE;
	if (can_iconify())
		kind |= SMALLER;
	win = wind_create(kind, desk.x, desk.y, desk.w, desk.h);
	if (win < 0)
		return 0;
	if (place && place->w > 0) {
		outer = *place;
	} else {
		/* 80 columns or what fits; the height of the desktop, on screens
		   higher than 400 pixels half the screen */
		wind_calc(WC_WORK, kind, desk.x, desk.y, desk.w, desk.h, &wx, &wy, &ww, &wh);
		if (ww > 81 * cw)
			ww = 81 * cw;
		wind_calc(WC_BORDER, kind, 0, 0, ww, wh, &outer.x, &outer.y, &outer.w, &outer.h);
		outer.h = scr_h > 400 ? scr_h / 2 : desk.h;
		outer.x = desk.x + (desk.w - outer.w) / 2;
		outer.y = desk.y;
	}
	limit_size(&outer);
	clamp_to_desk(&outer);
	wind_set_str(win, WF_NAME, title[0] ? title : rs_str(FS_WINTITLE));
	wind_set_str(win, WF_INFO, " ");
	wind_open(win, outer.x, outer.y, outer.w, outer.h);
	iconified = 0;
	slid_rows = slid_top = -1;
	update_work();
	return 1;
}

void tw_close(void)
{
	if (win < 0)
		return;
	wind_close(win);
	wind_delete(win);
	win = -1;
}

short tw_handle(void)
{
	return win;
}

static RECT last_place;

int tw_get_place(RECT *r)
{
	if (win >= 0 && !iconified)
		wind_get(win, WF_CURRXYWH, &r->x, &r->y, &r->w, &r->h);
	else if (last_place.w > 0)
		*r = last_place;
	else
		return 0;
	return 1;
}

void tw_title(const char *t)
{
	strncpy(title, t, sizeof title - 1);
	title[sizeof title - 1] = 0;
	if (win >= 0)
		wind_set_str(win, WF_NAME, title);
}

/* the info line again: the right part against the right edge */
static void show_status(void)
{
	short cols, l = strlen(info_left), r = strlen(info_right), i, wc, d;

	if (win < 0 || iconified)
		return;
	graf_handle(&wc, &d, &d, &d);
	cols = work.w / (wc > 0 ? wc : 8) - 1;
	if (cols > (short)sizeof info - 1)
		cols = sizeof info - 1;
	if (cols < 1)
		cols = 1;
	memset(info, ' ', cols);
	info[cols] = 0;
	if (r > cols - 1)
		r = cols - 1;
	if (l > cols - r - 3)
		l = cols - r - 3 > 0 ? cols - r - 3 : 0;
	for (i = 0; i < l; i++)
		info[1 + i] = info_left[i];
	memcpy(info + cols - r, info_right, r);
	wind_set_str(win, WF_INFO, info);
}

void tw_status(const char *left, const char *right)
{
	if (strcmp(left, info_left) == 0 && strcmp(right, info_right) == 0 && info[0])
		return;
	snprintf(info_left, sizeof info_left, "%s", left);
	snprintf(info_right, sizeof info_right, "%s", right);
	show_status();
}

static void set_size(RECT *r)
{
	limit_size(r);
	wind_set(win, WF_CURRXYWH, r->x, r->y, r->w, r->h);
	update_work();
	show_status();
	set_sliders();
	redraw(&work);
	mark_drawn();
}

static void scroll_to(long t)
{
	if (t > max_top()) t = max_top();
	if (t < 0) t = 0;
	if (t == top)
		return;
	top = t;
	follow = top == max_top();
	drawn_top = -1;
	tw_flush();
}

/* ---------------------------------------------------------------- */
/* selecting, copying, pasting                                       */
/* ---------------------------------------------------------------- */

#define SEL_LO  (sel_a < sel_b ? sel_a : sel_b)
#define SEL_HI  (sel_a < sel_b ? sel_b : sel_a)

/* the selection inverted in rectangle c (clipped to the text area) */
static void sel_paint(const RECT *c, long s, long e)
{
	RECT t = text_area(), cc = *c;
	MFDB scr;
	long r, vis = fit_from(top), next;
	short y = row_y(top), h, x0, x1, x2, pxy[8];

	if (e > len)
		e = len;
	if (s >= e || !rc_clip(&cc, &t))
		return;
	memset(&scr, 0, sizeof scr);
	for (r = top; r < nrows && r < top + vis; r++, y += h) {
		long start = rows[r].start, end = start + rows[r].len, a, b;
		short n;

		h = row_h(r);
		if (y >= cc.y + cc.h)
			break;
		next = r + 1 < nrows ? rows[r + 1].start : len;
		if (next < end)
			next = end;
		if (y + h <= cc.y || e <= start || s >= next)
			continue;
		a = s > start ? s : start;
		b = e < next ? e : next;
		x0 = work.x + mx + row_indent(r);
		n = (short)((a < end ? a : end) - start);
		x1 = x0 + (n > 0 ? wrap_width(&wr, start, n) : 0);
		if (b > end)                    /* the end of the line: a space more */
			x2 = x0 + rows[r].w + cw / 2;
		else {
			n = (short)(b - start);
			x2 = x0 + (n > 0 ? wrap_width(&wr, start, n) : 0);
		}
		if (x1 < cc.x)
			x1 = cc.x;
		if (x2 > cc.x + cc.w)
			x2 = cc.x + cc.w;
		if (x2 <= x1)
			continue;
		pxy[0] = pxy[4] = x1;
		pxy[1] = pxy[5] = y < cc.y ? cc.y : y;
		pxy[2] = pxy[6] = x2 - 1;
		pxy[3] = pxy[7] = y + h > cc.y + cc.h ? cc.y + cc.h - 1 : y + h - 1;
		vro_cpyfm(vh, SEL_INVERT, pxy, &scr, &scr);
	}
}

/* s ... e-1 inverted in the window as it is shown now */
static void sel_toggle(long s, long e)
{
	RECT t, scr;

	if (s >= e || win < 0 || iconified || fs || split)
		return;
	scr.x = scr.y = 0;
	scr.w = scr_w;
	scr.h = scr_h;
	wind_update(BEG_UPDATE);
	graf_mouse(M_OFF, NULL);
	wind_get(win, WF_FIRSTXYWH, &t.x, &t.y, &t.w, &t.h);
	while (t.w > 0 && t.h > 0) {
		short pxy[4];

		if (rc_clip(&t, &scr)) {
			pxy[0] = t.x;
			pxy[1] = t.y;
			pxy[2] = t.x + t.w - 1;
			pxy[3] = t.y + t.h - 1;
			set_font();
			vs_clip(vh, 1, pxy);
			sel_paint(&t, s, e);
			vs_clip(vh, 0, pxy);
		}
		wind_get(win, WF_NEXTXYWH, &t.x, &t.y, &t.w, &t.h);
	}
	graf_mouse(M_ON, NULL);
	wind_update(END_UPDATE);
}

/* the selection from a to b; only what changed is inverted */
static void sel_set(long a, long b)
{
	long ol = SEL_LO, oh = SEL_HI, nl, nh;
	int had = ol < oh;

	if (oh > len)
		oh = len;
	if (b > len) b = len;
	if (a > len) a = len;
	sel_a = a;
	sel_b = b;
	nl = SEL_LO;
	nh = SEL_HI;
	if (ol >= oh)
		sel_toggle(nl, nh);
	else if (nl >= nh)
		sel_toggle(ol, oh);
	else if (oh <= nl || nh <= ol) {
		sel_toggle(ol, oh);
		sel_toggle(nl, nh);
	} else {
		sel_toggle(ol < nl ? ol : nl, ol < nl ? nl : ol);
		sel_toggle(oh < nh ? oh : nh, oh < nh ? nh : oh);
	}
	if (had != (nl < nh))
		ui_menu_state();
}

/* the typed line is about to change: a selection reaching into it goes
   (the offsets there move) */
static void sel_over_input(void)
{
	if (sel_a != sel_b && SEL_HI > input_start)
		sel_set(0, 0);
}

int tw_has_selection(void)
{
	return sel_a != sel_b && SEL_LO < len;
}

void tw_select_all(void)
{
	if (len > 0)
		sel_set(0, len);
}

void tw_select_none(void)
{
	if (sel_a != sel_b)
		sel_set(0, 0);
}

/* the selected text (in buf, not a copy); 0 when there is none */
const char *tw_selection(long *n)
{
	long lo = SEL_LO, hi = SEL_HI;

	if (hi > len)
		hi = len;
	if (lo >= hi)
		return NULL;
	*n = hi - lo;
	return buf + lo;
}

/* text typed at the prompt: only printable characters; line ends and
   tabs become one space */
void tw_paste(const char *s, long n)
{
	char t[HIST_LEN];
	long i, k = 0, room;
	int gap = 0;

	if (!in_input)
		return;
	room = input_max - (len - input_start);
	if (room > (long)sizeof t)
		room = sizeof t;
	for (i = 0; i < n && k < room; i++) {
		unsigned char c = (unsigned char)s[i];

		if (c < 32 || c == 127) {
			if (c == '\n' || c == '\r' || c == '\t')
				gap = 1;
			continue;
		}
		if (gap && (k > 0 ? t[k - 1] != ' ' : cursor > input_start && buf[cursor - 1] != ' '))
			t[k++] = ' ';
		gap = 0;
		if (k < room)
			t[k++] = (char)c;
	}
	if (k <= 0)
		return;
	sel_over_input();
	make_room(k);
	if (len + k + 1 >= cap)
		return;
	/* all at once: a character at a time wraps the paragraph k times,
	   which takes seconds on an ST */
	memmove(buf + cursor + k, buf + cursor, len - cursor);
	memmove(attr + cursor + k, attr + cursor, len - cursor);
	memcpy(buf + cursor, t, k);
	memset(attr + cursor, 1, k);
	cursor += k;
	len += k;
	rewrap_last();
	follow = 1;
	drawn_top = -1;                     /* several rows may have come */
	tw_flush();
}

/* the character offset of the point (x, y); the first or last visible
   row for a point above or below the text */
static long pos_at(short x, short y)
{
	long r = top, vis = fit_from(top), start, k;
	short ry = row_y(top), px;
	long fx = 0, a;

	while (r + 1 < nrows && r + 1 < top + vis && y >= ry + row_h(r)) {
		ry += row_h(r);
		r++;
	}
	if (y < row_y(top))
		return rows[top].start;
	start = rows[r].start;
	px = work.x + mx + row_indent(r);
	for (k = 0; k < rows[r].len; k++) {
		a = wrap_fx(&wr, start + k);
		if (x < px + WRAP_PX(fx + a / 2))
			break;
		fx += a;
	}
	return start + k;
}

/* a left click at (x, y): 1 if it was in the text, which is selected by
   dragging (Shift: from where the selection began) */
int tw_click(short x, short y, short kstate)
{
	RECT t = text_area();
	short top_win, mxs, mys, mb, ks, moved = 0;
	long p;

	if (win < 0 || iconified || fs || split || nrows == 0)
		return 0;
	if (x < t.x || y < t.y || x >= t.x + t.w || y >= t.y + t.h)
		return 0;
	wind_get(0, WF_TOP, &top_win, &mxs, &mys, &mb);
	if (top_win != win || wind_find(x, y) != win)
		return 0;
	p = pos_at(x, y);
	if ((kstate & (K_LSHIFT | K_RSHIFT)) && sel_a != sel_b) {
		sel_set(sel_a, p);
		moved = 1;
	} else
		sel_set(p, p);
	wind_update(BEG_MCTRL);
	for (;;) {
		graf_mkstate(&mxs, &mys, &mb, &ks);
		if (!(mb & 1))
			break;
		if (!moved && (mxs - x > 2 || x - mxs > 2 || mys - y > 2 || y - mys > 2))
			moved = 1;
		if (moved) {
			/* past the top or bottom: the text scrolls */
			if (mys < t.y && top > 0)
				scroll_to(top - 1);
			else if (mys >= t.y + t.h && top < max_top())
				scroll_to(top + 1);
			p = pos_at(mxs, mys);
			if (p != sel_b) {
				sel_set(sel_a, p);
				continue;
			}
		}
		evnt_timer(20);
	}
	wind_update(END_MCTRL);
	return 1;
}

int tw_message(short *msg)
{
	RECT r;

	if (win < 0 || msg[3] != win)
		return 0;
	switch (msg[0]) {
	case WM_REDRAW:
		r.x = msg[4]; r.y = msg[5]; r.w = msg[6]; r.h = msg[7];
		redraw(&r);
		break;
	case WM_TOPPED:
		wind_set(win, WF_TOP, win, 0, 0, 0);
		break;
	case WM_CLOSED:
		return 2;
	case WM_FULLED: {
		RECT cur, full;

		wind_get(win, WF_CURRXYWH, &cur.x, &cur.y, &cur.w, &cur.h);
		wind_get(win, WF_FULLXYWH, &full.x, &full.y, &full.w, &full.h);
		if (cur.x == full.x && cur.y == full.y && cur.w == full.w && cur.h == full.h)
			wind_get(win, WF_PREVXYWH, &r.x, &r.y, &r.w, &r.h);
		else
			r = full;
		set_size(&r);
		break;
	}
	case WM_MOVED:
		wind_set(win, WF_CURRXYWH, msg[4], msg[5], msg[6], msg[7]);
		wind_get(win, WF_WORKXYWH, &work.x, &work.y, &work.w, &work.h);
		break;
	case WM_SIZED:
		r.x = msg[4]; r.y = msg[5]; r.w = msg[6]; r.h = msg[7];
		set_size(&r);
		break;
	case WM_ARROWED:
		switch (msg[4]) {
		case WA_UPPAGE: scroll_to(top - (shown - 1)); break;
		case WA_DNPAGE: scroll_to(top + (shown - 1)); break;
		case WA_UPLINE: scroll_to(top - 1); break;
		case WA_DNLINE: scroll_to(top + 1); break;
		}
		break;
	case WM_VSLID:
		scroll_to(max_top() * msg[4] / 1000);
		break;
	case WM_ICONIFY:
		wind_get(win, WF_CURRXYWH, &last_place.x, &last_place.y,
		         &last_place.w, &last_place.h);
		wind_set(win, WF_ICONIFY, msg[4], msg[5], msg[6], msg[7]);
		iconified = 1;
		update_work();
		break;
	case WM_UNICONIFY:
		wind_set(win, WF_UNICONIFY, msg[4], msg[5], msg[6], msg[7]);
		iconified = 0;
		update_work();
		slid_rows = -1;
		set_sliders();
		show_status();
		break;
	}
	return 1;
}

/* the picture window opened the first time at p: the text window goes
   below it, if there is room for a few rows */
void tw_below(const RECT *p)
{
	RECT r;
	short ny, nh;

	if (win < 0 || iconified)
		return;
	wind_get(win, WF_CURRXYWH, &r.x, &r.y, &r.w, &r.h);
	ny = p->y + p->h;
	nh = desk.y + desk.h - ny;
	if (r.y >= ny || nh < 4 * ch + 40)
		return;
	r.y = ny;
	r.h = nh;
	set_size(&r);
}

/* ---------------------------------------------------------------- */
/* colours, bold prompt, the picture at the top                      */
/* ---------------------------------------------------------------- */

void tw_colours(short f, short b)
{
	fg = f;
	bg = b;
	if (split)
		fs_text_colours(f, b);
	if (win >= 0)
		redraw(&work);
}

void tw_get_colours(short *f, short *b)
{
	*f = fg;
	*b = bg;
}

void tw_prompt_colour(short c)
{
	prompt_col = c;
	if (win >= 0)
		redraw(&work);
}

/* the fonts or their widths changed: the rows again, the window at
   least as big as its minimum, all of it drawn */
static void fonts_changed(int resize)
{
	rewrap_due = 1;
	if (win < 0 || iconified) {
		if (win < 0)
			rewrap_all();               /* not open: now */
		return;
	}
	if (resize && !fs) {
		RECT outer;

		wind_get(win, WF_CURRXYWH, &outer.x, &outer.y, &outer.w, &outer.h);
		limit_size(&outer);
		clamp_to_desk(&outer);
		wind_set(win, WF_CURRXYWH, outer.x, outer.y, outer.w, outer.h);
	}
	update_work();
	slid_rows = -1;
	set_sliders();
	redraw(&work);
	mark_drawn();
}

/* the effects of the game's text: 1 bold, 4 italics */
void tw_text_style(short fx)
{
	const unsigned short *old = wr.wt[0];

	text_fx = fx;
	layout_fonts();
	if (wr.wt[0] != old)
		fonts_changed(0);               /* other widths: other rows */
	else if (win >= 0)
		redraw(&work);
}

/* fn: the font of style st in a family (0 none); the fonts again */
void tw_font_variants(short (*fn)(short id, short st))
{
	variant_of = fn;
	if (tf[0].id) {
		load_fonts();
		fonts_changed(0);
	}
}

void tw_prompt_style(short fx)
{
	const unsigned short *old = wr.wt[1];

	prompt_fx = fx;
	layout_fonts();
	if (wr.wt[1] != old)
		fonts_changed(0);               /* other widths: other rows */
	else if (win >= 0)
		redraw(&work);
}

/* what is at a point: 0 nothing of ours, 1 the ground of the text,
   2 a letter (a pixel in the text colour) */
int tw_drop_target(short x, short y)
{
	RECT t = text_area();
	short pel, index;

	if (win < 0 || iconified || fs || wind_find(x, y) != win ||
	    x < t.x || y < t.y || x >= t.x + t.w || y >= t.y + t.h)
		return 0;
	graf_mouse(M_OFF, NULL);
	v_get_pixel(vh, x, y, &pel, &index);
	graf_mouse(M_ON, NULL);
	return (index == fg || index == pcolour()) && index != bg ? 2 : 1;
}

int tw_pic_room(short *w, short *h)
{
	if (win < 0 || iconified)
		return 0;
	*w = work.w;
	*h = work.h;
	return 1;
}

int tw_pic_visible(void)
{
	return win >= 0 && !iconified && pic_h > 0;
}

/* the picture at the top changed (content: only what it shows) */
void tw_pic_changed(void)
{
	short h;
	RECT p;

	if (win < 0 || iconified)
		return;
	h = pic_height();
	if (h != pic_h) {
		update_work();
		slid_rows = -1;
		set_sliders();
		redraw(&work);
		mark_drawn();
		return;
	}
	if (pic_h > 0) {
		p = work;
		p.h = pic_h;
		redraw(&p);
	}
}

/* Options > Fullscreen (fullscr.c has the screen then) */
void tw_fullscreen(int on)
{
	if (win < 0 || on == fs)
		return;
	if (on) {
		fs_icon = iconified;
		iconified = 0;
		fs = 1;
	} else {
		fs = 0;
		iconified = fs_icon;
	}
	update_work();                      /* the split, or not */
	set_font();
	slid_rows = -1;
	if (on)
		redraw(&work);                  /* all of the screen */
	else
		set_sliders();                  /* the AES sends redraws */
	mark_drawn();
}

/* a font of the Font protocol or the Settings: id (1 the system font)
   at size (points > 0, pixels < 0, 0 the standard size); fixed or
   proportional, bitmap or vector.  1 done; 0 no such font: then it
   stays as it was.  Not in full screen. */
int tw_font(short id, short size)
{
	if (fs)
		return 0;
	if (id < 1)
		id = font_id;
	if (!font_load(&spare, id, size))
		return 0;
	tf[0] = spare;
	font_id = id;
	font_size = size;
	load_prompt();                      /* its size may be the main one's */
	layout_fonts();
	fonts_changed(1);
	return 1;
}

/* the font of the prompt and the commands: id at size (0: the size of
   the main font); 1 done, 0 no such font; id 0, or that of the main font
   in its size: the main font */
int tw_prompt_font(short id, short size)
{
	short oid = pfont_id, osize = pfont_size;

	if (fs)
		return 0;
	if (size == font_size)
		size = 0;
	if (id == font_id && size == 0)
		id = 0;
	if (id < 1)
		size = 0;
	pfont_id = id;
	pfont_size = size;
	if (prompt_differs()) {
		if (!font_load(&spare, id, size ? size : font_size)) {
			pfont_id = oid;
			pfont_size = osize;
			return 0;
		}
		tf[1] = spare;
	}
	layout_fonts();
	fonts_changed(1);
	return 1;
}

short tw_get_prompt_font(void)
{
	return pfont_id > 0 ? pfont_id : font_id;
}

short tw_get_prompt_size(void)
{
	return pfont_id > 0 && pfont_size ? pfont_size : font_size;
}

void tw_get_font(short *id, short *size)
{
	*id = font_id;
	*size = font_size;
}
