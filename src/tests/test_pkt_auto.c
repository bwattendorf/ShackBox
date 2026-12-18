/* pkt_auto: the packet BBS's automatic control (app/pkt_auto.c; Bruce,
 * 2026-12-18, FCC 97.221): AUTO is OFF at every start; it answers only
 * with AUTO ON, Transmit ON and the dial inside tx_guard's 97.221
 * segments (6 m and up); its own limits: connections an hour, the rest
 * between them, a connection's length and idle time, keyed seconds an
 * hour; a connection under way is ended when any of these stops holding
 * (the dial moved out, AUTO or Transmit OFF). */
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "../drivers/tx_guard.c"
#include "../app/pkt_cfg.c"
#include "../app/pkt_auto.c"

#define MHZ(x) ((uint32_t)((x) * 1000000.0 + 0.5))
#define PKT MHZ(145.010)

static void start_off(void)
{
    struct pkt_auto a;

    memset(&a, 0x5A, sizeof a);         /* whatever was there */
    pkt_auto_init(&a);
    CHECK_EQ(pkt_auto_on(&a), 0);
    CHECK_EQ(pkt_auto_may_answer(&a, 100, PKT, RADIO_FM, 1), PKT_AUTO_IS_OFF);
}

static void answers(void)
{
    struct pkt_auto a;

    tx_guard_init();
    pkt_auto_init(&a);
    pkt_auto_set(&a, 1);
    CHECK_EQ(pkt_auto_on(&a), 1);
    CHECK_EQ(pkt_auto_may_answer(&a, 100, PKT, RADIO_FM, 0), PKT_AUTO_TX_OFF);  /* Transmit OFF */
    CHECK_EQ(pkt_auto_may_answer(&a, 100, PKT, RADIO_FM, 1), PKT_AUTO_YES);
    /* the segments, as tx_guard says */
    CHECK_EQ(pkt_auto_may_answer(&a, 100, MHZ(28.150), RADIO_FM, 1), PKT_AUTO_BAND + TXG_AUTO_BELOW_6M);
    CHECK_EQ(pkt_auto_may_answer(&a, 100, MHZ(14.100), RADIO_USB, 1), PKT_AUTO_BAND + TXG_AUTO_BELOW_6M);
    CHECK_EQ(pkt_auto_may_answer(&a, 100, MHZ(144.390), RADIO_FM, 1), PKT_AUTO_BAND + TXG_AUTO_KEEPOUT);
    CHECK_EQ(pkt_auto_may_answer(&a, 100, MHZ(148.5), RADIO_FM, 1), PKT_AUTO_BAND + TXG_AUTO_OUTSIDE);
    CHECK_EQ(pkt_auto_may_answer(&a, 100, PKT, RADIO_USB, 1), PKT_AUTO_BAND + TXG_AUTO_MODE);
    pkt_auto_set(&a, 0);
    CHECK_EQ(pkt_auto_may_answer(&a, 100, PKT, RADIO_FM, 1), PKT_AUTO_IS_OFF);
    CHECK(pkt_auto_text(PKT_AUTO_YES)[0] && pkt_auto_text(PKT_AUTO_BAND + TXG_AUTO_KEEPOUT)[0]);
    CHECK(pkt_auto_text(-1)[0] == '?');
}

/* connections an hour, the rest between, from the first of the hour */
static void per_hour(void)
{
    struct pkt_auto a;
    uint32_t t = 1000;

    tx_guard_init();
    pkt_auto_init(&a);
    pkt_auto_set(&a, 1);
    for (int k = 0; k < PKT_AUTO_PER_HOUR; k++) {
        CHECK_EQ(pkt_auto_may_answer(&a, t, PKT, RADIO_FM, 1), PKT_AUTO_YES);
        pkt_auto_connected(&a, t);
        CHECK_EQ(pkt_auto_check(&a, t + 30, PKT, RADIO_FM, 1), PKT_AUTO_YES);
        pkt_auto_ended(&a, t + 60);
        CHECK_EQ(pkt_auto_may_answer(&a, t + 60, PKT, RADIO_FM, 1), PKT_AUTO_REST);
        CHECK_EQ(pkt_auto_may_answer(&a, t + 60 + PKT_AUTO_REST_S - 1, PKT, RADIO_FM, 1), PKT_AUTO_REST);
        t += 60 + PKT_AUTO_REST_S;
    }
    CHECK_EQ(pkt_auto_may_answer(&a, t, PKT, RADIO_FM, 1), PKT_AUTO_HOUR_CONNS);
    CHECK_EQ(pkt_auto_may_answer(&a, 1000 + 3599, PKT, RADIO_FM, 1), PKT_AUTO_HOUR_CONNS);
    CHECK_EQ(pkt_auto_may_answer(&a, 1000 + 3600, PKT, RADIO_FM, 1), PKT_AUTO_YES);   /* the first is an hour old */
    /* AUTO OFF and ON again does not give the hour back */
    pkt_auto_set(&a, 0);
    pkt_auto_set(&a, 1);
    CHECK_EQ(pkt_auto_may_answer(&a, 1000 + 3599, PKT, RADIO_FM, 1), PKT_AUTO_HOUR_CONNS);
}

