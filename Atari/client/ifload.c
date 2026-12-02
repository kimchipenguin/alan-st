/*
 * ifload.c - see ifload.h.
 */

#include <ldg.h>
#include <mint/cookie.h>
#include <stddef.h>

#include "ifload.h"

/*
 * The loader ldg_open() uses without a manager (not in ldg.h).  Used even
 * with the LDG manager present: an engine is never shared.
 */
LDG *ldg_load (int apid, const char *path);
int ldg_unload (LDG *ldg);

const char *
ife_cpu_folder (void)
{
#ifdef __mcoldfire__
    return "V4E";
#else
    long cpu = 0;

    if (Getcookie (0x5f435055L /* _CPU */, &cpu) != C_FOUND)
        cpu = 0;
    return cpu >= 20 ? "020" : "000";
#endif
}

int
ife_load (IFE_PLUGIN *plugin, const char *path)
{
    const IFE_ENGINE *(*get) (void);
    LDG *ldg = ldg_load (0, path);

    plugin->library = NULL;
    plugin->engine = NULL;
    if (!ldg)
        return 0;
    get = (const IFE_ENGINE *(*) (void)) ldg_find ("ife_engine", ldg);
    if (get)
        plugin->engine = get ();
    if (!plugin->engine || plugin->engine->version != IFE_VERSION
        || plugin->engine->size < (int32_t) sizeof (IFE_ENGINE))
        {
            plugin->engine = NULL;
            ldg_unload (ldg);
            return 0;
        }
    plugin->library = ldg;
    return 1;
}

void
ife_unload (IFE_PLUGIN *plugin)
{
    if (plugin->library)
        ldg_unload (plugin->library);
    plugin->library = NULL;
    plugin->engine = NULL;
}
