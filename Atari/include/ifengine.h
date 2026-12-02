/*
 * ifengine.h - the interface between an adventure interpreter app and an
 * interpreter engine (version 1: flowing text and a status line).
 *
 * An engine knows nothing about GEM or files, an app nothing about the
 * game format.  The app gets the engine's table (IFE_ENGINE), hands it a
 * table of callbacks (IFE_HOST), opens a game and calls run().  The engine
 * asks for input through the callbacks until the game ends.
 *
 * Rules:
 *  - All text is UTF-8, NUL terminated; sizes are in bytes.
 *  - All memory the engine uses comes from alloc/resize/release.  The app
 *    keeps track of it and frees what is left after close() or fatal().
 *  - One game at a time, and a new copy of the engine for each game: load,
 *    init, open, run, close, unload.
 *  - After fatal() the engine is dead; only close() may follow.
 *  - Callbacks must return; they must not longjmp through the engine.
 *  - App and engine are built with 32-bit int.  Entries are only ever added
 *    at the end of the tables; both start with their own size.
 */

#ifndef IFENGINE_H
#define IFENGINE_H

#include <stdint.h>

#define IFE_VERSION 1

/* IFE_ENGINE.caps */
#define IFE_CAP_STATUS   0x0001     /* has a status line */
#define IFE_CAP_UNDO     0x0002
#define IFE_CAP_SAVE     0x0004
#define IFE_CAP_HINTS    0x0008
#define IFE_CAP_PICTURES 0x0010
#define IFE_CAP_SOUND    0x0020
#define IFE_CAP_OWN_PROMPT 0x0040   /* the game prints its own prompt: the
                                       app does not write "> " */

/* What read_line() and read_key() return. */
enum
{
    IFE_IN_TEXT = 0,    /* a typed line, or a key */
    IFE_IN_QUIT,        /* end the game now; the app has asked already */
    IFE_IN_RESTART,
    IFE_IN_UNDO,
    IFE_IN_SAVE,
    IFE_IN_RESTORE
};

/* style(): codes.  arg is "" unless said. */
enum
{
    IFE_ST_ITALIC_ON = 1, IFE_ST_ITALIC_OFF,
    IFE_ST_BOLD_ON, IFE_ST_BOLD_OFF,
    IFE_ST_UNDERLINE_ON, IFE_ST_UNDERLINE_OFF,
    IFE_ST_COLOUR_ON,       /* arg: colour, as the game names it */
    IFE_ST_COLOUR_OFF,
    IFE_ST_FONT_ON,         /* arg: font description */
    IFE_ST_FONT_OFF,
    IFE_ST_BACKGROUND,      /* arg: colour */
    IFE_ST_CENTRE_ON, IFE_ST_CENTRE_OFF,
    IFE_ST_RIGHT_ON, IFE_ST_RIGHT_OFF,
    IFE_ST_CLEAR,           /* clear the text */
    IFE_ST_PAUSE            /* arg: seconds, may have a fraction */
};

/* confirm(): the question */
enum
{
    IFE_ASK_QUIT = 0, IFE_ASK_RESTART, IFE_ASK_SAVE, IFE_ASK_RESTORE,
    IFE_ASK_HINTS
};

/* run(): how it ended */
enum
{
    IFE_END_QUIT = 0,       /* the player left */
    IFE_END_OVER,           /* the game is over (won, lost, died) */
    IFE_END_ERROR           /* fatal() was called, or run() was refused */
};

/* text_info() */
enum
{
    IFE_TEXT_TITLE = 0, IFE_TEXT_AUTHOR, IFE_TEXT_DATE,
    IFE_TEXT_ROOM,          /* for the status line */
    IFE_TEXT_STATUS         /* the game's own status line, often empty */
};

/* number_info() */
enum
{
    IFE_NUM_TURNS = 0, IFE_NUM_SCORE, IFE_NUM_MAX_SCORE,
    IFE_NUM_CAN_UNDO
};

