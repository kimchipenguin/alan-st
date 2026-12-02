/*
 * game.c - the app's side of ifengine.h: loads the engine, gives it memory,
 * the text window, the input line and files.  Nothing here knows Alan.
 *
 * The engine blocks in read_line(); GEM events are handled there (ui_wait).
 * While it computes it only calls alloc(), resize() and text(): those keep
 * the program answering (heartbeat()).  Callbacks always return; Open and
 * Quit end a game by returning IFE_IN_QUIT from the next input.
 */

#include <gem.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "app.h"
#include "charset.h"
#include "ifload.h"
#include "sound.h"
#include "textwin.h"
#include "pictures.h"

#define LINE_MAX    250

static IFE_PLUGIN plugin;
static const IFE_ENGINE *engine;
static IFE_GAME *game;

static int loading;                     /* open() runs: show dots */
static int no_memory;                   /* an allocation failed */
static int failed;                      /* fatal() was called */
static char game_file[300];             /* the game that is loaded */

/* ---- the test build ---------------------------------------------------- */

#ifdef ALANTEST
static FILE *test_script;

int game_test_start(char *path, int size)
{
	test_script = fopen("ALAN.TST", "r");
	if (!test_script || !fgets(path, size, test_script))
		return 0;
	path[strcspn(path, "\r\n")] = 0;
	return path[0] != 0;
}

/* the next command of the script, if there is one */
static int test_line(char *out, int size)
{
	if (!test_script || !fgets(out, size, test_script))
		return 0;
	out[strcspn(out, "\r\n")] = 0;
	return 1;
}
#else
int game_test_start(char *path, int size)
{
	(void)path;
	(void)size;
	return 0;
}
#endif

/* ---- keeping the program alive ----------------------------------------- */

static void heartbeat(void)
{
	static clock_t last, dot;
	clock_t now = clock();

	if (now - last < CLOCKS_PER_SEC / 4)
		return;
	last = now;
	ui_poll();
	if (loading && now - dot >= CLOCKS_PER_SEC) {
		dot = now;
		tw_putc('.');
		tw_flush();
	}
}

/* ---- memory: tracked, so that what the engine leaves can be freed ------ */

typedef struct block {
	struct block *prev, *next;
} BLOCK;

static BLOCK blocks = { &blocks, &blocks };

static void link_in(BLOCK *b)
{
	b->next = blocks.next;
	b->prev = &blocks;
	blocks.next->prev = b;
	blocks.next = b;
}

static void link_out(BLOCK *b)
{
	b->prev->next = b->next;
	b->next->prev = b->prev;
}

static void *host_resize(void *ctx, void *p, int32_t size)
{
	BLOCK *b = p ? (BLOCK *)p - 1 : NULL, *n;

	(void)ctx;
	heartbeat();
	if (b)
		link_out(b);
	n = realloc(b, sizeof(BLOCK) + size);
	if (!n) {
		no_memory = 1;
		if (b)
			link_in(b);
		return NULL;
	}
	link_in(n);
	return n + 1;
}

static void *host_alloc(void *ctx, int32_t size)
{
	return host_resize(ctx, NULL, size);
}

static void host_release(void *ctx, void *p)
{
	BLOCK *b = (BLOCK *)p - 1;

	(void)ctx;
	link_out(b);
	free(b);
}

static void free_leftovers(void)
{
	while (blocks.next != &blocks)
		host_release(NULL, blocks.next + 1);
}

/* ---- text -------------------------------------------------------------- */

/* UTF-8 into the text window, in the Atari character set */
static void put_utf8(const char *s, long n)
{
	const unsigned char *p = (const unsigned char *)s;
	int lossy = 0;

	while (n > 0) {
		unsigned char atari[4];
		uint32_t cp;
		int len = tl_utf8_seq(p, n, &cp), i, k;

		if (len == 0) {
			len = 1;
			cp = '?';
		}
		p += len;
		n -= len;
		if (cp == '\r')
			continue;
		if (cp == '\t')
			cp = ' ';
		k = tl_from_unicode(cp, atari, &lossy);
		for (i = 0; i < k; i++)
			tw_putc((char)atari[i]);
	}
}

