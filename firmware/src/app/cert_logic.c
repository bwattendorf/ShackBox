/* The LOG SEND certificate screens' decisions. See cert_logic.h. Pure logic,
 * no includes but stdint (through the header). */

#include "cert_logic.h"

/* These mirror shackbox_tq8.h's SBX_TQ8_KIND_* and SBX_TQ8_PW_*; the caller
 * passes those values. tests/test_cert_logic.c ties the two together so they
 * cannot drift. */
#define KIND_P12 0
#define KIND_TQ6 1
#define KIND_TQ5 2
#define KIND_GZIP 3
#define KIND_PEM 4
#define KIND_UNKNOWN 5
#define PW_NEEDED 0
#define PW_NONE 1

int cert_nopass_taken(int from_card)
{
    return from_card ? 1 : 0;
}

int cert_file_message(int kind, int pw_state, int old_format, int from_card)
{
    (void)from_card;
    if (kind < 0)
        return CERT_MSG_UNKNOWN;        /* a read error */
    switch (kind) {
    case KIND_TQ6:
        return CERT_MSG_TQ6;
    case KIND_TQ5:
        return CERT_MSG_TQ5;
    case KIND_GZIP:
        return CERT_MSG_GZIP;
    case KIND_PEM:
        return CERT_MSG_PEM;
    case KIND_P12:
        if (old_format)
            return CERT_MSG_OLD_FORMAT;
        if (pw_state == PW_NONE)
            return CERT_MSG_NO_PASS;
        return CERT_MSG_OK;
    default:
        return CERT_MSG_UNKNOWN;
    }
}

/* days since an epoch (1 March of year 0, proleptic Gregorian) so month
 * lengths and leap years fall out; only differences and ordering matter */
int32_t cert_date_ord(struct cert_date d)
{
    int32_t y, m, era, yoe, doy, doe;

    if (d.y == 0)
        return 0;
    y = (int32_t)d.y;
    m = (int32_t)d.m;
    y -= (m <= 2);
    era = (y >= 0 ? y : y - 399) / 400;
    yoe = y - era * 400;                                  /* 0..399 */
    doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + (int32_t)d.d - 1; /* 0..365 */
    doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;          /* 0..146096 */
    return era * 146097 + doe - 719468;                   /* days since 1970-01-01 */
}

int cert_date_status(const struct cert_fields *c, struct cert_date today)
{
    int32_t t;

    if (today.y == 0)
        return CERT_DATE_UNKNOWN;
    t = cert_date_ord(today);
    if (c->valid_to.y != 0 && t > cert_date_ord(c->valid_to))
        return CERT_DATE_EXPIRED;
    if (c->valid_from.y != 0 && t < cert_date_ord(c->valid_from))
        return CERT_DATE_NOT_YET;
    return CERT_DATE_OK;
}

int32_t cert_days_to_expiry(const struct cert_fields *c, struct cert_date today)
{
    if (today.y == 0 || c->valid_to.y == 0)
        return 1000000;                 /* "a long way off / unknown" */
    return cert_date_ord(c->valid_to) - cert_date_ord(today);
}

int cert_renewal_level(int32_t days_left)
{
    if (days_left <= 30)
        return 2;
    if (days_left <= 60)
        return 1;
    return 0;
}

int cert_covers_qso(const struct cert_fields *c, struct cert_date date)
{
    int32_t d;

    if (date.y == 0)
        return 0;
    d = cert_date_ord(date);
    if (c->qso_from.y != 0 && d < cert_date_ord(c->qso_from))
        return 0;
    if (c->qso_to.y != 0 && d > cert_date_ord(c->qso_to))
        return 0;
    return 1;
}

/* two upper-case NUL-ended calls equal? */
static int call_eq(const char *a, const char *b)
{
    int i;

    for (i = 0; i < 16; i++) {
        if (a[i] != b[i])
            return 0;
        if (a[i] == 0)
            return 1;
    }
    return 1;                           /* both filled 16 with no NUL: equal */
}

/* upper-case ASCII letter */
static char up(char c)
{
    return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c;
}

/* 1 if the upper-cased @needle appears in @hay (also upper-cased), case
 * ignored. @needle is an ASCII literal, upper case already. */
static int has_ci(const char *hay, const char *needle)
{
    int i, j;

    for (i = 0; hay[i]; i++) {
        for (j = 0; needle[j]; j++)
            if (up(hay[i + j]) != needle[j])
                break;
        if (!needle[j])
            return 1;
    }
    return 0;
}

int cert_issuer_is_arrl(const char *cn, const char *org)
{
    cn = cn ? cn : "";
    org = org ? org : "";
    /* the made-up test CA is "ShackBox TEST CA, not the ARRL": both of these
     * keep it out, so a TEST certificate, one whose issuer does not name the
     * ARRL, is known by it (CERT_W_NON_ARRL). Only the names are looked at,
     * not the signature under the certificate */
    if (has_ci(cn, "TEST") || has_ci(cn, "NOT THE ARRL") || has_ci(org, "TEST") || has_ci(org, "NOT THE ARRL"))
        return 0;
    return has_ci(org, "AMERICAN RADIO RELAY LEAGUE") || has_ci(cn, "ARRL") || has_ci(cn, "LOGBOOK OF THE WORLD");
}

int cert_pick(const struct cert_fields *certs, int n,
              const char *station_call, struct cert_date qso_date)
{
    int best = -1, i;
    int32_t best_end = 0;

    for (i = 0; i < n; i++) {
        int32_t end;

        if (!call_eq(certs[i].call, station_call))
            continue;
        if (!cert_covers_qso(&certs[i], qso_date))
            continue;
        /* an open QSO end is the latest of all; otherwise the later ord wins */
        end = certs[i].qso_to.y == 0 ? (int32_t)0x7fffffff : cert_date_ord(certs[i].qso_to);
        /* the ARRL's before a test one, whatever its dates; of two alike the
         * one issued later (a replace whose old one could not be erased) */
        if (best < 0 || certs[i].issuer_is_arrl > certs[best].issuer_is_arrl ||
            (certs[i].issuer_is_arrl == certs[best].issuer_is_arrl &&
             (end > best_end ||
              (end == best_end && cert_date_ord(certs[i].valid_from) > cert_date_ord(certs[best].valid_from))))) {
            best = i;
            best_end = end;
        }
    }
    return best;
}
