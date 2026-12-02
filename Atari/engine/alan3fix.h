/*
 * alan3fix.h - forced include (-include) for the Alan 3 sources: memory,
 * the clock, random numbers and stdio on the game's files go to the engine
 * layer instead of the C library.
 */

#ifndef ALAN3FIX_H
#define ALAN3FIX_H

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "ifglk.h"

#undef malloc
#undef calloc
#undef realloc
#undef free
#undef abort
#undef time
#undef rand
#undef srand
#define malloc(n)           ife_malloc (n)
#define calloc(n, m)        ife_calloc (n, m)
#define realloc(p, n)       ife_realloc (p, n)
#define free(p)             ife_free (p)
#undef strdup
#define strdup(s)           ife_strdup (s)
#define abort()             ife_abort ()
#define time(p)             ife_time (p)
#define rand()              ife_rand ()
#define srand(s)            ife_srand (s)

#undef printf
#define printf              ife_printf

#define FILE                IFFILE
#undef getc
#undef fgetc
#define fopen(n, m)         ife_fopen (n, m)
#define fclose(f)           ife_fclose (f)
#define fread(p, s, n, f)   ife_fread (p, s, n, f)
#define fwrite(p, s, n, f)  ife_fwrite (p, s, n, f)
#define getc(f)             ife_fgetc (f)
#define fgetc(f)            ife_fgetc (f)
#define fseek(f, o, w)      ife_fseek (f, o, w)
#define ftell(f)            ife_ftell (f)
#define rewind(f)           ife_rewind (f)


/* fnmatch.h of the source wants FNM_CASEFOLD, hidden by _POSIX_SOURCE */
#undef _POSIX_SOURCE

#endif
