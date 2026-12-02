/*
 * ifrun.c - test harness: plays a game through ifengine.h only and writes a
 * transcript to stdout, commands from stdin.  refrun.c writes the same
 * format straight from SCARE; the two must agree.
 *
 *   ifrun [-s seed] [-f n] game.taf
 *     -s seed   random seed (default 1)
 *     -f n      the n-th and all later allocations fail
 *
 * A command starting with '!' is an action: !quit !restart !undo !save
 * !restore.  Saved games go to the file named by IFSAVE (default ifrun.sav).
 * The last line on stderr is a summary of memory and errors.
 *
 * On the Atari (IFRUN.TOS) the engine is loaded as an LDG.  CASES.TXT lists
 * one game per line: "game commands out err"; each gets a fresh engine, and
 * its error file gets load time, time per command, memory and stack use.
 * DONE.TXT is written at the end.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ifengine.h"

#ifndef ENGINE_LDG
#define ENGINE_LDG "ALAN2.LDG"      /* the engine to load on the Atari */
#endif
#ifdef __MINT__
#include <mint/osbind.h>
#include <mint/sysvars.h>
#include "ifload.h"

long _stksize = 256 * 1024L;

#define PAINT   (200 * 1024L)           /* of the stack, to see its use */

static long since;                      /* 200 Hz, since the last input */
static long free_at_start, free_least;

static long
read_hz (void)
{
    return *(volatile long *) 0x4baL;
}

static long
ticks (void)
{
    return Supexec (read_hz);
}

static void
sample_memory (void)
{
    const long now = (long) Mxalloc (-1L, 3);
    const long block = now > 0 ? now : (long) Malloc (-1L);

    if (block < free_least)
        free_least = block;
}
#endif

static const IFE_ENGINE *engine;
static IFE_GAME *game;

/*
 * Commands, transcript, messages.  Not the standard streams: on the Atari
 * the LDG's start-up code closes the standard handles when it ends, which
 * undoes a redirection.
 */
static FILE *in, *out, *err;

/* ---- tracked memory ---------------------------------------------------- */

typedef union block
{
    struct
    {
        union block *prev, *next;
        long size;
    } h;
    long double align;
} BLOCK;

static BLOCK head = { { &head, &head, 0 } };
static long in_use, peak, allocations, fail_at, fatals;

static void
link_in (BLOCK *b)
{
    b->h.next = head.h.next;
    b->h.prev = &head;
    head.h.next->h.prev = b;
    head.h.next = b;
}

static void
link_out (BLOCK *b)
{
    b->h.prev->h.next = b->h.next;
    b->h.next->h.prev = b->h.prev;
}

static void *
host_resize (void *ctx, void *p, int32_t size)
{
    BLOCK *b = p ? (BLOCK *) p - 1 : NULL;
    BLOCK *n;
    long old = b ? b->h.size : 0;

    (void) ctx;
    if (fail_at && ++allocations >= fail_at)
        return NULL;
    if (b)
        link_out (b);
    n = realloc (b, sizeof (BLOCK) + size);
    if (!n)
        {
            if (b)
                link_in (b);
            return NULL;
        }
    n->h.size = size;
    link_in (n);
    in_use += size - old;
    if (in_use > peak)
        peak = in_use;
    return n + 1;
}

static void *
host_alloc (void *ctx, int32_t size)
{
    return host_resize (ctx, NULL, size);
}

static void
host_release (void *ctx, void *p)
{
    BLOCK *b = (BLOCK *) p - 1;

    (void) ctx;
    link_out (b);
    in_use -= b->h.size;
    free (b);
}

static long
free_leftovers (void)
{
    long n = 0;

    while (head.h.next != &head)
        {
            host_release (NULL, head.h.next + 1);
            n++;
        }
    return n;
}

/* ---- output ------------------------------------------------------------ */

static void
host_text (void *ctx, const char *s, int32_t length)
{
    (void) ctx;
    fwrite (s, 1, length, out);
}

static void
host_style (void *ctx, int32_t code, const char *arg)
{
    static const char *const name[] = {
        "", "i", "/i", "b", "/b", "u", "/u", "c", "/c", "font", "/font",
        "bg", "centre", "/centre", "right", "/right", "cls", "wait"
    };

    (void) ctx;
    fprintf (out, "{%s:%s}", name[code], arg);
}

/* ---- input ------------------------------------------------------------- */

static void
status (void)
{
    char room[256], line[256];

    engine->text_info (game, IFE_TEXT_ROOM, room, sizeof (room));
    engine->text_info (game, IFE_TEXT_STATUS, line, sizeof (line));
    fprintf (out, "{status:%s|%s|%d/%d %d}\n", room, line,
            (int) engine->number_info (game, IFE_NUM_SCORE),
            (int) engine->number_info (game, IFE_NUM_MAX_SCORE),
            (int) engine->number_info (game, IFE_NUM_TURNS));
}

