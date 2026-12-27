/* The LOG SEND > CERTIFICATES flow decisions. See cert_flow.h. Pure logic
 * on top of cert_logic.c; no includes but its header (and stdint through it). */

#include "cert_flow.h"

/* two upper-case NUL-ended calls equal? (same rule as cert_logic's own) */
static int call_eq(const char *a, const char *b)
{
    int i;

    for (i = 0; i < 16; i++) {
        if (a[i] != b[i])
            return 0;
        if (a[i] == 0)
            return 1;
    }
    return 1;
}

static int call_empty(const char *c)
{
    return c == 0 || c[0] == 0;
}

int cert_confirm_flags(const struct cert_fields *c, struct cert_date today,
                       const char *station_call,
                       const struct cert_fields *loaded, int n_loaded)
{
    int flags = 0;
    int i;

    switch (cert_date_status(c, today)) {
    case CERT_DATE_EXPIRED:
        flags |= CERT_W_EXPIRED;
        break;
    case CERT_DATE_NOT_YET:
        flags |= CERT_W_NOT_YET;
        break;
    case CERT_DATE_UNKNOWN:
        flags |= CERT_W_NO_DATE;
        break;
    default:
        break;
    }

    if (!call_empty(station_call) && !call_eq((const char *)c->call, station_call))
        flags |= CERT_W_OTHER_CALL;

    if (!c->issuer_is_arrl)
        flags |= CERT_W_NON_ARRL;

    for (i = 0; i < n_loaded; i++) {
        if (loaded[i].dxcc == c->dxcc && !loaded[i].issuer_is_arrl == !c->issuer_is_arrl &&
            call_eq((const char *)loaded[i].call, (const char *)c->call)) {
            flags |= CERT_W_REPLACE;
            break;
        }
    }

    return flags;
}

int cert_confirm_blocked(int flags)
{
    return (flags & CERT_W_EXPIRED) ? 1 : 0;
}

int cert_row_bang(const struct cert_fields *c, struct cert_date today)
{
    if (today.y == 0)
        return 0;                       /* no date: nothing to warn about yet */
    return cert_renewal_level(cert_days_to_expiry(c, today)) >= 1;
}

int cert_row_kind(const struct cert_fields *c, struct cert_date today)
{
    if (cert_row_bang(c, today))
        return CERT_ROW_DAYS_LEFT;
    /* a former call: its QSO range has a closed end that is in the past */
    if (today.y != 0 && c->qso_to.y != 0 &&
        cert_date_ord(c->qso_to) < cert_date_ord(today))
        return CERT_ROW_QSO_TO;
    return CERT_ROW_TO_VALID;
}

int cert_renewal_note(const struct cert_fields *loaded, int n,
                      struct cert_date today, int *which, int32_t *days_left)
{
    int best = -1;
    int32_t best_days = 0;
    int i;

    if (today.y == 0)
        return 0;                       /* the radio has no date: no note */

    for (i = 0; i < n; i++) {
        int32_t d = cert_days_to_expiry(&loaded[i], today);

        if (cert_renewal_level(d) < 2)
            continue;                   /* only 30 days or fewer (expired included) */
        if (best < 0 || d < best_days) {
            best = i;
            best_days = d;
        }
    }

    if (best < 0)
        return 0;
    if (which)
        *which = best;
    if (days_left)
        *days_left = best_days;
    return 1;
}
