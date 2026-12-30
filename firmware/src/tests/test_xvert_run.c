/* The transverter in use (app/xvert_run.c, #158) with the real tx_guard,
 * SPLIT (drivers/txfreq.c) and duplex: what ACCEPT sets, the dial followed,
 * OFF putting it back; and what tx_guard then lets out, for every source:
 * nothing while locked, held or outside the limits, and no power over the
 * transverter's. Frequencies: EA5SW's QO-100 examples. */
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "radio.h"
#include "duplex.h"
#include "settings.h"
#include "tx_guard.h"
#include "txfreq.h"
#include "../app/tx_enable.h"
#include "../app/xvert_run.h"

struct radio_state radio;
struct radio_tx_state radio_tx;
static struct settings set;
static int leaves, no_rx;
int remote_local(void) { return 1; }
void settings_get(struct settings *s) { *s = set; }
void settings_set(const struct settings *s) { set = *s; }
void settings_update(int (*f)(struct settings *s, void *arg), void *arg) { f(&set, arg); }
void radio_request(uint32_t hz, int mode) { radio.hz = hz; (void)mode; }
int radio_can_tune(uint32_t hz) { (void)hz; return !no_rx; }
int cp_tune_leave(uint32_t hz, int mode) { (void)hz; (void)mode; leaves++; return 0; }

static const char csv[] =
    "SAT70,A,B,432500000,10057000000,0,144500000,144000000,146000000,2255500000,0,1,-8089500000,10\n"
    "SAT2,A,B,144500000,10345000000,0,432500000,430000000,440000000,1968000000,0,1,-8089500000,25\n"
    "23CM,A,B,144200000,1152000000,0,144200000,144000000,146000000,1152000000,0,1,0,5\n"
    "RXONLY,A,B,144200000,1152000000,0,144200000,144000000,146000000,1152000000,0,1,0,0\n";
static struct xvert l[XVERT_MAX];
static int str_is(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }

static int key(int src, uint32_t hz) { return tx_guard_may_key(src, hz, RADIO_USB, 0); }

/* no source gets out on @hz because of @why */
static void none(uint32_t hz, int why)
{
    for (int s = 0; s < TXG_SRC_N; s++)
        CHECK(key(s, hz) != TXG_OK);
    CHECK_EQ(key(TXG_SRC_MIC, hz), why);
    CHECK_EQ(tx_guard_ptt_why(hz, RADIO_USB, 0, 0), why);
    CHECK_EQ(tx_guard_freq(hz, RADIO_USB, 0), why);
}

static void ready(void)
{
    memset(&set, 0, sizeof set);
    memset(&radio_tx, 0, sizeof radio_tx);
    tx_guard_init();
    duplex_init();
    txfreq_init();
    tx_guard_hold(TXG_HOLD_NONE);
    tx_guard_set_region(TXG_REGION_US, 1);
    tx_guard_set_max_power(100);
    tx_guard_set_enabled(1);
    radio.rx = 1;
    radio.mode = RADIO_USB;
    radio.hz = 14200000;
    xvert_run_load(&set);
    xvert_run_unlock(0);
}