static int32_t
host_read_line (void *ctx, char *line, int32_t size)
{
    static const char *const action[] = {
        "!quit", "!restart", "!undo", "!save", "!restore"
    };
    char buffer[512];
    int i;

    (void) ctx;
    status ();
#ifdef __MINT__
    fprintf (err, "ms %ld\n", (ticks () - since) * 5);
    sample_memory ();
#endif
    if (!fgets (buffer, sizeof (buffer), in))
        return IFE_IN_QUIT;
    buffer[strcspn (buffer, "\r\n")] = '\0';
    fprintf (out, "> %s\n", buffer);
#ifdef __MINT__
    since = ticks ();
#endif
    for (i = 0; i < 5; i++)
        if (strcmp (buffer, action[i]) == 0)
            return IFE_IN_QUIT + i;
    snprintf (line, size, "%s", buffer);
    return IFE_IN_TEXT;
}

static int32_t
host_read_key (void *ctx)
{
    (void) ctx;
    fprintf (out, "{key}");
    return IFE_IN_TEXT;
}

static int32_t
host_confirm (void *ctx, int32_t question)
{
    (void) ctx;
    fprintf (out, "{ask:%d}\n", (int) question);
    return 1;
}

/* ---- saved games ------------------------------------------------------- */

static void *
host_open_save (void *ctx, int32_t writing)
{
    const char *name = getenv ("IFSAVE");

    (void) ctx;
    return fopen (name ? name : "ifrun.sav", writing ? "wb" : "rb");
}

static void
host_write_save (void *ctx, void *file, const void *buf, int32_t size)
{
    (void) ctx;
    fwrite (buf, 1, size, file);
}

static int32_t
host_read_save (void *ctx, void *file, void *buf, int32_t size)
{
    (void) ctx;
    return (int32_t) fread (buf, 1, size, file);
}

static void
host_close_save (void *ctx, void *file)
{
    (void) ctx;
    fclose (file);
}

/* ---- the rest ---------------------------------------------------------- */

static void
host_done (void *ctx, int32_t action, int32_t ok)
{
    (void) ctx;
    fprintf (err, "done %d %d\n", (int) action, (int) ok);
}

static int32_t
host_hint (void *ctx, const char *q, const char *gentle, const char *answer)
{
    (void) ctx;
    fprintf (out, "{hint:%s|%s|%s}\n", q, gentle, answer);
    return 1;
}

static void
host_picture (void *ctx, const char *name, int32_t offset, int32_t length)
{
    (void) ctx;
    fprintf (out, "{picture:%s %d %d}", name, (int) offset, (int) length);
}

static void
host_sound (void *ctx, const char *name, int32_t offset, int32_t length,
            int32_t loop)
{
    (void) ctx;
    if (name)
        fprintf (out, "{sound:%s %d %d %d}", name, (int) offset, (int) length,
                (int) loop);
    else
        fprintf (out, "{silence}");
}

static void
host_log (void *ctx, const char *message)
{
    (void) ctx;
    fprintf (err, "log: %s\n", message);
}

static void
host_fatal (void *ctx, const char *message)
{
    (void) ctx;
    fatals++;
    fprintf (err, "fatal: %s\n", message);
}

static const char *game_name;           /* the game being played */

/* a file next to the game with another extension */
static void *
host_open_related (void *ctx, const char *ext)
{
    char path[512], *dot;
    int variant;
    FILE *f;

    (void) ctx;
    if (!game_name || strlen (game_name) + strlen (ext) + 2 > sizeof (path))
        return NULL;
    for (variant = 0; variant < 2; variant++)
        {
            size_t i;

            strcpy (path, game_name);
            dot = strrchr (path, '.');
            if (!dot || strchr (dot, '/') || strchr (dot, '\\'))
                dot = path + strlen (path);
            *dot++ = '.';
            for (i = 0; ext[i]; i++)
                dot[i] = variant ? ext[i] & ~0x20 : ext[i];
            dot[i] = '\0';
            f = fopen (path, "rb");
            if (f)
                return f;
        }
    return NULL;
}

static const IFE_HOST host = {
    sizeof (IFE_HOST), NULL,
    host_alloc, host_resize, host_release,
    host_text, host_style,
    host_read_line, host_read_key, host_confirm,
    host_open_save, host_write_save, host_read_save, host_close_save,
    host_done, host_hint, host_picture, host_sound,
    host_log, host_fatal, host_open_related
};

static long reads;

static int32_t
read_file (void *ctx, void *buf, int32_t size)
{
    reads++;
    return (int32_t) fread (buf, 1, size, ctx);
}

#ifdef __MINT__
static IFE_PLUGIN plugin;
#endif

