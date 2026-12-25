/* The LOG SEND > CERTIFICATES flow decisions (app/cert_flow.c,
 * docs/LOGGING_DESIGN.md B5.4 step 4 and B5.5): the "is this your
 * certificate?" warnings, the list-row kind and its "!" , and when a
 * renewal note is due. Made-up calls only (Q-prefix). */
#include <stdio.h>
#include "host.h"
#include "../app/cert_flow.h"

static struct cert_date D(int y, int m, int d)
{
    struct cert_date r;

    r.y = (uint16_t)y;
    r.m = (uint8_t)m;
    r.d = (uint8_t)d;
    return r;
}

static struct cert_fields cert(const char *call, int arrl,
                               struct cert_date vf, struct cert_date vt,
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
    c.issuer_is_arrl = (uint8_t)arrl;
    return c;
}

int main(void)
{
    struct cert_date none = D(0, 0, 0);
    /* a good certificate for Q0ABC, valid 2026-03-14..2029-03-14, QSOs from
     * 2009-05-01 with no end */
    struct cert_fields good = cert("Q0ABC", 1, D(2026, 3, 14), D(2029, 3, 14),
                                   D(2009, 5, 1), none);
    struct cert_date in_window = D(2027, 6, 1);   /* inside the validity */
    int flags;
    int which;
    int32_t days;

    /* ---- step-4 flags ---- */
    /* the good one, right call, no date trouble: nothing to warn about */
    flags = cert_confirm_flags(&good, in_window, "Q0ABC", NULL, 0);
    CHECK(flags == 0);
    CHECK(cert_confirm_blocked(flags) == 0);

    /* expired blocks loading */
    {
        struct cert_date after = D(2029, 4, 1);
        flags = cert_confirm_flags(&good, after, "Q0ABC", NULL, 0);
        CHECK((flags & CERT_W_EXPIRED) != 0);
        CHECK(cert_confirm_blocked(flags) == 1);
    }
    /* not yet valid: a warning, not a block */
    {
        struct cert_date before = D(2025, 1, 1);
        flags = cert_confirm_flags(&good, before, "Q0ABC", NULL, 0);
        CHECK((flags & CERT_W_NOT_YET) != 0);
        CHECK(cert_confirm_blocked(flags) == 0);
    }
    /* no date on the radio: loaded, "dates not checked", no expired/not-yet */
    flags = cert_confirm_flags(&good, none, "Q0ABC", NULL, 0);
    CHECK((flags & CERT_W_NO_DATE) != 0);
    CHECK((flags & (CERT_W_EXPIRED | CERT_W_NOT_YET)) == 0);
    CHECK(cert_confirm_blocked(flags) == 0);

    /* a different station call: a warning, allowed (former/club call) */
    flags = cert_confirm_flags(&good, in_window, "Q0XYZ", NULL, 0);
    CHECK((flags & CERT_W_OTHER_CALL) != 0);
    CHECK(cert_confirm_blocked(flags) == 0);
    /* an empty station call does not warn "other call" */
    flags = cert_confirm_flags(&good, in_window, "", NULL, 0);
    CHECK((flags & CERT_W_OTHER_CALL) == 0);

    /* a non-ARRL issuer (every test certificate): a note, allowed */
    {
        struct cert_fields testca = good;
        testca.issuer_is_arrl = 0;
        flags = cert_confirm_flags(&testca, in_window, "Q0ABC", NULL, 0);
        CHECK((flags & CERT_W_NON_ARRL) != 0);
        CHECK(cert_confirm_blocked(flags) == 0);
    }

    /* replace: another certificate for the same call AND entity is loaded */
    {
        struct cert_fields loaded[1];
        loaded[0] = cert("Q0ABC", 1, D(2023, 1, 1), D(2026, 3, 14), D(2009, 5, 1), none);
        flags = cert_confirm_flags(&good, in_window, "Q0ABC", loaded, 1);
        CHECK((flags & CERT_W_REPLACE) != 0);
        /* a loaded one for a DIFFERENT entity is not a replace */
        loaded[0].dxcc = 1;
        flags = cert_confirm_flags(&good, in_window, "Q0ABC", loaded, 1);
        CHECK((flags & CERT_W_REPLACE) == 0);
        /* a loaded one for a different call is not a replace */
        loaded[0] = cert("Q0XYZ", 1, D(2023, 1, 1), D(2026, 3, 14), D(2009, 5, 1), none);
        flags = cert_confirm_flags(&good, in_window, "Q0ABC", loaded, 1);
        CHECK((flags & CERT_W_REPLACE) == 0);
    }

    /* ---- list rows ---- */
    /* the usual case: "to <valid_to>", no bang */
    CHECK(cert_row_kind(&good, in_window) == CERT_ROW_TO_VALID);
    CHECK(cert_row_bang(&good, in_window) == 0);
    /* 60 days or fewer left: days-left with a bang */
    {
        struct cert_date near = D(2029, 2, 1);    /* ~41 days before 2029-03-14 */
        CHECK(cert_row_kind(&good, near) == CERT_ROW_DAYS_LEFT);
        CHECK(cert_row_bang(&good, near) == 1);
    }
    /* a former call: valid today, but its QSO range has ended -> QSOs to ... */
    {
        struct cert_fields former = cert("Q0XYZ", 1, D(2015, 1, 1), D(2030, 1, 1),
                                          D(2010, 1, 1), D(2019, 6, 30));
        CHECK(cert_row_kind(&former, in_window) == CERT_ROW_QSO_TO);
        CHECK(cert_row_bang(&former, in_window) == 0);
    }
    /* bang also just before the 60-day edge but not well before it */
    {
        struct cert_date d60 = D(2029, 1, 13);    /* 60 days before 2029-03-14 */
        struct cert_date d61 = D(2029, 1, 12);    /* 61 days before */
        CHECK(cert_row_bang(&good, d60) == 1);
        CHECK(cert_row_bang(&good, d61) == 0);
    }

    /* ---- renewal note ---- */
    /* not due when far from expiry */
    CHECK(cert_renewal_note(&good, 1, in_window, &which, &days) == 0);
    /* due within 30 days */
    {
        struct cert_date near = D(2029, 3, 1);    /* 13 days before 2029-03-14 */
        which = -1;
        days = 999;
        CHECK(cert_renewal_note(&good, 1, near, &which, &days) == 1);
        CHECK(which == 0);
        CHECK(days == 13);
    }
    /* not due between 30 and 60 days (that is only a list "!" ) */
    {
        struct cert_date mid = D(2029, 2, 1);
        CHECK(cert_renewal_note(&good, 1, mid, NULL, NULL) == 0);
    }
    /* with two loaded, the closest-to-expiry level-2 one is chosen */
    {
        struct cert_fields two[2];
        struct cert_date near = D(2029, 3, 1);
        two[0] = good;                            /* 13 days left */
        two[1] = cert("Q0ABC", 1, D(2026, 1, 1), D(2029, 3, 10), D(2009, 5, 1), none); /* 9 days */
        which = -1;
        CHECK(cert_renewal_note(two, 2, near, &which, &days) == 1);
        CHECK(which == 1);
        CHECK(days == 9);
    }
    /* no date: no note is forced (dates unknown) */
    CHECK(cert_renewal_note(&good, 1, none, NULL, NULL) == 0);
    /* expired is still a note (level 2, days <= 0) */
    {
        struct cert_date after = D(2029, 4, 1);
        which = -1;
        CHECK(cert_renewal_note(&good, 1, after, &which, &days) == 1);
        CHECK(days < 0);
    }

    return check_done("test_cert_flow");
}
