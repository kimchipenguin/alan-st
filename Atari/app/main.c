/*
 * Alan for the Atari - the GEM front end: menus, dialogs, files, events
 *
 * The interpreter engine is an LDG behind ifengine.h; game.c is the
 * program's side of that interface.  The engine blocks while it waits for
 * input, so the GEM events are handled from there: ui_wait() below.  Open
 * and Quit set ui_stop and the next input tells the engine to leave; Save,
 * Restore, Undo and Restart are handed to it by the next input too.
 *
 * Taken from the Level 9 port's front end.
 */

#include <gem.h>
#include <cflib.h>
#include <mint/osbind.h>
#include <mint/cookie.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include "textwin.h"
#include "clip.h"
#include "pictures.h"
#include "sound.h"
#include "ownfont.h"
#include "aesfix.h"
#include "cftabs.h"
#include "colsel.h"
#include "recent.h"
#include "ifengine.h"
#include "app.h"

#define RSC_FILE    "ALAN.RSC"
#define INF_FILE    "ALAN.INF"
#define TEXT_SIZE   32000L          /* scroll-back in characters */

/* AV protocol (see "AV protocol and drag & drop" below) */
#define MX_GLOBAL_AV        0x20    /* Mxalloc(): readable by all */
#define AV_PROTOKOLL        0x4700
#define VA_PROTOSTATUS      0x4701
#define VA_START            0x4711
#define AV_ACCWINDOPEN      0x4724
#define VA_DRAGACCWIND      0x4725
#define AV_ACCWINDCLOSED    0x4726
#define AV_EXIT             0x4736
/* Colour protocol (Holger Weets): msg[3]/msg[4] the mouse, msg[5] the
   VDI colour index */
#define COLOR_ID    0xC010
/* Font protocol (revision 4) */
#define FONT_CHANGED    0x7A18
#define FONT_SELECT     0x7A19
#define FONT_ACK        0x7A1A
#define XFONT_CHANGED   0x7A1B
#define AV_STARTED  0x4738

/* ---------------------------------------------------------------- */
/* globals                                                           */
/* ---------------------------------------------------------------- */

short vh;
short scr_w, scr_h;
RECT desk;
int ui_stop;
int ui_in_input;

static OBJECT *menu, *abouttree, *viewtree;
static WDIALOG *wd_about, *wd_view;
static short abt_x = -1, abt_y = -1;
static short vie_x = -1, vie_y = -1;
static short planes, um_w, um_h;        /* of the screen */

/* View */
static int bold_prompt;
static int game_colours = 1;             /* show the game's colours */
static int italic_prompt;
static int bold_text, italic_text;       /* the game's text */
static CFTABS set_tabs;                 /* the tab cards of Settings */

/* the font popups of Settings (Main, Prompt): all fonts,
   made at the start; the boxes show "  name " in FONT_TEXT_LEN
   characters, a longer name cut with "..." */
#define FONT_TEXT_LEN 23
#define FONT_NAME_MAX (FONT_TEXT_LEN - 3)
#define MAX_FONTS     64
static POPUP font_pop;
static short font_ids[MAX_FONTS], font_count;
static char font_names[MAX_FONTS][33];
static short font_var[MAX_FONTS][4];    /* their fonts: regular, bold,
                                           italic, bold italic; 0 none */
static short font_shown;                /* entries of the popup */
static int font_target;                 /* FONT_SELECT sent for: 1 prompt */
static short inf_pfont, inf_psize;      /* ALAN.INF: PFONT */


static short sys_fonts = 1;             /* fonts of the workstation */
static short gdos_count;                /* fonts vst_load_fonts() added */
static short col_fg[33], col_bg[33];    /* text colours per depth, -1 = standard */
static short col_pr[33];                /* prompt colour per depth, -1 = text */
static int gdos_fonts;                  /* vst_load_fonts() was called */
static short inf_font_id = OWNFONT_ID, inf_font_size;   /* ALAN.INF: FONT */
extern OBJECT *cf_alert_box;            /* CF-Lib's alert tree */

static int quit;
static char game_path[MAX_PATH];        /* the game that was loaded */
static char pending[MAX_PATH];          /* a game to load next */
static int pending_restart;
static int playing;                     /* the engine runs a game */
static int action;                      /* IFE_IN_... for the next input */
static char title[80];

static char inf_path[300];
static char sel_game[300];              /* file selector folders + masks */
static char sel_save[300];
static RECT win_place;

/* keys typed while the game ran */
#define KEYQ 32
static short kq_key[KEYQ], kq_state[KEYQ];
static short kq_n;

static void do_message(short *msg);
static void do_menu(short title_obj, short item);
static void settings_sync(void);
static void font_popup_make(void);
static void colour_boxes_make(void);
static void font_select(int prompt);
static void dhst_add(const char *game);
static void absolute_path(const char *p, char *out, size_t size);

/* ---------------------------------------------------------------- */
/* helpers                                                           */
/* ---------------------------------------------------------------- */

/* the text of object i of the tree STRINGS (FS_..., AL_...) */
char *rs_str(short i)
{
	static OBJECT *t;

	if (!t && !rsrc_gaddr(R_TREE, STRINGS, &t))
		t = NULL;
	return t && i > 0 ? t[i].ob_spec.free_string : "";
}

void alert(short i)
{
	do_walert(1, 1, rs_str(i), rs_str(FS_WINTITLE));
}

short ask(short i, short def)
{
	return do_walert(def, 0, rs_str(i), rs_str(FS_WINTITLE));
}

int rc_clip(RECT *r, const RECT *c)
{
	short x1 = r->x > c->x ? r->x : c->x;
	short y1 = r->y > c->y ? r->y : c->y;
	short x2 = (r->x + r->w < c->x + c->w) ? r->x + r->w : c->x + c->w;
	short y2 = (r->y + r->h < c->y + c->h) ? r->y + r->h : c->y + c->h;

	r->x = x1;
	r->y = y1;
	r->w = x2 - x1;
	r->h = y2 - y1;
	return r->w > 0 && r->h > 0;
}

static int has_getinfo(void)
{
	return _AESversion >= 0x400 || appl_find("?AGI") == 0;
}

int can_iconify(void)
{
	short o1, o2, o3, o4;

	if (!has_getinfo() || !appl_getinfo(AES_WINDOW, &o1, &o2, &o3, &o4))
		return 0;
	return (o1 & 0x80) != 0;
}

void clamp_to_desk(RECT *r)
{
	if (r->w > desk.w) r->w = desk.w;
	if (r->h > desk.h) r->h = desk.h;
	if (r->x + r->w > desk.x + desk.w) r->x = desk.x + desk.w - r->w;
	if (r->y + r->h > desk.y + desk.h) r->y = desk.y + desk.h - r->h;
	if (r->x < desk.x) r->x = desk.x;
	if (r->y < desk.y) r->y = desk.y;
}

int ui_action(void)
{
	int a = action;

	action = 0;
	return a;
}

/* Save, Restore and Undo only while the game waits for a command */
void ui_menu_state(void)
{
	menu_ienable(menu, MI_SAVE, ui_in_input && game_has_cap(IFE_CAP_SAVE));
	menu_ienable(menu, MI_RESTORE, ui_in_input && game_has_cap(IFE_CAP_SAVE));
	menu_ienable(menu, MI_UNDO, ui_in_input && game_has_cap(IFE_CAP_UNDO));
	menu_ienable(menu, MI_RESTART, game_path[0] != 0);
	menu_ienable(menu, MI_COPY, tw_has_selection());
	menu_ienable(menu, MI_PASTE, ui_in_input);
	menu_icheck(menu, MI_PICTURES, pictures_on());
	settings_sync();
}

/* the prompt and typed commands: VDI text effects */
static void apply_prompt_style(void)
{
	tw_prompt_style((bold_prompt ? 1 : 0) | (italic_prompt ? 4 : 0));
}

static void apply_text_style(void)
{
	tw_text_style((bold_text ? 1 : 0) | (italic_text ? 4 : 0));
}

/* ---------------------------------------------------------------- */
/* files                                                             */
/* ---------------------------------------------------------------- */

/* the folder the program was started from, with a backslash at the end */
static void app_folder(char *out)
{
	char *p;

	strcpy(out, inf_path);
	p = strrchr(out, '\\');
	if (p)
		p[1] = 0;
}

/* does the folder of a path (folder and mask) exist? */
static int folder_exists(const char *path)
{
	char d[300], *p;
	_DTA dta, *old;
	long r;

	if (!path[0] || strlen(path) >= sizeof d - 4)
		return 0;
	strcpy(d, path);
	p = strrchr(d, '\\');
	if (!p)
		return 0;
	p[1] = 0;
	if (d[0] && d[1] == ':') {
		short drv = (d[0] & ~0x20) - 'A';

		if (drv < 0 || drv > 31 || !(Drvmap() & (1L << drv)))
			return 0;
		if (d[2] == '\\' && d[3] == 0)
			return 1;
	}
	strcat(d, "*.*");
	old = Fgetdta();
	Fsetdta(&dta);
	r = Fsfirst(d, 0x17);
	Fsetdta(old);
	return r == 0;
}

/* a folder for the file selector: its own, or the program's */
static void check_sel(char *sel, const char *mask)
{
	if (sel[0] && folder_exists(sel))
		return;
	app_folder(sel);
	strcat(sel, mask);
}

/* the file selector; sel is the folder with the mask, name the file
   name shown; 1 and the full path in out if a file was chosen */