/* a connection: its length, its idle time, the dial, AUTO and Transmit */
static void connection(void)
{
    struct pkt_auto a;
    uint32_t t = 5000;

    tx_guard_init();
    pkt_auto_init(&a);
    pkt_auto_set(&a, 1);
    pkt_auto_connected(&a, t);
    for (uint32_t s = 0; s < PKT_AUTO_CONN_S; s += 30) {
        pkt_auto_heard(&a, t + s);
        CHECK_EQ(pkt_auto_check(&a, t + s, PKT, RADIO_FM, 1), PKT_AUTO_YES);
    }
    CHECK_EQ(pkt_auto_check(&a, t + PKT_AUTO_CONN_S, PKT, RADIO_FM, 1), PKT_AUTO_TOO_LONG);
    /* idle */
    pkt_auto_init(&a);
    pkt_auto_set(&a, 1);
    pkt_auto_connected(&a, t);
    CHECK_EQ(pkt_auto_check(&a, t + PKT_AUTO_IDLE_S - 1, PKT, RADIO_FM, 1), PKT_AUTO_YES);
    CHECK_EQ(pkt_auto_check(&a, t + PKT_AUTO_IDLE_S, PKT, RADIO_FM, 1), PKT_AUTO_IDLE);
    /* the dial moved out, AUTO OFF, Transmit OFF: ended */
    pkt_auto_init(&a);
    pkt_auto_set(&a, 1);
    pkt_auto_connected(&a, t);
    CHECK_EQ(pkt_auto_check(&a, t + 1, MHZ(144.390), RADIO_FM, 1), PKT_AUTO_BAND + TXG_AUTO_KEEPOUT);
    CHECK_EQ(pkt_auto_check(&a, t + 1, MHZ(50.62), RADIO_FM, 1), PKT_AUTO_YES);
    CHECK_EQ(pkt_auto_check(&a, t + 1, PKT, RADIO_FM, 0), PKT_AUTO_TX_OFF);
    pkt_auto_set(&a, 0);
    CHECK_EQ(pkt_auto_check(&a, t + 1, PKT, RADIO_FM, 1), PKT_AUTO_IS_OFF);
}

/* keyed seconds an hour */
static void air(void)
{
    struct pkt_auto a;
    uint32_t t = 7200;

    tx_guard_init();
    pkt_auto_init(&a);
    pkt_auto_set(&a, 1);
    CHECK_EQ(pkt_auto_may_key(&a, t), 1);
    for (int k = 0; k < PKT_AUTO_AIR_S * 2; k++)    /* half-second transmissions */
        pkt_auto_air(&a, t + (uint32_t)k, 500);
    CHECK_EQ(pkt_auto_air_ms(&a, t + PKT_AUTO_AIR_S * 2), PKT_AUTO_AIR_S * 1000);
    CHECK_EQ(pkt_auto_may_key(&a, t + PKT_AUTO_AIR_S * 2), 0);
    CHECK_EQ(pkt_auto_may_answer(&a, t + PKT_AUTO_AIR_S * 2, PKT, RADIO_FM, 1), PKT_AUTO_HOUR_AIR);
    pkt_auto_connected(&a, t + PKT_AUTO_AIR_S * 2);
    CHECK_EQ(pkt_auto_check(&a, t + PKT_AUTO_AIR_S * 2, PKT, RADIO_FM, 1), PKT_AUTO_HOUR_AIR);
    /* an hour on, it is back */
    CHECK_EQ(pkt_auto_may_key(&a, t + 3600 + PKT_AUTO_AIR_S * 2 + 60), 1);
    CHECK_EQ(pkt_auto_air_ms(&a, t + 3600 + PKT_AUTO_AIR_S * 2 + 60), 0);
    /* a long gap, the clock far on: nothing left over */
    pkt_auto_air(&a, 100000, 2000);
    CHECK_EQ(pkt_auto_air_ms(&a, 100000), 2000);
    CHECK_EQ(pkt_auto_air_ms(&a, 100000 + 3600), 0);
}

/* the limits are strict and fit tx_guard's BBS source */
static void limits(void)
{
    const struct tx_guard_rule *r = &tx_guard_rules[TXG_SRC_BBS];

    CHECK(TXG_SRC_AUTOMATIC(TXG_SRC_BBS));
    CHECK(PKT_AUTO_PER_HOUR <= 6 && PKT_AUTO_CONN_S <= 900 && PKT_AUTO_AIR_S <= 120);
    CHECK(PKT_AUTO_REST_S >= 30 && PKT_AUTO_IDLE_S <= 300);
    CHECK(r->key_s > 0 && r->per_hour > 0 && r->tries > 0);
    CHECK(PKT_ID_S <= 600);                         /* 97.119(a): every 10 minutes */
}

/* the limits the operator set (pkt_cfg.h) are the ones held, each way;
 * a set out of range changes nothing; the band and Transmit still first */
