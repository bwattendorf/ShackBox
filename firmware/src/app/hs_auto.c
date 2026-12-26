/* The hotspot's automatic RF-mode finder: see hs_auto.h */
#include "hs_auto.h"
#include "hs_core.h"

/* the next enabled mode after @from (cyclically), or -1 if none enabled */
static int next_enabled(unsigned enabled, int from)
{
    int i;

    enabled &= HSM_ALL;
    if (!enabled)
        return -1;
    for (i = 1; i <= HSM_N; i++) {
        int m = (from + i) % HSM_N;
        if (enabled & HSM_BIT(m))
            return m;
    }
    return from >= 0 && (enabled & HSM_BIT(from)) ? from : -1;
}

/* the first mode to park in: the last-heard one if still enabled, else the
 * lowest enabled mode; -1 if none */
static int first_mode(const struct hs_auto *a)
{
    if (a->last >= 0 && (a->enabled & HSM_BIT(a->last)))
        return a->last;
    return next_enabled(a->enabled, HSM_N - 1);
}

void hs_auto_init(struct hs_auto *a, uint32_t dwell_ms, uint32_t settle_ms)
{
    a->enabled = 0;
    a->active = 0;
    a->held = 0;
    a->mode = -1;
    a->last = -1;
    a->try_ms = 0;
    a->dwell_ms = dwell_ms ? dwell_ms : HS_AUTO_DWELL_MS;
    a->settle_ms = settle_ms;
}

int hs_auto_set(struct hs_auto *a, unsigned enabled, int auto_on, uint32_t now)
{
    int was = a->mode;

    a->enabled = (uint8_t)(enabled & HSM_ALL);
    a->active = (uint8_t)(auto_on == 1 && a->enabled != 0);
    if (!a->active) {                   /* FIXED, or nothing enabled */
        a->held = 0;
        a->mode = -1;
        return was != -1;
    }
    if (a->held && !(a->enabled & HSM_BIT(a->mode)))    /* its mode turned off */
        a->held = 0;
    if (a->held)                        /* a call is on: leave it be */
        return 0;
    if (a->mode < 0 || !(a->enabled & HSM_BIT(a->mode))) {
        a->mode = (int8_t)first_mode(a);
        a->try_ms = now;
    }
    return a->mode != was;
}

void hs_auto_call_begin(struct hs_auto *a, uint32_t now)
{
    if (!a->active || a->mode < 0)
        return;
    a->held = 1;
    a->last = a->mode;
    a->try_ms = now;
}

void hs_auto_call_end(struct hs_auto *a, uint32_t now)
{
    if (!a->active)
        return;
    a->held = 0;
    /* keep @mode (the just-heard one is last-heard and tried first); the
     * dwell timer runs from the floor freeing, which the caller signals by
     * clearing @busy on the next poll */
    a->try_ms = now;
}

int hs_auto_poll(struct hs_auto *a, int busy, uint32_t now, int *mode)
{
    int nxt;

    if (!a->active || a->held || busy) {
        a->try_ms = now;                /* the dwell runs only while free */
        return 0;
    }
    if (a->mode < 0) {                  /* defensive: pick one */
        a->mode = (int8_t)first_mode(a);
        a->try_ms = now;
        if (a->mode >= 0 && mode) {
            *mode = a->mode;
            return 1;
        }
        return 0;
    }
    if (now - a->try_ms < a->dwell_ms + a->settle_ms)
        return 0;
    nxt = next_enabled(a->enabled, a->mode);
    a->try_ms = now;
    if (nxt < 0 || nxt == a->mode)      /* only one mode enabled: stay */
        return 0;
    a->mode = (int8_t)nxt;
    if (mode)
        *mode = nxt;
    return 1;
}

void hs_auto_put(struct hs_auto *a, int mode, uint32_t now)
{
    if (!a->active || mode < 0 || mode >= HSM_N || !(a->enabled & HSM_BIT(mode)))
        return;
    if (mode != a->mode)
        a->held = 0;
    a->mode = (int8_t)mode;
    a->try_ms = now;
}

int hs_auto_mode(const struct hs_auto *a)
{
    return a->active ? a->mode : -1;
}

int hs_auto_is_auto(const struct hs_auto *a)
{
    return a->active;
}

int hs_auto_held(const struct hs_auto *a)
{
    return a->active && a->held;
}

int hs_auto_enabled_count(const struct hs_auto *a)
{
    int m, n = 0;

    for (m = 0; m < HSM_N; m++)
        if (a->enabled & HSM_BIT(m))
            n++;
    return n;
}

uint32_t hs_auto_worst_lost_ms(const struct hs_auto *a)
{
    int n = hs_auto_enabled_count(a);

    if (!a->active || n <= 1)
        return 0;
    /* the call begins just after the finder leaves its mode: it waits
     * through the other (n-1) modes' dwells and their retune settles before
     * it is parked in the right one again */
    return (uint32_t)(n - 1) * (a->dwell_ms + a->settle_ms);
}

uint32_t hs_auto_typical_lost_ms(const struct hs_auto *a)
{
    (void)a;
    /* the call is in the last-heard mode, parked and tried first: no cycle
     * to wait through (the receiver's own sync time is not counted here) */
    return 0;
}
