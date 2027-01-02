/* Network time as the radio runs it: app/qso_ntp.c's poll, wifi/udp_ntp.c's
 * exchange on a pretended Wi-Fi chip and server (host/ntp_host.c), and the
 * rule that takes the answer (rtos/ontime.c):
 *
 * - OFF, or no server chosen: no packet, no name looked up, no time;
 * - a good answer: the true time within the error it is said to have, on ways
 *   there and back as unequal as they come;
 * - a wrong origin, address, port, length, mode or version, a server not in
 *   step, an absurd date, a second answer, a late one: no time of it;
 * - how often it asks: hourly; 30 s doubled to an hour without an answer;
 *   never 2 within 16 s, never over 12 an hour whatever is switched; RATE asks
 *   half as often, DENY and RSTR end it;
 * - Wi-Fi gone, OFF, or another server while an answer is awaited;
 * - the tick's count coming round meanwhile; a day off the GPS's time. */
#include <stdio.h>
#include "rtos.h"
#include "host.h"
#include "ntp_host.h"
#include "udp_ntp.h"
#include "../app/qso_ntp.c"

#define MIN 60000u
#define H   (60u * MIN)

/* a power-on: RAM gone, nothing chosen */
static void power_on(void)
{
    udp_ntp_cancel();
    udp_ntp_poll(0);
    CHECK_EQ(nh_open, 0);               /* no socket stays */
    ontime_net_clear();
    memset(&live, 0, sizeof live);
    memset(refused, 0, sizeof refused);
    memset(slowed, 0, sizeof slowed);
    last_why = slowed_by = waiting = begun = hour_n = 0;
    host_rtos_ticks = 5000;
    nh_utc0 = 1800000000123LL;
    nh_reset();
}

static void on(void) { CHECK_EQ(qso_ntp_set(1, "time.example.org"), 0); }

static int why(void)
{
    struct qso_ntp_status s;

    qso_ntp_status(&s);
    return s.why;
}

static enum ontime_src src(void)
{
    struct ontime o;

    return ontime_get(&o);
}

/* the time is right to the error it gives: that error */
static uint32_t right(void)
{
    struct ontime o;
    int64_t d;

    CHECK_EQ(ontime_get(&o), ONTIME_NET);
    d = o.unix_ms - nh_truth();
    CHECK((d < 0 ? -d : d) <= (int64_t)o.err_ms);
    return o.err_ms;
}

static void test_off(void)
{
    struct qso_ntp_status s;

    power_on();                         /* as it comes */
    nh_run(10 * MIN);
    CHECK_EQ(qso_ntp_set(1, 0), 0);     /* ON, no server chosen: none of ours is taken */
    nh_run(10 * MIN);
    qso_ntp_status(&s);
    CHECK(s.on && !s.server[0] && !s.have);
    CHECK_EQ(qso_ntp_set(0, "time.example.org"), 0);    /* chosen, OFF */
    nh_run(10 * MIN);
    CHECK_EQ(nh_looked, 0);
    CHECK_EQ(nh_sent, 0);
    CHECK_EQ(src(), ONTIME_NONE);
    CHECK_EQ(qso_net_time(host_rtos_ticks), 0u);
    nh_ready = 0;                       /* the settings not read yet: not asked */
    on();
    nh_run(MIN);
    CHECK_EQ(nh_sent, 0);
    /* a damaged byte is OFF */
    nh_ready = 1;
    {
        struct settings w;

        settings_read(0, &w, sizeof w);
        CHECK_EQ(w.ntp_on, NTP_SAVED_ON);
    }
}