/* UTF-8 into a string of Atari characters */
static void atari_string(const char *s, char *out, int size)
{
	const unsigned char *p = (const unsigned char *)s;
	long n = strlen(s);
	int at = 0, lossy = 0;

	while (n > 0) {
		unsigned char atari[4];
		uint32_t cp;
		int len = tl_utf8_seq(p, n, &cp), k;

		if (len == 0) {
			len = 1;
			cp = '?';
		}
		p += len;
		n -= len;
		k = tl_from_unicode(cp, atari, &lossy);
		if (at + k >= size)
			break;
		memcpy(out + at, atari, k);
		at += k;
	}
	out[at] = 0;
}

/* a message of the program's own, on a line of its own */
static void say(const char *s)
{
	tw_style(0);
	tw_look(0, 0);
	if (!tw_at_line_start())
		tw_putc('\n');
	tw_puts(s);
	tw_putc('\n');
	tw_flush();
}

/* ---- how the text looks ------------------------------------------------ */

/* how deep each tag is in; games don't always close what they open */
static short bold, italic, under, centre, right;
static unsigned char colours[8];
static short ncolours;

static void apply_look(void)
{
	tw_style((bold ? 1 : 0) | (italic ? 4 : 0) | (under ? 8 : 0));
	tw_look(ncolours ? colours[ncolours - 1] : 0, right ? 2 : centre ? 1 : 0);
}

static void plain_look(void)
{
	bold = italic = under = centre = right = ncolours = 0;
	apply_look();
}

/* a colour as a game names it (a name or #rrggbb); black, white and grey
   are the text colour: games assume all sorts of grounds */
static unsigned char colour_code(const char *s)
{
	static const struct { const char *name; unsigned char code; } names[] = {
		{ "red", TW_COLOUR_RED }, { "green", TW_COLOUR_GREEN },
		{ "lime", TW_COLOUR_GREEN }, { "blue", TW_COLOUR_BLUE },
		{ "navy", TW_COLOUR_BLUE }, { "yellow", TW_COLOUR_YELLOW },
		{ "magenta", TW_COLOUR_MAGENTA }, { "fuchsia", TW_COLOUR_MAGENTA },
		{ "purple", TW_COLOUR_MAGENTA }, { "maroon", TW_COLOUR_RED },
		{ "cyan", TW_COLOUR_CYAN }, { "aqua", TW_COLOUR_CYAN },
		{ "teal", TW_COLOUR_CYAN }
	};
	long rgb;
	short r, g, b, hi, lo;
	size_t i;

	while (*s == '"' || *s == '\'' || *s == ' ')
		s++;
	for (i = 0; i < sizeof names / sizeof names[0]; i++)
		if (strncasecmp(s, names[i].name, strlen(names[i].name)) == 0)
			return names[i].code;
	if (*s == '#')
		s++;
	if (strspn(s, "0123456789abcdefABCDEF") < 6)
		return 0;
	rgb = strtol(s, NULL, 16);
	r = (rgb >> 16) & 255;
	g = (rgb >> 8) & 255;
	b = rgb & 255;
	hi = r > g ? (r > b ? r : b) : (g > b ? g : b);
	lo = r < g ? (r < b ? r : b) : (g < b ? g : b);
	if (hi - lo < 64)
		return 0;
	r = r > (hi + lo) / 2;
	g = g > (hi + lo) / 2;
	b = b > (hi + lo) / 2;
	if (r && g)
		return TW_COLOUR_YELLOW;
	if (r && b)
		return TW_COLOUR_MAGENTA;
	if (g && b)
		return TW_COLOUR_CYAN;
	return r ? TW_COLOUR_RED : g ? TW_COLOUR_GREEN : TW_COLOUR_BLUE;
}

static void push_colour(unsigned char code)
{
	if (ncolours < (short)sizeof colours)
		colours[ncolours++] = code;
}

/* a line that is centred or to the right begins and ends on its own */
static void own_line(void)
{
	if (!tw_at_line_start())
		tw_putc('\n');
}

