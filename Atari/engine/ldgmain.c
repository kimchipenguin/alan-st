/*
 * ldgmain.c - AdvSys as an LDG: one function, ife_engine().  Not shared:
 * every load is a private copy (the interpreter has global state).
 *
 * main() ends as soon as ldg_init() returns; the engine then runs as part of
 * the app, so nothing here may rely on what the C library set up at start.
 */

#include <ldg.h>
#include <stddef.h>

#include "ifengine.h"

#ifndef LDG_DESC
#define LDG_DESC "adventure interpreter engine"
#endif

static PROC functions[] = {
    { "ife_engine", "const IFE_ENGINE *ife_engine(void)", ife_engine }
};

static LDGLIB library = {
    0x0001, 1, functions,
    LDG_DESC,
    LDG_NOT_SHARED, NULL, 0
};

int
main (void)
{
    ldg_init (&library);
    return 0;
}