static void test_names(void)
{
    struct qso_ntp_status s;
    char n[80];

    power_on();
    CHECK_EQ(qso_ntp_set(1, "Time.Example.ORG"), 0);
    qso_ntp_status(&s);
    CHECK_STR(s.server, "time.example.org");
    CHECK_EQ(qso_ntp_set(1, ""), -1);
    CHECK_EQ(qso_ntp_set(1, "two words"), -1);
    CHECK_EQ(qso_ntp_set(1, "a/b"), -1);
    memset(n, 'a', sizeof n);
    n[63] = 0;
    CHECK_EQ(qso_ntp_set(1, n), -1);
    qso_ntp_status(&s);
    CHECK_STR(s.server, "time.example.org");    /* nothing changed */
    n[62] = 0;
    CHECK_EQ(qso_ntp_set(1, n), 0);
    qso_ntp_status(&s);
    CHECK_STR(s.server, n);
    nh_run(1000);
    CHECK_STR(nh_name, n);
    for (int i = 0; qso_ntp_listed(i); i++) {
        CHECK_EQ(qso_ntp_set(0, qso_ntp_listed(i)), 0);
    }
    CHECK(!qso_ntp_listed(4) && !qso_ntp_listed(-1));
    /* the operators who allow it (docs/SERVICES.md), and no other: a new one is looked up first */
    CHECK_STR(qso_ntp_listed(0), "time.nist.gov");
    CHECK_STR(qso_ntp_listed(1), "time.cloudflare.com");
    CHECK_STR(qso_ntp_listed(2), "ntp.se");
    CHECK_STR(qso_ntp_listed(3), "ntp.nict.jp");
    /* an address in numbers: no name looked up */
    power_on();
    CHECK_EQ(qso_ntp_set(1, "10.1.2.3"), 0);
    nh_run(1000);
    CHECK_EQ(nh_looked, 0);
    CHECK_EQ(nh_sent, 1);
    right();
}

static void test_good(void)
{
    struct qso_ntp_status s;

    power_on();
    on();
    nh_run(1000);
    CHECK_EQ(nh_sent, 1);
    CHECK_EQ(nh_bad_sent, 0);
    CHECK_STR(nh_name, "time.example.org");
    CHECK(right() <= 20 + 5 + 3 + 2 + 5);       /* half the way, the server's 8, the step, a turn */
    CHECK_EQ(qso_net_time(host_rtos_ticks), (uint32_t)(nh_truth() / 1000));
    qso_ntp_status(&s);
    CHECK(s.on && s.have && s.slots && s.why == QSO_NTP_WHY_NONE && s.age_s <= 1);
    /* one an hour, all day */
    nh_run(24 * H);
    CHECK_EQ(nh_sent, 24);                      /* an hour and a poll's 0.2 s apart */
    CHECK_EQ(nh_looked, 24);                    /* the name anew each time */
    for (int i = 1; i < nh_sent; i++)
        CHECK(nh_sent_at[i] - nh_sent_at[i - 1] >= H);
    CHECK_EQ(nh_open, 0);
}

/* the error bound holds however the way is shared out */
static void test_bound(void)
{
    static const uint32_t ms[][3] = { { 0, 0, 0 }, { 300, 0, 0 }, { 0, 300, 0 }, { 190, 190, 0 }, { 5, 380, 40 },
                                      { 380, 5, 900 }, { 1, 2, 2000 } };

    for (unsigned i = 0; i < sizeof ms / sizeof ms[0]; i++) {
        power_on();
        nh_there = ms[i][0], nh_back = ms[i][1], nh_held = ms[i][2];
        on();
        nh_run(4000);
        if (live.err_ms <= ONTIME_SLOT_ERR_MS)
            right();
        else
            CHECK_EQ(src(), ONTIME_NONE);
        CHECK(live.have && live.err_ms >= (nh_there + nh_back) / 2);
    }
    /* too slow for the slots: asked twice more, 5 minutes apart, then hourly */
    power_on();
    nh_there = 30, nh_back = 600;
    on();
    nh_run(4 * MIN);
    CHECK_EQ(nh_sent, 1);
    CHECK_EQ(src(), ONTIME_NONE);
    CHECK(qso_net_time(host_rtos_ticks) != 0);  /* the clocks and the logbook have it */
    nh_run(50 * MIN);
    CHECK_EQ(nh_sent, 3);
    nh_back = 30;
    nh_run(20 * MIN);
    CHECK_EQ(nh_sent, 4);
    right();
}

static void no_time_of(enum nh_how how, int is_why)
{
    power_on();
    nh_how = how;
    on();
    nh_run(5000);
    CHECK_EQ(nh_sent, 1);
    CHECK_EQ(src(), ONTIME_NONE);
    CHECK_EQ(qso_net_time(host_rtos_ticks), 0u);
    CHECK_EQ(why(), is_why);
    CHECK_EQ(nh_open, 0);
}

