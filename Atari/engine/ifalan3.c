/*
 * ifalan3.c - the Alan 3 interpreter (Arun 3, Thomas Nilsson) as an engine
 * behind ifengine.h: the description ifglk.c needs.  The source is in
 * ../../source3 and is used as it is, except that Gargoyle's glkstart.c is
 * replaced by the start-up code below (no program info; the resource file
 * is read by ifglk.c, for pictures and sounds).
 *
 * Copyright (C) 2026.
 */

#include <stddef.h>
#include <string.h>

#include "glk.h"
#include "glkstart.h"
#include "ifglk.h"

#include "args.h"
#include "glkio.h"
#include "main.h"
#include "utils.h"

#ifndef A3OPT
#define A3OPT "-p"
#endif

extern void glk_main (void);

/* An Alan 3 game file starts with "ALAN", then the compiler version. */
static int32_t
alan3_probe (const void *head, int32_t size)
{
    return size >= 8 && memcmp (head, "ALAN", 4) == 0;
}

glkunix_argumentlist_t glkunix_arguments[] = {
    { NULL, glkunix_arg_End, NULL }
};

/* glkstart.c without the Gargoyle and Blorb parts */
int
glkunix_startup_code (glkunix_startup_t *data)
{
    glk_stylehint_set (wintype_AllTypes, style_Emphasized, stylehint_Weight, 0);
    glk_stylehint_set (wintype_AllTypes, style_Emphasized, stylehint_Oblique, 1);
    glk_stylehint_set (wintype_AllTypes, style_BlockQuote, stylehint_Indentation, 10);

    glkMainWin = glk_window_open (0, 0, 0, wintype_TextBuffer, 0);
    if (glkMainWin == NULL)
        glk_exit ();
    glkStatusWin = glk_window_open (glkMainWin, winmethod_Above | winmethod_Fixed,
                                    1, wintype_TextGrid, 0);
    glk_set_window (glkStatusWin);
    glk_set_style (style_Preformatted);
    glk_set_window (glkMainWin);

    args (data->argc, data->argv);
    return 1;
}

static void
alan3_main (void)
{
    static char name[] = "game";
    static char p[] = A3OPT;
    static char *argv[] = { "arun", p, name, NULL };
    glkunix_startup_t data;

    data.argc = 3;
    data.argv = argv;
    glkunix_startup_code (&data);
    glk_main ();
}

const IFGLK_DESC ifglk_desc = {
    "Alan 3", "3.0", "a3c",
    IFE_CAP_SAVE | IFE_CAP_PICTURES | IFE_CAP_SOUND,
    alan3_probe,
    /* IFE_IN_TEXT, QUIT, RESTART, UNDO, SAVE, RESTORE */
    { NULL, NULL, "restart", "undo", "save", "restore" },
    NULL,
    alan3_main,
    NULL,
    "a3r"
};