/* set_option() / get_option(), all on or off */
enum
{
    IFE_OPT_VERBOSE = 0, IFE_OPT_BOLD_ROOMS, IFE_OPT_NOTIFY_SCORE
};

/* Fill buf with up to size bytes of the game file; 0 at the end. */
typedef int32_t (*IFE_READ)(void *ctx, void *buf, int32_t size);

typedef struct
{
    int32_t size;           /* sizeof (IFE_HOST) */
    void *ctx;              /* first argument of every callback */

    /* memory; resize(ctx, NULL, n) allocates; NULL when there is none */
    void *(*alloc)(void *ctx, int32_t size);
    void *(*resize)(void *ctx, void *block, int32_t size);
    void (*release)(void *ctx, void *block);

    /* output */
    void (*text)(void *ctx, const char *utf8, int32_t length);
    void (*style)(void *ctx, int32_t code, const char *arg);

    /* input: IFE_IN_...; line has room for size bytes with the NUL */
    int32_t (*read_line)(void *ctx, char *line, int32_t size);
    int32_t (*read_key)(void *ctx);
    int32_t (*confirm)(void *ctx, int32_t question);    /* non-zero: yes */

    /* saved games; open_save returns NULL if the player cancels */
    void *(*open_save)(void *ctx, int32_t writing);
    void (*write_save)(void *ctx, void *file, const void *buf, int32_t size);
    int32_t (*read_save)(void *ctx, void *file, void *buf, int32_t size);
    void (*close_save)(void *ctx, void *file);

    /* how an IFE_IN_RESTART/UNDO/SAVE/RESTORE went */
    void (*done)(void *ctx, int32_t action, int32_t ok);

    /* one hint; return 0 to see no more */
    int32_t (*hint)(void *ctx, const char *question, const char *gentle,
                    const char *answer);

    /* resources: where in which file; sound with name NULL stops.  A
       picture or sound name that starts with '.' is an extension: the file next to
       the game with it; length 0 then means that a Blorb chunk (type and
       length, then the picture) starts at offset */
    void (*picture)(void *ctx, const char *name, int32_t offset,
                    int32_t length);
    void (*sound)(void *ctx, const char *name, int32_t offset,
                  int32_t length, int32_t loop);

    void (*log)(void *ctx, const char *message);
    void (*fatal)(void *ctx, const char *message);

    /* a file that belongs to the game and has another extension (Alan 2:
       .dat next to .acd); the handle is read with read_save() and closed
       with close_save().  NULL if there is none. */
    void *(*open_related)(void *ctx, const char *extension);
} IFE_HOST;

typedef struct IFE_GAME IFE_GAME;

typedef struct
{
    int32_t size;               /* sizeof (IFE_ENGINE) */
    int32_t version;            /* IFE_VERSION the engine was built with */
    int32_t caps;               /* IFE_CAP_... */
    const char *name;           /* "SCARE" */
    const char *engine_version; /* "1.3.10" */
    const char *extensions;     /* "taf", more separated by spaces */

    /* call once, first; the table must stay valid.  Non-zero: accepted */
    int32_t (*init)(const IFE_HOST *host);

    /* the first bytes of a file: non-zero if this engine can play it */
    int32_t (*probe)(const void *head, int32_t size);

    /* seed 0: random numbers from the clock.  NULL if it can't be read */
    IFE_GAME *(*open)(IFE_READ read, void *read_ctx, uint32_t seed);
    int32_t (*run)(IFE_GAME *game);             /* IFE_END_... */
    void (*close)(IFE_GAME *game);              /* not while running */

    /* may be called from the callbacks while run() is waiting */
    int32_t (*text_info)(IFE_GAME *game, int32_t what, char *buf,
                         int32_t size);         /* length written */
    int32_t (*number_info)(IFE_GAME *game, int32_t what);
    void (*set_option)(IFE_GAME *game, int32_t option, int32_t on);
    int32_t (*get_option)(IFE_GAME *game, int32_t option);
} IFE_ENGINE;

/* The one thing an engine exports. */
const IFE_ENGINE *ife_engine(void);

#endif