static void test_bad_answers(void)
{
    uint8_t late[48];

    no_time_of(NH_LOST, QSO_NTP_WHY_NO_ANSWER);
    no_time_of(NH_WRONG_ORIGIN, QSO_NTP_WHY_NO_ANSWER);         /* passed over, as if none came */
    no_time_of(NH_WRONG_ADDRESS, QSO_NTP_WHY_NO_ANSWER);
    no_time_of(NH_WRONG_PORT, QSO_NTP_WHY_NO_ANSWER);
    no_time_of(NH_SHORT, QSO_NTP_WHY_NO_ANSWER);
    no_time_of(NH_UNSYNC, QSO_NTP_WHY_BAD);
    no_time_of(NH_MODE, QSO_NTP_WHY_BAD);
    no_time_of(NH_VERSION, QSO_NTP_WHY_BAD);
    no_time_of(NH_FAR, QSO_NTP_WHY_BAD);
    no_time_of(NH_NEGATIVE, QSO_NTP_WHY_BAD);

    /* absurd dates */
    static const int64_t off[] = { -365LL * 86400000, 21LL * 366 * 86400000, -1800000000123LL };
    for (int i = 0; i < 3; i++) {
        power_on();
        nh_wrong = off[i];
        on();
        nh_run(5000);
        CHECK_EQ(src(), ONTIME_NONE);
        CHECK_EQ(qso_net_time(host_rtos_ticks), 0u);
        CHECK_EQ(why(), QSO_NTP_WHY_BAD);
    }

    /* forged ones first, then the server's: the server's is taken */
    power_on();
    nh_there = nh_back = 100;
    on();
    while (!nh_sent)
        nh_run(5);
    memset(late, 0x24, sizeof late);
    nh_deliver(10, NH_SERVER, 123, late, 48);
    nh_deliver(10, NH_OTHER, 123, late, 48);
    nh_deliver(20, NH_SERVER, 53, late, 20);
    nh_run(1000);
    right();

    /* a second answer, and the next question is not answered by it */
    power_on();
    nh_how = NH_TWICE;
    on();
    nh_run(1000);
    right();
    nh_how = NH_LOST;
    nh_run(H + 5000);
    CHECK_EQ(nh_sent, 2);
    CHECK_EQ(why(), QSO_NTP_WHY_NO_ANSWER);
    right();                                    /* the first one runs on */

    /* too late: 3 s are over */
    power_on();
    nh_there = 100, nh_back = UDP_NTP_WAIT_MS;
    on();
    nh_run(5000);
    CHECK_EQ(src(), ONTIME_NONE);
    CHECK_EQ(why(), QSO_NTP_WHY_NO_ANSWER);
    nh_there = nh_back = 20;
    nh_run(MIN);
    right();
}

static void test_back_off(void)
{
    uint32_t want = QSO_NTP_RETRY_MS;

    power_on();
    nh_how = NH_LOST;
    on();
    nh_run(8 * H);
    CHECK(nh_sent >= 12 && nh_sent <= 15);
    for (int i = 1; i < nh_sent; i++) {
        uint32_t d = nh_sent_at[i] - nh_sent_at[i - 1];

        CHECK(d >= want && d <= want + 1000);
        want = want * 2 > QSO_NTP_ASK_MS ? QSO_NTP_ASK_MS : want * 2;
    }
    nh_how = NH_ANSWER;
    nh_run(H + 1000);
    right();

    /* the name not found: three tries a question, no packet */
    power_on();
    nh_dns_bad = 1;
    on();
    nh_run(10000);
    CHECK_EQ(nh_looked, 3);
    CHECK_EQ(nh_sent, 0);
    CHECK_EQ(why(), QSO_NTP_WHY_NO_NAME);
    nh_dns_bad = 0;
    nh_run(MIN);
    right();
}

static void kiss(const char *code)
{
    power_on();
    nh_how = NH_KISS;
    memcpy(nh_kiss, code, 5);
    on();
    nh_run(5000);
    CHECK_EQ(nh_sent, 1);
    CHECK_EQ(src(), ONTIME_NONE);
}