static int file_select(char *sel, const char *mask, char *name, short title_str, char *out)
{
	short button = 0, ok;
	char *p;

	check_sel(sel, mask);
	wind_update(BEG_UPDATE);
	if (_AESversion >= 0x140)
		ok = fsel_exinput(sel, name, &button, rs_str(title_str));
	else
		ok = fsel_input(sel, name, &button);
	wind_update(END_UPDATE);
	if (!ok || !button || name[0] == 0)
		return 0;
	strcpy(out, sel);
	p = strrchr(out, '\\');
	if (p)
		p[1] = 0;
	else
		out[0] = 0;
	strcat(out, name);
	return 1;
}

/* the name part of a path */
static const char *base_name(const char *path)
{
	const char *p = strrchr(path, '\\');

	if (!p)
		p = strrchr(path, '/');
	return p ? p + 1 : path;
}

int ui_select_save(char *out, int loading)
{
	static char name[16];
	static char for_game[MAX_PATH];

	/* for a new game the name of its file with .SAV is offered, then
	   the name chosen last */
	if (!name[0] || strcmp(for_game, game_path) != 0) {
		char *dot;

		strcpy(for_game, game_path);
		strncpy(name, base_name(game_path), 8);
		name[8] = 0;
		dot = strchr(name, '.');
		if (dot)
			*dot = 0;
		if (!name[0])
			strcpy(name, "ALAN");
		strcat(name, ".SAV");
	}
	return file_select(sel_save, "*.SAV", name, loading ? FS_FSEL_LOAD : FS_FSEL_SAVE, out);
}

const char *ui_engine_folder(void)
{
	static char folder[300];

	app_folder(folder);
	return folder;
}

/* ---------------------------------------------------------------- */
/* ALAN.INF                                                        */
/* ---------------------------------------------------------------- */

static void inf_load(void)
{
	FILE *f = fopen(inf_path, "r");
	char line[320];
	int a, b, c, d;

	if (f) {
		while (fgets(line, sizeof line, f)) {
			char *nl = strpbrk(line, "\r\n");


			if (nl)
				*nl = 0;
			if (strncmp(line, "PATH ", 5) == 0)
				snprintf(sel_game, sizeof sel_game, "%.255s", line + 5);
			else if (strncmp(line, "SAVE ", 5) == 0)
				snprintf(sel_save, sizeof sel_save, "%.255s", line + 5);
			else if (recent_parse(line, "REC"))
				;
			else if (sscanf(line, "WIN %d %d %d %d", &a, &b, &c, &d) == 4) {
				win_place.x = a; win_place.y = b; win_place.w = c; win_place.h = d;
				clamp_to_desk(&win_place);
			} else if (sscanf(line, "GAMECOL %d", &a) == 1) {
				game_colours = a != 0;
			} else if (sscanf(line, "VIEW %d %d %d", &a, &b, &c) >= 2) {
				bold_prompt = a != 0;
				italic_prompt = sscanf(line, "VIEW %d %d %d", &a, &b, &c) == 3 && c != 0;
			} else if (sscanf(line, "TSTYLE %d %d", &a, &b) == 2) {
				bold_text = a != 0;
				italic_text = b != 0;
			} else if (sscanf(line, "PICS %d", &a) == 1) {
				pictures_set(a != 0);
			} else if (sscanf(line, "PFONT %d %d", &a, &b) >= 1) {
				inf_pfont = a;
				inf_psize = sscanf(line, "PFONT %d %d", &a, &b) == 2 ? b : 0;
			} else if (sscanf(line, "FONT %d %d", &a, &b) == 2) {
				inf_font_id = a;
				inf_font_size = b;
			} else if (sscanf(line, "VIE %d %d", &a, &b) == 2) {
				vie_x = a;
				vie_y = b;
			} else if (sscanf(line, "COL %d %d %d", &a, &b, &c) == 3) {
				if (a >= 1 && a <= 32) {
					col_fg[a] = b;
					col_bg[a] = c;
					if (sscanf(line, "COL %d %d %d %d", &a, &b, &c, &d) == 4)
						col_pr[a] = d;
				}
			} else if (sscanf(line, "ABT %d %d", &a, &b) == 2) {
				abt_x = a;
				abt_y = b;
			}
		}
		fclose(f);
	}
	check_sel(sel_game, "*.A*");
	check_sel(sel_save, "*.SAV");
}

static void inf_save(void)
{
	FILE *f = fopen(inf_path, "w");


	if (!f)
		return;
	fprintf(f, "PATH %s\n", sel_game);
	fprintf(f, "SAVE %s\n", sel_save);
	recent_write(f, "REC");
	if (win_place.w > 0)
		fprintf(f, "WIN %d %d %d %d\n", win_place.x, win_place.y, win_place.w, win_place.h);
	fprintf(f, "GAMECOL %d\n", game_colours);
	fprintf(f, "TSTYLE %d %d\n", bold_text, italic_text);
	if (pictures_setting() >= 0)
		fprintf(f, "PICS %d\n", pictures_setting());
	fprintf(f, "VIEW %d %d %d\n", bold_prompt, 0, italic_prompt);
	{
		short id, size;

		tw_get_font(&id, &size);
		fprintf(f, "FONT %d %d\n", id, size);
		if (tw_get_prompt_font() != id || tw_get_prompt_size() != size)
			fprintf(f, "PFONT %d %d\n", tw_get_prompt_font(), tw_get_prompt_size());
	}
	if (wd_view && wd_view->win_handle > 0)
		fprintf(f, "VIE %d %d\n", wd_view->work.g_x, wd_view->work.g_y);
	else if (vie_x >= 0)
		fprintf(f, "VIE %d %d\n", vie_x, vie_y);
	{
		short i;

		for (i = 1; i <= 32; i++)
			if (col_fg[i] >= 0 || col_bg[i] >= 0 || col_pr[i] >= 0)
				fprintf(f, "COL %d %d %d %d\n", i, col_fg[i], col_bg[i],
				        col_pr[i]);
	}
	if (wd_about && wd_about->win_handle > 0)
		fprintf(f, "ABT %d %d\n", wd_about->work.g_x, wd_about->work.g_y);
	else if (abt_x >= 0)
		fprintf(f, "ABT %d %d\n", abt_x, abt_y);
	fclose(f);
}

/* ---------------------------------------------------------------- */
/* About                                                             */
/* ---------------------------------------------------------------- */

/* rows for this resolution: the title one character from the edges,
   the lines below it, the button at least 17 pixels high */
static void layout_about(void)
{
	OBJECT *t = abouttree;
	short bh = gl_hchar + 2 < 17 ? 17 : gl_hchar + 2;
	short y, i;

	t[1].ob_x = gl_wchar;
	t[1].ob_y = gl_hchar;
	t[1].ob_width = t[ROOT].ob_width - 2 * gl_wchar;
	t[1].ob_height = gl_hchar + 2;
	y = t[1].ob_y + t[1].ob_height + gl_hchar;
	for (i = A_LINE1; i <= A_LINE7; i++) {
		t[i].ob_width = (short)strlen(t[i].ob_spec.free_string) * gl_wchar;
		t[i].ob_x = (t[ROOT].ob_width - t[i].ob_width) / 2;
		t[i].ob_y = y;
		t[i].ob_height = gl_hchar;
		y += gl_hchar + (i == A_LINE3 || i == A_LINE4 ? gl_hchar / 2 : 0);
	}
	y += gl_hchar;
	t[A_OK].ob_y = y;
	t[A_OK].ob_height = bh;
	t[ROOT].ob_height = y + bh + gl_hchar;
}

/* the same as clamp_to_desk() for a dialog window, given by the place
   of its work area; the title object is not shown */
static void clamp_dialog(OBJECT *t, short *x, short *y)
{
	const short k = NAME | MOVER | CLOSER;
	RECT w, o;

	if (*x < 0 || *y < 0)
		return;
	w.x = *x;
	w.y = *y;
	w.w = t[ROOT].ob_width;
	w.h = t[ROOT].ob_height - (t[1].ob_y + t[1].ob_height);
	wind_calc(WC_BORDER, k, w.x, w.y, w.w, w.h, &o.x, &o.y, &o.w, &o.h);
	clamp_to_desk(&o);
	wind_calc(WC_WORK, k, o.x, o.y, o.w, o.h, &w.x, &w.y, &w.w, &w.h);
	*x = w.x;
	*y = w.y;
}

static int about_exit(WDIALOG *d, short obj)
{
	(void)d;
	(void)obj;
	return 1;                           /* OK, Undo or the closer */
}

static void about(void)
{
	if (!wd_about) {
		wd_about = create_wdial(abouttree, NULL, 0, WOCB_NULL, about_exit);
		if (!wd_about)
			return;
	}
	if (wd_about->win_handle > 0 || abt_x < 0 || abt_y < 0)
		open_wdial(wd_about, -1, -1);
	else {
		clamp_dialog(abouttree, &abt_x, &abt_y);
		open_wdial(wd_about, abt_x, abt_y);
	}
}

static int about_is_top(void)
{
	short t, d;

	if (!wd_about || wd_about->mode != WD_OPEN)
		return 0;
	wind_get(0, WF_TOP, &t, &d, &d, &d);
	return t == wd_about->win_handle;
}

/* ---------------------------------------------------------------- */
/* View: a non-modal dialog; text colours by the Colour protocol      */
/* ---------------------------------------------------------------- */

static int is_frame(OBJECT *t, short i)
{
	return (t[i].ob_type & 0xFF) == G_BUTTON && (t[i].ob_state & 0xFF00) == 0xFE00;
}

/* the objects of a box in rows for this resolution, from y on (as in
   CHIP-8): group frames with their objects in the rows of the RSC
   (1 = first), other objects one row each; buttons at least 17 pixels
   high.  Returns the y below the last one. */
