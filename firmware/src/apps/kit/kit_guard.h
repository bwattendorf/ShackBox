/* What a card app that holds a secret for a moment has to look at besides
 * its own screens (kit_guard.c): the key pressed, the card taken out, and
 * today's date with how good it is. Reads only: nothing here keys, tunes
 * or sets anything. */
#ifndef KIT_GUARD_H
#define KIT_GUARD_H

#include <stdint.h>

int kit_guard_mic(void);                /* any task: 1 while the microphone's key is held */
int kit_guard_card_in(void);            /* the remote task: 1 the card is in its slot (0 takes a second to say) */

/* today's date in UTC, for a rule that must be right (a certificate's
 * dates): docs/LOGGING_DESIGN.md C1.5 */
enum kit_date_src {
    KIT_DATE_NONE,                      /* no time at all */
    KIT_DATE_CHECK,                     /* ShackBox's when it started the app: it may be the clock
                                           chip's, which is never good enough to refuse by */
    KIT_DATE_HELD,                      /* the GPS's of this app's run, 12 hours old at most */
    KIT_DATE_GPS                        /* the GPS's, now */
};
struct kit_date { uint16_t y; uint8_t m, d; };
/* the gui task: the date into @out (all 0 when none) and where it is from */
enum kit_date_src kit_date(struct kit_date *out);

/* the gui task: LOG SEND's switches on the card are as this radio's operator
 * set them (@on 1), or do not count (settings.h logsend_set; its one byte) */
void kit_logsend_set(int on);

/* the gui task: the same clock in Unix seconds, 0 none */
uint32_t kit_utc(void);

/* the rule, for the host tests: @src the page's clock's (rx_clock.h RX_T_*)
 * and @gps_age_ms since the GPS was last heard (UINT32_MAX never) */
enum kit_date_src kit_date_good(int src, uint32_t gps_age_ms);
#define KIT_DATE_HOLD_MS (12u * 60u * 60u * 1000u)      /* as QSO_TIME_HOLD_MS */

#endif