static void test_kiss(void)
{
    kiss("DENY");
    CHECK_EQ(why(), QSO_NTP_WHY_REFUSED);
    nh_how = NH_ANSWER;
    nh_run(30 * H);
    CHECK_EQ(nh_sent, 1);
    qso_ntp_set(0, 0);                  /* OFF and ON does not get round it */
    nh_run(1000);
    qso_ntp_set(1, 0);
    nh_run(30 * H);
    CHECK_EQ(nh_sent, 1);
    CHECK_EQ(why(), QSO_NTP_WHY_REFUSED);
    qso_ntp_set(1, "ntp.example.net");  /* another server: asked */
    nh_run(1000);
    CHECK_EQ(nh_sent, 2);
    right();
    qso_ntp_set(1, "time.example.org"); /* back: still refused */
    nh_run(2 * H);
    CHECK_EQ(nh_sent, 2);

    kiss("RSTR");
    nh_run(30 * H);
    CHECK_EQ(nh_sent, 1);

    kiss("RATE");                       /* 2, 4, 8, 16, 16 hours */
    CHECK_EQ(why(), QSO_NTP_WHY_BAD);
    nh_run(2 * H + 1000);
    CHECK_EQ(nh_sent, 2);
    qso_ntp_set(0, 0);                  /* OFF and ON: one question, and as rarely after it */
    nh_run(MIN);
    qso_ntp_set(1, 0);
    nh_run(MIN);
    CHECK_EQ(nh_sent, 3);
    nh_run(8 * H - 2 * MIN);
    CHECK_EQ(nh_sent, 3);
    nh_run(40 * H);
    CHECK_EQ(nh_sent, 6);
    nh_how = NH_ANSWER;                 /* it answers: still as rarely */
    nh_run(40 * H);
    CHECK(nh_sent >= 8 && nh_sent <= 9);

    kiss("INIT");                       /* not one of the three: hourly */
    nh_run(H - 10000);
    CHECK_EQ(nh_sent, 1);
    nh_run(20000);
    CHECK_EQ(nh_sent, 2);
}

/* whatever is switched: not two in 16 s, not over 12 in any hour counted */
static void test_switching(void)
{
    power_on();
    for (int i = 0; i < 3600; i++) {
        qso_ntp_set(i & 1, i % 4 < 2 ? "time.example.org" : "ntp.example.net");
        nh_run(1000);
    }
    CHECK(nh_sent > 1 && nh_sent <= QSO_NTP_HOUR_N);
    for (int i = 1; i < nh_sent; i++)
        CHECK(nh_sent_at[i] - nh_sent_at[i - 1] >= QSO_NTP_GAP_MS - 1000);
}

static void test_meanwhile(void)
{
    /* Wi-Fi goes while the answer is on its way, and comes back */
    power_on();
    nh_there = nh_back = 500;
    on();
    nh_run(500);
    CHECK_EQ(nh_sent, 1);
    nh_joined = 0;
    nh_run(2000);
    CHECK_EQ(src(), ONTIME_NONE);
    CHECK_EQ(why(), QSO_NTP_WHY_NO_WIFI);
    CHECK_EQ(nh_open, 0);
    nh_joined = 1;
    nh_there = nh_back = 20;
    nh_run(MIN);
    CHECK_EQ(nh_sent, 2);
    right();

    /* the module stops: its sockets are gone, and it is not waited for */
    power_on();
    nh_there = nh_back = 500;
    on();
    nh_run(500);
    nh_open = 0;
    udp_ntp_lost();
    nh_run(300);
    CHECK_EQ(why(), QSO_NTP_WHY_NO_WIFI);

    /* not joined: nothing is asked, and it says so; joined: soon */
    power_on();
    nh_joined = 0;
    on();
    nh_run(3 * H);
    CHECK_EQ(nh_looked + nh_sent, 0);
    CHECK_EQ(why(), QSO_NTP_WHY_NO_WIFI);
    nh_joined = 1;
    nh_run(1000);
    right();
    CHECK_EQ(why(), QSO_NTP_WHY_NONE);

    /* OFF while it waits: the answer comes, and is nobody's */
    power_on();
    nh_there = nh_back = 500;
    on();
    nh_run(500);
    CHECK_EQ(nh_sent, 1);
    qso_ntp_set(0, 0);
    nh_run(5000);
    CHECK_EQ(src(), ONTIME_NONE);
    CHECK_EQ(qso_net_time(host_rtos_ticks), 0u);
    CHECK_EQ(nh_open, 0);

    /* OFF with a time in use: it goes at once */
    power_on();
    on();
    nh_run(1000);
    right();
    qso_ntp_set(0, 0);
    nh_run(300);
    CHECK_EQ(src(), ONTIME_NONE);

    /* another server while it waits: the first one's answer is not taken for
     * the second's (the first is an hour wrong) */
    power_on();
    nh_there = nh_back = 500;
    nh_wrong = (int64_t)H;
    on();
    nh_run(500);
    CHECK_EQ(nh_sent, 1);
    nh_wrong = 0;
    qso_ntp_set(1, "ntp.example.net");
    nh_run(5000);
    CHECK_EQ(src(), ONTIME_NONE);       /* 16 s between two */
    nh_there = nh_back = 20;
    nh_run(20000);
    CHECK_EQ(nh_sent, 2);
    right();

    /* the chip busy: sent when it is not, and timed from then */
    power_on();
    nh_busy = 100;
    on();
    nh_run(2000);
    CHECK_EQ(nh_sent, 1);
    CHECK(right() < 40);
    /* no socket */
    power_on();
    nh_gone = 1;
    on();
    nh_run(2000);
    CHECK_EQ(why(), QSO_NTP_WHY_NO_WIFI);
    /* no random bits from the module: asked all the same, and matched */
    power_on();
    nh_no_random = 1;
    on();
    nh_run(1000);
    right();
}