static short layout_rows(OBJECT *t, short box, short y)
{
	short bh = gl_hchar + 2 < 17 ? 17 : gl_hchar + 2;
	short rh = bh + (gl_hchar >= 16 ? gl_hchar / 4 : 1);
	short ft = gl_hchar + gl_hchar / 4;
	short gap = gl_hchar / 2;
	short i, o, row, last_row = -1, row_y = y;

	for (i = t[box].ob_head; i != box && i >= 0; i = t[i].ob_next) {
		short rows = 0, type = t[i].ob_type & 0xFF;

		if (!is_frame(t, i)) {
			short h = type == G_BUTTON || type == G_BOXTEXT ? bh : gl_hchar;

			/* objects in the same RSC row share it */
			row = t[i].ob_y / gl_hchar;
			if (row != last_row) {
				row_y = y;
				y += rh;
				last_row = row;
			}
			t[i].ob_height = h;
			t[i].ob_y = row_y + (rh - h) / 2;
			continue;
		}
		last_row = -1;
		for (o = t[i].ob_head; o != i && o >= 0; o = t[o].ob_next) {
			row = t[o].ob_y / gl_hchar - 1;
			if (row + 1 > rows)
				rows = row + 1;
			t[o].ob_y = row;
		}
		for (o = t[i].ob_head; o != i && o >= 0; o = t[o].ob_next) {
			short h = (t[o].ob_type & 0xFF) == G_BUTTON ? bh : gl_hchar;

			t[o].ob_height = h;
			t[o].ob_y = ft + t[o].ob_y * rh + (rh - h) / 2;
		}
		t[i].ob_y = y;
		t[i].ob_height = ft + rows * rh + 2;
		y += t[i].ob_height + gap;
	}
	return y;
}

/* The tab pages are trees of their own in ALAN.RSC (PAGE_TREE0, ...,
   NPAGES of them).  One tree is made of Settings and the pages for the
   dialog: the objects of the pages are put behind those of Settings, in
   order (tools/mkrsc.py numbers them that way), and the page roots become
   the children of the frame S_PAGES, page n for tab n.  NULL: no memory,
   or the file is not the one this program was made for. */
static OBJECT *merge_pages(OBJECT *base, short frame, short first, short n)
{
	OBJECT *m, *t;
	short nb = 0, at, k, i, cnt, root[8], prev;

	if (n > 8)
		return NULL;
	while (!(base[nb++].ob_flags & OF_LASTOB))
		;
	at = nb;
	for (k = 0; k < n; k++) {
		if (!rsrc_gaddr(R_TREE, first + k, &t))
			return NULL;
		for (cnt = 0; !(t[cnt++].ob_flags & OF_LASTOB); )
			;
		at += cnt;
	}
	if (at != SETTINGS_OBJS)
		return NULL;
	m = malloc((size_t)at * sizeof *m);
	if (!m)
		return NULL;
	memcpy(m, base, (size_t)nb * sizeof *m);
	m[nb - 1].ob_flags &= ~OF_LASTOB;
	at = nb;
	for (k = 0; k < n; k++) {
		rsrc_gaddr(R_TREE, first + k, &t);
		for (cnt = 0; !(t[cnt++].ob_flags & OF_LASTOB); )
			;
		memcpy(m + at, t, (size_t)cnt * sizeof *m);
		for (i = at; i < at + cnt; i++) {
			if (m[i].ob_next >= 0)
				m[i].ob_next += at;
			if (m[i].ob_head >= 0)
				m[i].ob_head += at;
			if (m[i].ob_tail >= 0)
				m[i].ob_tail += at;
			m[i].ob_flags &= ~OF_LASTOB;
		}
		root[k] = at;
		at += cnt;
	}
	m[at - 1].ob_flags |= OF_LASTOB;
	prev = -1;
	for (k = 0; k < n; k++) {
		if (prev >= 0)
			m[prev].ob_next = root[k];
		prev = root[k];
	}
	m[prev].ob_next = frame;            /* the last child points to its parent */
	m[frame].ob_head = root[0];
	m[frame].ob_tail = root[n - 1];
	return m;
}

/* Settings: the title (object 1), the tab bar, the page frame with the
   pages (all as high as the highest), the Close button below it */
static void layout_settings(OBJECT *t)
{
	short bh = gl_hchar + 2 < 17 ? 17 : gl_hchar + 2;
	short pad = gl_hchar / 2, y, p, h, maxh = 0;

	t[1].ob_x = gl_wchar;
	t[1].ob_y = gl_hchar;
	t[1].ob_width = t[ROOT].ob_width - 2 * gl_wchar;
	t[1].ob_height = gl_hchar + 2;
	y = t[1].ob_y + t[1].ob_height + gl_hchar / 2;

	t[S_BAR].ob_height = gl_hchar + 6;  /* tabs_init() puts it on the frame */
	t[S_PAGES].ob_x = gl_wchar;
	t[S_PAGES].ob_y = y + t[S_BAR].ob_height;
	t[S_PAGES].ob_width = t[ROOT].ob_width - 2 * gl_wchar;
	for (p = t[S_PAGES].ob_head; p != S_PAGES && p >= 0; p = t[p].ob_next) {
		h = layout_rows(t, p, 0);
		if (h > maxh)
			maxh = h;
	}
	for (p = t[S_PAGES].ob_head; p != S_PAGES && p >= 0; p = t[p].ob_next) {
		t[p].ob_x = gl_wchar;
		t[p].ob_y = pad;
		t[p].ob_width = t[S_PAGES].ob_width - 2 * gl_wchar;
		t[p].ob_height = maxh;
	}
	t[S_PAGES].ob_height = maxh + 2 * pad;

	y = t[S_PAGES].ob_y + t[S_PAGES].ob_height + gl_hchar;
	t[S_CLOSE].ob_y = y;
	t[S_CLOSE].ob_height = bh;
	t[S_CLOSE].ob_x = t[ROOT].ob_width - gl_wchar - t[S_CLOSE].ob_width;
	t[ROOT].ob_height = y + bh + gl_hchar;
}

/* how light a colour looks, 0 .. 1000 */
static short lightness(const short *rgb)
{
	return (3L * rgb[0] + 6L * rgb[1] + rgb[2]) / 10;
}

/*
 * The pens of the game's colours.  Games assume the dark ground Alan has,
 * and their yellow or cyan can't be read on a light one; the palettes of
 * TOS, MiNT desktops and graphics cards differ too much to go by pen
 * numbers.  So for each colour the pen is looked for that is nearest to the
 * shade wanted on this ground, among those that stand out from it and are
 * no grey.  None: the text colour.
 */
static void apply_game_colours(void)
{
	/* red, green, blue, yellow, magenta, cyan, highlight */
	static const short on_light[TW_COLOURS - 1][3] = {
		{ 800, 0, 0 }, { 0, 500, 0 }, { 0, 0, 850 }, { 600, 450, 0 },
		{ 650, 0, 650 }, { 0, 450, 550 }, { 0, 0, 600 }
	};
	static const short on_dark[TW_COLOURS - 1][3] = {
		{ 1000, 350, 350 }, { 0, 1000, 0 }, { 450, 550, 1000 },
		{ 1000, 1000, 0 }, { 1000, 400, 1000 }, { 0, 1000, 1000 },
		{ 0, 1000, 0 }
	};
	short pen[TW_COLOURS], f, ground, rgb[3] = { 1000, 1000, 1000 };
	short count = planes >= 8 ? 256 : 1 << planes;
	short i, k, back;
	long best[TW_COLOURS];

	for (k = 0; k < TW_COLOURS; k++) {
		pen[k] = -1;
		best[k] = 0x7FFFFFFFL;
	}
	tw_get_colours(&f, &ground);
	vq_color(vh, ground, 1, rgb);
	back = lightness(rgb);
	if (game_colours && planes >= 2)
		for (i = 0; i < count; i++) {
			short hi, lo, light;

			if (i == ground || i == f || vq_color(vh, i, 1, rgb) < 0)
				continue;
			light = lightness(rgb);
			hi = rgb[0] > rgb[1] ? rgb[0] : rgb[1];
			lo = rgb[0] < rgb[1] ? rgb[0] : rgb[1];
			if (rgb[2] > hi)
				hi = rgb[2];
			if (rgb[2] < lo)
				lo = rgb[2];
			if (hi - lo < 250 ||
			    (back > 500 ? back - light < 400 : light - back < 350))
				continue;
			for (k = 1; k < TW_COLOURS; k++) {
				const short *want = back > 500 ? on_light[k - 1]
				                               : on_dark[k - 1];
				long r = rgb[0] - want[0], g = rgb[1] - want[1];
				long bl = rgb[2] - want[2];
				long far = r * r + g * g + bl * bl;

				if (far < best[k]) {
					best[k] = far;
					pen[k] = i;
				}
			}
		}
	tw_game_pens(pen);
}

/* the text colours of this colour depth (standard: black on white) */
static void apply_colours(void)
{
	short d = planes >= 1 && planes <= 32 ? planes : 1;

	tw_colours(col_fg[d] >= 0 ? col_fg[d] : G_BLACK,
	           col_bg[d] >= 0 ? col_bg[d] : G_WHITE);
	tw_prompt_colour(col_pr[d]);
	apply_game_colours();
}

/* a colour dropped on the text window: on a letter it is the colour of
   the text, elsewhere that of the ground; if it is the colour the other
   one has, the two change places, so the text never vanishes */
