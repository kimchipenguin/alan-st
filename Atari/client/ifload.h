/*
 * ifload.h - the app side: loading an interpreter engine (an LDG that
 * exports ife_engine()).  Knows nothing of any particular engine.
 */

#ifndef IFLOAD_H
#define IFLOAD_H

#include "ifengine.h"

typedef struct
{
    void *library;              /* the LDG */
    const IFE_ENGINE *engine;
} IFE_PLUGIN;

/* "000", "020" or "V4E": this machine's folder below ENGINES */
const char *ife_cpu_folder (void);

/*
 * Load a private copy of the engine at path.  Returns 0 when it can't be
 * loaded or isn't an engine of this interface version.
 */
int ife_load (IFE_PLUGIN *plugin, const char *path);

/* Unload; the engine's table is gone after this. */
void ife_unload (IFE_PLUGIN *plugin);

#endif
