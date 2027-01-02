/* SCAN: see scan.h */
#include "dials.h"
#include "input.h"
#include "keys.h"
#include "scan.h"

/* channel @k of the step's grid, Hz (nearest) */
static uint32_t hz_of(const struct scan *s, int64_t k)
{
    return (uint32_t)((k * s->cfg.num + s->cfg.den / 2) / s->cfg.den);
}

/* the next memory channel holding one after @ch, round the end; -1 none */
static int next_mem(const struct scan *s, int ch, struct mem_ch *c)
{
    for (int i = 1; i <= MEM_N; i++) {
        int n = (ch + i) % MEM_N;

        if (s->cfg.get(n, c))
            return n;
    }
    return -1;
}

/* one channel on: 0, or -1 if there is none */
static int step(struct scan *s)
{
    if (s->cfg.kind == SCAN_MEM) {
        struct mem_ch c;
        int n = next_mem(s, s->ch, &c);

        if (n < 0)                      /* emptied while scanning */
            return -1;
        s->ch = n;
        s->hz = c.hz;
        s->mode = c.mode;
    } else {
        s->k = s->k >= s->k_hi ? s->k_lo : s->k + 1;
        s->hz = hz_of(s, s->k);
        s->mode = s->cfg.mode;
    }
    return 0;
}

/* on to the next channel the radio may tune (cfg.ok): SCAN_TUNING there;
 * SCAN_OFF if a whole round finds none */
static void advance(struct scan *s, uint32_t now)
{
    int64_t round = s->cfg.kind == SCAN_MEM ? MEM_N : s->k_hi - s->k_lo + 1;

    for (int64_t i = 0;; i++) {
        if (step(s) < 0 || i >= round) {
            s->state = SCAN_OFF;
            return;
        }
        if (!s->cfg.ok || s->cfg.ok(s->mode, s->hz))
            break;
        if (i >= SCAN_SKIP_MAX)         /* a long refused stretch: on next poll */
            break;                      /* (asked; WAITING skips it) */
    }
    s->state = SCAN_TUNING;
    s->t = now;
}

int scan_start(struct scan *s, const struct scan_cfg *cfg, uint32_t hz, uint32_t now_ms)
{
    s->cfg = *cfg;
    s->state = SCAN_OFF;
    if (cfg->kind == SCAN_MEM) {
        struct mem_ch c;
        int at = -1;

        if (!cfg->get)
            return -1;
        /* from the channel the radio is on, if it is one; else from the top */
        for (int i = 0; i < MEM_N && at < 0; i++)
            if (cfg->get(i, &c) && c.hz == hz)
                at = i;
        s->ch = at >= 0 ? at : MEM_N - 1;
        if (next_mem(s, s->ch, &c) < 0)
            return -1;                  /* no channels */
    } else {
        if (!cfg->num || !cfg->den || cfg->lo >= cfg->hi)
            return -1;
        s->k_lo = ((int64_t)cfg->lo * cfg->den + cfg->num - 1) / cfg->num;   /* the first inside */
        s->k_hi = (int64_t)cfg->hi * cfg->den / cfg->num;                     /* the last inside */
        if (s->k_lo > s->k_hi)
            return -1;
        s->k = ((int64_t)hz * cfg->den + cfg->num / 2) / cfg->num;            /* the nearest */
        if (s->k < s->k_lo || s->k > s->k_hi)
            s->k = s->k_hi;             /* outside: from the bottom edge (next wraps) */
    }
    advance(s, now_ms);
    return s->state == SCAN_OFF ? -1 : 0;
}

void scan_stop(struct scan *s)
{
    s->state = SCAN_OFF;
}

int scan_running(const struct scan *s)
{
    return s->state != SCAN_OFF;
}

int scan_poll(struct scan *s, uint32_t now, uint32_t hz_now, int open, uint32_t *hz, int *mode)
{
    for (;;) {
        switch (s->state) {
        case SCAN_OFF:
            return 0;
        case SCAN_TUNING:               /* ask for it, then wait for the radio */
            *hz = s->hz;
            *mode = s->mode;
            scan_look_begin(&s->look, s->hz, s->mode);
            s->state = SCAN_WAITING;
            s->t = now;
            return 1;
        case SCAN_WAITING:
            if (hz_now != s->hz && now - s->t < SCAN_TUNE_MS)
                return 0;
            if (hz_now && hz_now != s->hz) {
                advance(s, now);        /* still elsewhere: refused, skipped */
                continue;
            }
            s->state = SCAN_SETTLING;   /* there (or not known): settle from now */
            s->t = now;
            continue;
        case SCAN_SETTLING:
            if (now - s->t >= SCAN_SETTLE_MS)
                s->t = now;
            else if (scan_look_empty(&s->look) || scan_look_signal(&s->look))
                s->t += SCAN_SETTLE_MS; /* known already; the dwell, if it comes to that, no shorter */
            else
                return 0;
            s->state = SCAN_LISTENING;
            continue;
        case SCAN_LISTENING:
            if (open && !scan_look_stale_open(&s->look, now)) {
                scan_look_count.heard++;
                /* a signal: held there, or (resume off) the scan ends */
                s->state = s->cfg.resume ? SCAN_HOLDING : SCAN_OFF;
                s->t = now;
                return 0;
            }
            if (scan_look_empty(&s->look))
                scan_look_count.early++;
            else if ((int32_t)(now - (s->t + scan_look_dwell(&s->look, now, SCAN_DWELL_MS))) < 0)
                return 0;
            else
                scan_look_count.full++;
            advance(s, now);
            continue;
        case SCAN_HOLDING:
            if (open) {
                s->t = now;             /* the signal still there */
                return 0;
            }
            if (now - s->t < SCAN_RESUME_MS)
                return 0;
            advance(s, now);
            continue;
        }
    }
}

int scan_stopped_by(int type, int id, int value)
{
    return type == INPUT_KEY ? value && id != KEY_AF_PUSH : type == INPUT_DIAL && id == DIAL_MAIN;
}