static void drop_colour(short mx, short my, short index)
{
	short d = planes >= 1 && planes <= 32 ? planes : 1, f, b;
	int t = tw_drop_target(mx, my);

	if (!t || index < 0 || (planes <= 8 && index >= (1 << planes)))
		return;
	tw_get_colours(&f, &b);
	if (t == 2) {
		if (index == b)
			b = f;
		f = index;
	} else {
		if (index == f)
			f = b;
		b = index;
	}
	col_fg[d] = f;
	col_bg[d] = b;
	apply_colours();
}

/* the style of a font name's last words (1 bold, 2 italic), which are
   cut off: "Lato Bold Italic" is Lato, 3.  Weights other than bold
   (Light, Black, ...) stay families of their own. */
static short font_style(char *name)
{
	static const struct { const char *w; short st; } words[] = {
		{ "regular", 0 }, { "roman", 0 }, { "normal", 0 }, { "plain", 0 },
		{ "bold", 1 }, { "italic", 2 }, { "oblique", 2 }, { "kursiv", 2 },
		{ "bolditalic", 3 }, { "boldoblique", 3 }
	};
	short st = 0, i, found;

	do {
		char *e = name + strlen(name), *w;

		while (e > name && (e[-1] == ' ' || e[-1] == '-'))
			*--e = 0;
		for (w = e; w > name && w[-1] != ' ' && w[-1] != '-'; w--)
			;
		found = 0;
		if (w == name)
			break;                      /* the family's name stays */
		for (i = 0; i < (short)(sizeof words / sizeof words[0]); i++)
			if (strcasecmp(w, words[i].w) == 0) {
				st |= words[i].st;
				*w = 0;
				found = 1;
				break;
			}
	} while (found);
	return st;
}

/* the family of font id (any of its styles): its entry 0 .., -1 none */
static short font_family(short id)
{
	short i, st;

	for (i = 0; i < font_count; i++)
		for (st = 0; st < 4; st++)
			if (font_var[i][st] == id)
				return i;
	return -1;
}

/* for textwin: the font of style st in id's family, 0 none */
static short font_variant(short id, short st)
{
	short f = font_family(id);

	return f >= 0 && font_var[f][st] != id ? font_var[f][st] : 0;
}

/* a font picked in a selector: a Bold, Italic ... font becomes its
   family's and the check boxes *bold, *italic; else id as it is */
static short font_pick(short id, int *bold, int *italic)
{
	short f = font_family(id), st;

	if (f < 0 || font_ids[f] == id || !font_var[f][0])
		return id;
	for (st = 1; st < 4; st++)
		if (font_var[f][st] == id) {
			*bold = (st & 1) != 0;
			*italic = (st & 2) != 0;
			return font_var[f][0];
		}
	return id;
}

/* the fonts into the font popup of Settings: the built-in one first,
   then the system font and the GDOS ones, fixed or proportional, one
   entry per family (its Bold and Italic fonts are what the check boxes
   choose), A to Z; as many as fit on the screen, as CF-Lib's popups do
   not scroll */
static void font_popup_make(void)
{
	char name[40], text[48];
	short i, n, id, w, st, f, max = gl_desk.g_h / gl_hchar - 1;

	n = sys_fonts + (gdos_fonts ? gdos_count : 0);
	strcpy(font_names[0], OWNFONT_NAME);
	font_ids[0] = OWNFONT_ID;
	memset(font_var, 0, sizeof font_var);
	font_var[0][0] = OWNFONT_ID;
	font_count = 1;
	for (i = 1; i <= n; i++) {
		char *e;

		memset(name, 0, sizeof name);
		id = vqt_name(vh, i, name);
		if (id < 1 || font_family(id) >= 0)
			continue;
		name[32] = 0;
		for (e = name + strlen(name); e > name && e[-1] == ' '; )
			*--e = 0;
		st = id == 1 ? 0 : font_style(name);
		for (f = 1; f < font_count; f++)
			if (strcasecmp(font_names[f], name) == 0)
				break;
		if (f == font_count) {
			if (font_count == MAX_FONTS)
				continue;
			strcpy(font_names[f], name);
			font_count++;
		}
		if (!font_var[f][st])
			font_var[f][st] = id;
	}
	/* each family's font in the list: the regular one, else the first */
	for (f = 1; f < font_count; f++)
		for (st = 3; st >= 0; st--)
			if (font_var[f][st])
				font_ids[f] = font_var[f][st];
	/* A to Z, whatever the case; the built-in font stays at the top */
	for (i = 2; i < font_count; i++) {
		short j = i, sid = font_ids[i], sv[4];

		strcpy(name, font_names[i]);
		memcpy(sv, font_var[i], sizeof sv);
		while (j > 1 && strcasecmp(font_names[j - 1], name) > 0) {
			strcpy(font_names[j], font_names[j - 1]);
			font_ids[j] = font_ids[j - 1];
			memcpy(font_var[j], font_var[j - 1], sizeof sv);
			j--;
		}
		strcpy(font_names[j], name);
		font_ids[j] = sid;
		memcpy(font_var[j], sv, sizeof sv);
	}
	/* the entries: "  name ", all as long */
	font_shown = font_count < max ? font_count : max;
	for (w = 0, i = 0; i < font_shown; i++)
		if ((short)strlen(font_names[i]) > w)
			w = strlen(font_names[i]);
	for (i = 0; i < font_shown; i++) {
		sprintf(text, "  %-*s ", w, font_names[i]);
		if (i == 0) {
			if (!create_popup(&font_pop, font_shown, w + 3, text)) {
				font_shown = 0;
				return;
			}
		} else if (!append_popup(&font_pop, text)) {
			font_shown = i;
			break;
		}
	}
}

/* the entry (1 ..) of a font's family, 0 if it is not in the popup */
static short font_entry(short id)
{
	short f = font_family(id);

	return f >= 0 && f < font_shown ? f + 1 : 0;
}

/* the name of entry e into a popup box, cut with "..." if too long */
static void font_box(short box, short e)
{
	char t[FONT_TEXT_LEN + 1], n[FONT_NAME_MAX + 1];
	const char *name = e ? font_names[e - 1] : "";

	if ((short)strlen(name) > FONT_NAME_MAX) {
		memcpy(n, name, FONT_NAME_MAX - 3);
		strcpy(n + FONT_NAME_MAX - 3, "...");
	} else
		strcpy(n, name);
	sprintf(t, "  %s ", n);
	set_string(viewtree, box, t);
}

static void font_show(void)
{
	short id, size;

	tw_get_font(&id, &size);
	font_box(S_FONT, font_entry(id));
	font_box(S_PFONTBOX, font_entry(tw_get_prompt_font()));
	set_state(viewtree, S_FONT, OS_DISABLED, font_shown < 2);
	set_state(viewtree, S_FONTLBL, OS_DISABLED, font_shown < 2);
	set_state(viewtree, S_PFONTBOX, OS_DISABLED, font_shown < 2);
	set_state(viewtree, S_PFONTLBL, OS_DISABLED, font_shown < 2);
}

/* a popup tree at a box of the dialog, entry cur over the box; POP_CYCLE
   takes the next entry.  The new entry (1 ..), 0 if none was chosen. */
static short popup_at(OBJECT *pop, short n, short box, short cur, short mode)
{
	struct _menu m1, m2;            /* MENU is a tree name here */
	GRECT r;
	short x, y;

	if (n < 1)
		return 0;
	if (cur < 1 || cur > n)
		cur = 0;
	if (mode == POP_CYCLE)
		return cur % n + 1;
	if (cur == 0)
		cur = 1;
	/* cf_menu_popup() puts entry cur at x, y itself; the whole list (top
	   at y - the entry's offset) has to stay on the screen */
	objc_offset(viewtree, box, &x, &y);
	get_objframe(pop, ROOT, &r);
	r.g_y = y - pop[cur].ob_y;
	if (r.g_y + r.g_h > gl_desk.g_y + gl_desk.g_h)
		r.g_y = gl_desk.g_y + gl_desk.g_h - r.g_h;
	if (r.g_y < gl_desk.g_y)
		r.g_y = gl_desk.g_y;
	y = r.g_y + pop[cur].ob_y;
	if (x + r.g_w > gl_desk.g_x + gl_desk.g_w)
		x = gl_desk.g_x + gl_desk.g_w - r.g_w;
	if (x < gl_desk.g_x)
		x = gl_desk.g_x;
	memset(&m1, 0, sizeof m1);
	m1.mn_tree = pop;
	m1.mn_menu = ROOT;
	m1.mn_item = cur;
	if (!cf_menu_popup(&m1, x, y, &m2, 1, 0) || m2.mn_item < 1)
		return 0;
	return m2.mn_item;
}

/* ---- the colour buttons: colsel (up to 256 colours) */

static const short colour_obj[3] = { S_COLT, S_COLB, S_COLP };

/* after fix_dial(), before aesfix_userdefs() */
static void colour_boxes_make(void)
{
	short i;

	colsel_use_vdi(vh);                 /* one workstation (fVDI) */
	for (i = 0; i < 3; i++)
		colsel_button(viewtree, colour_obj[i], G_BLACK);
}

static short depth_index(void)
{
	return planes >= 1 && planes <= 32 ? planes : 1;
}

/* the colours shown: text, background, prompt (as the text if it
   follows it) */
static void colours_now(short *c)
{
	short d = depth_index();

	c[0] = col_fg[d] >= 0 ? col_fg[d] : G_BLACK;
	c[1] = col_bg[d] >= 0 ? col_bg[d] : G_WHITE;
	c[2] = col_pr[d] >= 0 ? col_pr[d] : c[0];
}

static void colour_show(void)
{
	short c[3], i;

	colours_now(c);
	for (i = 0; i < 3; i++)
		colsel_set(viewtree, colour_obj[i], c[i]);
}

