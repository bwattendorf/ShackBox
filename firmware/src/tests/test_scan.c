/* scan.c against a made-up radio: it gets to a frequency 30 ms after it is
 * asked, and its squelch opens on the frequencies a test says */
#include "host.h"
#include "lib.h"
#include "radio.h"
#include "dials.h"
#include "input.h"
#include "keys.h"
#include "../app/scan.c"

#define LAG_MS 30

static struct {
    uint32_t hz, want, asked_at;
    int mode;
    uint32_t open_hz[4];
    int n_open;
    int never_there;                    /* the radio never reports the frequency */
    uint32_t visited[400];
    int n_visited;
} r;

static struct mem_ch mems[MEM_N];

static int get(int ch, struct mem_ch *out)
{
    *out = mems[ch];
    return mems[ch].hz != 0;
}

/* the radio's own refusals (radio_mode_ok), as cfg.ok sees them */
static int refuse_144060(int mode, uint32_t hz)
{
    return hz != 144060000u;
}

static int refuse_all(int mode, uint32_t hz)
{
    return 0;
}

static int open_at(uint32_t hz)
{
    for (int i = 0; i < r.n_open; i++)
        if (r.open_hz[i] == hz)
            return 1;
    return 0;
}

/* @ms of time, a poll every 10 ms */
static void run(struct scan *s, uint32_t *now, uint32_t ms)
{
    for (uint32_t end = *now + ms; *now < end; *now += 10) {
        uint32_t hz;
        int mode;

        if (r.want && *now - r.asked_at >= LAG_MS && !r.never_there) {
            r.hz = r.want;
            r.want = 0;
        }
        if (scan_poll(s, *now, r.hz, r.hz && open_at(r.hz), &hz, &mode)) {
            r.want = hz;
            r.mode = mode;
            r.asked_at = *now;
            if (r.n_visited < 400)
                r.visited[r.n_visited++] = hz;
        }
    }
}

static void reset(uint32_t hz)
{
    memset(&r, 0, sizeof r);
    r.hz = hz;
}

