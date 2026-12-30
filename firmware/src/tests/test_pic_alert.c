/* app/pic_alert.c: when a D-STAR picture coming in is shown and heard */
#include <string.h>
#include "host.h"
#include "../app/pic_alert.c"

static struct pa_state s;
static struct pa_in in;
static uint32_t now;

static int at(uint32_t ms)
{
    now += ms;
    return pa_step(&s, &in, now);
}

static void start(void)
{
    memset(&s, 0, sizeof s);
    memset(&in, 0, sizeof in);
    now = 0xFFFFF000u;                  /* the clock turns over meanwhile */
    CHECK_EQ(at(20), PA_QUIET);
    CHECK(!s.box && !s.mark);
}

static void begin(int all)
{
    in.id++;
    in.on = 1;
    in.got = 1;
    in.all = all;
}

int main(void)
{
    /* one comes in, whole: one sound at either end, the mark until looked at */
    start();
    begin(80);
    CHECK_EQ(at(20), PA_BEGUN);
    CHECK(s.box && s.mark);
    for (in.got = 2; in.got < 80; in.got++)
        CHECK_EQ(at(100), PA_QUIET);
    CHECK(s.box);
    in.on = 0;
    CHECK_EQ(at(20), PA_WHOLE);
    CHECK_EQ(at(PA_STAY_MS - 20), PA_QUIET);
    CHECK(s.box);
    CHECK_EQ(at(20), PA_QUIET);
    CHECK(!s.box && s.mark);
    CHECK_EQ(at(3600000), PA_QUIET);
    CHECK(s.mark);
    in.page = 1;
    CHECK_EQ(at(20), PA_QUIET);
    in.page = 0;
    CHECK_EQ(at(20), PA_QUIET);
    CHECK(!s.box && !s.mark);

    /* the rest of it at once after its end, with parts missing: one
     * beginning heard, both ends */
    start();
    begin(300);
    CHECK_EQ(at(20), PA_BEGUN);
    in.on = 0;
    CHECK_EQ(at(1000), PA_PARTS);
    begin(300);
    CHECK_EQ(at(1000), PA_QUIET);
    CHECK(s.box);
    in.on = 0;
    in.got = 300;
    CHECK_EQ(at(1000), PA_WHOLE);
    begin(300);
    CHECK_EQ(at(PA_GAP_MS), PA_BEGUN);

    /* closed by hand: this one's not again, the mark stays; the next one's is */
    pa_shut(&s);
    CHECK_EQ(at(20), PA_QUIET);
    CHECK(!s.box && s.mark);
    in.on = 0;
    CHECK_EQ(at(20), PA_PARTS);
    CHECK(!s.box);
    begin(80);
    CHECK_EQ(at(PA_GAP_MS), PA_BEGUN);
    CHECK(s.box);

    /* begun and over between two turns: its end alone */
    start();
    begin(80);
    in.on = 0;
    in.got = 80;
    CHECK_EQ(at(20), PA_WHOLE);
    CHECK(s.box && s.mark);

    /* on the page itself: heard, not shown */
    start();
    in.page = 1;
    begin(80);
    CHECK_EQ(at(20), PA_BEGUN);
    CHECK(!s.box && !s.mark);
    in.page = 0;                        /* left meanwhile: seen */
    CHECK_EQ(at(20), PA_QUIET);
    CHECK(!s.box && !s.mark);

    /* NO BEEP: shown only; while sending no sound; OFF: nothing, and what
     * came meanwhile is no news when it is ON again */
    start();
    in.no_beep = 1;
    begin(80);
    CHECK_EQ(at(20), PA_QUIET);
    CHECK(s.box && s.mark);
    in.no_beep = 0;
    in.sending = 1;
    in.on = 0;
    CHECK_EQ(at(20), PA_QUIET);
    in.sending = 0;
    in.off = 1;
    CHECK_EQ(at(20), PA_QUIET);
    CHECK(!s.box && !s.mark);
    begin(80);
    CHECK_EQ(at(PA_GAP_MS), PA_QUIET);
    in.off = 0;
    CHECK_EQ(at(20), PA_QUIET);
    CHECK(!s.box && !s.mark);
    return check_done("test_pic_alert");
}