/* colour k (0 text, 1 background, 2 prompt) set to index; text and
   background change places rather than be one colour */
static void colour_set(short k, short index)
{
	short d = depth_index(), c[3];

	colours_now(c);
	if (k == 0) {
		if (index == c[1])
			c[1] = c[0];
		if (col_pr[d] < 0 || col_pr[d] == index)
			col_pr[d] = -1;         /* the prompt keeps following */
		c[0] = index;
	} else if (k == 1) {
		if (index == c[0])
			c[0] = c[1];
		c[1] = index;
	} else
		col_pr[d] = index == c[0] ? -1 : index;
	col_fg[d] = c[0];
	col_bg[d] = c[1];
	apply_colours();
}

static void view_fill(void)
{
	set_state(viewtree, S_GAMECOL, OS_SELECTED, game_colours);
	set_state(viewtree, S_BOLD, OS_SELECTED, bold_prompt);
	set_state(viewtree, S_ITALIC, OS_SELECTED, italic_prompt);
	set_state(viewtree, S_TBOLD, OS_SELECTED, bold_text);
	set_state(viewtree, S_TITALIC, OS_SELECTED, italic_text);
	font_show();
	colour_show();
}

/* the open dialog after a change elsewhere (Control+P, the picture
   window closed, a new font or colour): the page shown is drawn again
   if anything on it changed */
#define SNAP_OBJS 40
static void settings_sync(void)
{
	short st[SNAP_OBJS], i, n = 0;
	char f1[FONT_TEXT_LEN + 1], f2[FONT_TEXT_LEN + 1];
	char t1[FONT_TEXT_LEN + 1], t2[FONT_TEXT_LEN + 1];
	short cb[3];
	int changed = 0;

	if (!wd_view || wd_view->mode != WD_OPEN)
		return;
	do
		st[n] = viewtree[n].ob_state;
	while (!(viewtree[n++].ob_flags & OF_LASTOB) && n < SNAP_OBJS);
	get_string(viewtree, S_FONT, f1);
	get_string(viewtree, S_PFONTBOX, f2);
	for (i = 0; i < 3; i++)
		cb[i] = colsel_get(viewtree, colour_obj[i]);
	view_fill();
	for (i = 0; i < n; i++)
		if (viewtree[i].ob_state != st[i])
			changed = 1;
	get_string(viewtree, S_FONT, t1);
	get_string(viewtree, S_PFONTBOX, t2);
	if (strcmp(f1, t1) || strcmp(f2, t2))
		changed = 1;
	for (i = 0; i < 3; i++)
		if (colsel_get(viewtree, colour_obj[i]) != cb[i])
			changed = 1;
	if (changed)
		redraw_wdobj(wd_view, S_PAGES);
}

/* a button of a page: up again */
static void button_up(short obj)
{
	set_state(viewtree, obj, OS_SELECTED, 0);
	redraw_wdobj(wd_view, obj);
}

static void font_alert(int r)
{
	if (r == 0)
		alert(AL_NOFONT);
}

static int view_exit(WDIALOG *d, short obj)
{
	short i, id, size, e, mode;

	if (tabs_wdial(&set_tabs, d, obj))
		return 0;                       /* a tab: the page changed */
	obj &= 0x7FFF;
	/* a font label (Alt+its letter) takes the next font */
	mode = obj == S_FONTLBL || obj == S_PFONTLBL ? POP_CYCLE : POP_OPEN;
	switch (obj) {
	case S_RESET:
		/* the standard colours in every depth */
		button_up(S_RESET);
		for (i = 0; i <= 32; i++)
			col_fg[i] = col_bg[i] = col_pr[i] = -1;
		apply_colours();
		settings_sync();
		return 0;
	case S_FONTSEL:
	case S_PFONTSEL:
		button_up(obj);
		font_select(obj == S_PFONTSEL);
		return 0;
	case S_FONT:
	case S_FONTLBL:
	case S_PFONTBOX:
	case S_PFONTLBL:
		if (font_shown < 2)
			return 0;
		tw_get_font(&id, &size);
		if (obj == S_FONT || obj == S_FONTLBL) {
			e = popup_at(font_pop.tree, font_shown, S_FONT,
			             font_entry(id), mode);
			if (e > 0 && font_ids[e - 1] != id)
				font_alert(tw_font(font_ids[e - 1], size));
		} else {
			e = popup_at(font_pop.tree, font_shown, S_PFONTBOX,
			             font_entry(tw_get_prompt_font()), mode);
			if (e > 0 && font_ids[e - 1] != tw_get_prompt_font())
				font_alert(tw_prompt_font(font_ids[e - 1], tw_get_prompt_size()));
		}
		settings_sync();
		return 0;
	case S_COLT:
	case S_COLTLBL:
	case S_COLB:
	case S_COLBLBL:
	case S_COLP:
	case S_COLPLBL:
		i = obj == S_COLT || obj == S_COLTLBL ? 0 :
		    obj == S_COLB || obj == S_COLBLBL ? 1 : 2;
		/* the label (Alt+its letter) opens the popup as well */
		if (colsel_do(viewtree, colour_obj[i])) {
			redraw_wdobj(wd_view, colour_obj[i]);
			colour_set(i, colsel_get(viewtree, colour_obj[i]));
			settings_sync();            /* a swapped colour */
		}
		return 0;
	}
	i = get_state(viewtree, S_GAMECOL, OS_SELECTED) != 0;
	if (i != game_colours) {
		game_colours = i;
		apply_game_colours();
	}
	i = get_state(viewtree, S_BOLD, OS_SELECTED) != 0;
	if (i != bold_prompt) {
		bold_prompt = i;
		apply_prompt_style();
	}
	i = get_state(viewtree, S_ITALIC, OS_SELECTED) != 0;
	if (i != italic_prompt) {
		italic_prompt = i;
		apply_prompt_style();
	}
	i = get_state(viewtree, S_TBOLD, OS_SELECTED) != 0;
	if (i != bold_text) {
		bold_text = i;
		apply_text_style();
	}
	i = get_state(viewtree, S_TITALIC, OS_SELECTED) != 0;
	if (i != italic_text) {
		italic_text = i;
		apply_text_style();
	}
	return obj == S_CLOSE || obj == WD_CLOSER;
}

static void view(void)
{
	view_fill();
	if (!wd_view) {
		wd_view = create_wdial(viewtree, NULL, 0, WOCB_NULL, view_exit);
		if (!wd_view)
			return;
	}
	if (wd_view->win_handle > 0 || vie_x < 0 || vie_y < 0)
		open_wdial(wd_view, -1, -1);
	else {
		clamp_dialog(viewtree, &vie_x, &vie_y);
		open_wdial(wd_view, vie_x, vie_y);
	}
}

static int view_is_top_dialog(void)
{
	short t, d;

	if (!wd_view || wd_view->mode != WD_OPEN)
		return 0;
	wind_get(0, WF_TOP, &t, &d, &d, &d);
	return t == wd_view->win_handle;
}

/* ---------------------------------------------------------------- */
/* games                                                             */
/* ---------------------------------------------------------------- */

static void set_title(const char *name)
{
	strcpy(title, rs_str(FS_TITLEGAME));
	strncat(title, name[0] ? name : base_name(game_path),
	        sizeof title - strlen(title) - 2);
	strcat(title, " ");
	tw_title(title);
}

/* end the game that is on (it leaves at its next input) */
static void stop_game(void)
{
	ui_stop = 1;
}

static void ask_open(void)
{
	static char name[16];
	char path[300];

	if (!file_select(sel_game, "*.A*", name, FS_FSEL_OPEN, path))
		return;
	strncpy(pending, path, sizeof pending - 1);
	pending[sizeof pending - 1] = 0;
	stop_game();
}

static void play_game(const char *path)
{
	char name[64], full[MAX_PATH];

	strncpy(game_path, path, sizeof game_path - 1);
	game_path[sizeof game_path - 1] = 0;
	tw_clear();
	set_title("");
	ui_stop = 0;
	action = 0;
	kq_n = 0;
	playing = 1;
	ui_menu_state();
	if (game_load(game_path, name, sizeof name)) {
		set_title(name);
		absolute_path(game_path, full, sizeof full);
		recent_add_named(full, name[0] ? name : NULL);
		dhst_add(game_path);            /* Document History */
		game_run();
	}
	game_unload();
	playing = 0;
	ui_in_input = 0;
	ui_menu_state();
	tw_flush();
}

/* the text for an empty window */
static void welcome(void)
{
	tw_puts(rs_str(FS_WELCOME1));
	tw_puts("\n\n");
	tw_puts(rs_str(FS_WELCOME2));
	tw_puts("\n");
	tw_flush();
}

/* ---------------------------------------------------------------- */
/* events                                                            */
/* ---------------------------------------------------------------- */

static void quit_program(void)
{
	quit = 1;
	stop_game();
}

/* Restart: by the engine while it plays, else the game is loaded again */
static void restart_game(void)
{
	if (ui_in_input) {
		if (ask(AL_ASK_RESTART, 1) == 1)
			action = IFE_IN_RESTART;
	} else if (game_path[0] && !playing)
		pending_restart = 1;
}

/* Edit > Copy: the selected text to the clipboard */
static void copy_selection(void)
{
	long n;
	const char *s = tw_selection(&n);

	if (!s)
		return;
	graf_mouse(BUSYBEE, NULL);
	if (!clip_put(s, n)) {
		graf_mouse(ARROW, NULL);
		alert(AL_NOCLIP);
		return;
	}
	graf_mouse(ARROW, NULL);
}

