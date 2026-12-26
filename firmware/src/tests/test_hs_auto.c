/* hs_auto.c: the hotspot's automatic RF-mode finder. One receiver, so it
 * steps through the enabled modes between calls, holds the mode it hears a
 * call in and tries it first next time, and never moves while a call is on,
 * the operator is busy, or in FIXED mode. Callsigns and IDs do not appear;
 * these are timing and mode-choice checks only. */
#include "host.h"
#include "../app/hs_auto.c"

#define DWELL 400u
#define SETTLE 80u
#define STEP (DWELL + SETTLE)

static void fresh(struct hs_auto *a)
{
    hs_auto_init(a, DWELL, SETTLE);
}

/* FIXED never changes the mode, however the modes are set */
static void fixed_leaves_alone(void)
{
    struct hs_auto a;
    int m = 99;
    uint32_t t = 1000;

    fresh(&a);
    CHECK_EQ(hs_auto_set(&a, HSM_BIT(HSM_DMR) | HSM_BIT(HSM_YSF), 0, t), 0);
    CHECK_EQ(hs_auto_is_auto(&a), 0);
    CHECK_EQ(hs_auto_mode(&a), -1);
    for (int i = 0; i < 20; i++) {
        t += STEP * 2;
        CHECK_EQ(hs_auto_poll(&a, 0, t, &m), 0);
    }
    CHECK_EQ(m, 99);                    /* untouched */
    CHECK_EQ(hs_auto_worst_lost_ms(&a), 0);
}

/* AUTO with one mode parks there and never cycles (nothing to cycle to) */
static void one_mode(void)
{
    struct hs_auto a;
    int m = -5;
    uint32_t t = 0;

    fresh(&a);
    CHECK_EQ(hs_auto_set(&a, HSM_BIT(HSM_M17), 1, t), 1);   /* changed from -1 to M17 */
    CHECK_EQ(hs_auto_mode(&a), HSM_M17);
    CHECK_EQ(hs_auto_enabled_count(&a), 1);
    CHECK_EQ(hs_auto_worst_lost_ms(&a), 0);
    for (int i = 0; i < 10; i++) {
        t += STEP * 2;
        CHECK_EQ(hs_auto_poll(&a, 0, t, &m), 0);            /* no change: only one */
    }
    CHECK_EQ(hs_auto_mode(&a), HSM_M17);
}

/* AUTO steps through exactly the enabled modes, in a stable cycle, only
 * once a mode's dwell passes with nothing heard */
static void cycles_enabled_only(void)
{
    struct hs_auto a;
    unsigned en = HSM_BIT(HSM_DSTAR) | HSM_BIT(HSM_DMR) | HSM_BIT(HSM_M17);
    int m = -1, seen = 0;
    uint32_t t = 0;

    fresh(&a);
    hs_auto_set(&a, en, 1, t);
    CHECK_EQ(hs_auto_enabled_count(&a), 3);
    CHECK_EQ(hs_auto_mode(&a), HSM_DSTAR);               /* lowest enabled first */
    /* before the dwell: no step */
    t += DWELL;                                          /* just short of dwell+settle */
    CHECK_EQ(hs_auto_poll(&a, 0, t, &m), 0);
    /* after dwell+settle: one step */
    for (int i = 0; i < 9; i++) {
        t += STEP + 1;
        CHECK_EQ(hs_auto_poll(&a, 0, t, &m), 1);
        /* only enabled modes ever appear */
        CHECK(m == HSM_DSTAR || m == HSM_DMR || m == HSM_M17);
        if (m == HSM_M17)
            seen = 1;
    }
    CHECK(seen);
    /* P25/YSF/NXDN were never chosen */
    CHECK_EQ(hs_auto_worst_lost_ms(&a), 2u * STEP);      /* (3-1) cycles */
    CHECK_EQ(hs_auto_typical_lost_ms(&a), 0);
}

/* a call holds the mode through the whole dwell cycle; its mode is tried
 * first after it ends */
static void holds_then_tries_first(void)
{
    struct hs_auto a;
    unsigned en = HSM_BIT(HSM_DSTAR) | HSM_BIT(HSM_DMR) | HSM_BIT(HSM_YSF);
    int m = -1;
    uint32_t t = 0;

    fresh(&a);
    hs_auto_set(&a, en, 1, t);
    /* step until parked in DMR */
    while (hs_auto_mode(&a) != HSM_DMR) {
        t += STEP + 1;
        hs_auto_poll(&a, 0, t, &m);
    }
    /* a DMR call begins */
    hs_auto_call_begin(&a, t);
    CHECK_EQ(hs_auto_held(&a), 1);
    /* no cycling while held, even long past the dwell */
    for (int i = 0; i < 10; i++) {
        t += STEP * 2;
        CHECK_EQ(hs_auto_poll(&a, 0, t, &m), 0);
        CHECK_EQ(hs_auto_mode(&a), HSM_DMR);
    }
    /* the call ends; the caller holds the floor (busy) through the hang */
    hs_auto_call_end(&a, t);
    CHECK_EQ(hs_auto_held(&a), 0);
    for (int i = 0; i < 5; i++) {       /* busy: still DMR, a reply comes back in DMR */
        t += STEP;
        CHECK_EQ(hs_auto_poll(&a, 1, t, &m), 0);
        CHECK_EQ(hs_auto_mode(&a), HSM_DMR);
    }
    /* the floor frees: DMR (last heard) is where it stays first, then it
     * cycles if nothing new comes */
    CHECK_EQ(hs_auto_mode(&a), HSM_DMR);
    t += STEP + 1;
    CHECK_EQ(hs_auto_poll(&a, 0, t, &m), 1);             /* now it steps on */
    CHECK(m != HSM_DMR);
    /* a mid-cycle config touch keeps the current valid mode (it does not
     * jump back to last-heard); only (re)activating from FIXED re-parks */
    CHECK_EQ(hs_auto_set(&a, en, 1, t), 0);
    CHECK(hs_auto_mode(&a) != HSM_DMR);
}

