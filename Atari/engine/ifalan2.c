/*
 * ifalan2.c - the Alan 2 interpreter (Arun 2.8, Thomas Nilsson) as an
 * engine behind ifengine.h: the description ifglk.c needs.  The source is
 * in ../../source2 and is used as it is.
 *
 * Copyright (C) 2026.
 */

#include <stddef.h>

#include "glk.h"
#include "glkstart.h"
#include "ifglk.h"

extern void glk_main (void);

/*
 * An Alan 2 game file starts with the version of the compiler: 2, 5 to 8,
 * and a revision.  (Alan 3 files start with "ALAN".)
 */
static int32_t
alan2_probe (const void *head, int32_t size)
{
    const unsigned char *p = head;

    return size >= 8 && p[0] == 2 && p[1] >= 5 && p[1] <= 8;
}

/* what Gargoyle's glkstart.c does, with a name of our own */
static void
alan2_main (void)
{
    static char name[] = "game";
    static char *argv[] = { "arun", name, NULL };
    glkunix_startup_t data;

    data.argc = 2;
    data.argv = argv;
    glkunix_startup_code (&data);
    glk_main ();
}

const IFGLK_DESC ifglk_desc = {
    "Alan 2", "2.8.6", "acd",
    IFE_CAP_SAVE,
    alan2_probe,
    /* IFE_IN_TEXT, QUIT, RESTART, UNDO, SAVE, RESTORE */
    { NULL, NULL, "restart", NULL, "save", "restore" },
    NULL,
    alan2_main,
    "dat",
    NULL
};
