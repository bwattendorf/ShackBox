/* The logbook's time rule (app/qso_time.c, qso_time_pick): GPS first, then
 * network time, then the held last-good time of this power-on for 12 hours
 * at most, else "none" for the operator to type. Driven here with canned
 * inputs: no GPS, no clock, no SNTP, no FreeRTOS. Calls and times made up. */
#include <stdio.h>
#include <string.h>
#include "rtos.h"
#include "../app/qso_time.c"

/* stubs so qso_time.c links (qso_time_now's glue is not exercised here) */
struct gps_state gps;
uint32_t qso_net_time(uint32_t now_ms) { (void)now_ms; return 0; }

int main(void)
{
    struct qso_time_hold h;
    uint32_t d, t;
    char s;
    uint32_t u1 = timeset_unix_of(2026, 11, 2, 18, 5, 22);   /* a made-up contact time */
    uint32_t u2 = timeset_unix_of(2026, 11, 2, 19, 0, 0);

    CHECK(u1 != 0 && u2 != 0);

    /* G: GPS current -> source G, the GPS time, hold remembered */
    memset(&h, 0, sizeof h);
    CHECK_EQ(qso_time_pick(1, u1, 0, 0, 100000, &h, &d, &t, &s), 1);
    CHECK_EQ(d, 20261102);
    CHECK_EQ(t, 180522);
    CHECK_EQ(s, 'G');
    CHECK(h.valid && h.unix_s == u1 && h.at_ms == 100000);

    /* N: no GPS, network time -> source N, the network time, hold remembered */
    CHECK_EQ(qso_time_pick(0, 0, 1, u2, 200000, &h, &d, &t, &s), 1);
    CHECK_EQ(d, 20261102);
    CHECK_EQ(t, 190000);
    CHECK_EQ(s, 'N');
    CHECK(h.valid && h.unix_s == u2 && h.at_ms == 200000);

    /* G wins over N when both are current */
    CHECK_EQ(qso_time_pick(1, u1, 1, u2, 250000, &h, &d, &t, &s), 1);
    CHECK_EQ(s, 'G');
    CHECK_EQ(t, 180522);

    /* H: both gone, within 12 h of the last fix -> source H, carried on by
     * the tick. Last fix was u1 at 100000. */
    memset(&h, 0, sizeof h);
    (void)qso_time_pick(1, u1, 0, 0, 100000, &h, &d, &t, &s);     /* fix at 100000 */
    CHECK_EQ(qso_time_pick(0, 0, 0, 0, 100000 + 90 * 1000, &h, &d, &t, &s), 1);
    CHECK_EQ(s, 'H');
    CHECK_EQ(t, 180522 + 130);     /* +90 s = 18:06:52 */
    CHECK_EQ(d, 20261102);
    /* the hold's base is unchanged by a held read */
    CHECK(h.unix_s == u1 && h.at_ms == 100000);

    /* H right up to the 12 h edge, then M past it */
    CHECK_EQ(qso_time_pick(0, 0, 0, 0, 100000 + (QSO_TIME_HOLD_MS - 1000), &h, &d, &t, &s), 1);
    CHECK_EQ(s, 'H');
    CHECK_EQ(qso_time_pick(0, 0, 0, 0, 100000 + QSO_TIME_HOLD_MS, &h, &d, &t, &s), 0);
    CHECK_EQ(s, 'M');

    /* M: no GPS, no network, nothing held -> source M, no time */
    memset(&h, 0, sizeof h);
    CHECK_EQ(qso_time_pick(0, 0, 0, 0, 500000, &h, &d, &t, &s), 0);
    CHECK_EQ(s, 'M');
    CHECK_EQ(d, 0);
    CHECK_EQ(t, 0);

    /* a held read does not update the base, so a later real fix is from the
     * fix, not the carried time */
    memset(&h, 0, sizeof h);
    (void)qso_time_pick(1, u1, 0, 0, 1000, &h, &d, &t, &s);
    (void)qso_time_pick(0, 0, 0, 0, 1000 + 60000, &h, &d, &t, &s);   /* H */
    CHECK_EQ(qso_time_pick(1, u2, 0, 0, 1000 + 120000, &h, &d, &t, &s), 1);
    CHECK_EQ(s, 'G');
    CHECK_EQ(t, 190000);
    CHECK(h.unix_s == u2 && h.at_ms == 1000 + 120000);

    {   /* the glue: nothing known, then the clock chip's (H: "check time"), then the GPS's */
        extern struct utc_now utc_stub;

        CHECK_EQ(qso_time_now(&d, &t, &s), 0);
        CHECK_EQ(s, 'M');
        utc_stub.src = UTC_CHIP_RAW;            /* a time of no known zone never stamps a contact */
        utc_stub.unix_s = u1;
        CHECK_EQ(qso_time_now(&d, &t, &s), 0);
        CHECK_EQ(s, 'M');
        CHECK_EQ(d, 0);
        utc_stub.src = UTC_CHIP;
        CHECK_EQ(qso_time_now(&d, &t, &s), 1);
        CHECK_EQ(s, 'H');
        CHECK_EQ(d, 20261102);
        CHECK_EQ(t, 180522);
        utc_stub.src = UTC_PC;                  /* the PC's, over USB: "check time" too */
        utc_stub.unix_s = u2;
        CHECK_EQ(qso_time_now(&d, &t, &s), 1);
        CHECK_EQ(s, 'H');
        CHECK_EQ(t, 190000);
        utc_stub.src = UTC_CHIP;
        utc_stub.unix_s = u1;
        gps.on = gps.time_ok = 1;
        gps.year = 2026, gps.month = 11, gps.day = 2, gps.hh = 19;
        gps.rmc_ms = host_rtos_ticks;
        CHECK_EQ(qso_time_now(&d, &t, &s), 1);
        CHECK_EQ(s, 'G');
        CHECK_EQ(t, 190000);
    }
    return check_done("test_qso_time");
}
