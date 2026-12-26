/* The LOG SEND certificate screens' decisions (app/cert_logic.c,
 * docs/LOGGING_DESIGN.md B5.4/B5.5): the message for each wrong file, the
 * date states, the renewal warning, and which of several certificates signs
 * a contact. Made-up calls only. */
#include <stdio.h>
#include "host.h"
#include "../app/cert_logic.h"
#include "shackbox_tq8.h"              /* ties the mirror constants to the header */

static struct cert_date D(int y, int m, int d)
{
    struct cert_date r;

    r.y = (uint16_t)y;
    r.m = (uint8_t)m;
    r.d = (uint8_t)d;
    return r;
}

static struct cert_fields cert(const char *call, struct cert_date vf, struct cert_date vt,
                               struct cert_date qf, struct cert_date qt)
{
    struct cert_fields c;
    int i;

    for (i = 0; i < 16; i++)
        c.call[i] = 0;
    for (i = 0; i < 15 && call[i]; i++)
        c.call[i] = call[i];
    c.dxcc = 291;
    c.valid_from = vf;
    c.valid_to = vt;
    c.qso_from = qf;
    c.qso_to = qt;
    c.issuer_is_arrl = 1;
    return c;
}

int main(void)
{
    struct cert_date none = D(0, 0, 0);

    /* the mirror constants match shackbox_tq8.h */
    CHECK(SBX_TQ8_KIND_P12 == 0 && SBX_TQ8_KIND_TQ6 == 1 && SBX_TQ8_KIND_TQ5 == 2);
    CHECK(SBX_TQ8_KIND_GZIP == 3 && SBX_TQ8_KIND_PEM == 4 && SBX_TQ8_KIND_UNKNOWN == 5);
    CHECK(SBX_TQ8_PW_NEEDED == 0 && SBX_TQ8_PW_NONE == 1);

    /* ---- file messages ---- */
    CHECK(cert_file_message(SBX_TQ8_KIND_P12, SBX_TQ8_PW_NEEDED, 0, 0) == CERT_MSG_OK);
    CHECK(cert_file_message(SBX_TQ8_KIND_P12, SBX_TQ8_PW_NEEDED, 0, 1) == CERT_MSG_OK);
    CHECK(cert_file_message(SBX_TQ8_KIND_P12, SBX_TQ8_PW_NONE, 0, 1) == CERT_MSG_NO_PASS);
    CHECK(cert_file_message(SBX_TQ8_KIND_P12, SBX_TQ8_PW_NONE, 0, 0) == CERT_MSG_NO_PASS);
    CHECK(cert_file_message(SBX_TQ8_KIND_P12, SBX_TQ8_PW_NEEDED, 1, 0) == CERT_MSG_OLD_FORMAT);
    CHECK(cert_file_message(SBX_TQ8_KIND_TQ6, 0, 0, 0) == CERT_MSG_TQ6);
    CHECK(cert_file_message(SBX_TQ8_KIND_TQ5, 0, 0, 0) == CERT_MSG_TQ5);
    CHECK(cert_file_message(SBX_TQ8_KIND_GZIP, 0, 0, 0) == CERT_MSG_GZIP);
    CHECK(cert_file_message(SBX_TQ8_KIND_PEM, 0, 0, 0) == CERT_MSG_PEM);
    CHECK(cert_file_message(SBX_TQ8_KIND_UNKNOWN, 0, 0, 0) == CERT_MSG_UNKNOWN);
    CHECK(cert_file_message(-1, 0, 0, 0) == CERT_MSG_UNKNOWN);
    /* a no-password file: taken on the card (sealed, then destroyed), refused on the web */
    CHECK(cert_nopass_taken(1) == 1);
    CHECK(cert_nopass_taken(0) == 0);

    /* ---- dates ---- */
    CHECK(cert_date_ord(D(1970, 1, 1)) == 0);
    CHECK(cert_date_ord(D(2009, 5, 1)) > cert_date_ord(D(2008, 12, 31)));
    CHECK(cert_date_ord(D(2024, 3, 1)) - cert_date_ord(D(2024, 2, 28)) == 2);  /* 2024 leap */
    CHECK(cert_date_ord(none) == 0);

    /* valid 2026-03-14..2029-03-14 */
    struct cert_fields c = cert("Q1ABC", D(2026, 3, 14), D(2029, 3, 14), D(2009, 5, 1), none);
    CHECK(cert_date_status(&c, D(2027, 1, 1)) == CERT_DATE_OK);
    CHECK(cert_date_status(&c, D(2030, 1, 1)) == CERT_DATE_EXPIRED);
    CHECK(cert_date_status(&c, D(2025, 1, 1)) == CERT_DATE_NOT_YET);
    CHECK(cert_date_status(&c, none) == CERT_DATE_UNKNOWN);
    CHECK(cert_date_status(&c, D(2029, 3, 14)) == CERT_DATE_OK);     /* the last day */
    CHECK(cert_date_status(&c, D(2026, 3, 14)) == CERT_DATE_OK);     /* the first day */

    /* ---- renewal warning ---- */
    CHECK(cert_days_to_expiry(&c, D(2029, 3, 14)) == 0);
    CHECK(cert_days_to_expiry(&c, D(2029, 2, 12)) == 30);
    CHECK(cert_days_to_expiry(&c, none) >= 100000);                  /* unknown today */
    CHECK(cert_renewal_level(61) == 0);
    CHECK(cert_renewal_level(60) == 1);
    CHECK(cert_renewal_level(31) == 1);
    CHECK(cert_renewal_level(30) == 2);
    CHECK(cert_renewal_level(0) == 2);
    CHECK(cert_renewal_level(-5) == 2);

    /* ---- QSO coverage ---- */
    CHECK(cert_covers_qso(&c, D(2020, 6, 1)) == 1);                  /* after qso_from, open end */
    CHECK(cert_covers_qso(&c, D(2000, 1, 1)) == 0);                  /* before qso_from */
    CHECK(cert_covers_qso(&c, none) == 0);

    /* ---- pick among several ---- */
    struct cert_fields set[3];
    set[0] = cert("Q1ABC", D(2026, 3, 14), D(2029, 3, 14), D(2009, 5, 1), none);      /* current, open end */
    set[1] = cert("Q1ABC", D(2010, 1, 1), D(2013, 1, 1), D(2001, 1, 1), D(2009, 4, 30)); /* old run, closed */
    set[2] = cert("Q0XYZ", D(2010, 1, 1), D(2013, 1, 1), D(2001, 1, 1), D(2008, 12, 31)); /* a former call */

    /* a 2020 contact as Q1ABC -> the open-ended current cert (index 0) */
    CHECK(cert_pick(set, 3, "Q1ABC", D(2020, 6, 1)) == 0);
    /* a 2005 contact as Q1ABC -> the old run that covers it (index 1) */
    CHECK(cert_pick(set, 3, "Q1ABC", D(2005, 6, 1)) == 1);
    /* a 2005 contact as Q0XYZ -> the former-call cert (index 2) */
    CHECK(cert_pick(set, 3, "Q0XYZ", D(2005, 6, 1)) == 2);
    /* a contact as a call with no certificate -> held (-1) */
    CHECK(cert_pick(set, 3, "W1XYZ", D(2020, 1, 1)) == -1);
    /* a Q0XYZ contact in 2020 -> no cert covers it (-1) */
    CHECK(cert_pick(set, 3, "Q0XYZ", D(2020, 1, 1)) == -1);

    /* tie-break: two Q1ABC certs both covering a date, the later end wins */
    struct cert_fields tie[2];
    tie[0] = cert("Q1ABC", D(2000, 1, 1), D(2030, 1, 1), D(2000, 1, 1), D(2025, 1, 1));
    tie[1] = cert("Q1ABC", D(2000, 1, 1), D(2030, 1, 1), D(2000, 1, 1), D(2028, 1, 1)); /* ends later */
    CHECK(cert_pick(tie, 2, "Q1ABC", D(2010, 1, 1)) == 1);
    /* and an open end beats any closed end */
    tie[1].qso_to = none;
    CHECK(cert_pick(tie, 2, "Q1ABC", D(2010, 1, 1)) == 1);

    /* 20 example contacts across the years: each lands on the right cert */
    for (int yr = 2001; yr <= 2020; yr++) {
        int want = (yr <= 2008) ? 1 : 0;               /* set[1] covers ..2009-04-30, set[0] after */
        int got = cert_pick(set, 3, "Q1ABC", D(yr, 7, 1));
        CHECK(got == want);
        if (got != want)
            printf("  year %d -> %d, wanted %d\n", yr, got, want);
    }

    /* cert_issuer_is_arrl: a real LoTW issuer reads true, the made-up test
     * CA and anything else reads false (B5.5 CERT_W_NON_ARRL). */
    CHECK(cert_issuer_is_arrl("ARRL Logbook of the World", "") == 1);
    CHECK(cert_issuer_is_arrl("arrl logbook of the world CA", "") == 1);
    CHECK(cert_issuer_is_arrl("ShackBox TEST CA, not the ARRL", "") == 0);
    CHECK(cert_issuer_is_arrl("TEST ARRL", "") == 0);       /* a test build of the name */
    CHECK(cert_issuer_is_arrl("Some Other CA", "") == 0);
    CHECK(cert_issuer_is_arrl("", "") == 0);
    CHECK(cert_issuer_is_arrl(0, "") == 0);
    /* the League is in the organisation, the name is the authority's own
     * (a user's certificate, shown in public) */
    CHECK(cert_issuer_is_arrl("Logbook of the World Production CA", "American Radio Relay League") == 1);
    CHECK(cert_issuer_is_arrl("Any name", "American Radio Relay League") == 1);
    CHECK(cert_issuer_is_arrl("Logbook of the World Production CA", "") == 1);
    CHECK(cert_issuer_is_arrl("", "AMERICAN RADIO RELAY LEAGUE, Inc.") == 1);
    CHECK(cert_issuer_is_arrl("Some Other CA", "Some Radio Club") == 0);
    CHECK(cert_issuer_is_arrl("ShackBox TEST CA, not the ARRL", "ShackBox TEST CA, not the ARRL") == 0);
    CHECK(cert_issuer_is_arrl("TEST CA", "American Radio Relay League") == 0);
    CHECK(cert_issuer_is_arrl("Logbook of the World Production CA", "ShackBox TEST CA, not the ARRL") == 0);
    CHECK(cert_issuer_is_arrl(0, 0) == 0);

    /* the ARRL's before a test one, whatever the dates; of two alike the
     * later issued */
    {
        struct cert_fields two[2];

        two[0] = cert("Q1ABC", D(2026, 1, 1), D(2029, 1, 1), D(2000, 1, 1), none);
        two[0].issuer_is_arrl = 0;
        two[1] = cert("Q1ABC", D(2020, 1, 1), D(2023, 1, 1), D(2000, 1, 1), D(2028, 1, 1));
        CHECK(cert_pick(two, 2, "Q1ABC", D(2010, 1, 1)) == 1);
        two[0] = two[1];
        two[0].valid_from = D(2023, 1, 1);
        CHECK(cert_pick(two, 2, "Q1ABC", D(2010, 1, 1)) == 0);
        two[0].valid_from = D(2019, 1, 1);
        CHECK(cert_pick(two, 2, "Q1ABC", D(2010, 1, 1)) == 1);
    }

    return check_done("test_cert_logic");
}