static void configured(void)
{
    struct pkt_auto a;
    struct pkt_cfg c;
    uint32_t t = 5000;

    tx_guard_init();
    pkt_auto_init(&a);
    CHECK_EQ(a.cfg.v[PKT_CFG_CONNS], PKT_AUTO_PER_HOUR);       /* the defaults at every start */
    pkt_cfg_defaults(&c);
    pkt_cfg_set(&c, PKT_CFG_CONNS, 1);
    pkt_cfg_set(&c, PKT_CFG_CONN_MIN, 2);
    pkt_cfg_set(&c, PKT_CFG_IDLE_MIN, 1);
    pkt_cfg_set(&c, PKT_CFG_AIR_S, 10);
    pkt_cfg_set(&c, PKT_CFG_REST_S, 600);
    CHECK_EQ(pkt_auto_config(&a, &c), 0);
    pkt_auto_set(&a, 1);
    /* one connection an hour */
    CHECK_EQ(pkt_auto_may_answer(&a, t, PKT, RADIO_FM, 1), PKT_AUTO_YES);
    pkt_auto_connected(&a, t);
    CHECK_EQ(pkt_auto_check(&a, t + 59, PKT, RADIO_FM, 1), PKT_AUTO_YES);
    CHECK_EQ(pkt_auto_check(&a, t + 60, PKT, RADIO_FM, 1), PKT_AUTO_IDLE);   /* 1 minute idle */
    pkt_auto_heard(&a, t + 100);
    CHECK_EQ(pkt_auto_check(&a, t + 119, PKT, RADIO_FM, 1), PKT_AUTO_YES);
    CHECK_EQ(pkt_auto_check(&a, t + 120, PKT, RADIO_FM, 1), PKT_AUTO_TOO_LONG);  /* 2 minutes */
    pkt_auto_ended(&a, t + 120);
    CHECK_EQ(pkt_auto_may_answer(&a, t + 120 + 599, PKT, RADIO_FM, 1), PKT_AUTO_REST);   /* 600 s */
    CHECK_EQ(pkt_auto_may_answer(&a, t + 720, PKT, RADIO_FM, 1), PKT_AUTO_HOUR_CONNS);  /* 1 an hour */
    CHECK_EQ(pkt_auto_may_answer(&a, t + 3600, PKT, RADIO_FM, 1), PKT_AUTO_YES);
    /* 10 s keyed an hour */
    pkt_auto_air(&a, t + 3600, 9999);
    CHECK_EQ(pkt_auto_may_key(&a, t + 3600), 1);
    pkt_auto_air(&a, t + 3600, 1);
    CHECK_EQ(pkt_auto_may_key(&a, t + 3600), 0);
    CHECK_EQ(pkt_auto_may_answer(&a, t + 3600, PKT, RADIO_FM, 1), PKT_AUTO_HOUR_AIR);
    /* looser: 10 an hour, 300 s keyed, still inside the band and Transmit */
    pkt_auto_init(&a);
    pkt_cfg_defaults(&c);
    pkt_cfg_set(&c, PKT_CFG_CONNS, 10);
    pkt_cfg_set(&c, PKT_CFG_REST_S, 10);
    pkt_cfg_set(&c, PKT_CFG_AIR_S, 300);
    CHECK_EQ(pkt_auto_config(&a, &c), 0);
    pkt_auto_set(&a, 1);
    t = 20000;
    for (int k = 0; k < 10; k++, t += 20) {
        CHECK_EQ(pkt_auto_may_answer(&a, t, PKT, RADIO_FM, 1), PKT_AUTO_YES);
        pkt_auto_connected(&a, t);
        pkt_auto_ended(&a, t + 5);
    }
    CHECK_EQ(pkt_auto_may_answer(&a, t, PKT, RADIO_FM, 1), PKT_AUTO_HOUR_CONNS);
    pkt_auto_air(&a, t, 299000);
    CHECK_EQ(pkt_auto_may_key(&a, t), 1);
    CHECK_EQ(pkt_auto_may_answer(&a, t + 3600, MHZ(28.150), RADIO_FM, 1), PKT_AUTO_BAND + TXG_AUTO_BELOW_6M);
    CHECK_EQ(pkt_auto_may_answer(&a, t + 3600, MHZ(144.390), RADIO_FM, 1), PKT_AUTO_BAND + TXG_AUTO_KEEPOUT);
    CHECK_EQ(pkt_auto_may_answer(&a, t + 3600, PKT, RADIO_FM, 0), PKT_AUTO_TX_OFF);
    /* out of range: refused, the limits as they were */
    c.v[PKT_CFG_WINDOW] = 8;
    CHECK_EQ(pkt_auto_config(&a, &c), -1);
    CHECK_EQ(a.cfg.v[PKT_CFG_WINDOW], PKT_WINDOW);
    CHECK_EQ(a.cfg.v[PKT_CFG_CONNS], 10);
    CHECK_EQ(pkt_auto_config(&a, 0), -1);
    /* AUTO OFF at every start whatever the limits */
    pkt_auto_init(&a);
    CHECK_EQ(pkt_auto_on(&a), 0);
}

int main(void)
{
    start_off();
    answers();
    per_hour();
    connection();
    air();
    limits();
    configured();
    return check_done("test_pkt_auto");
}
