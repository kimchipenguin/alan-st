/*
 * ifglk.h - a small Glk library on top of ifengine.h, for interpreters that
 * were written for Glk.  The engine's own source stays as it is; ifglk.c
 * supplies the Glk calls, the engine table and the plumbing (memory, errors,
 * leaving by longjmp), and a file like ifadvsys.c says which engine it is.
 *
 * Version 1 of ifengine.h has no windows: a text buffer window becomes the
 * flowing text, text grid windows are kept as character grids and show up as
 * the status line.  Graphics windows, sound and hyperlinks are not there.
 */

#ifndef IFGLK_H
#define IFGLK_H

#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "ifengine.h"

typedef struct
{
    const char *name;           /* "AdvSys" */
    const char *version;        /* "1.2" */
    const char *extensions;     /* "dat" */
    int32_t caps;               /* IFE_CAP_..., IFE_CAP_OWN_PROMPT added */

    int32_t (*probe) (const void *head, int32_t size);

    /* What a menu action types: indexed by IFE_IN_RESTART..IFE_IN_RESTORE;
       NULL when the game has no such command. */
    const char *action[IFE_IN_RESTORE + 1];

    /* the game's title from the file (UTF-8); NULL: none */
    int32_t (*title) (const unsigned char *file, int32_t size, char *buf,
                      int32_t buflen);

    /* the engine's main(); it ends by returning or by glk_exit() */
    void (*main) (void);

    /* extension of a second file of the game (Alan 2: "dat"), or NULL */
    const char *related;

    /* extension of the Blorb resource file with pictures and sounds (Alan
       3: "a3r"), or NULL; needs IFE_CAP_PICTURES or _SOUND in caps */
    const char *blorb;
} IFGLK_DESC;

/* Supplied by the engine's glue file. */
extern const IFGLK_DESC ifglk_desc;

/* Services for the glue and the engine, with the C library off limits. */
void *ife_malloc (size_t size);
void *ife_calloc (size_t count, size_t size);
void *ife_realloc (void *block, size_t size);
void ife_free (void *block);
time_t ife_time (time_t *where);
void ife_abort (void) __attribute__ ((noreturn));
void ife_assert_fail (const char *what, const char *file, int line)
    __attribute__ ((noreturn));
void ife_log (const char *message);

/*
 * Files for engines that use stdio on their game files: the game as a
 * read-only file, the related file, and the saved game the player chose.
 * Everything else cannot be opened.  See ifglk.c.
 */
typedef struct IFFILE IFFILE;
IFFILE *ife_fopen (const char *name, const char *mode);
int ife_fclose (IFFILE *f);
size_t ife_fread (void *ptr, size_t size, size_t n, IFFILE *f);
size_t ife_fwrite (const void *ptr, size_t size, size_t n, IFFILE *f);
int ife_fgetc (IFFILE *f);
int ife_fseek (IFFILE *f, long offset, int whence);
long ife_ftell (IFFILE *f);
void ife_rewind (IFFILE *f);
char *ife_strdup (const char *s);
int ife_printf (const char *format, ...);
int ife_rand (void);
void ife_srand (unsigned seed);

/* the game file as read at open(); valid until close() */
const unsigned char *ifglk_file (int32_t *size);

#endif