/* the info line: where the player is, score and turns */
static void show_status(void)
{
	char utf8[128], room[100], right_part[50];
	int32_t score, max, turns;

	room[0] = 0;
	if (engine->text_info(game, IFE_TEXT_ROOM, utf8, sizeof utf8) > 0)
		atari_string(utf8, room, sizeof room);
	if (engine->text_info(game, IFE_TEXT_STATUS, utf8, sizeof utf8) > 0) {
		int at = strlen(room);

		if (at + 4 < (int)sizeof room) {
			strcpy(room + at, "  ");
			atari_string(utf8, room + at + 2, sizeof room - at - 2);
		}
	}
	if (!(engine->caps & IFE_CAP_STATUS)) {
		tw_status(room, "");            /* what the game's windows show */
		return;
	}
	score = engine->number_info(game, IFE_NUM_SCORE);
	max = engine->number_info(game, IFE_NUM_MAX_SCORE);
	turns = engine->number_info(game, IFE_NUM_TURNS);
	if (max > 0)
		snprintf(right_part, sizeof right_part, "%s %ld/%ld  %s %ld",
		         rs_str(FS_SCORE), (long)score, (long)max,
		         rs_str(FS_TURNS), (long)turns);
	else
		snprintf(right_part, sizeof right_part, "%s %ld",
		         rs_str(FS_TURNS), (long)turns);
	tw_status(room, right_part);
}

static void host_text(void *ctx, const char *s, int32_t length)
{
	(void)ctx;
	put_utf8(s, length);
	heartbeat();
}

/* Wait for a key, "[More]" at the end of the text; 0 when the game is to
   end.  Also what the text window calls when it is full of new text. */
static int more(void)
{
	short ks, k;
	int r;

	if (ui_stop)
		return 0;
#ifdef ALANTEST
	if (test_script)
		return 1;
#endif
	tw_more_begin();
	tw_flush();
	graf_mouse(ARROW, NULL);
	do
		r = ui_wait(-1, &ks, &k);
	while (r == UI_TIME);
	tw_more_end();
	tw_more_reset();
	return r != UI_STOP;
}

void game_more(void)
{
	more();
}

static void host_style(void *ctx, int32_t code, const char *arg)
{
	short ks, k;

	(void)ctx;
	switch (code) {
	case IFE_ST_CLEAR:
		tw_clear();
		break;
	case IFE_ST_PAUSE:
		tw_flush();
		if (!ui_stop) {
			long ms = (long)(atof(arg) * 1000);

			if (ms > 0)
				ui_wait(ms < 30000 ? ms : 30000, &ks, &k);
		}
		break;
	case IFE_ST_BOLD_ON:       bold++; break;
	case IFE_ST_BOLD_OFF:      if (bold) bold--; break;
	case IFE_ST_ITALIC_ON:     italic++; break;
	case IFE_ST_ITALIC_OFF:    if (italic) italic--; break;
	case IFE_ST_UNDERLINE_ON:  under++; break;
	case IFE_ST_UNDERLINE_OFF: if (under) under--; break;
	case IFE_ST_CENTRE_ON:     own_line(); centre++; break;
	case IFE_ST_CENTRE_OFF:    if (centre) { own_line(); centre--; } break;
	case IFE_ST_RIGHT_ON:      own_line(); right++; break;
	case IFE_ST_RIGHT_OFF:     if (right) { own_line(); right--; } break;
	case IFE_ST_COLOUR_ON:      /* the game's second colour */
		push_colour(TW_COLOUR_HIGHLIGHT);
		break;
	case IFE_ST_FONT_ON: {      /* only its colour is used */
		const char *c = strstr(arg, "color=");

		if (!c)
			c = strstr(arg, "colour=");
		push_colour(c ? colour_code(strchr(c, '=') + 1)
		              : ncolours ? colours[ncolours - 1] : 0);
		break;
	}
	case IFE_ST_COLOUR_OFF:
	case IFE_ST_FONT_OFF:
		if (ncolours)
			ncolours--;
		break;
	}
	apply_look();
}

/* ---- input ------------------------------------------------------------- */

static const char *action_word(int action)
{
	switch (action) {
	case IFE_IN_RESTART: return "restart";
	case IFE_IN_UNDO:    return "undo";
	case IFE_IN_SAVE:    return "save";
	case IFE_IN_RESTORE: return "restore";
	default:             return "";
	}
}

static void to_utf8(const char *atari, char *out, int size)
{
	int at = 0;

	for (; *atari && at + 4 <= size; atari++)
		at += tl_to_utf8((unsigned char)*atari, (unsigned char *)out + at);
	out[at] = 0;
}