int main(void)
{
    int bad, why;
    uint32_t tx;
    char t[40];

    CHECK_EQ(xvert_parse(csv, sizeof csv - 1, l, &bad, &why), 4);
    CHECK_EQ(XVERT_TX_BENCHED, 0);              /* built locked (Makefile), so both ways are seen; it ships open since
                                                   its bench, 2026-12-30 (tools/test_tx_paths.py) */

    ready();
    CHECK_EQ(tx_guard_freq(144200000, RADIO_USB, 0), TXG_OK);
    CHECK_EQ(xvert_run_state(), XVR_OFF);
    CHECK(!xvert_run_text(t, sizeof t, 144200000, 0));
    xvert_run_dial(144200000);                  /* none on: nothing moves */
    CHECK_EQ(tx_guard_xvert_how(), TXG_XV_NONE);

    /* locked: receive set, nothing out anywhere */
    duplex_set(DUP_MINUS);
    CHECK_EQ(xvert_run_accept(&l[0]), 0);
    CHECK_EQ(xvert_run_state(), XVR_ON);
    CHECK_EQ(set.xvert_on, TXG_XV_SAVED_ON);
    CHECK_EQ(radio.hz, 432500000);
    CHECK(txfreq_split() && txfreq_split_hz() == 144500000 && txfreq_cross(432500000, 144500000));
    CHECK_EQ(duplex_get(), DUP_SIMPLEX);
    none(144500000, TXG_XVERT);
    none(432500000, TXG_XVERT);
    none(14200000, TXG_XVERT);
    CHECK(xvert_run_text(t, sizeof t, 432510000, 0) && str_is(t, "XV 10489.510.0"));
    CHECK(xvert_run_text(t, sizeof t, 144510000, 1) && str_is(t, "TX 2400.010.0"));
    CHECK(xvert_run_text(t, sizeof t, 14200000, 0) && str_is(t, "XV ---"));

    /* unlocked for the bench: at the next look at the dial */
    xvert_run_unlock(1);
    xvert_run_dial(432500000);
    CHECK_EQ(tx_guard_xvert_how(), TXG_XV_ON);
    CHECK_EQ(key(TXG_SRC_MIC, 144500000), TXG_OK);
    none(432500000, TXG_XVERT_OUT);             /* the frequency shown: SPLIT off, or a source that knows no SPLIT */
    none(14200000, TXG_XVERT_OUT);
    none(144000000 - 1, TXG_XVERT_OUT);
    none(146000000, TXG_XVERT_OUT);             /* the emission over the edge, not only the carrier */
    CHECK_EQ(key(TXG_SRC_MIC, 145990000), TXG_OK);
    for (int p = 1; p <= 100; p++) {            /* no ceiling over the transverter's 10 % */
        tx_guard_set_max_power(p);
        CHECK_EQ(tx_guard_ceiling(), p < 10 ? p : 10);
        CHECK(tx_guard_ceiling_now() <= 10 && tx_guard_sweep_ceiling() <= 10 && tx_guard_power(100) <= 10);
        CHECK(tx_guard_ceiling_at(144500000, RADIO_USB, 0) <= 10);
    }

    /* the dial followed, and past the limits: held, never the limit */
    xvert_run_dial(432750000);
    CHECK_EQ(txfreq_split_hz(), 144750000);
    CHECK_EQ(key(TXG_SRC_MIC, 144750000), TXG_OK);
    xvert_run_dial(431000000);
    none(144750000, TXG_XVERT);
    xvert_run_dial(7100000);                    /* another band */
    none(7100000, TXG_XVERT);
    xvert_run_dial(432600000);
    CHECK_EQ(key(TXG_SRC_MIC, 144600000), TXG_OK);
    txfreq_set_split(0);                        /* the operator's SPLIT key: the receive frequency is refused */
    none(432600000, TXG_XVERT_OUT);

    /* while sending nothing changes */
    radio_tx.on = 1;
    CHECK_EQ(xvert_run_accept(&l[1]), -1);
    CHECK_EQ(xvert_run_off(), -1);
    xvert_run_dial(432900000);
    CHECK_EQ(txfreq_split_hz(), 144600000);
    radio_tx.on = 0;

    /* another one straight after, then OFF: the radio's own again */
    CHECK_EQ(xvert_run_accept(&l[1]), 0);
    CHECK_EQ(txfreq_split_hz(), 432000000);
    CHECK_EQ(tx_guard_ceiling(), 25);
    none(144500000, TXG_XVERT_OUT);
    CHECK_EQ(xvert_run_accept(&l[2]), 0);       /* one band: no SPLIT */
    CHECK(!txfreq_split() && !xvert_run_now()->rx_high);
    CHECK_EQ(key(TXG_SRC_MIC, 144200000), TXG_OK);
    CHECK_EQ(xvert_run_accept(&l[3]), 0);       /* receive only, unlocked or not */
    none(144200000, TXG_XVERT);
    no_rx = 1;
    CHECK_EQ(xvert_run_accept(&l[0]), -2);
    none(144200000, TXG_XVERT);                 /* the one before stays */
    no_rx = 0;
    CHECK_EQ(xvert_run_off(), 0);
    CHECK_EQ(set.xvert_on, 0);
    CHECK_EQ(xvert_run_state(), XVR_OFF);
    CHECK(!txfreq_split() && txfreq_xband() == TXF_XB_OFF);
    CHECK_EQ(duplex_get(), DUP_MINUS);
    CHECK_EQ(tx_guard_ceiling(), 100);
    CHECK_EQ(key(TXG_SRC_MIC, 432600000), TXG_OK);

    /* a restart, or a card app, with one on: held until ACCEPT or OFF */
    CHECK_EQ(xvert_run_accept(&l[2]), 0);
    for (int again = 0; again < 2; again++) {
        tx_guard_init();
        tx_enable_load(&set);
        tx_guard_hold(TXG_HOLD_NONE);
        tx_guard_set_enabled(1);
        xvert_run_load(&set);
        CHECK_EQ(xvert_run_state(), XVR_WAS_ON);
        CHECK(!xvert_run_now());
        CHECK_EQ(tx_guard_freq(144200000, RADIO_USB, 0), TXG_XVERT);
        xvert_run_dial(144200000);
        CHECK_EQ(tx_guard_xvert_how(), TXG_XV_HOLD);
    }
    CHECK_EQ(xvert_run_off(), 0);
    CHECK_EQ(tx_guard_freq(144200000, RADIO_USB, 0), TXG_OK);
    for (int v = 0; v < 256; v++) {
        set.xvert_on = (uint8_t)v;
        tx_enable_load(&set);
        CHECK_EQ(tx_guard_xvert_how(), v == TXG_XV_SAVED_ON ? TXG_XV_HOLD : TXG_XV_NONE);
    }
    /* limits that make no sense: held */
    tx_guard_xvert(TXG_XV_ON, 145000000, 144000000, 10);
    CHECK_EQ(tx_guard_xvert_how(), TXG_XV_HOLD);
    tx_guard_xvert(TXG_XV_ON, 144000000, 146000000, 0);
    CHECK_EQ(tx_guard_xvert_how(), TXG_XV_HOLD);
    tx_guard_xvert(TXG_XV_ON, 144000000, 146000000, 101);
    CHECK_EQ(tx_guard_xvert_how(), TXG_XV_HOLD);
    tx_guard_xvert(99, 144000000, 146000000, 10);
    CHECK_EQ(tx_guard_xvert_how(), TXG_XV_HOLD);
    /* a dial from end to end: what goes out is the sum's, inside the limits */
    CHECK_EQ(xvert_run_accept(&l[0]), 0);
    for (uint32_t hz = 430000000; hz <= 440000000; hz += 9973) {
        xvert_run_dial(hz);
        if (tx_guard_xvert_how() == TXG_XV_ON)
            CHECK(xvert_tx_for(&l[0], hz, &tx) && tx == txfreq_split_hz() && tx >= 144000000 && tx <= 146000000 &&
                  xvert_tx_air(&l[0], tx) == xvert_rx_air(&l[0], hz) - 8089500000ll);
    }
    CHECK(leaves > 0);
    return check_done("test_xvert_run");
}
