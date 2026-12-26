/* app/hs_net.c as a unit of its own on the host's FreeRTOS, for
 * tests/test_hs_e2e.c (which has app/hotspot.c in its own) */
#include "host.h"
#include "rtos.h"
#include "../../app/hs_net.c"

int hs_net_unit_crypt(int link)         /* what @link's P25 stream said: 1 encrypted, 0 clear, -1 not yet */
{
    return nm->k[link].rg.crypt;
}