static int32_t host_read_line(void *ctx, char *line, int32_t size)
{
	char typed[LINE_MAX + 1];
	short ks, k;
	int action = 0, r;

	(void)ctx;
	if (ui_stop)
		return IFE_IN_QUIT;
	plain_look();
	show_status();
	if (engine->caps & IFE_CAP_OWN_PROMPT) {
		/* the game printed its prompt; the typed line follows it */
		if (!tw_at_line_start())
			tw_putc(' ');
	} else {
		if (!tw_at_line_start())
			tw_putc('\n');
		tw_puts("> ");
	}
#ifdef ALANTEST
	if (test_line(typed, sizeof typed)) {
		ui_poll();
		tw_input_begin(LINE_MAX);
		tw_input_set(typed);
		tw_input_end();
		tw_flush();
		to_utf8(typed, line, size);
		return IFE_IN_TEXT;
	}
#endif
	tw_input_begin(LINE_MAX);
	tw_flush();
	ui_in_input = 1;
	ui_menu_state();
	graf_mouse(ARROW, NULL);
	for (;;) {
		r = ui_wait(-1, &ks, &k);
		if (r == UI_STOP)
			break;
		action = ui_action();
		if (action)
			break;
		if (r == UI_KEY) {
			int done = tw_input_key(ks, k);

			tw_flush();
			if (done)
				break;
		}
	}
	ui_in_input = 0;
	ui_menu_state();
	if (action)
		tw_input_set(action_word(action));  /* as if typed */
	tw_input_text(typed, sizeof typed);
	tw_input_end();
	tw_flush();
	tw_more_reset();
	graf_mouse(BUSYBEE, NULL);
	if (r == UI_STOP)
		return IFE_IN_QUIT;
	if (action)
		return action;
	to_utf8(typed, line, size);
	return IFE_IN_TEXT;
}

static int32_t host_read_key(void *ctx)
{
	int on;

	(void)ctx;
	on = more();
	graf_mouse(BUSYBEE, NULL);
	return on ? IFE_IN_TEXT : IFE_IN_QUIT;
}

static int32_t host_confirm(void *ctx, int32_t question)
{
	static const short text[] = {
		AL_ASK_QUIT, AL_ASK_RESTART, AL_ASK_SAVE, AL_ASK_RESTORE,
		AL_ASK_HINTS
	};

	(void)ctx;
	if (ui_stop || question < 0 || question > IFE_ASK_HINTS)
		return 0;
	tw_flush();
	return ask(text[question], 1) == 1;
}

/* ---- saved games ------------------------------------------------------- */

static void *host_open_save(void *ctx, int32_t writing)
{
	char path[300];
	FILE *f;

	(void)ctx;
	if (!ui_select_save(path, !writing))
		return NULL;
	f = fopen(path, writing ? "wb" : "rb");
	if (!f)
		alert(AL_NOSAVE);
	return f;
}

static void host_write_save(void *ctx, void *file, const void *buf, int32_t size)
{
	(void)ctx;
	if (fwrite(buf, 1, size, file) != (size_t)size)
		alert(AL_NOSAVE);
}

static int32_t host_read_save(void *ctx, void *file, void *buf, int32_t size)
{
	(void)ctx;
	return (int32_t)fread(buf, 1, size, file);
}

static void host_close_save(void *ctx, void *file)
{
	(void)ctx;
	fclose(file);
}

static void host_done(void *ctx, int32_t action, int32_t ok)
{
	short text;

	(void)ctx;
	switch (action) {
	case IFE_IN_UNDO:
		text = ok ? FS_UNDONE : FS_NOUNDO;
		break;
	case IFE_IN_SAVE:
		text = ok ? FS_SAVED : FS_NOTSAVED;
		break;
	case IFE_IN_RESTORE:
		text = ok ? FS_RESTORED : FS_NOTRESTORED;
		break;
	default:
		return;
	}
	say(rs_str(text));
	tw_putc('\n');                  /* a blank row before the prompt */
}

/* ---- the rest ---------------------------------------------------------- */

static void paragraph(const char *utf8)
{
	if (*utf8) {
		if (!tw_at_line_start())
			tw_putc('\n');
		put_utf8(utf8, strlen(utf8));
		tw_putc('\n');
	}
}

