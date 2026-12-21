/* PSKReporter's UDP sender (wifi/udp_psk.h) for the simulator, which has
 * no Wi-Fi: the socket never opens, so no buffer is ever handed out and
 * nothing is sent (app/pskrep_run.c waits, as on a radio with no network). */
#include <string.h>
#include "udp_psk.h"

void udp_psk_want(int on)
{
    (void)on;
}

uint8_t *udp_psk_claim(void)
{
    return 0;
}

void udp_psk_commit(int n)
{
    (void)n;
}

uint32_t udp_psk_opened(void)
{
    return 0;
}

void udp_psk_info(struct udp_psk_info *i)
{
    memset(i, 0, sizeof *i);
}
