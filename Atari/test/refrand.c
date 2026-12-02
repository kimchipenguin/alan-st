/* the engines' random number generator, for the reference interpreters */
#include <stdint.h>
#include <stdlib.h>
#include <time.h>

static uint32_t state = 1;

int ife_rand (void)
{
    state = state * 1103515245u + 12345u;
    return (int) ((state >> 16) & 0x7fff);
}

void ife_srand (unsigned seed)
{
    state = seed;
}

/* a fixed clock: random numbers repeat */
long ref_time (void *p)
{
    (void) p;
    return 1000L;
}

/* the reference interpreter's line input (its own readline.c does not build) */
#include <stdio.h>
#include <string.h>

int readline (char usrbuf[])
{
    if (!fgets (usrbuf, 256, stdin))
        return 0;
    usrbuf[strcspn (usrbuf, "\r\n")] = '\0';
    return 1;
}

/* what the oracle's save and restore ask of Glk */
#include "glk.h"
#include "glkstart.h"

void glk_set_style (glui32 style) { (void) style; }

static int fake;

frefid_t glk_fileref_create_by_prompt (glui32 usage, glui32 mode, glui32 rock)
{
    (void) usage; (void) mode; (void) rock;
    return (frefid_t) &fake;
}

void glk_fileref_destroy (frefid_t f) { (void) f; }

const char *glkunix_fileref_get_filename (frefid_t f)
{
    (void) f;
    return getenv ("IFSAVE") ? getenv ("IFSAVE") : "ref.sav";
}

/* no paging: a page break would eat a command from the input */
#ifndef REF3
extern int paglen, pagwidth;

void getPageSize (void)
{
    paglen = 1000000;
    pagwidth = 80;
}
#endif