static void test_wrap(void)
{
    /* between the question and the answer */
    power_on();
    nh_there = nh_back = 150;
    host_rtos_ticks = 0u - 200;
    nh_utc0 = 1800000000123LL - (0u - 200);
    on();
    nh_run(150);
    CHECK_EQ(nh_sent, 1);
    CHECK(host_rtos_ticks > 0xFFFFFF00u);
    for (int i = 0; i < 100; i++) {     /* (the true time goes on over it) */
        uint32_t was = host_rtos_ticks;

        nh_run(5);
        if (host_rtos_ticks < was)
            nh_utc0 += 1LL << 32;
    }
    CHECK(host_rtos_ticks < 1000);
    right();
    nh_run(H + 1000);
    CHECK_EQ(nh_sent, 2);
    right();
}

static void gps_says(int64_t unix_ms)
{
    struct timeset_tm c;

    timeset_civil((uint32_t)(unix_ms / 1000), &c);
    gps.on = gps.time_ok = 1;
    gps.year = c.year, gps.month = c.month, gps.day = c.day;
    gps.hh = c.hh, gps.mm = c.mm, gps.ss = c.ss;
    gps.rmc_ms = host_rtos_ticks;
}

static void test_gps(void)
{
    /* over a day from the GPS's: not taken */
    for (int far = 0; far < 2; far++) {
        power_on();
        nh_wrong = far ? 2 * 86400000LL : 3600000LL;
        on();
        for (int i = 0; i < 20; i++) {
            gps_says(nh_truth());
            nh_run(100);
        }
        CHECK_EQ(src(), ONTIME_GPS);    /* first, always */
        CHECK_EQ(why(), far ? QSO_NTP_WHY_BAD : QSO_NTP_WHY_NONE);
        CHECK_EQ(qso_net_time(host_rtos_ticks) != 0, !far);
    }
}

/* back from a card app with the network's time: asked when that is an hour old */
static void test_came_along(void)
{
    power_on();
    on();
    CHECK_EQ(ontime_net_give(nh_truth() - 20 * (int64_t)MIN, 20, host_rtos_ticks - 20 * MIN), ONTIME_OK);
    nh_run(39 * MIN);
    CHECK_EQ(nh_sent, 0);
    CHECK_EQ(src(), ONTIME_NET);
    nh_run(2 * MIN);
    CHECK_EQ(nh_sent, 1);
    /* ... OFF: it goes */
    power_on();
    ontime_net_give(nh_truth(), 20, host_rtos_ticks);
    nh_run(300);
    CHECK_EQ(src(), ONTIME_NONE);
}

int main(void)
{
    test_off();
    test_names();
    test_good();
    test_bound();
    test_bad_answers();
    test_back_off();
    test_kiss();
    test_switching();
    test_meanwhile();
    test_wrap();
    test_gps();
    test_came_along();
    return check_done("test_udp_ntp");
}
