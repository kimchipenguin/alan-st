/*
 * Alan for the Atari (from the Level 9 port) - the text window: what the game writes, and the
 * line the player types
 */

#ifndef TEXTWIN_H
#define TEXTWIN_H

#include "app.h"

int   tw_init(long size);               /* the text buffer; 0 = no memory */
int   tw_open(const RECT *place);       /* place NULL: a default one */
void  tw_close(void);
short tw_handle(void);
int   tw_get_place(RECT *r);            /* for ALAN.INF */
void  tw_below(const RECT *p);          /* move below the picture */

/* window messages for the text window: 0 not ours, 1 done,
   2 the closer was clicked */
int   tw_message(short *msg);
void  tw_title(const char *t);

/* output: '\n' ends a paragraph; the window wraps the words */
void  tw_putc(char c);
void  tw_puts(const char *s);
void  tw_flush(void);                   /* draw what is new */
void  tw_clear(void);
int   tw_at_line_start(void);

/* selecting with the mouse, copying and pasting (the clipboard is in clip.c) */
int   tw_click(short x, short y, short kstate);  /* 1: a click in the text */
int   tw_has_selection(void);
void  tw_select_all(void);
void  tw_select_none(void);
const char *tw_selection(long *n);      /* in the text buffer; NULL: none */
void  tw_paste(const char *s, long n);  /* at the prompt */

/* how the game's text that follows looks: VDI effects (1 bold, 4 italics,
   8 underline); a colour (TW_COLOUR_..., 0 the text colour) and where the
   line goes (0 left, 1 centre, 2 right) */
enum { TW_COLOUR_RED = 1, TW_COLOUR_GREEN, TW_COLOUR_BLUE, TW_COLOUR_YELLOW,
       TW_COLOUR_MAGENTA, TW_COLOUR_CYAN, TW_COLOUR_HIGHLIGHT, TW_COLOURS };
void  tw_style(short effects);
void  tw_look(short colour, short align);
/* the VDI colour of each TW_COLOUR_..., -1: the text colour */
void  tw_game_pens(const short *pen);

/* the window's info line: left and right part; two empty strings: blank */
void  tw_status(const char *left, const char *right);

/* [More]: called when a window full of new text has come since the
   last key; it is expected to draw (tw_flush) and wait for a key */
void  tw_more_hook(void (*fn)(void));
void  tw_more_reset(void);
void  tw_more_begin(void);              /* "[More]" at the end of the text */
void  tw_more_end(void);                /* and away again */

/* the input line, at the end of the text */
void  tw_input_begin(short max);
/* 1: Return (the line is done), 0: the key was used or ignored */
int   tw_input_key(short kstate, short key);
void  tw_input_text(char *out, short size);
void  tw_input_set(const char *s);      /* replace what is typed */
void  tw_input_end(void);               /* the line becomes text */

/* colours (VDI indices), bold prompt and commands */
void  tw_colours(short fg, short bg);
void  tw_get_colours(short *fg, short *bg);
/* the prompt and typed commands: VDI effects, 1 bold, 4 italics */
void  tw_prompt_style(short fx);
/* the same for the game's text */
void  tw_text_style(short fx);
/* fn(id, FW style) gives the Bold, Italic ... font of id's family, 0 none */
void  tw_font_variants(short (*fn)(short id, short st));
/* the colour of the prompt and the commands, -1: the text colour */
void  tw_prompt_colour(short c);
/* their font, any kind, at size (points > 0, pixels < 0, 0 the size of
   the main font): 1 done, 0 no such font; id 0 = the main font */
int   tw_prompt_font(short id, short size);
short tw_get_prompt_font(void);
short tw_get_prompt_size(void);         /* the size in use */
/* a colour drop at x, y: 0 not on the text, 1 the ground, 2 a letter */
int   tw_drop_target(short x, short y);

/* the picture at the top of the window (pictures.c) */
int   tw_pic_room(short *w, short *h);   /* the window's inside; 0: none */
int   tw_pic_visible(void);
void  tw_pic_changed(void);

/* the font (Font protocol, Settings): id 1 the system font; size in
   points (> 0), pixels (< 0) or 0 for the standard size; fixed or
   proportional, bitmap or vector.  1 done, 0 no such font */
int   tw_font(short id, short size);
void  tw_get_font(short *id, short *size);
/* the number of fonts of the workstation (system + GDOS), before tw_init:
   to find out which are vector fonts */
void  tw_font_count(short n);

/* Options > Fullscreen: the window's contents on the whole screen */
void  tw_fullscreen(int on);

/* Shift+cursor up/down, Clr Home: scroll the window; 1 if used */
int   tw_scroll_key(short kstate, short key);

#endif