/* one hint, the answers only when asked for */
static int32_t host_hint(void *ctx, const char *question, const char *gentle,
                         const char *answer)
{
	short b;

	(void)ctx;
	if (ui_stop)
		return 0;
	tw_putc('\n');
	paragraph(question);
	tw_flush();
	if (*gentle) {
		b = ask(AL_HINT_GENTLE, 1);
		if (b == 3)
			return 0;
		if (b == 2)
			return 1;
		paragraph(gentle);
		tw_flush();
	}
	if (*answer) {
		b = ask(AL_HINT_ANSWER, 2);
		if (b == 3)
			return 0;
		if (b == 1) {
			paragraph(answer);
			tw_flush();
		}
	}
	return 1;
}

/* a file next to the game with another extension (Alan 2: .DAT, Alan 3:
   .A3R): open, its name in path */
static FILE *related_file(const char *ext, char *path, size_t size)
{
	int dot = -1, i, variant;
	FILE *f;

	for (i = 0; game_file[i]; i++) {
		if (game_file[i] == '\\' || game_file[i] == '/' || game_file[i] == ':')
			dot = -1;
		else if (game_file[i] == '.')
			dot = i;
	}
	if (dot < 0)
		dot = i;
	if (dot + strlen(ext) + 2 > size)
		return NULL;
	for (variant = 0; variant < 2; variant++) {
		int k;

		memcpy(path, game_file, dot);
		path[dot] = '.';
		for (k = 0; ext[k]; k++)
			path[dot + 1 + k] = variant ? ext[k] & ~0x20 : ext[k];
		path[dot + 1 + k] = 0;
		f = fopen(path, "rb");
		if (f)
			return f;
	}
	return NULL;
}

static void *host_open_related(void *ctx, const char *ext)
{
	char path[320];

	(void)ctx;
	return related_file(ext, path, sizeof path);
}

/* a picture: ".a3r" and the place of its chunk there (see ifengine.h) */
static void host_picture(void *ctx, const char *name, int32_t offset, int32_t length)
{
	char path[320];
	FILE *f;

	(void)ctx;
	if (!name || name[0] != '.' || length != 0)
		return;
	f = related_file(name + 1, path, sizeof path);
	if (!f)
		return;
	fclose(f);
	tw_flush();
	pictures_show(path, offset);
}

/*
 * A sound that is a file of its own (version 3.90 and earlier): the game
 * names it with the author's path, so only the file's name counts.  It is
 * looked for next to the game and in the folder SOUNDS there.
 */
static FILE *open_sound(const char *name, char *path, int size)
{
	static const char *const folder[] = { "", "SOUNDS\\" };
	char atari[160];
	const char *base, *p;
	int dir = 0, i;

	atari_string(name, atari, sizeof atari);
	base = atari;
	for (p = atari; *p; p++)
		if (*p == '\\' || *p == '/' || *p == ':')
			base = p + 1;
	if (!*base)
		return NULL;
	for (i = 0; game_file[i]; i++)
		if (game_file[i] == '\\' || game_file[i] == '/' || game_file[i] == ':')
			dir = i + 1;
	for (i = 0; i < 2; i++) {
		FILE *f;

		snprintf(path, size, "%.*s%s%s", dir, game_file, folder[i], base);
		f = fopen(path, "rb");
		if (f)
			return f;
	}
	return NULL;
}

/* name NULL: silence.  length > 0: the sound is inside the game file
   (version 4.00); else it is a file of its own. */
static void host_sound(void *ctx, const char *name, int32_t offset, int32_t length,
                       int32_t loop)
{
	char path[320], key[64];
	FILE *f;

	(void)ctx;
	sound_stop();
	if (!name || ui_stop || !sound_available())
		return;
	if (name[0] == '.' && length == 0) {    /* a Blorb chunk (Alan 3) */
		unsigned char head[8];

		f = related_file(name + 1, path, sizeof path);
		if (f && (fseek(f, offset, SEEK_SET) || fread(head, 1, 8, f) != 8 ||
		          memcmp(head, "FORM", 4) || fseek(f, offset, SEEK_SET))) {
			fclose(f);                      /* AIFF only: no Ogg, no MOD */
			f = NULL;
		}
		if (f)
			length = 8 + ((long)head[4] << 24 | (long)head[5] << 16 |
			              (long)head[6] << 8 | head[7]);
		snprintf(key, sizeof key, "#%ld", (long)offset);
	} else if (length > 0) {
		f = fopen(game_file, "rb");
		if (f && fseek(f, offset, SEEK_SET) != 0) {
			fclose(f);
			f = NULL;
		}
		snprintf(key, sizeof key, "@%ld", (long)offset);
	} else {
		f = open_sound(name, path, sizeof path);
		if (f) {
			fseek(f, 0, SEEK_END);
			length = ftell(f);
			fseek(f, 0, SEEK_SET);
			/* the end of the path tells sounds apart */
			{
				size_t n = strlen(path);

				strcpy(key, n < sizeof key ? path
				       : path + n - (sizeof key - 1));
			}
		}
	}
	if (!f)
		return;
	graf_mouse(BUSYBEE, NULL);
	sound_play(f, length, key, loop);
	fclose(f);
}

