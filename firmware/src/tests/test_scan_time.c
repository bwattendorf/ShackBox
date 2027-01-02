/* scan_time: the sums of the console's "scan time" (app/scan_time.c): from
 * made-up readings of three tunes, the figures it must give. */
#include "host.h"
#include "scan_time.h"

static struct radio_look at(int there, int jump, int locked)
{
    struct radio_look r = { .n = 1, .there_ms = there, .jump = jump, .locked = locked };

    return r;
}

int main(void)
{
    struct scan_time t = { 0 };
    struct radio_look r;

    /* radio.hz after 7 ms, the frequency sent at 9; readings each 10 ms,
     * the second still the channel before's */
    scan_time_tune(&t);
    CHECK_EQ(scan_time_set(&t), 15);    /* nothing wrong: a reading's spacing and half */
    scan_time_hz(&t, 7);
    r = at(-1, 0, 1);
    scan_time_read(&t, 8, &r, 0, 1);    /* not there yet: counts for nothing */
    r = at(3, 0, 1);
    scan_time_read(&t, 12, &r, 0, 0);
    r = at(13, 0, 1);
    scan_time_read(&t, 22, &r, 0, 0);
    r = at(23, 0, 1);
    scan_time_read(&t, 32, &r, 1, 1);
    scan_time_end(&t);
    CHECK_EQ(t.hz_ms, 7);
    CHECK_EQ(t.sent_ms, 9);
    CHECK_EQ(t.first_ms, 12);
    CHECK_EQ(t.second_ms, 22);
    CHECK_EQ(t.wrong_ms, 13);
    CHECK_EQ(t.open_n, 3);
    CHECK_EQ(scan_time_set(&t), 34);    /* 13 + 10, and half */
    CHECK_EQ(t.lost, 0);
    CHECK_EQ(t.jump, 0);
    /* a quicker one changes no "most" */
    scan_time_tune(&t);
    scan_time_hz(&t, 2);
    r = at(5, 0, 0);
    scan_time_read(&t, 8, &r, 1, 1);
    r = at(15, 0, 1);
    scan_time_read(&t, 18, &r, 1, 1);
    scan_time_end(&t);
    CHECK_EQ(t.hz_ms, 7);
    CHECK_EQ(t.first_ms, 12);
    CHECK_EQ(t.open_n, 3);
    CHECK_EQ(t.wrong_ms, 13);
    CHECK_EQ(t.unlocked, 1);
    /* one never taken, and one reading only: another band's */
    scan_time_tune(&t);
    r = at(1, 1, 1);
    scan_time_read(&t, 50, &r, 0, 1);   /* open, but not for it */
    scan_time_end(&t);
    CHECK_EQ(t.tunes, 3);
    CHECK_EQ(t.taken, 2);
    CHECK_EQ(t.lost, 1);
    CHECK_EQ(t.first_ms, 50);
    CHECK_EQ(t.open_n, 3);
    CHECK_EQ(t.jump, 1);
    return check_done("test_scan_time");
}