/* busy (a call on either side, the hang time, transmitting, operator) and
 * off both stop every change */
static void never_moves_when_busy_or_off(void)
{
    struct hs_auto a;
    unsigned en = HSM_ALL;
    int m = -1, start;
    uint32_t t = 0;

    fresh(&a);
    hs_auto_set(&a, en, 1, t);
    start = hs_auto_mode(&a);
    for (int i = 0; i < 20; i++) {      /* busy the whole time */
        t += STEP * 3;
        CHECK_EQ(hs_auto_poll(&a, 1, t, &m), 0);
    }
    CHECK_EQ(hs_auto_mode(&a), start);  /* never moved */

    /* turning AUTO off clears the finder; the caller then restores the
     * operator's own mode */
    CHECK_EQ(hs_auto_set(&a, en, 0, t), 1);              /* mode went to -1 */
    CHECK_EQ(hs_auto_mode(&a), -1);
    CHECK_EQ(hs_auto_is_auto(&a), 0);
    t += STEP * 3;
    CHECK_EQ(hs_auto_poll(&a, 0, t, &m), 0);             /* off: nothing */
}

/* a held call whose mode is turned off in SETUP is dropped, and an empty
 * enabled set deactivates */
static void mode_turned_off_and_empty(void)
{
    struct hs_auto a;
    int m = -1;
    uint32_t t = 0;

    fresh(&a);
    hs_auto_set(&a, HSM_BIT(HSM_DMR) | HSM_BIT(HSM_YSF), 1, t);
    while (hs_auto_mode(&a) != HSM_DMR) {
        t += STEP + 1;
        hs_auto_poll(&a, 0, t, &m);
    }
    hs_auto_call_begin(&a, t);
    CHECK_EQ(hs_auto_held(&a), 1);
    /* operator turns DMR off, keeps YSF: the held DMR call is dropped and
     * the finder moves to YSF */
    hs_auto_set(&a, HSM_BIT(HSM_YSF), 1, t);
    CHECK_EQ(hs_auto_held(&a), 0);
    CHECK_EQ(hs_auto_mode(&a), HSM_YSF);
    /* everything off: inactive, mode -1 */
    CHECK_EQ(hs_auto_set(&a, 0, 1, t), 1);
    CHECK_EQ(hs_auto_is_auto(&a), 0);
    CHECK_EQ(hs_auto_mode(&a), -1);
}

/* the last-heard mode survives an off/on cycle and is tried first on AUTO */
static void last_heard_persists(void)
{
    struct hs_auto a;
    unsigned en = HSM_BIT(HSM_DSTAR) | HSM_BIT(HSM_M17);
    int m = -1;
    uint32_t t = 0;

    fresh(&a);
    hs_auto_set(&a, en, 1, t);
    while (hs_auto_mode(&a) != HSM_M17) {
        t += STEP + 1;
        hs_auto_poll(&a, 0, t, &m);
    }
    hs_auto_call_begin(&a, t);
    hs_auto_call_end(&a, t);
    hs_auto_set(&a, en, 0, t);           /* FIXED */
    CHECK_EQ(hs_auto_mode(&a), -1);
    hs_auto_set(&a, en, 1, t);           /* AUTO again */
    CHECK_EQ(hs_auto_mode(&a), HSM_M17); /* last heard, tried first */
}

/* sent to a mode by the caller: the finder goes on from it */
static void put(void)
{
    struct hs_auto a;
    int m = -1;

    hs_auto_init(&a, HS_AUTO_DWELL_MS, HS_AUTO_SETTLE_MS);
    hs_auto_put(&a, HSM_DMR, 0);
    CHECK_EQ(hs_auto_mode(&a), -1);             /* inactive */
    hs_auto_set(&a, HSM_BIT(HSM_DSTAR) | HSM_BIT(HSM_DMR) | HSM_BIT(HSM_YSF), 1, 0);
    hs_auto_put(&a, HSM_M17, 0);
    CHECK_EQ(hs_auto_mode(&a), HSM_DSTAR);      /* not enabled */
    hs_auto_put(&a, HSM_DMR, 1000);
    CHECK_EQ(hs_auto_mode(&a), HSM_DMR);
    CHECK_EQ(hs_auto_poll(&a, 0, 1000 + HS_AUTO_DWELL_MS - 1, &m), 0);  /* its dwell anew */
    CHECK_EQ(hs_auto_poll(&a, 0, 1000 + HS_AUTO_DWELL_MS + HS_AUTO_SETTLE_MS, &m), 1);
    CHECK_EQ(m, HSM_YSF);
    hs_auto_call_begin(&a, 3000);
    hs_auto_put(&a, HSM_YSF, 3000);
    CHECK_EQ(hs_auto_held(&a), 1);
    hs_auto_put(&a, HSM_DMR, 3000);
    CHECK_EQ(hs_auto_held(&a), 0);
}

int main(void)
{
    put();
    fixed_leaves_alone();
    one_mode();
    cycles_enabled_only();
    holds_then_tries_first();
    never_moves_when_busy_or_off();
    mode_turned_off_and_empty();
    last_heard_persists();
    return check_done("test_hs_auto");
}