static void host_log(void *ctx, const char *message)
{
	(void)ctx;
	(void)message;
}

static void host_fatal(void *ctx, const char *message)
{
	(void)ctx;
	failed = 1;
	say(message);
	alert(no_memory ? AL_GAMEMEM : AL_FATAL);
}

static const IFE_HOST host = {
	sizeof(IFE_HOST), NULL,
	host_alloc, host_resize, host_release,
	host_text, host_style,
	host_read_line, host_read_key, host_confirm,
	host_open_save, host_write_save, host_read_save, host_close_save,
	host_done, host_hint, host_picture, host_sound,
	host_log, host_fatal, host_open_related
};

static int32_t read_file(void *ctx, void *buf, int32_t size)
{
	heartbeat();
	return (int32_t)fread(buf, 1, size, ctx);
}

/* ---- load, run, unload ------------------------------------------------- */

void game_unload(void)
{
	if (game && engine)
		engine->close(game);
	game = NULL;
	engine = NULL;
	sound_flush();                  /* quiet, and the samples gone */
	pictures_clear();
	free_leftovers();
	ife_unload(&plugin);
}

int game_load(const char *path, char *title, int size)
{
	char file[300], name[128];
	unsigned char head[16];
	FILE *f;
	int32_t n;

	game_unload();
	title[0] = 0;
	no_memory = failed = 0;
	snprintf(game_file, sizeof game_file, "%s", path);
	f = fopen(path, "rb");
	if (!f) {
		alert(AL_NOGAME);
		return 0;
	}
	/* a fresh copy of the engine for every game */
	n = (int32_t)fread(head, 1, sizeof head, f);
	rewind(f);
	snprintf(file, sizeof file, "%sENGINES\\%s\\%s", ui_engine_folder(),
	         ife_cpu_folder(),
	         n >= 4 && memcmp(head, "ALAN", 4) == 0 ? "ALAN3.LDG" : "ALAN2.LDG");
	if (!ife_load(&plugin, file) || !plugin.engine->init(&host)) {
		fclose(f);
		ife_unload(&plugin);
		alert(AL_NOENGINE);
		return 0;
	}
	engine = plugin.engine;
	if (!engine->probe(head, n)) {
		fclose(f);
		game_unload();
		alert(AL_NOTGAME);
		return 0;
	}
	rewind(f);
	plain_look();
	tw_status("", "");
	tw_puts(rs_str(FS_LOADING));
	tw_flush();
	graf_mouse(BUSYBEE, NULL);
	loading = 1;
	game = engine->open(read_file, f, 0);
	loading = 0;
	graf_mouse(ARROW, NULL);
	fclose(f);
	if (!game || ui_stop) {
		if (!game && !failed && !ui_stop)
			alert(no_memory ? AL_GAMEMEM : AL_NOTGAME);
		game_unload();
		tw_putc('\n');
		tw_flush();
		return 0;
	}
	tw_clear();
	if (engine->text_info(game, IFE_TEXT_TITLE, name, sizeof name) > 0)
		atari_string(name, title, size);
	return 1;
}

void game_run(void)
{
	int32_t end;

	if (!game)
		return;
	tw_more_reset();
	graf_mouse(BUSYBEE, NULL);
	end = engine->run(game);
	graf_mouse(ARROW, NULL);
	plain_look();
	if (end == IFE_END_OVER && !ui_stop)
		show_status();
	if (end != IFE_END_ERROR && !ui_stop) {
		tw_putc('\n');
		say(rs_str(FS_ENDED));
	}
}

/* does the running engine have this IFE_CAP_...? */
int game_has_cap(int cap)
{
	return engine && game && (engine->caps & cap) != 0;
}