static const IFE_ENGINE *
get_engine (void)
{
#ifdef __MINT__
    static char path[64];
    long start = ticks ();

    sprintf (path, "ENGINES\\%s\\" ENGINE_LDG, ife_cpu_folder ());
    if (!ife_load (&plugin, path))
        {
            fprintf (err, "cannot load %s\n", path);
            return NULL;
        }
    fprintf (err, "ldg %ld ms\n", (ticks () - start) * 5);
    return plugin.engine;
#else
    return ife_engine ();
#endif
}

/* One game, the commands from stdin, the transcript to stdout. */
static int
play (const char *name, uint32_t seed)
{
    unsigned char start[64];
    int32_t n, end = IFE_END_ERROR;
    FILE *f = fopen (name, "rb");
    long left, leftovers;

    in_use = peak = allocations = fatals = 0;
    game = NULL;
    game_name = name;
    if (!f)
        {
            fprintf (err, "cannot open %s\n", name);
            return 2;
        }
    engine = get_engine ();
    if (!engine || !engine->init (&host))
        return 2;
    n = (int32_t) fread (start, 1, sizeof (start), f);
    if (!engine->probe (start, n))
        {
            fprintf (err, "not a game for %s\n", engine->name);
            fclose (f);
            return 2;
        }
    rewind (f);
#ifdef __MINT__
    since = ticks ();
#endif
    game = engine->open (read_file, f, seed);
    fclose (f);
#ifdef __MINT__
    fprintf (err, "open %ld ms, memory %ld, reads %ld\n",
             (ticks () - since) * 5, in_use, reads);
    since = ticks ();
#endif
    if (game)
        {
            end = engine->run (game);
            fprintf (out, "{end:%s}\n", end == IFE_END_OVER ? "over"
                    : end == IFE_END_QUIT ? "quit" : "error");
            engine->close (game);
        }

    left = in_use;
    leftovers = free_leftovers ();
#ifdef __MINT__
    ife_unload (&plugin);           /* each game gets a fresh engine */
#endif
    fprintf (err, "summary: game=%d fatals=%ld peak=%ld left=%ld in %ld\n",
             game != NULL, fatals, peak, left, leftovers);
    return game && end != IFE_END_ERROR ? 0 : 1;
}

#ifdef __MINT__
int
main (void)
{
    char name[16], in_name[16], out_name[16], err_name[16];
    FILE *cases, *done;

    (void) Dsetdrv (2);                 /* from the AUTO folder: C:\ */
    (void) Dsetpath ("\\");
    cases = fopen ("CASES.TXT", "r");
    if (!cases)
        return 2;
    while (fscanf (cases, "%15s %15s %15s %15s", name, in_name, out_name,
                   err_name) == 4)
        {
            char here;
            volatile unsigned char *low
                = (unsigned char *) ((uintptr_t) &here - PAINT);
            long i, used;

            in = fopen (in_name, "r");
            out = fopen (out_name, "w");
            err = fopen (err_name, "w");
            if (!in || !out || !err)
                break;
            setvbuf (err, NULL, _IONBF, 0);         /* shows how far it got */
            fprintf (err, "case %s\n", name);
            for (i = 0; i < PAINT - 512; i++)
                low[i] = 0xa5;
            free_at_start = free_least = (long) Malloc (-1L);
            play (name, 1);
            for (i = 0; i < PAINT - 512 && low[i] == 0xa5; i++)
                ;
            used = PAINT - i;
            fprintf (err, "stack %ld, free %ld, least %ld\n", used,
                     free_at_start, free_least);
            fclose (in);
            fclose (out);
            fclose (err);
        }
    fclose (cases);
    if ((done = fopen ("DONE.TXT", "w")) != NULL)
        {
            /* does loading and unloading the engine give everything back? */
            long i, before;

            err = done;
            for (i = 0; i < 12; i++)
                {
                    before = (long) Malloc (-1L);
                    if (!get_engine ())
                        break;
                    ife_unload (&plugin);
                    fprintf (done, "reload %ld: largest block %ld -> %ld\n", i,
                             before, (long) Malloc (-1L));
                }
            fclose (done);
        }
    return 0;
}
#else
int
main (int argc, char **argv)
{
    uint32_t seed = 1;
    int i = 1;

    in = stdin;
    out = stdout;
    err = stderr;

    for (; i + 1 < argc && argv[i][0] == '-'; i += 2)
        if (argv[i][1] == 's')
            seed = strtoul (argv[i + 1], NULL, 10);
        else if (argv[i][1] == 'f')
            fail_at = strtol (argv[i + 1], NULL, 10);
    if (i >= argc)
        {
            fprintf (err, "usage: ifrun [-s seed] [-f n] game.taf\n");
            return 2;
        }
    return play (argv[i], seed);
}
#endif
