/* The Wi-Fi module's network processor: its power, and the SimpleLink
 * host driver's port (nwp.c). The Wi-Fi task (wifi.c) only. */
#ifndef NWP_H
#define NWP_H

#include <stdint.h>

void nwp_power(int on);                 /* the module's supply and reset, as stock */
void nwp_poll(void);                    /* while idle: the NWP's messages, the driver's work */
int nwp_irq_line(void);                 /* the IRQ line now (for the console) */
void nwp_wait(uint32_t ms);             /* the Wi-Fi task: asleep until the NWP or nwp_wake */
void nwp_wake(void);
/* What came after the driver last wrote (its pattern before each message it
 * reads): for the log when it says the sync is lost (error 3) */
struct nwp_sync {
    uint32_t start, last, gap;          /* ms: the pattern sent, the last read, the longest time between two */
    uint32_t reads, bytes;              /* bytes: those in head */
    uint8_t head[24];                   /* the first bytes read */
    uint8_t seen[8];                    /* the last bytes read, the newest last */
};
const struct nwp_sync *nwp_sync(int older);     /* @older: the one before the last */                    /* any task: the Wi-Fi task has work */

/* sl_Start, but not waiting forever: the driver started without blocking
 * (an init callback), then its init-complete waited for @ms at most. The
 * role (>= 0), the driver's error, or NWP_START_TIMEOUT if the module said
 * nothing in time (with sl_Start(0, 0, 0) the driver would wait for ever:
 * a module stuck from before kept the Wi-Fi task there, silent). */
int nwp_start(uint32_t ms);
#define NWP_START_TIMEOUT (-30000)
/* After its init-complete the module is left alone this long. It is not ready
 * for a run of commands yet: in 17 of 29 starts one of the first dozen, 5 to
 * 10 ms after it, was never answered, the module's line high and one stale
 * word read for the driver's 500 ms, then "module error 3" and a restart
 * (issue #135). With 300 ms none did [radio, 2026-12-30] */
#define NWP_SETTLE_MS     300
#define NWP_START_MS      10000         /* stock's module starts in about 1 s */

/* From program to program without a stop (nwp_pass.c, nwp_note.h). All
 * sockets closed first: the next program knows none of them.
 * nwp_pass_on: 1, the module runs on, its note left, and this program is
 * done with it; 0, it is not in a state for that: stop it as ever.
 * nwp_take_over: 1, the program before handed it on and it answers: as
 * after nwp_start, but still joined; 0, none, or no good: nwp_power(1) and
 * nwp_start as ever. */
int nwp_pass_on(void);
int nwp_take_over(void);
/* nwp.c for nwp_pass.c */
void nwp_power_kept(void);
void nwp_power_lost(void);
void nwp_limit(uint32_t ms);            /* no wait for the module longer than @ms; 0: as ever */

/* @n random bytes from the NWP's true random number generator (TI's
 * SL_NETUTIL_TRUE_RANDOM), 4 at a time: 0, or -1 (an error or a short
 * answer: @out is then not to be used). The module started; the Wi-Fi task
 * only. The web page's logins and keys (web.c), and wifi_random(). */
int nwp_random(uint8_t *out, int n);

#endif
