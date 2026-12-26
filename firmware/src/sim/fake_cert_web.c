/* The simulator's stand-in for LOG SEND's certificate page (wifi/cert_web.h):
 * no network; the screens only. Not in this version, as in the radio's build, until
 * cert_web_sim() (the console's "logsend demo f" and "logsend demo r"). */
#if !SIM
#error "sim/fake_cert_web.c is the simulator's: never in a radio build"
#endif
#include <string.h>
#include "cert_web.h"

static int there, open, came;

void cert_web_sim(int file)
{
    there = 1;
    came = file;
}

enum cert_web_why cert_web_why(void) { return there ? CERT_WEB_READY : CERT_WEB_ABSENT; }
void cert_web_open(void) { open = 1; }
void cert_web_close(void) { open = came = 0; }
uint32_t cert_web_secs(void) { return open && !came ? 287 : 0; }
int cert_web_up(void) { return open; }
uint32_t cert_web_ip(void) { return 0xC0A80132u; }

int cert_web_held(uint32_t *len, uint32_t *ip)
{
    if (!open || !came)
        return 0;
    if (len)
        *len = 2614;
    if (ip)
        *ip = 0xC0A80117u;
    return 1;
}

uint32_t cert_web_take(uint8_t *out, uint32_t size)
{
    static const char good[] = "SBXFAKEP12 made-up certificate, sim only";
    uint32_t n = cert_web_held(0, 0) && size >= sizeof good ? sizeof good - 1 : 0;

    memcpy(out, good, n);
    cert_web_close();
    return n;
}