/* Edit > Paste: the text of the clipboard at the prompt */
static void paste_clipboard(void)
{
	long n;
	char *s;

	if (!ui_in_input)
		return;
	s = clip_get(&n);
	if (!s) {
		alert(AL_NOCLIP);
		return;
	}
	tw_paste(s, n);
	free(s);
}

static void do_menu(short title_obj, short item)
{
	switch (item) {
	case MI_ABOUT:
		about();
		break;
	case MI_OPEN:
		ask_open();
		break;
	case MI_RESTART:
		restart_game();
		break;
	case MI_SAVE:
		if (ui_in_input)
			action = IFE_IN_SAVE;
		break;
	case MI_RESTORE:
		if (ui_in_input)
			action = IFE_IN_RESTORE;
		break;
	case MI_UNDO:
		if (ui_in_input)
			action = IFE_IN_UNDO;
		break;
	case MI_QUIT:
		quit_program();
		break;
	case MI_COPY:
		copy_selection();
		break;
	case MI_PASTE:
		paste_clipboard();
		break;
	case MI_ALL:
		tw_select_all();
		break;
	case MI_PICTURES:
		pictures_set(!pictures_on());
		ui_menu_state();
		break;
	case MI_SETTINGS:
		view();
		break;
	case MI_FONT:
		font_select(0);
		break;
	}
	menu_tnormal(menu, title_obj, 1);
}

/* a pointer in two words of a message */
static char *msg_ptr(const short *w)
{
	return (char *)(((unsigned long)(unsigned short)w[0] << 16) | (unsigned short)w[1]);
}

/* the first file name of a command line: in quotes ('...', '' is a
   quote) if it has blanks */
static void first_name(const char *cmd, char *out, short max)
{
	short n = 0;

	while (*cmd == ' ')
		cmd++;
	if (*cmd == '\'') {
		cmd++;
		while (*cmd && n < max - 1) {
			if (*cmd == '\'') {
				if (cmd[1] != '\'')
					break;
				cmd++;
			}
			out[n++] = *cmd++;
		}
	} else
		while (*cmd && *cmd != ' ' && n < max - 1)
			out[n++] = *cmd++;
	out[n] = 0;
}

/* a game sent by the desktop, a shell or a drop: the text window comes
   to the top, the game that runs ends, and the new one starts */
static void open_sent(const char *name)
{
	if (tw_handle() >= 0)
		wind_set(tw_handle(), WF_TOP, tw_handle(), 0, 0, 0);
	if (name[0]) {
		strncpy(pending, name, sizeof pending - 1);
		pending[sizeof pending - 1] = 0;
		stop_game();
	}
}

/* File > Open Recent: a game of the list (one that is gone leaves it) */
static void open_recent(const short *msg)
{
	char path[MAX_PATH];
	const char *p = recent_pick(msg);

	menu_tnormal(menu, msg[3], 1);
	if (!p)
		return;
	strncpy(path, p, sizeof path - 1);
	path[sizeof path - 1] = 0;
	if (access(path, 0) != 0) {
		recent_remove(path);
		alert(AL_RECENT);
		return;
	}
	open_sent(path);
}

/* a game sent by the desktop or a shell (VA_START) */
static void va_start(short *msg)
{
	char *cmd = msg_ptr(&msg[3]);
	char name[MAX_PATH];
	short reply[8];

	name[0] = 0;
	if (cmd)
		first_name(cmd, name, sizeof name);
	reply[0] = AV_STARTED;
	reply[1] = gl_apid;
	reply[2] = 0;
	reply[3] = msg[3];
	reply[4] = msg[4];
	reply[5] = reply[6] = reply[7] = 0;
	appl_write(msg[1], 16, reply);

	open_sent(name);
}

/* ---------------------------------------------------------------- */
/* AV protocol and drag & drop                                       */
/* ---------------------------------------------------------------- */

/* Our part of the AV protocol: at the start we tell the AV server (the
   desktop: Thing, Jinnee, the MagiC desktop, ...) that we understand
   VA_START, AV_STARTED and quoted file names, and announce the text
   window (AV_ACCWINDOPEN), so files dropped on it come as
   VA_DRAGACCWIND.  At the end AV_ACCWINDCLOSED and AV_EXIT. */

static short av_server = -1;
static char *av_name;                   /* "ALAN    ", in global memory */

/* memory other programs may read (global under MiNT and MagiC) */
static void *global_alloc(long size)
{
	long v;
	void *p;

	if (Getcookie(0x4D616758L, &v) == C_FOUND ||    /* MagX */
	    Getcookie(0x4D694E54L, &v) == C_FOUND)      /* MiNT */
		p = (void *)Mxalloc(size, 0 | MX_GLOBAL_AV);
	else
		p = (void *)Malloc(size);
	return (long)p > 0 ? p : NULL;
}

static void av_send(short type, short w3, const void *ptr)
{
	short msg[8];
	unsigned long a = (unsigned long)ptr;

	if (av_server < 0)
		return;
	msg[0] = type;
	msg[1] = gl_apid;
	msg[2] = 0;
	msg[3] = w3;
	msg[4] = msg[5] = 0;
	msg[6] = (short)(a >> 16);
	msg[7] = (short)a;
	appl_write(av_server, 16, msg);
}

/* the AV server: AVSERVER in the environment, then the known names */
static void av_init(void)
{
	static const char *const names[] = {
		"AVSERVER", "GEMINI  ", "THING   ", "JINNEE  ", "MAGXDESK"
	};
	char *env = NULL, name[9];
	short i;

	if (shel_envrn(&env, "AVSERVER=") && env && *env) {
		for (i = 0; i < 8 && env[i] && env[i] != '.'; i++)
			name[i] = env[i] >= 'a' && env[i] <= 'z' ? env[i] - 32 : env[i];
		while (i < 8)
			name[i++] = ' ';
		name[8] = 0;
		av_server = appl_find(name);
	}
	for (i = 0; av_server < 0 && i < (short)(sizeof names / sizeof names[0]); i++)
		av_server = appl_find(names[i]);
	if (av_server < 0 || av_server == gl_apid) {
		av_server = -1;
		return;
	}
	av_name = global_alloc(10);
	if (!av_name) {
		av_server = -1;
		return;
	}
	strcpy(av_name, "ALAN    ");
	/* bits: VA_START, AV_STARTED, quoting */
	av_send(AV_PROTOKOLL, 0x0002 | 0x0004 | 0x0010, av_name);
}

/* ---- Document History protocol: each game opened goes to the DHST
   server (Start Me Up and others), whose AES id is in the cookie DHST.
   The strings are in global memory, allocated once; the server answers
   with DHST_ACK. */

#define DHST_ADD 0xDADD

typedef struct {
	char *appname, *apppath, *docname, *docpath;
} DHSTINFO;

static DHSTINFO *dhst;
static char dhst_last[MAX_PATH];        /* the game sent last */

/* p with the current folder in front if it has no drive */
static void absolute_path(const char *p, char *out, size_t size)
{
	short drv;

	if (p[0] && p[1] == ':') {
		strncpy(out, p, size - 1);
		out[size - 1] = 0;
		return;
	}
	drv = Dgetdrv();
	out[0] = 'A' + drv;
	out[1] = ':';
	if (p[0] == '\\')
		out[2] = 0;
	else {
		Dgetpath(out + 2, drv + 1);
		if (out[strlen(out) - 1] != '\\')
			strcat(out, "\\");
	}
	strncat(out, p, size - strlen(out) - 1);
}

static void dhst_add(const char *game)
{
	long server;
	short msg[8];
	char path[MAX_PATH];
	const char *name;

	if (Getcookie(0x44485354L, &server) != C_FOUND || server <= 0 ||
	    server == gl_apid)                  /* 'DHST' */
		return;
	absolute_path(game, path, sizeof path);
	if (strcmp(path, dhst_last) == 0)
		return;                         /* a restart */
	if (!dhst) {
		char cmd[MAX_PATH], tail[128];

		dhst = global_alloc(sizeof *dhst + 16 + 3 * MAX_PATH);
		if (!dhst)
			return;
		dhst->appname = (char *)(dhst + 1);
		dhst->apppath = dhst->appname + 16;
		dhst->docpath = dhst->apppath + MAX_PATH;
		dhst->docname = dhst->docpath + MAX_PATH;
		strcpy(dhst->appname, "ALAN");
		/* the program: from shel_read, else the folder it started in */
		cmd[0] = 0;
		if (!shel_read(cmd, tail) || !strchr(cmd, '\\') ||
		    strlen(cmd) < 4)
			strcpy(cmd, "ALAN.APP");
		absolute_path(cmd, dhst->apppath, MAX_PATH);
	}
	strcpy(dhst->docpath, path);
	name = strrchr(path, '\\');
	name = name ? name + 1 : path;
	strcpy(dhst->docname, name);
	strcpy(dhst_last, path);
	memset(msg, 0, sizeof msg);
	msg[0] = (short)DHST_ADD;
	msg[1] = gl_apid;
	*(DHSTINFO **)(msg + 3) = dhst;
	appl_write((short)server, 16, msg);
}

static void av_window(int open)
{
	if (tw_handle() >= 0)
		av_send(open ? AV_ACCWINDOPEN : AV_ACCWINDCLOSED, tw_handle(), NULL);
}

static void av_exit(void)
{
	av_send(AV_EXIT, gl_apid, NULL);
	av_server = -1;
}

/* the desktop dropped files on the text window: the first one is
   opened */
static void va_dragaccwind(short *msg)
{
	char *names = msg_ptr(&msg[6]);
	char name[MAX_PATH];

	if (!names)
		return;
	first_name(names, name, sizeof name);
	open_sent(name);
}

