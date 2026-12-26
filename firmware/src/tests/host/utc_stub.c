/* app/utc_clock.c stood in for, for the host tests of its callers: what
 * the test puts into utc_stub is "UTC now" (all 0: none) */
#include "utc_clock.h"

struct utc_now utc_stub;

enum utc_src utc_clock_get(struct utc_now *o)
{
    *o = utc_stub;
    return o->src;
}

uint32_t utc_clock_unix(void)
{
    return utc_stub.src >= UTC_CHIP ? utc_stub.unix_s : 0;
}
