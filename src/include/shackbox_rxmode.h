/* The receivers' shared work area (shackbox-modes,
 * crates/shackbox-ffi/src/rxmode_if.rs). FT8, FT4 and WSPR receive each
 * need most of a megabyte, JT65 and JT9 about 900 and 800 kB, the VARA
 * monitor about 235 kB, Olivia receive 74 kB, and only one runs at a time, so they share one
 * static area as large as the largest
 * (WSPR's), not the sum. The mode detector (shackbox_detect.h, 262 kB)
 * lives there too: it runs only while none of the others does, and its
 * user should let go as soon as one of them is wanted.
 *
 * Claim it for a mode before using that mode's receiver, release it after.
 * While one mode holds it, a claim for another fails (SBX_RXMODE_BUSY)
 * and changes nothing, and the other modes' receive functions do nothing
 * (their start and finish return -1). A claim gives the mode a new
 * receiver; claiming the mode that already holds it is a no-op.
 *
 * Claim, use and release from the same task (the mode's own), so the area
 * is never released while a call into its receiver is running. The holder
 * is kept atomically: of two tasks claiming at once, one wins. */
#ifndef SHACKBOX_RXMODE_H
#define SHACKBOX_RXMODE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_RXMODE_NONE  0
#define SBX_RXMODE_FT8   1
#define SBX_RXMODE_FT4   2
#define SBX_RXMODE_WSPR  3
#define SBX_RXMODE_VARA  4             /* the VARA monitor (shackbox_vara_rx.h) */
#define SBX_RXMODE_DETECT 5            /* the mode detector (shackbox_detect.h) */
#define SBX_RXMODE_JT65  6             /* JT65 receive (shackbox_jt65.h) */
#define SBX_RXMODE_JT9   7             /* JT9 receive (shackbox_jt9.h) */
#define SBX_RXMODE_OLIVIA 8            /* Olivia receive (shackbox_olivia.h); its transmit needs no claim */

#define SBX_RXMODE_BUSY  (-1)          /* another mode holds it (claim); not held by this mode (release) */
#define SBX_RXMODE_BAD   (-2)          /* not a mode */

int      sbx_rxmode_claim(int mode);     /* 0, BUSY or BAD */
int      sbx_rxmode_release(int mode);   /* 0, BUSY or BAD */
int      sbx_rxmode_owner(void);         /* the mode holding it, NONE */
uint32_t sbx_rxmode_bytes(void);         /* the area's size */

#ifdef __cplusplus
}
#endif
#endif