/* Drag & drop protocol (MiNT, MagiC): AP_DRAGDROP, msg[7] names the pipe.
   We want ARGS (a command line: the file names, quoted where they
   have blanks); anything else is answered with DD_EXT, so the sender
   can offer another type. */
static void drag_drop(short *msg)
{
	static char exts[DD_EXTSIZE] = "ARGS";
	char name[DD_NAMEMAX], ext[5], file[MAX_PATH], *args;
	long size;
	int fd;

	fd = dd_open(msg[7], exts);
	if (fd < 0)
		return;
	for (;;) {
		if (!dd_rtry(fd, name, ext, &size))
			break;
		if (strncmp(ext, "ARGS", 4) == 0 && size > 0 && size < 4096) {
			if (!dd_reply(fd, DD_OK))
				return;                 /* dd_reply() closed the pipe */
			args = malloc(size + 1);
			if (!args)
				break;
			if (Fread(fd, size, args) != size) {
				free(args);
				break;
			}
			args[size] = 0;
			dd_close(fd);
			first_name(args, file, sizeof file);
			free(args);
			open_sent(file);
			return;
		}
		if (!dd_reply(fd, DD_EXT))
			return;
	}
	dd_close(fd);
}

/* ---------------------------------------------------------------- */
/* Font protocol                                                     */
/* ---------------------------------------------------------------- */

/* a font from a selector or the Font protocol for the text or (prompt)
   the prompt: a Bold or Italic font of a family is the family's font
   with the check boxes set; 1 done, 0 no such font */
static int picked_font(int prompt, short id, short size)
{
	int b = prompt ? bold_prompt : bold_text;
	int i = prompt ? italic_prompt : italic_text, r;

	id = font_pick(id, &b, &i);
	r = prompt ? tw_prompt_font(id, size) : tw_font(id, size);
	if (r && prompt && (b != bold_prompt || i != italic_prompt)) {
		bold_prompt = b;
		italic_prompt = i;
		apply_prompt_style();
	} else if (r && !prompt && (b != bold_text || i != italic_text)) {
		bold_text = b;
		italic_text = i;
		apply_text_style();
	}
	return r;
}

/* FONT_CHANGED from a font selector: msg[3] the window (negative: all),
   msg[4] the font ID (0: as it is), msg[5] the size in points (> 0) or
   pixels (< 0; 0: as it is).  Colour and effects are not used; the
   colours come from the View dialog and colour drops.  Answered with
   FONT_ACK.  Not taken in full screen. */
static void font_changed(const short *msg)
{
	short reply[8], id, size;
	int r = 0;

	tw_get_font(&id, &size);
	if (msg[3] < 0 || msg[3] == tw_handle()) {
		if (font_target)                /* our FONT_SELECT for the prompt */
			r = picked_font(1, msg[4] > 0 ? msg[4] : tw_get_prompt_font(),
			                msg[5] != 0 ? msg[5] : tw_get_prompt_size());
		else
			r = picked_font(0, msg[4] > 0 ? msg[4] : id,
			                msg[5] != 0 ? msg[5] : size);
		font_target = 0;
		font_alert(r);
		settings_sync();
	}
	memset(reply, 0, sizeof reply);
	reply[0] = FONT_ACK;
	reply[1] = gl_apid;
	reply[3] = r > 0;
	appl_write(msg[1], 16, reply);
}

/* the AES name of a program: the file name without folder and
   extension, upper case, filled with blanks to 8 characters */
static void aes_name(const char *file, char *out)
{
	const char *p = file, *q;
	int i;

	for (q = file; *q; q++)
		if (*q == '\\' || *q == '/' || *q == ':')
			p = q + 1;
	for (i = 0; i < 8 && p[i] && p[i] != '.'; i++)
		out[i] = (p[i] >= 'a' && p[i] <= 'z') ? p[i] - 32 : p[i];
	for (; i < 8; i++)
		out[i] = ' ';
	out[8] = 0;
}

/* the font selectors named in FONTSELECT (separated by ';', with or
   without folder and extension), else the usual ones: the AES ID of the
   first that runs.  Under a multitasking AES one named with its folder
   is started if none runs. */
static short find_font_selector(void)
{
	char list[256], name[9], *env = NULL, *p, *next;
	short id, i;

	if (shel_envrn(&env, "FONTSELECT=") && env && *env)
		snprintf(list, sizeof list, "%s", env);
	else
		strcpy(list, "FONT_PAL;FONT_SEL;XFONTSEL");
	for (p = list; p && *p; p = next) {
		next = strchr(p, ';');
		if (next)
			*next++ = 0;
		aes_name(p, name);
		if ((id = appl_find(name)) >= 0)
			return id;
	}
	if (_AESnumapps == 1 || _AESversion < 0x400)
		return -1;
	/* none runs: start the first one with a folder, and wait a few
	   seconds for it */
	snprintf(list, sizeof list, "%s", env ? env : "");
	for (p = list; p && *p; p = next) {
		next = strchr(p, ';');
		if (next)
			*next++ = 0;
		if (!strchr(p, '\\'))
			continue;
		if (!shel_write(SWM_LAUNCH, 1, 0, p, "\0"))
			continue;
		aes_name(p, name);
		graf_mouse(BUSYBEE, NULL);
		for (i = 0; i < 40; i++) {
			evnt_timer(250);
			if ((id = appl_find(name)) >= 0)
				break;
		}
		graf_mouse(ARROW, NULL);
		return id;
	}
	return -1;
}

/* Options > Font...: an xFSL or MagiC font selector gives the font at
   once (CF-Lib's do_fontsel(), all fonts; its own Font
   protocol call only knows FONTSELECT without folder, so ours is used);
   else FONT_SELECT to a Font protocol
   selector, with the window and its font, which answers with
   FONT_CHANGED */
/* a font selector for the text window's font, or (prompt) for that of
   the prompt (its size 0 follows the main font) */
static void font_select(int prompt)
{
	short msg[8], id, size, sel, r;

	if (tw_handle() < 0)
		return;
	tw_get_font(&id, &size);
	if (prompt) {
		id = tw_get_prompt_font();
		size = tw_get_prompt_size();
	}
	if (do_fontsel(FS_M_XFSL | FS_M_MAGX,
	               (char *)rs_str(prompt ? FS_PFONTSEL : FS_FONTSEL), &id, &size)) {
		r = picked_font(prompt, id, size);
		font_alert(r);
		settings_sync();
		return;
	}
	if (id != -1)
		return;                         /* a selector was there: cancelled */
	sel = find_font_selector();
	if (sel < 0) {
		alert(AL_NOFONTSEL);
		return;
	}
	tw_get_font(&id, &size);
	if (prompt) {
		id = tw_get_prompt_font();
		size = tw_get_prompt_size();
	}
	font_target = prompt;
	msg[0] = FONT_SELECT;
	msg[1] = gl_apid;
	msg[2] = 0;
	msg[3] = tw_handle();
	msg[4] = id;
	msg[5] = size;                      /* 0: the standard size */
	msg[6] = -1;                        /* colour and effects: not used */
	msg[7] = -1;
	appl_write(sel, 16, msg);
}

static void do_message(short *msg)
{
	switch ((unsigned short)msg[0]) {
	case VA_START:
		va_start(msg);
		return;
	case DHST_ACK:                      /* the history has the game */
		return;
	case VA_DRAGACCWIND:
		va_dragaccwind(msg);
		return;
	case VA_PROTOSTATUS:
		return;                         /* the server is there */
	case AP_DRAGDROP:
		drag_drop(msg);
		return;
	case COLOR_ID:
		drop_colour(msg[3], msg[4], msg[5]);
		return;
	case FONT_CHANGED:
		font_changed(msg);
		return;
	case XFONT_CHANGED:                 /* only the size in points is used,
	                                       which FONT_CHANGED has too */
		return;
	case MN_SELECTED:                   /* msg[3] is a menu title, not a
	                                       window: before the windows */
		if (recent_mine(msg)) {
			open_recent(msg);
			return;
		}
		do_menu(msg[3], msg[4]);
		return;
	}
	if (message_wdial(msg))
		return;
	switch (tw_message(msg)) {
	case 1:
		return;
	case 2:                             /* the closer */
		quit_program();
		return;
	}
	switch (msg[0]) {
	case AP_TERM:
		quit_program();
		break;
	}
}

/* the program's own keys; 1 if the key is for the game */
static int do_key(short kstate, short key)
{
	short ascii = key & 0xFF;
	short scan = (key >> 8) & 0xFF;
	/* Control+letter gives the letter - 0x40; the ASCII code is tested,
	   so it also works on other keyboard layouts */
	int ctrl_code = ascii >= 0x01 && ascii <= 0x1A && scan != 0x1C &&
	                scan != 0x72 && scan != 0x0E && scan != 0x0F;

	if ((kstate & K_CTRL) || ctrl_code) {
		switch (ascii | 0x40) {
		case 'Q':
			quit_program();
			break;
		case 'O':
			ask_open();
			break;
		case 'N':
			do_menu(T_FILE, MI_RESTART);
			break;
		case 'S':
			do_menu(T_FILE, MI_SAVE);
			break;
		case 'R':
			do_menu(T_FILE, MI_RESTORE);
			break;
		case 'Z':
			do_menu(T_FILE, MI_UNDO);
			break;
		case 'C':
			do_menu(T_EDIT, MI_COPY);
			break;
		case 'V':
			do_menu(T_EDIT, MI_PASTE);
			break;
		case 'A':
			do_menu(T_EDIT, MI_ALL);
			break;
		case 'P':
			do_menu(T_OPT, MI_PICTURES);
			break;
		case 'E':
			do_menu(T_OPT, MI_SETTINGS);
			break;
		case 'F':
			do_menu(T_OPT, MI_FONT);
			break;
		case 'W':
			if (about_is_top())
				close_wdial(wd_about);
			else if (view_is_top_dialog())
				close_wdial(wd_view);
			break;
		}
		return 0;
	}
	if (key_wdial(key, kstate))
		return 0;
	if (scan == 0x61) {                 /* Undo */
		do_menu(T_FILE, MI_UNDO);
		return 0;
	}
	if (tw_scroll_key(kstate, key))
		return 0;
	return tw_handle() >= 0;
}

