/* app/el_node.c with the real library (crates/echolink, the PC's build):
 * signing in, looking for a station, a contact both ways, every way each of
 * them ends, and that nothing goes out while the gate is shut. The far end
 * is tests/el_far.h's: made-up calls, addresses and password. Nothing here
 * reaches a network. */
#include <stdlib.h>
#include "host.h"
#include "el_node.h"
#include "el_far.h"

static struct el_node n;
static struct el_cfg cfg;
static uint32_t now;
static int wifi = 1, played;

static int io_open(void *a, const char *h, uint16_t p) { (void)a; return far_open(h, p); }
static int io_state(void *a) { (void)a; CHECK(far.open); return far_state(); }
static int io_write(void *a, const uint8_t *p, int k) { (void)a; CHECK(far.open); return far_write(p, k); }
static int io_read(void *a, uint8_t *p, int c) { (void)a; CHECK(far.open); return far_read(p, c); }
static void io_close(void *a) { (void)a; CHECK(far.open && !far.busy); far_close(); }
static int io_uopen(void *a, uint32_t ip) { (void)a; far.ip = ip; far.uopen = 1; return 0; }
static void io_uclose(void *a) { (void)a; far.uopen = 0; }
static int io_uready(void *a) { (void)a; return far.uready; }
static void io_usend(void *a, int c, const uint8_t *p, int k) { (void)a; CHECK(far.uopen); far_station(c, p, k); }
static void io_play(void *a, const int16_t *p, int k) { (void)a, (void)p; played += k; }
static int io_minutes(void *a) { (void)a; return 7 * 60 + 5; }
static const struct el_node_io io = { 0, io_open, io_state, io_write, io_read, io_close, io_uopen, io_uclose,
                                      io_uready, io_usend, io_play, io_minutes };

static void run(uint32_t ms)
{
    for (uint32_t t = 0; t < ms; t += 10) {
        int k = far.waiting;

        now += 10;
        far.waiting = 0;
        for (int i = 0; i < k; i++) {
            uint8_t b[200];

            memcpy(b, far.from[i], sizeof b);
            el_node_rx(&n, far.from_control[i], b, far.from_n[i], now);
        }
        el_node_tick(&n, wifi, now);
    }
}

static void fresh(void)
{
    memset(&far, 0, sizeof far);
    strcpy(far.pw, "made up");
    far.uready = 1;
    el_node_init(&n, &io);
    el_cfg_default(&cfg);
    cfg.on = 1;
    strcpy(cfg.pw, "made up");
    strcpy(cfg.place, "RV, New England");
    el_node_cfg(&n, &cfg, "q9abc");
    now += 1000000;
    played = 0;
    wifi = 1;
}

static void up(void)
{
    fresh();
    CHECK_EQ(el_node_connect(&n, "Q1DEMO-R", wifi, now), 0);
    run(3000);
    CHECK_EQ(n.phase, ELP_UP);
}

