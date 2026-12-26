/* The Wi-Fi module's network processor: its power, and the SimpleLink
 * host driver's port (nwp.c). The Wi-Fi task (wifi.c) only. */
#ifndef NWP_H
#define NWP_H

#include <stdint.h>

void nwp_power(int on);                 /* the module's supply and reset, as stock */
void nwp_poll(void);                    /* while idle: the NWP's messages, the driver's work */
int nwp_irq_line(void);                 /* the IRQ line now (for the console) */
void nwp_wait(uint32_t ms);             /* the Wi-Fi task: asleep until the NWP or nwp_wake */
void nwp_wake(void);                    /* any task: the Wi-Fi task has work */

/* sl_Start, but not waiting forever: the driver started without blocking
 * (an init callback), then its init-complete waited for @ms at most. The
 * role (>= 0), the driver's error, or NWP_START_TIMEOUT if the module said
 * nothing in time (with sl_Start(0, 0, 0) the driver would wait for ever:
 * a module stuck from before kept the Wi-Fi task there, silent). */
int nwp_start(uint32_t ms);
#define NWP_START_TIMEOUT (-30000)
#define NWP_START_MS      10000         /* stock's module starts in about 1 s */

/* @n random bytes from the NWP's true random number generator (TI's
 * SL_NETUTIL_TRUE_RANDOM), 4 at a time: 0, or -1 (an error or a short
 * answer: @out is then not to be used). The module started; the Wi-Fi task
 * only. The web page's logins and keys (web.c), and wifi_random(). */
int nwp_random(uint8_t *out, int n);

#endif