/* one round of events; keep: game keys go into the queue */
static int events(long ms, short *kstate, short *key, int keep)
{
	short msg[8];
	short ev, mx, my, mb, ks, k, clicks;

	ev = evnt_multi(MU_MESAG | MU_KEYBD | MU_BUTTON | (ms >= 0 ? MU_TIMER : 0),
	                0x102, 3, 0,
	                0, 0, 0, 0, 0,
	                0, 0, 0, 0, 0,
	                msg, ms >= 0 ? ms : 0,
	                &mx, &my, &mb, &ks, &k, &clicks);
	if (ev & MU_MESAG) {
		do_message(msg);
		pictures_check();
	}
	if ((ev & MU_BUTTON) && (mb & 1)) {
		click_wdial(clicks, mx, my, ks, 1);
		if (tw_click(mx, my, ks))
			ui_menu_state();
	}
	if ((ev & MU_KEYBD) && do_key(ks, k)) {
		if (keep) {
			if (kq_n < KEYQ) {
				kq_key[kq_n] = k;
				kq_state[kq_n] = ks;
				kq_n++;
			}
		} else {
			*kstate = ks;
			*key = k;
			return UI_KEY;
		}
	}
	return (ev & MU_TIMER) ? UI_TIME : -1;
}

int ui_wait(long ms, short *kstate, short *key)
{
	int r;

	for (;;) {
		if (ui_stop)
			return UI_STOP;
		if (kq_n > 0) {
			*key = kq_key[0];
			*kstate = kq_state[0];
			kq_n--;
			memmove(kq_key, kq_key + 1, kq_n * sizeof *kq_key);
			memmove(kq_state, kq_state + 1, kq_n * sizeof *kq_state);
			return UI_KEY;
		}
		r = events(ms, kstate, key, 0);
		if (ui_stop)
			return UI_STOP;
		if (r == UI_KEY || r == UI_TIME || ms == 0)
			return r == UI_KEY ? UI_KEY : UI_TIME;
		if (action)
			return UI_TIME;             /* the input picks it up */
	}
}

/* while the game runs: messages, and keys for later */
void ui_poll(void)
{
	static clock_t last;
	clock_t now = clock();
	short ks, k;

	events(0, &ks, &k, 1);
	/* new text is shown a few times a second */
	if (now - last >= CLOCKS_PER_SEC / 5) {
		last = now;
		tw_flush();
	}
}

/* Control+Q: wait until Control is let go and throw away the keys, so
   no Control+Q reaches the desktop (it opens drive Q there) */
static void quit_flush(void)
{
	short ev, d, k;
	short msg[8];
	int n;

	for (n = 0; n < 150 && (Kbshift(-1) & 0x04); n++)
		evnt_timer(20);
	do {
		ev = evnt_multi(MU_KEYBD | MU_TIMER, 0, 0, 0, 0, 0, 0, 0, 0,
		                0, 0, 0, 0, 0, msg, 50, &d, &d, &d, &d, &k, &d);
	} while (ev & MU_KEYBD);
}

/* ---------------------------------------------------------------- */
/* start and end                                                     */
/* ---------------------------------------------------------------- */

static int open_vdi(void)
{
	short work_in[11], work_out[57];
	short i, dummy;

	vh = graf_handle(&dummy, &dummy, &dummy, &dummy);
	for (i = 0; i < 10; i++)
		work_in[i] = 1;
	work_in[10] = 2;                    /* raster coordinates */
	v_opnvwk(work_in, &vh, work_out);
	if (vh <= 0)
		return 0;
	scr_w = work_out[0] + 1;
	scr_h = work_out[1] + 1;
	sys_fonts = work_out[10] > 0 ? work_out[10] : 1;
	um_w = work_out[3];
	um_h = work_out[4];
	vq_extnd(vh, 1, work_out);
	planes = work_out[4];
	ownfont_init(planes);
	pictures_init(planes, um_w, um_h);
	return 1;
}

/* while a CF-Lib alert is open, it passes on the messages for our
   windows */
static void mdial_messages(short *msg)
{
	switch (msg[0]) {
	case WM_REDRAW:
	case WM_MOVED:
	case WM_SIZED:
		do_message(msg);
		break;
	}
}

/* ALAN.INF lives in the folder the program was started from */
static void find_inf(void)
{
	short drv = Dgetdrv();

	inf_path[0] = 'A' + drv;
	inf_path[1] = ':';
	Dgetpath(inf_path + 2, drv + 1);
	if (inf_path[strlen(inf_path) - 1] != '\\')
		strcat(inf_path, "\\");
	strcat(inf_path, INF_FILE);
}

static void shut_down(void)
{
	tw_get_place(&win_place);
	av_window(0);
	av_exit();
	sound_exit();
	tw_close();
	inf_save();
	if (wd_about)
		delete_wdial(wd_about);
	if (wd_view)
		delete_wdial(wd_view);
	tabs_exit();
	if (font_pop.tree)
		free_popup(&font_pop);
	delete_menu();
	if (gdos_fonts)
		vst_unload_fonts(vh, 0);
	colsel_exit();
	v_clsvwk(vh);
	exit_gem();
}

int main(int argc, char **argv)
{
	find_inf();
	init_app(RSC_FILE);                 /* stops with an alert without it */
	if (gl_apid < 0)
		return 1;
	rsrc_gaddr(R_TREE, MENU, &menu);
	rsrc_gaddr(R_TREE, ABOUT, &abouttree);
	rsrc_gaddr(R_TREE, SETTINGS, &viewtree);

	/* under MultiTOS/MagiC: our name in the application list, and AP_TERM */
	if (_AESnumapps != 1)
		menu_register(gl_apid, rs_str(FS_APPNAME));
	if (_AESversion >= 0x400)
		shel_write(SWM_NEWMSG, NM_APTERM, 0, NULL, NULL);

	if (!open_vdi()) {
		alert(AL_NOVDI);
		exit_gem();
		return 1;
	}
	if (scr_w < 320 || scr_h < 200) {
		alert(AL_SMALL);
		v_clsvwk(vh);
		exit_gem();
		return 1;
	}
	wind_get(0, WF_WORKXYWH, &desk.x, &desk.y, &desk.w, &desk.h);

	viewtree = merge_pages(viewtree, S_PAGES, PAGE_TREE0, NPAGES);
	if (!viewtree) {
		alert(AL_NOMEM);
		v_clsvwk(vh);
		exit_gem();
		return 1;
	}
	layout_about();
	layout_settings(viewtree);
	fix_dial(abouttree);
	fix_dial(viewtree);
	/* the tab cards: after fix_dial, before the USERDEF stack fix */
	if (!tabs_init(&set_tabs, viewtree, S_BAR, S_PAGES, 0)) {
		alert(AL_NOMEM);
		v_clsvwk(vh);
		exit_gem();
		return 1;
	}
	colour_boxes_make();
	aesfix_userdefs(abouttree);
	aesfix_userdefs(viewtree);
	aesfix_userdefs(cf_alert_box);
	set_mdial_wincb(mdial_messages);

	{
		short i;

		for (i = 0; i <= 32; i++)
			col_fg[i] = col_bg[i] = col_pr[i] = -1;
	}
	recent_init(8);
	inf_load();
	create_menu(menu);
	recent_attach(menu, MI_RECENT);
	aesfix_userdefs(menu);
	graf_mouse(ARROW, NULL);

	/* the GDOS fonts, for the Font protocol */
	if (vq_gdos()) {
		gdos_count = vst_load_fonts(vh, 0);
		gdos_fonts = 1;
	}
	tw_font_count(sys_fonts + (gdos_fonts ? gdos_count : 0));
	if (!tw_init(TEXT_SIZE)) {
		alert(AL_NOMEM);
		shut_down();
		return 1;
	}
	font_popup_make();                  /* the families, for the variants */
	tw_font_variants(font_variant);
	if (inf_font_id != 1 || inf_font_size != 0)
		tw_font(inf_font_id, inf_font_size);    /* if it is still there */
	if (inf_pfont > 0)
		tw_prompt_font(inf_pfont, inf_psize);
	if (!tw_open(win_place.w > 0 ? &win_place : NULL)) {
		alert(AL_NOWINDOW);
		shut_down();
		return 1;
	}
	av_init();
	av_window(1);
	tw_more_hook(game_more);
	apply_colours();
	apply_prompt_style();
	apply_text_style();
	tw_title(rs_str(FS_WINTITLE));
	ui_menu_state();

	if (!game_test_start(pending, sizeof pending)) {
		if (argc > 1)
			strncpy(pending, argv[1], sizeof pending - 1);
		else
			welcome();
	}

	while (!quit) {
		if (pending[0] || pending_restart) {
			char path[MAX_PATH];

			strcpy(path, pending[0] ? pending : game_path);
			pending[0] = 0;
			pending_restart = 0;
			play_game(path);
		} else {
			short ks, k;

			ui_stop = 0;
			ui_wait(-1, &ks, &k);
		}
	}

	quit_flush();
	shut_down();
	return 0;
}