int main(void)
{
    struct scan s;
    struct scan_cfg prog = { SCAN_PROG, 144000000, 144100000, 20000, 1, RADIO_FM, 1, 0, 0 };
    uint32_t now = 1000;

    /* up from where it is, along the grid, round from the top edge to the bottom */
    reset(144040000);
    CHECK_EQ(scan_start(&s, &prog, 144040000, now), 0);
    run(&s, &now, 3000);
    CHECK(r.n_visited >= 8);
    CHECK_EQ(r.visited[0], 144060000u);
    CHECK_EQ(r.visited[1], 144080000u);
    CHECK_EQ(r.visited[2], 144100000u);
    CHECK_EQ(r.visited[3], 144000000u);          /* round */
    CHECK_EQ(r.visited[4], 144020000u);
    CHECK_EQ(r.mode, RADIO_FM);
    /* a channel takes the lag, the settling and the listening */
    CHECK(r.n_visited <= 3000 / (LAG_MS + SCAN_SETTLE_MS + SCAN_DWELL_MS) + 1);
    CHECK(r.n_visited >= 3000 / (LAG_MS + SCAN_SETTLE_MS + SCAN_DWELL_MS + 30));

    /* a signal: held there while it lasts, on SCAN_RESUME_MS after it ends */
    reset(144000000);
    r.open_hz[r.n_open++] = 144060000;
    scan_start(&s, &prog, 144000000, now);
    run(&s, &now, 3000);
    CHECK_EQ(s.state, SCAN_HOLDING);
    CHECK_EQ(r.hz, 144060000u);
    CHECK_EQ(r.visited[r.n_visited - 1], 144060000u);
    r.n_open = 0;                                /* the signal ends */
    run(&s, &now, SCAN_RESUME_MS - 50);
    CHECK_EQ(s.state, SCAN_HOLDING);             /* not yet */
    run(&s, &now, 200);
    CHECK_EQ(r.visited[r.n_visited - 1], 144080000u);
    CHECK(scan_running(&s));

    /* resume off: the scan ends on the signal */
    reset(144000000);
    prog.resume = 0;
    r.open_hz[r.n_open++] = 144040000;
    scan_start(&s, &prog, 144000000, now);
    run(&s, &now, 3000);
    CHECK(!scan_running(&s));
    CHECK_EQ(r.hz, 144040000u);
    prog.resume = 1;

    /* the squelch open as it gets there, while settling: not a signal yet
     * (the last channel's audio); open while listening: one */
    reset(144000000);
    scan_start(&s, &prog, 144000000, now);
    run(&s, &now, LAG_MS + SCAN_SETTLE_MS - 20);
    CHECK_EQ(s.state, SCAN_SETTLING);

    /* 8.33 kHz: the air band's channels, 25000 / 3 Hz apart */
    {
        struct scan_cfg air = { SCAN_PROG, 118000000, 118050000, 25000, 3, RADIO_AM, 1, 0, 0 };

        reset(118000000);
        CHECK_EQ(scan_start(&s, &air, 118000000, now), 0);
        run(&s, &now, 1000);
        CHECK_EQ(r.visited[0], 118008333u);
        CHECK_EQ(r.visited[1], 118016667u);
        CHECK_EQ(r.visited[2], 118025000u);
    }

    /* off the range: from its bottom edge */
    reset(146520000);
    scan_start(&s, &prog, 146520000, now);
    run(&s, &now, 100);
    CHECK_EQ(r.visited[0], 144000000u);

    /* a radio that never says it got there: on anyway, after SCAN_TUNE_MS */
    reset(144000000);
    r.never_there = 1;
    scan_start(&s, &prog, 144000000, now);
    run(&s, &now, SCAN_TUNE_MS + SCAN_SETTLE_MS + SCAN_DWELL_MS + 50);
    CHECK_EQ(r.n_visited, 2);

    /* a radio that refuses the channel stays where it was, with the old
     * channel's squelch open: skipped after SCAN_TUNE_MS, never listened
     * to or held (it held there, showing a refused frequency) */
    reset(144000000);
    r.never_there = 1;
    r.open_hz[r.n_open++] = 144000000;
    scan_start(&s, &prog, 144000000, now);
    run(&s, &now, SCAN_TUNE_MS + SCAN_SETTLE_MS + SCAN_DWELL_MS + 50);
    CHECK(s.state != SCAN_HOLDING);
    CHECK(s.state == SCAN_WAITING);
    CHECK_EQ(r.n_visited, 2);

    /* a radio that says nothing (0, not receiving): on anyway, as before */
    reset(0);
    r.never_there = 1;
    scan_start(&s, &prog, 144000000, now);
    run(&s, &now, SCAN_TUNE_MS + SCAN_SETTLE_MS / 2);
    CHECK_EQ(s.state, SCAN_SETTLING);
    CHECK_EQ(r.n_visited, 1);

    /* channels the radio refuses (cfg.ok) are passed over, never asked for */
    reset(144040000);
    prog.ok = refuse_144060;
    CHECK_EQ(scan_start(&s, &prog, 144040000, now), 0);
    run(&s, &now, 3000);
    CHECK(r.n_visited >= 6);
    CHECK_EQ(r.visited[0], 144080000u);
    for (int i = 0; i < r.n_visited; i++)
        CHECK(r.visited[i] != 144060000u);
    /* every channel refused: nothing to scan */
    prog.ok = refuse_all;
    CHECK_EQ(scan_start(&s, &prog, 144040000, now), -1);
    CHECK(!scan_running(&s));
    prog.ok = 0;

    /* nothing to scan */
    {
        struct scan_cfg bad = prog;

        bad.lo = bad.hi;
        CHECK_EQ(scan_start(&s, &bad, 144000000, now), -1);
        CHECK(!scan_running(&s));
        bad = prog;
        bad.num = 0;
        CHECK_EQ(scan_start(&s, &bad, 144000000, now), -1);
    }

    /* the memories: only the channels that hold one, from the one the radio
     * is on, round the end; each in its own mode */
    {
        struct scan_cfg mem = { SCAN_MEM, 0, 0, 0, 0, 0, 1, get, 0 };

        memset(mems, 0, sizeof mems);
        CHECK_EQ(scan_start(&s, &mem, 146520000, now), -1);     /* none */
        mems[0] = (struct mem_ch){ 162550000, RADIO_FM, "NOAA" };
        mems[4] = (struct mem_ch){ 7074000, RADIO_USB, "" };
        mems[50] = (struct mem_ch){ 146520000, RADIO_FM, "" };
        reset(7074000);
        CHECK_EQ(scan_start(&s, &mem, 7074000, now), 0);         /* on channel 5 */
        run(&s, &now, 1500);
        CHECK(r.n_visited >= 4);
        CHECK_EQ(r.visited[0], 146520000u);
        CHECK_EQ(r.visited[1], 162550000u);
        CHECK_EQ(r.visited[2], 7074000u);
        CHECK_EQ(r.visited[3], 146520000u);
        /* not on a channel: from the first */
        reset(145000000);
        scan_start(&s, &mem, 145000000, now);
        run(&s, &now, 100);
        CHECK_EQ(r.visited[0], 162550000u);
        CHECK_EQ(r.mode, RADIO_FM);
        /* every channel emptied while it runs: it stops */
        memset(mems, 0, sizeof mems);
        run(&s, &now, 1000);
        CHECK(!scan_running(&s));
    }

    /* what stops a running scan (#287): any key going down and the MAIN
     * dial; never the AF knob, pushed or turned: SQL is set with it */
    for (int k = 0; k < KEY_COUNT; k++) {
        CHECK_EQ(scan_stopped_by(INPUT_KEY, k, 1), k != KEY_AF_PUSH);
        CHECK_EQ(scan_stopped_by(INPUT_KEY, k, 0), 0);
    }
    CHECK_EQ(scan_stopped_by(INPUT_DIAL, DIAL_MAIN, 1), 1);
    CHECK_EQ(scan_stopped_by(INPUT_DIAL, DIAL_MAIN, -4), 1);
    CHECK_EQ(scan_stopped_by(INPUT_DIAL, DIAL_AF, 1), 0);
    CHECK_EQ(scan_stopped_by(INPUT_DIAL, DIAL_AF, -3), 0);
    CHECK_EQ(scan_stopped_by(INPUT_DIAL, DIAL_MULTI, 1), 0);
    CHECK_EQ(scan_stopped_by(INPUT_DIAL, DIAL_PBT, 1), 0);

    return check_done("test_scan");
}
