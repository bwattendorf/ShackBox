/* LOG SEND without its certificate page: "Nothing serves in an app"
 * (docs/APP_PLATFORM.md), and wifi/cert_web.c does. That page is built and
 * tested (tests/test_cert_web.c); until the rule has an exception for it, the
 * app links these instead, and says that the page is not in this version.
 * Weak: the simulator's own (sim/fake_cert_web.c) replace them.
 * To have the page: apps/pages.mk LOGSEND_WEB. */
#include "cert_web.h"

#define ABSENT __attribute__((weak))

ABSENT enum cert_web_why cert_web_why(void) { return CERT_WEB_ABSENT; }
ABSENT void cert_web_open(void) {}
ABSENT void cert_web_close(void) {}
ABSENT uint32_t cert_web_secs(void) { return 0; }
ABSENT int cert_web_up(void) { return 0; }
ABSENT uint32_t cert_web_ip(void) { return 0; }
ABSENT int cert_web_held(uint32_t *len, uint32_t *ip) { (void)len, (void)ip; return 0; }
ABSENT uint32_t cert_web_take(uint8_t *out, uint32_t size) { (void)out, (void)size; return 0; }
