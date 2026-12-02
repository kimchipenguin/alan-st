/*
 * Alan for the Atari - things all parts of the GEM front end use
 */

#ifndef APP_H
#define APP_H

#include <stddef.h>

#include "alan_rsc.h"

typedef struct { short x, y, w, h; } RECT;

#define MAX_PATH 256                    /* of a file name with its folder */

/* the VDI workstation, set up by main.c */
extern short vh;
extern short scr_w, scr_h;
extern RECT desk;                       /* the desktop work area */

char *rs_str(short i);                  /* a free string of ALAN.RSC */
void alert(short i);                    /* do_walert() with a free string */
short ask(short i, short def);          /* an alert; the button, 1 .. */
int  rc_clip(RECT *r, const RECT *c);   /* r = r within c; 0 if empty */
int  can_iconify(void);
void clamp_to_desk(RECT *r);

/* ---- events (main.c) ---- */

/* What a game waits for.  ui_wait() handles messages, the menu and the
   program's own keys, and returns
     UI_KEY    a key for the game (in *key: scan code << 8 | ASCII,
               in *kstate the shift keys)
     UI_TIME   the time ran out (ms >= 0), or a menu command is waiting
     UI_STOP   the game has to end (Open, Quit): the caller gives up
   ms < 0 waits for ever, 0 only looks. */
enum { UI_TIME, UI_KEY, UI_STOP };
int  ui_wait(long ms, short *kstate, short *key);

/* Save, Restore, Undo or Restart from the menu: an IFE_IN_... code once,
   else 0 */
int  ui_action(void);

void ui_poll(void);                     /* events while a game computes */
extern int ui_stop;                     /* the game has to end */
extern int ui_in_input;                 /* a command is being typed */
void ui_menu_state(void);
int  ui_select_save(char *out, int loading);
const char *ui_engine_folder(void);     /* the program's, with '\' */

/* ---- the game (game.c) ---- */

/* load the engine afresh and the game: 1 done (title: its name, may be
   empty), 0 not (the player has been told) */
int  game_load(const char *path, char *title, int size);
void game_run(void);                    /* play it to its end */
void game_unload(void);
int  game_has_cap(int cap);             /* IFE_CAP_... of the engine in use */
void game_more(void);                   /* the [More] wait (textwin.c) */

/* the test build: ALAN.TST names a game and the commands to type */
int  game_test_start(char *path, int size);

#endif
