/* The transverter in use: see xvert_run.h */
#define LOG_TAG "xvert"
#include "duplex.h"
#include "lib.h"
#include "log.h"
#include "radio.h"
#include "settings.h"
#include "tx_guard.h"
#include "txfreq.h"
#include "cp_tune.h"
#include "xvert_run.h"

static struct xvert now;
static int state;
static volatile int unlocked;
static int was_unlocked;
static uint32_t at;                     /* the dial the limits and SPLIT stand for; 0 none */
static struct {
    int split, xband, dup;
    uint32_t split_hz;
} was;

static int put_on(struct settings *s, void *arg)
{
    uint8_t v = *(const uint8_t *)arg;

    if (s->xvert_on == v)
        return 0;
    s->xvert_on = v;
    return 1;
}

static void keep(int on)
{
    uint8_t v = on ? TXG_XV_SAVED_ON : 0;

    settings_update(put_on, &v);
}

void xvert_run_load(const struct settings *s)
{
    state = s->xvert_on == TXG_XV_SAVED_ON ? XVR_WAS_ON : XVR_OFF;     /* tx_guard holds: tx_enable_load */
}

int xvert_run_state(void)
{
    return state;
}

const struct xvert *xvert_run_now(void)
{
    return state == XVR_ON ? &now : 0;
}

int xvert_run_tx_locked(void)
{
    return !XVERT_TX_BENCHED && !unlocked;
}

void xvert_run_unlock(int on)
{
    unlocked = !!on;
}

/* SPLIT and tx_guard for the dial at @hz: held first, open last */
static void apply(uint32_t hz)
{
    uint32_t tx;

    at = hz;
    was_unlocked = unlocked;
    tx_guard_xvert(TXG_XV_HOLD, 0, 0, 0);
    if (!xvert_in_band(&now, hz) || !xvert_tx_for(&now, hz, &tx))
        return;                         /* no transmit frequency from here: held */
    if (xvert_split(&now)) {
        if (now.link || !txfreq_split())
            txfreq_set_split_hz(tx);    /* not linked: the operator's own once it is on */
        txfreq_set_xband(TXF_XB_ON);    /* only a 2 m and 70 cm pair is one (txfreq.h) */
        txfreq_set_split(1);
    } else {
        txfreq_set_split(0);
    }
    if (now.max_pct && !xvert_run_tx_locked())
        tx_guard_xvert(TXG_XV_ON, now.tx_min, now.tx_max, now.max_pct);
}

static void put_back(void)
{
    txfreq_set_split(was.split);
    if (was.split_hz)
        txfreq_set_split_hz(was.split_hz);
    txfreq_set_xband(was.xband);
    if (was.dup == DUP_SIMPLEX)
        duplex_clear();
    else
        duplex_set(was.dup);
}

int xvert_run_accept(const struct xvert *x)
{
    if (radio_tx.on)
        return -1;
    if (!radio.rx || !radio_can_tune(x->if_rx) || cp_tune_leave(x->if_rx, radio.mode))
        return -2;
    tx_guard_xvert(TXG_XV_HOLD, 0, 0, 0);       /* before anything moves */
    if (state == XVR_ON) {
        put_back();                     /* one for another: the radio's own kept once */
    }
    was.split = txfreq_split();
    was.split_hz = txfreq_split_hz();
    was.xband = txfreq_xband();
    was.dup = duplex_get();
    now = *x;
    state = XVR_ON;
    keep(1);
    duplex_clear();
    txfreq_set_split(0);
    radio_request(now.if_rx, -1);
    apply(now.if_rx);
    LOGW("%s on, transmit %s", now.name, tx_guard_xvert_how() == TXG_XV_ON ? "within its limits" : "held");
    return 0;
}

int xvert_run_off(void)
{
    if (radio_tx.on)
        return -1;
    if (state == XVR_ON)
        put_back();
    state = XVR_OFF;
    at = 0;
    keep(0);
    tx_guard_xvert(TXG_XV_NONE, 0, 0, 0);
    LOGW("off: the radio's own frequency and power again");
    return 0;
}

void xvert_run_dial(uint32_t hz)
{
    if (state == XVR_ON && !radio_tx.on && hz && (hz != at || unlocked != was_unlocked))
        apply(hz);
}

int xvert_run_text(char *t, int size, uint32_t hz, int sending)
{
    char f[24];
    int64_t air;
    int n;

    if (state != XVR_ON)
        return 0;
    air = sending ? xvert_tx_air(&now, hz) : xvert_in_band(&now, hz) ? xvert_rx_air(&now, hz) : 0;
    xvert_text(f, sizeof f, air);
    for (n = 0; f[n] && f[n] != ' '; n++)
        ;
    f[air > 0 ? n - 1 : n] = 0;         /* no " MHz", and to 100 Hz: the line is short */
    n = format(t, size, sending ? "TX%s%s" : "XV%s%s", air > 0 ? "" : " ", f);
    if (n > XVERT_TEXT_MAX)             /* "10489.500.0": into the big digits beside it, which show the rest */
        n = XVERT_TEXT_MAX;
    if (n > 0 && t[n - 1] == '.')
        n--;
    t[n] = 0;
    return 1;
}