int main(void)
{
    int16_t v[SBX_EL_FRAME] = { 0 };

    /* the gate: nothing goes out, whatever is asked */
    fresh();
    cfg.on = 0;
    el_node_cfg(&n, &cfg, "Q9ABC");
    CHECK_EQ(el_node_search(&n, "demo", 1, now), -1);
    CHECK_EQ(el_node_connect(&n, "Q1DEMO-R", 1, now), -1);
    run(700000);
    CHECK(!far.opens && !far.uopen);
    cfg.on = 1;
    el_node_cfg(&n, &cfg, "Q9ABC");
    run(700000);
    CHECK(!far.opens);                          /* turned on is not signed in: only when it is used */
    CHECK_EQ(el_node_connect(&n, "Q1DEMO-R", 0, now), -1);
    CHECK_EQ(el_node_connect(&n, "Q9ABC", 1, now), -1);         /* itself */
    CHECK_EQ(el_node_connect(&n, "x", 1, now), -1);
    CHECK_EQ(el_node_search(&n, "", 1, now), -1);

    /* a search: signed in, then the list, the best first */
    CHECK_EQ(el_node_search(&n, "demo", 1, now), 0);
    run(10);
    CHECK_EQ(n.phase, ELP_SIGN_IN);
    run(2000);
    CHECK_STR(far.last, "lQ9ABC\xAC\xACmade up\rONLINE3.38(07:05)\rRV, New England\r");
    CHECK_STR(far.host, "servers.echolink.org");
    CHECK_EQ(far.port, 5200);
    CHECK(n.phase == ELP_IDLE && n.end == ELE_LISTED && !far.open);
    CHECK(n.n_found == 2 && n.stations == 4 && n.finds == 1);
    CHECK_STR(n.found[0].call, "Q1DEMO-R");
    CHECK_EQ(n.found[0].ip, 0x0A000002);
    CHECK(far.logins == 1 && far.lists == 1);

    /* one found just now is called at once */
    CHECK_EQ(el_node_connect(&n, "q1demo-r", 1, now), 0);
    run(100);
    CHECK_EQ(n.phase, ELP_UP);
    CHECK(far.lists == 1 && far.ip == 0x0A000002 && far.texts == 1);
    CHECK_STR(n.s.who, "Q1DEMO-R");
    CHECK_STR(n.s.name, "Demo");

    /* its sound, ours, one at a time */
    far_sound();
    run(20);
    CHECK_EQ(played, SBX_EL_PACKET);
    CHECK(!el_node_ptt(&n, 1, 1, 0, now) && n.talk_why == ELT_WAIT);
    el_node_ptt(&n, 0, 1, 0, now);
    run(600);
    CHECK(!el_node_ptt(&n, 1, 0, 0, now) && n.talk_why == ELT_TX_OFF);  /* Transmit OFF: nothing goes out */
    CHECK(!el_node_ptt(&n, 1, 1, 1, now) && n.talk_why == ELT_RF_BUSY);
    CHECK(el_node_ptt(&n, 1, 1, 0, now));
    CHECK(el_node_ptt(&n, 1, 1, 0, now));
    for (int i = 0; i < 10; i++) {
        el_node_voice(&n, v, now);
        run(20);
        el_node_talk_tick(&n, 1, 0, now);
    }
    CHECK_EQ(far.sounds, 2);
    el_node_ptt(&n, 0, 1, 0, now);
    CHECK(far.sounds == 3 && !n.s.talking);
    el_node_voice(&n, v, now);
    CHECK_EQ(far.sounds, 3);
    CHECK(el_node_ptt(&n, 1, 1, 0, now));
    el_node_talk_tick(&n, 0, 0, now);           /* Transmit turned OFF while talking */
    CHECK(!n.s.talking && n.talk_why == ELT_TX_OFF);
    CHECK(el_node_ptt(&n, 1, 1, 0, now));
    run(1100);
    CHECK(!n.s.talking && n.talk_why == ELT_NO_MIC);
    CHECK(el_node_ptt(&n, 1, 1, 0, now));
    for (int i = 0; i < 7000 && n.s.talking; i++) {
        if (i % 1000 == 0)
            far_who();
        run(20);
        el_node_voice(&n, v, now);
    }
    CHECK(!n.s.talking && n.talk_why == ELT_TOO_LONG && n.phase == ELP_UP);

    /* a long contact: signed in again now and then, shown as busy */
    int logins = far.logins;
    for (int i = 0; i < 70; i++)
        run(10000);
    CHECK_EQ(n.phase, ELP_UP);
    CHECK(far.logins >= logins + 2 && far.logins <= logins + 3);
    CHECK(strstr(far.last, "\rBUSY3.40(07:05)\r") != 0);
    /* a look round meanwhile leaves it alone */
    CHECK_EQ(el_node_search(&n, "q0tst", 1, now), 0);
    run(12000);
    CHECK(n.phase == ELP_UP && n.n_found == 1 && far.up);
    /* its end: told twice, the sockets shut after */
    el_node_disconnect(&n, now);
    CHECK(n.phase == ELP_IDLE && n.end == ELE_BY_US && far.byes == 2 && far.uopen);
    run(1000);
    CHECK(!far.uopen);
    /* unused for ten minutes: signed out, and quiet from then on */
    for (int i = 0; i < 90; i++)
        run(10000);
    CHECK(far.gone == 1 && !n.signed_in && !far.open);
    logins = far.opens;
    run(1000000);
    CHECK_EQ(far.opens, logins);

    /* a call out of nowhere: looked up first; only the one that was meant */
    fresh();
    CHECK_EQ(el_node_connect(&n, "Q1DEMO", wifi, now), 0);
    run(3000);
    CHECK(n.phase == ELP_IDLE && n.end == ELE_NOT_FOUND && !far.uopen);
    /* the list is not asked for again and again */
    CHECK_EQ(el_node_connect(&n, "Q0TST", wifi, now), 0);
    run(2000);
    CHECK(far.lists == 1 && n.phase == ELP_LIST);
    run(8000);
    CHECK(far.lists == 2 && n.phase == ELP_UP && far.ip == 0x0A000004);
    /* another one straight from a contact: the first is told */
    CHECK_EQ(el_node_connect(&n, "Q1DEMO-L", wifi, now), 0);
    CHECK_EQ(far.byes, 2);
    run(10000);
    CHECK(n.phase == ELP_UP && far.ip == 0x0A000003);
    /* Wi-Fi goes */
    wifi = 0;
    run(1000);
    CHECK(n.phase == ELP_IDLE && n.end == ELE_NO_NET && !far.uopen);
    wifi = 1;
    run(20000);
    CHECK(n.phase == ELP_IDLE && !far.uopen);   /* and does not call again by itself */

    /* turned off in a contact */
    up();
    cfg.on = 0;
    el_node_cfg(&n, &cfg, "Q9ABC");
    run(1000);
    CHECK(n.phase == ELP_IDLE && !far.uopen && far.byes == 2);

    /* it ends it, refuses, says nothing, goes quiet */
    up();
    el_node_ptt(&n, 1, 1, 0, now);
    far_bye();
    run(20);
    CHECK(n.phase == ELP_IDLE && n.end == ELE_BY_THEM && !n.s.talking);
    fresh();
    far.refuse = 1;
    el_node_connect(&n, "Q1DEMO-R", wifi, now);
    run(3000);
    CHECK(n.phase == ELP_IDLE && n.end == ELE_REFUSED);
    fresh();
    far.silent = 1;
    el_node_connect(&n, "Q1DEMO-R", wifi, now);
    run(3000);
    CHECK_EQ(n.phase, ELP_CALL);
    run(20000);
    CHECK(n.phase == ELP_IDLE && n.end == ELE_NO_ANSWER && far.byes == 1);
    up();
    far.silent = 1;
    run(61000);
    CHECK(n.phase == ELP_IDLE && n.end == ELE_LOST);
    fresh();
    far.uready = 0;                             /* the chip has no socket free */
    el_node_connect(&n, "Q1DEMO-R", wifi, now);
    run(12000);
    CHECK(n.phase == ELP_IDLE && n.end == ELE_NO_NET && !far.uopen);

    /* a wrong password: said, and not sent again until it is changed */
    fresh();
    strcpy(cfg.pw, "wrong");
    el_node_cfg(&n, &cfg, "Q9ABC");
    el_node_search(&n, "demo", wifi, now);
    run(3000);
    CHECK(n.phase == ELP_IDLE && n.end == ELE_PASSWORD && far.logins == 1);
    el_node_search(&n, "demo", wifi, now);
    run(10000);
    CHECK(n.end == ELE_PASSWORD && far.logins == 1);
    strcpy(cfg.place, "elsewhere");             /* not that */
    el_node_cfg(&n, &cfg, "Q9ABC");
    el_node_search(&n, "demo", wifi, now);
    run(10000);
    CHECK_EQ(far.logins, 1);
    strcpy(cfg.pw, "made up");
    el_node_cfg(&n, &cfg, "Q9ABC");
    el_node_search(&n, "demo", wifi, now);
    run(10000);
    CHECK(far.logins == 2 && n.end == ELE_LISTED);
    fresh();
    far.not_valid = 1;
    el_node_search(&n, "demo", wifi, now);
    run(3000);
    CHECK(n.phase == ELP_IDLE && n.end == ELE_LOGIN);

    /* the servers: the next one if one is down, then it is said */
    fresh();
    far.down = 1;
    el_node_search(&n, "demo", wifi, now);
    run(20);
    CHECK_STR(far.host, "nasouth.echolink.org");
    run(5000);
    CHECK(far.opens == 4 && n.end == ELE_NO_DIR && n.phase == ELP_IDLE && !far.open);
    far.down = 0;
    el_node_search(&n, "demo", wifi, now);
    run(3000);
    CHECK_EQ(n.end, ELE_LISTED);
    fresh();
    far.hush = 1;                               /* it answers nothing */
    el_node_search(&n, "demo", wifi, now);
    run(61000);
    CHECK(n.end == ELE_NO_DIR && far.opens == 4);
    fresh();
    far.cut = 1;                                /* half a list */
    el_node_search(&n, "demo", wifi, now);
    run(9000);
    CHECK(n.end == ELE_NO_DIR && !n.n_found);
    fresh();
    strcpy(cfg.host, "dir.example.net");        /* the operator's own: no other */
    cfg.port = 5201;
    el_node_cfg(&n, &cfg, "Q9ABC");
    far.down = 1;
    el_node_search(&n, "demo", wifi, now);
    run(5000);
    CHECK(far.opens == 1 && far.port == 5201 && n.end == ELE_NO_DIR);
    CHECK_STR(far.host, "dir.example.net");

    /* the radio's one TCP link in use by a page: waited for, never closed */
    fresh();
    far.busy = 1;
    el_node_search(&n, "demo", wifi, now);
    run(5000);
    CHECK_EQ(n.phase, ELP_SIGN_IN);
    far.busy = 0;
    run(3000);
    CHECK_EQ(n.end, ELE_LISTED);
    fresh();
    far.busy = 1;
    el_node_search(&n, "demo", wifi, now);
    run(70000);
    CHECK(n.phase == ELP_IDLE && n.end == ELE_NO_DIR);

    /* END while it is still looking: over, and the contact never comes */
    for (int ms = 10; ms < 400; ms += 10) {
        fresh();
        el_node_connect(&n, "Q1DEMO-R", wifi, now);
        run((uint32_t)ms);
        el_node_disconnect(&n, now);
        run(12000);
        CHECK(n.phase == ELP_IDLE && !far.uopen && !far.up && !far.open);
    }

    for (int i = -1; i < 14; i++)
        CHECK(el_phase_text(i) && el_end_text(i) && el_talk_text(i));
    return check_done("test_el_node");
}
