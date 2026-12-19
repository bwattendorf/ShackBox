/* The packet BBS's automatic control: see pkt_auto.h */
#include "lib.h"
#include "pkt_auto.h"
#include "tx_guard.h"

void pkt_auto_init(struct pkt_auto *a)
{
    memset(a, 0, sizeof *a);            /* AUTO OFF, nothing counted */
    pkt_cfg_defaults(&a->cfg);
}

int pkt_auto_config(struct pkt_auto *a, const struct pkt_cfg *c)
{
    if (!c || !pkt_cfg_valid(c))
        return -1;
    a->cfg = *c;
    return 0;
}

void pkt_auto_set(struct pkt_auto *a, int on)
{
    a->on = !!on;                       /* the hour's counts stay */
}

int pkt_auto_on(const struct pkt_auto *a)
{
    return a->on;
}

static int hour_conns(const struct pkt_auto *a, uint32_t now_s)
{
    int n = 0;

    for (int i = 0; i < a->n_conn && i < PKT_CFG_CONNS_MAX; i++)
        n += now_s - a->conn_at[i] < 3600u;
    return n;
}

uint32_t pkt_auto_air_ms(const struct pkt_auto *a, uint32_t now_s)
{
    uint32_t m = now_s / 60, sum = 0;

    for (int i = 0; i < 60; i++)        /* the minutes of the last hour, this one included */
        if (a->air_stamp[i] && m - (a->air_stamp[i] - 1) < 60u)
            sum += a->air_min[i];
    return sum;
}

void pkt_auto_air(struct pkt_auto *a, uint32_t now_s, uint32_t ms)
{
    uint32_t m = now_s / 60;
    int i = (int)(m % 60);

    if (a->air_stamp[i] != m + 1) {     /* a minute an hour or more old: its slot again */
        a->air_stamp[i] = m + 1;
        a->air_min[i] = 0;
    }
    a->air_min[i] += ms;
}

int pkt_auto_may_key(const struct pkt_auto *a, uint32_t now_s)
{
    return pkt_auto_air_ms(a, now_s) < a->cfg.v[PKT_CFG_AIR_S] * 1000u;
}

/* what holds both before and during a connection */
static int common(const struct pkt_auto *a, uint32_t now_s, uint32_t hz, int mode, int tx_on)
{
    int band;

    if (!a->on)
        return PKT_AUTO_IS_OFF;
    if (!tx_on)
        return PKT_AUTO_TX_OFF;
    band = tx_guard_auto_digital(hz, mode);
    if (band != TXG_AUTO_OK)
        return PKT_AUTO_BAND + band;
    if (!pkt_auto_may_key(a, now_s))
        return PKT_AUTO_HOUR_AIR;
    return PKT_AUTO_YES;
}

int pkt_auto_may_answer(struct pkt_auto *a, uint32_t now_s, uint32_t hz, int mode, int tx_on)
{
    int why = common(a, now_s, hz, mode, tx_on);

    if (why != PKT_AUTO_YES)
        return why;
    if (a->rest_until && (int32_t)(now_s - a->rest_until) < 0)
        return PKT_AUTO_REST;
    if (hour_conns(a, now_s) >= a->cfg.v[PKT_CFG_CONNS])
        return PKT_AUTO_HOUR_CONNS;
    return PKT_AUTO_YES;
}

void pkt_auto_connected(struct pkt_auto *a, uint32_t now_s)
{
    int oldest = 0;

    if (a->n_conn < PKT_CFG_CONNS_MAX) {
        oldest = a->n_conn++;
    } else {
        for (int i = 1; i < PKT_CFG_CONNS_MAX; i++)
            if (now_s - a->conn_at[i] > now_s - a->conn_at[oldest])
                oldest = i;
    }
    a->conn_at[oldest] = now_s;
    a->start_s = a->heard_s = now_s;
}

void pkt_auto_heard(struct pkt_auto *a, uint32_t now_s)
{
    a->heard_s = now_s;
}

int pkt_auto_check(struct pkt_auto *a, uint32_t now_s, uint32_t hz, int mode, int tx_on)
{
    int why = common(a, now_s, hz, mode, tx_on);

    if (why != PKT_AUTO_YES)
        return why;
    if (now_s - a->start_s >= a->cfg.v[PKT_CFG_CONN_MIN] * 60u)
        return PKT_AUTO_TOO_LONG;
    if (now_s - a->heard_s >= a->cfg.v[PKT_CFG_IDLE_MIN] * 60u)
        return PKT_AUTO_IDLE;
    return PKT_AUTO_YES;
}

void pkt_auto_ended(struct pkt_auto *a, uint32_t now_s)
{
    a->rest_until = now_s + a->cfg.v[PKT_CFG_REST_S];
    if (!a->rest_until)
        a->rest_until = 1;              /* 0 is none */
}

static const char *const text[] = {
    [PKT_AUTO_YES] = "answering",
    [PKT_AUTO_IS_OFF] = "AUTO is OFF",
    [PKT_AUTO_TX_OFF] = "Transmit is OFF",
    [PKT_AUTO_REST] = "resting after a connection",
    [PKT_AUTO_HOUR_CONNS] = "connections for this hour used",
    [PKT_AUTO_HOUR_AIR] = "transmit time for this hour used",
    [PKT_AUTO_TOO_LONG] = "connection time up",
    [PKT_AUTO_IDLE] = "caller idle",
};

const char *pkt_auto_text(int why)
{
    if (why >= PKT_AUTO_BAND && why < PKT_AUTO_BAND + TXG_AUTO_N)
        return tx_guard_auto_text(why - PKT_AUTO_BAND);
    return why >= 0 && why < (int)(sizeof text / sizeof text[0]) && text[why] ? text[why] : "?";
}
