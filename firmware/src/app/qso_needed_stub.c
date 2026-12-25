/* The weak stub for the entry card's "needed" line (qso_needed.h): it
 * returns an empty line until the NEEDED engine (cloud/b4-log-needed) lands
 * with its own strong definition, which wins at link. Keeping it weak means
 * the entry card builds and the card draws with no fourth line until then,
 * and nothing has to change in the card when the engine arrives. */
#include "qso_needed.h"

__attribute__((weak))
int qso_needed_line(const struct sbx_logj_entry *e, char *out, int cap)
{
    (void)e;
    if (cap > 0)
        out[0] = 0;
    return 0;
}
