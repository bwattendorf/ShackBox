/* Scanning a card app's channels (apps/kit/kit_scan.c): every channel in
 * turn, staying where something is heard, off when the operator tunes. */
#include "host.h"
#include "kit_scan.h"

static struct kit_scan s = { .dwell_ms = 2000, .hold_ms = 5000 };
static int here;                        /* where the radio is */

/* @ms of it from @t, @busy or not; the channels gone to, as digits */
static uint32_t run(uint32_t t, int ms, int busy, int n, int *moves)
{
    for (int i = 0; i < ms; i += 100, t += 100) {
        int to = kit_scan_turn(&s, n, here, busy, t);

        if (to >= 0) {
            here = to;
            *moves = *moves * 10 + to;
        }
    }
    return t;
}

int main(void)
{
    int m = 0;
    uint32_t t = 0xFFFFF000u;           /* across the clock's wrap */

    CHECK_EQ(kit_scan_turn(&s, 3, 0, 1, t), -1);        /* off: nothing */
    here = 1;
    kit_scan_start(&s, 1, t);
    t = run(t, 8100, 0, 3, &m);
    CHECK_EQ(m, 2012);                  /* round and round, 2 s each */

    /* heard: it stays, also through short pauses, and goes on 5 s after */
    m = 0;
    t = run(t, 9000, 1, 3, &m);
    t = run(t, 4000, 0, 3, &m);
    t = run(t, 500, 1, 3, &m);
    t = run(t, 4900, 0, 3, &m);
    CHECK_EQ(m, 0);
    CHECK_EQ(here, 2);
    t = run(t, 300, 0, 3, &m);
    CHECK_EQ(here, 0);
    CHECK_EQ(s.heard, 0);

    /* the radio takes a moment to get there: no end of the scan */
    CHECK_EQ(kit_scan_turn(&s, 3, 2, 0, t), -1);
    CHECK_EQ(s.on, 1);
    /* tuned away by hand: the scan ends and does not pull it back */
    here = -1;
    m = 0;
    t = run(t, 9000, 0, 3, &m);
    CHECK_EQ(s.on, 0);
    CHECK_EQ(here, -1);

    here = 0;
    kit_scan_start(&s, 0, t);
    kit_scan_stop(&s);
    run(t, 9000, 0, 3, &m);
    CHECK_EQ(here, 0);

    /* channels left out: passed over, one left stays on itself (#255) */
    CHECK_EQ(kit_scan_next(3, 0, 0), 1);
    CHECK_EQ(kit_scan_next(3, 2, 0), 0);
    CHECK_EQ(kit_scan_next(3, 0, 2), 2);
    CHECK_EQ(kit_scan_next(3, 2, 1), 1);
    CHECK_EQ(kit_scan_next(3, 1, 5), 1);
    CHECK_EQ(kit_scan_next(3, 0, 5), 1);
    return check_done("test_kit_scan");
}
