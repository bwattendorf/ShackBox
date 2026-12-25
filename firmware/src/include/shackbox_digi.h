/* APRS digipeater for ShackBox (shackbox-modes, crates/aprs/src/digi.rs and
 * crates/shackbox-ffi/src/digi_if.rs). Off until enabled. It is a station
 * under automatic control: it only runs while the dial frequency is inside
 * its allowed list (default 6 m and up; unknown frequency = not allowed),
 * and it repeats a frame only when the modem is free and the channel is not
 * marked busy (sbx_ax25_set_channel_busy). Integers and pointers only. */
#ifndef SHACKBOX_DIGI_H
#define SHACKBOX_DIGI_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* mode 0 fill-in (WIDE1-1 only), 1 wide-area (WIDEn-N up to max_n, usually 2);
 * call is the digipeater's own, "W1BAW-3". 0, or -1 for a bad call. */
int  sbx_digi_enable(const char *call, int mode, int max_n);
void sbx_digi_disable(void);
void sbx_digi_set_frequency(uint32_t hz);                 /* dial frequency; 0 = unknown = not allowed */
void sbx_digi_allow_clear(void);
int  sbx_digi_allow_add(uint32_t low_hz, uint32_t high_hz);   /* 0 or -1 */
int  sbx_digi_allow_hf_automatic(void);   /* add the HF segments 97.221(b) names (docs/PART97.md); off by default; 0 or -1 */
int  sbx_digi_pending(void);                               /* a frame is waiting to go out */

#ifdef __cplusplus
}
#endif
#endif
