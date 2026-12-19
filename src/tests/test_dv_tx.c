/* dv_tx.c: the DV modes' transmit settings. Each field's range from the
 * mode's public specification, edges +-1; what the operator types (the
 * NAC in hex); destinations (ALL, the characters, the length); the
 * settings bytes read back, an older file (all 0) and damaged values
 * giving the fixed values upstream always sent; and the bench lock: a
 * locked mode sends the fixed values whatever is saved, the console's
 * unlock only when allowed, locking from anywhere. */
#include "host.h"
#include "lib.h"
#include "settings.h"
#include "../modes/dv_tx.c"

static void test_fixed(void)
{
    struct dv_tx_cfg c;

    dv_tx_fixed(&c);
    /* what src/modes sent before these settings */
    CHECK_EQ(c.dmr_tg, 91u);
    CHECK_EQ(c.dmr_contact, 0u);
    CHECK_EQ(c.dmr_cc, 1);
    CHECK_EQ(c.ysf_dgid, 0);
    CHECK_EQ(c.p25_nac, 0x293);
    CHECK_EQ(c.p25_tg, 1);
    CHECK_EQ(c.nxdn_ran, 1);
    CHECK_EQ(c.nxdn_grp, 1);
    CHECK_EQ(c.m17_can, 0);
    CHECK_STR(c.ysf_dst, "");
    CHECK_STR(c.m17_dst, "");
    /* each fixed value is inside its own range */
    for (int f = 0; f < DVTX_F_N; f++)
        if (!dv_tx_field_text(f))
            CHECK(dv_tx_ok(f, dv_tx_get(&c, f)));
}

static void test_ranges(void)
{
    /* DMR, ETSI TS 102 361: IDs 1..0xFFFCDF, colour code 4 bits */
    CHECK_EQ(dv_tx_ok(DVTX_F_DMR_TG, 0), 0);
    CHECK_EQ(dv_tx_ok(DVTX_F_DMR_TG, 1), 1);
    CHECK_EQ(dv_tx_ok(DVTX_F_DMR_TG, 16776415u), 1);
    CHECK_EQ(dv_tx_ok(DVTX_F_DMR_TG, 16776416u), 0);
    CHECK_EQ(dv_tx_ok(DVTX_F_DMR_TG, 0xFFFFFFu), 0);
    CHECK_EQ(dv_tx_ok(DVTX_F_DMR_CONTACT, 0), 1);               /* none */
    CHECK_EQ(dv_tx_ok(DVTX_F_DMR_CONTACT, 16776415u), 1);
    CHECK_EQ(dv_tx_ok(DVTX_F_DMR_CONTACT, 16776416u), 0);
    CHECK_EQ(dv_tx_ok(DVTX_F_DMR_CC, 15), 1);
    CHECK_EQ(dv_tx_ok(DVTX_F_DMR_CC, 16), 0);
    /* YSF DG-ID 00..99 */
    CHECK_EQ(dv_tx_ok(DVTX_F_YSF_DGID, 0), 1);
    CHECK_EQ(dv_tx_ok(DVTX_F_YSF_DGID, 99), 1);
    CHECK_EQ(dv_tx_ok(DVTX_F_YSF_DGID, 100), 0);
    CHECK_EQ(dv_tx_ok(DVTX_F_YSF_DGID, 127), 0);                /* fits the field, not a DG-ID */
    /* P25 TIA-102.BAAA: NAC 12 bits, not the "any NAC" values */
    CHECK_EQ(dv_tx_ok(DVTX_F_P25_NAC, 0), 1);
    CHECK_EQ(dv_tx_ok(DVTX_F_P25_NAC, 0x293), 1);
    CHECK_EQ(dv_tx_ok(DVTX_F_P25_NAC, 0xF7D), 1);
    CHECK_EQ(dv_tx_ok(DVTX_F_P25_NAC, 0xF7E), 0);
    CHECK_EQ(dv_tx_ok(DVTX_F_P25_NAC, 0xF7F), 0);
    CHECK_EQ(dv_tx_ok(DVTX_F_P25_NAC, 0xF80), 1);
    CHECK_EQ(dv_tx_ok(DVTX_F_P25_NAC, 0xFFF), 1);
    CHECK_EQ(dv_tx_ok(DVTX_F_P25_NAC, 0x1000), 0);
    CHECK_EQ(dv_tx_ok(DVTX_F_P25_TG, 0), 0);
    CHECK_EQ(dv_tx_ok(DVTX_F_P25_TG, 1), 1);
    CHECK_EQ(dv_tx_ok(DVTX_F_P25_TG, 0xFFFF), 1);
    CHECK_EQ(dv_tx_ok(DVTX_F_P25_TG, 0x10000), 0);
    /* NXDN: RAN 6 bits, groups 1..65519 */
    CHECK_EQ(dv_tx_ok(DVTX_F_NXDN_RAN, 0), 1);
    CHECK_EQ(dv_tx_ok(DVTX_F_NXDN_RAN, 63), 1);
    CHECK_EQ(dv_tx_ok(DVTX_F_NXDN_RAN, 64), 0);
    CHECK_EQ(dv_tx_ok(DVTX_F_NXDN_GRP, 0), 0);
    CHECK_EQ(dv_tx_ok(DVTX_F_NXDN_GRP, 65519), 1);
    CHECK_EQ(dv_tx_ok(DVTX_F_NXDN_GRP, 65520), 0);
    /* M17 CAN 4 bits */
    CHECK_EQ(dv_tx_ok(DVTX_F_M17_CAN, 15), 1);
    CHECK_EQ(dv_tx_ok(DVTX_F_M17_CAN, 16), 0);
    /* text fields and unknown fields are not numbers */
    CHECK_EQ(dv_tx_ok(DVTX_F_YSF_DST, 1), 0);
    CHECK_EQ(dv_tx_ok(DVTX_F_N, 1), 0);
    CHECK_EQ(dv_tx_ok(-1, 1), 0);
}

static void test_set(void)
{
    struct dv_tx_cfg c, before;

    dv_tx_fixed(&c);
    CHECK_EQ(dv_tx_set(&c, DVTX_F_DMR_TG, 3100), 0);
    CHECK_EQ(c.dmr_tg, 3100u);
    before = c;
    CHECK_EQ(dv_tx_set(&c, DVTX_F_DMR_TG, 0), -1);              /* refused: nothing changed */
    CHECK_EQ(dv_tx_set(&c, DVTX_F_P25_NAC, 0xF7E), -1);
    CHECK_EQ(dv_tx_set(&c, DVTX_F_YSF_DST, 1), -1);
    CHECK_EQ(lib_memcmp(&c, &before, sizeof c), 0);
    CHECK_EQ(dv_tx_set(&c, DVTX_F_NXDN_GRP, 65519), 0);
    CHECK_EQ(c.nxdn_grp, 65519);
    CHECK_EQ(dv_tx_set(&c, DVTX_F_M17_CAN, 15), 0);
    CHECK_EQ(c.m17_can, 15);
    /* every number field: its own place only */
    for (int f = 0; f < DVTX_F_N; f++) {
        if (dv_tx_field_text(f))
            continue;
        dv_tx_fixed(&c);
        before = c;
        CHECK_EQ(dv_tx_set(&c, f, dv_tx_get(&c, f) == 2 ? 3 : 2), 0);
        CHECK(dv_tx_get(&c, f) == 2 || dv_tx_get(&c, f) == 3);
        for (int g = 0; g < DVTX_F_N; g++)
            if (g != f && !dv_tx_field_text(g))
                CHECK_EQ(dv_tx_get(&c, g), dv_tx_get(&before, g));
    }
    for (int f = 0; f < DVTX_F_N; f++)
        CHECK(dv_tx_field_mode(f) >= 0 && dv_tx_field_mode(f) < DVTX_N);
    CHECK_EQ(dv_tx_field_mode(DVTX_F_N), -1);
}

static void test_text(void)
{
    struct dv_tx_cfg c, before;
    char t[16];

    dv_tx_fixed(&c);
    CHECK_EQ(dv_tx_set_text(&c, DVTX_F_YSF_DST, "k1abc"), 0);
    CHECK_STR(c.ysf_dst, "K1ABC");
    CHECK_EQ(dv_tx_set_text(&c, DVTX_F_YSF_DST, "K1ABC/P   "), 0);     /* trailing spaces */
    CHECK_STR(c.ysf_dst, "K1ABC/P");
    CHECK_EQ(dv_tx_set_text(&c, DVTX_F_YSF_DST, "ABCDEFGHIJ"), 0);     /* 10, the field */
    CHECK_STR(c.ysf_dst, "ABCDEFGHIJ");
    before = c;
    CHECK_EQ(dv_tx_set_text(&c, DVTX_F_YSF_DST, "ABCDEFGHIJK"), -1);   /* 11 */
    CHECK_EQ(dv_tx_set_text(&c, DVTX_F_YSF_DST, "K1 ABC"), -1);        /* a space inside */
    CHECK_EQ(dv_tx_set_text(&c, DVTX_F_YSF_DST, "K1.ABC"), -1);        /* '.' M17's only */
    CHECK_EQ(dv_tx_set_text(&c, DVTX_F_YSF_DST, "*********"), -1);
    CHECK_EQ(dv_tx_set_text(&c, DVTX_F_YSF_DST, "   "), -1);
    CHECK_EQ(dv_tx_set_text(&c, DVTX_F_YSF_DST, 0), -1);
    CHECK_EQ(dv_tx_set_text(&c, DVTX_F_DMR_TG, "91"), -1);             /* not a text field */
    CHECK_EQ(lib_memcmp(&c, &before, sizeof c), 0);
    CHECK_EQ(dv_tx_set_text(&c, DVTX_F_YSF_DST, "all"), 0);            /* ALL */
    CHECK_STR(c.ysf_dst, "");
    dv_tx_text(&c, DVTX_F_YSF_DST, t, sizeof t);
    CHECK_STR(t, "ALL");
    CHECK_EQ(dv_tx_set_text(&c, DVTX_F_M17_DST, "n0call.x"), 0);
    CHECK_STR(c.m17_dst, "N0CALL.X");
    CHECK_EQ(dv_tx_set_text(&c, DVTX_F_M17_DST, "123456789"), 0);      /* 9 */
    CHECK_EQ(dv_tx_set_text(&c, DVTX_F_M17_DST, "1234567890"), -1);    /* 10 */
    CHECK_EQ(dv_tx_set_text(&c, DVTX_F_M17_DST, "#ECHO"), -1);         /* M17's specials: not offered */
    CHECK_EQ(dv_tx_set_text(&c, DVTX_F_M17_DST, ""), 0);
    CHECK_STR(c.m17_dst, "");
}

static void test_parse(void)
{
    uint32_t v = 77;
    char t[16];
    struct dv_tx_cfg c;

    CHECK_EQ(dv_tx_parse(DVTX_F_DMR_TG, "3100", &v), 0);
    CHECK_EQ(v, 3100u);
    CHECK_EQ(dv_tx_parse(DVTX_F_DMR_TG, "0", &v), -1);
    CHECK_EQ(dv_tx_parse(DVTX_F_DMR_TG, "", &v), -1);
    CHECK_EQ(dv_tx_parse(DVTX_F_DMR_TG, "16776416", &v), -1);
    CHECK_EQ(dv_tx_parse(DVTX_F_DMR_TG, "123456789", &v), -1);       /* 9 digits */
    CHECK_EQ(dv_tx_parse(DVTX_F_DMR_TG, "12a", &v), -1);
    CHECK_EQ(dv_tx_parse(DVTX_F_P25_NAC, "293", &v), 0);
    CHECK_EQ(v, 0x293u);
    CHECK_EQ(dv_tx_parse(DVTX_F_P25_NAC, "f7d", &v), 0);
    CHECK_EQ(v, 0xF7Du);
    CHECK_EQ(dv_tx_parse(DVTX_F_P25_NAC, "F7E", &v), -1);
    CHECK_EQ(dv_tx_parse(DVTX_F_P25_NAC, "1000", &v), -1);
    CHECK_EQ(dv_tx_parse(DVTX_F_P25_NAC, "G", &v), -1);
    CHECK_EQ(dv_tx_parse(DVTX_F_P25_TG, "A", &v), -1);              /* decimal only */
    CHECK_EQ(dv_tx_parse(DVTX_F_YSF_DST, "1", &v), -1);
    CHECK_EQ(dv_tx_parse(DVTX_F_DMR_TG, 0, &v), -1);
    CHECK_EQ(v, 0xF7Du);                                            /* untouched by the refusals */
    dv_tx_fixed(&c);
    dv_tx_text(&c, DVTX_F_P25_NAC, t, sizeof t);
    CHECK_STR(t, "293");
    dv_tx_text(&c, DVTX_F_DMR_TG, t, sizeof t);
    CHECK_STR(t, "91");
    dv_tx_text(&c, DVTX_F_DMR_CONTACT, t, sizeof t);
    CHECK_STR(t, "-");
    dv_tx_set(&c, DVTX_F_P25_NAC, 0x00A);
    dv_tx_text(&c, DVTX_F_P25_NAC, t, sizeof t);
    CHECK_STR(t, "00A");
    dv_tx_set(&c, DVTX_F_DMR_CONTACT, 16776415u);
    dv_tx_text(&c, DVTX_F_DMR_CONTACT, t, sizeof t);
    CHECK_STR(t, "16776415");
    dv_tx_text(&c, DVTX_F_DMR_CONTACT, t, 4);                       /* cut, ended */
    CHECK_STR(t, "167");
    /* every value shown parses back to itself */
    dv_tx_fixed(&c);
    for (int f = 0; f < DVTX_F_N; f++) {
        if (dv_tx_field_text(f) || f == DVTX_F_DMR_CONTACT)
            continue;
        dv_tx_text(&c, f, t, sizeof t);
        CHECK_EQ(dv_tx_parse(f, t, &v), 0);
        CHECK_EQ(v, dv_tx_get(&c, f));
    }
}

static void test_settings_bytes(void)
{
    struct settings s;
    struct dv_tx_cfg c, d;

    /* an older file, a reset: all 0, the fixed values */
    lib_memset(&s, 0, sizeof s);
    dv_tx_load(&c, &s);
    dv_tx_fixed(&d);
    CHECK_EQ(lib_memcmp(&c, &d, sizeof c), 0);
    /* saved and read back, every field */
    dv_tx_set(&c, DVTX_F_DMR_TG, 3100);
    dv_tx_set(&c, DVTX_F_DMR_CONTACT, 1234567);
    dv_tx_set(&c, DVTX_F_DMR_CC, 0);
    dv_tx_set(&c, DVTX_F_YSF_DGID, 0);
    dv_tx_set(&c, DVTX_F_P25_NAC, 0);
    dv_tx_set(&c, DVTX_F_P25_TG, 0xFFFF);
    dv_tx_set(&c, DVTX_F_NXDN_RAN, 0);
    dv_tx_set(&c, DVTX_F_NXDN_GRP, 65519);
    dv_tx_set(&c, DVTX_F_M17_CAN, 15);
    dv_tx_set_text(&c, DVTX_F_YSF_DST, "ABCDEFGHIJ");
    dv_tx_set_text(&c, DVTX_F_M17_DST, "123456789");
    dv_tx_store(&c, &s);
    dv_tx_load(&d, &s);
    CHECK_EQ(lib_memcmp(&c, &d, sizeof c), 0);
    CHECK_EQ(d.dmr_cc, 0);                                          /* 0 a value, kept + 1 */
    CHECK_EQ(d.p25_nac, 0);
    CHECK_EQ(d.nxdn_ran, 0);
    CHECK_STR(d.ysf_dst, "ABCDEFGHIJ");                             /* the whole field, no NUL in it */
    CHECK_STR(d.m17_dst, "123456789");
    /* damaged bytes: each the fixed value, the others kept */
    lib_memset(&s, 0xFF, sizeof s);
    dv_tx_load(&d, &s);
    CHECK_EQ(d.p25_tg, 0xFFFF);                                     /* the one all-ones value in range */
    dv_tx_fixed(&c);
    c.p25_tg = 0xFFFF;
    CHECK_EQ(lib_memcmp(&c, &d, sizeof c), 0);
    lib_memset(&s, 0, sizeof s);
    s.dvtx_p25_nac = 0xF7E + 1;                                     /* "any NAC": not sent */
    s.dvtx_dmr_cc = 17;
    s.dvtx_dmr_tg = 3100;
    lib_memcpy(s.dvtx_ysf_dst, "K1 ABC", 6);
    lib_memcpy(s.dvtx_m17_dst, "N0CALL", 6);
    dv_tx_load(&d, &s);
    CHECK_EQ(d.p25_nac, 0x293);
    CHECK_EQ(d.dmr_cc, 1);
    CHECK_EQ(d.dmr_tg, 3100u);
    CHECK_STR(d.ysf_dst, "");
    CHECK_STR(d.m17_dst, "N0CALL");
}

static void test_lock(void)
{
    struct settings s;
    struct dv_tx_cfg c, fixed, saved;

    dv_tx_lock_all();
    lib_memset(&s, 0, sizeof s);
    dv_tx_fixed(&saved);
    dv_tx_set(&saved, DVTX_F_DMR_TG, 3100);
    dv_tx_set(&saved, DVTX_F_P25_NAC, 0x123);
    dv_tx_set_text(&saved, DVTX_F_M17_DST, "K1ABC");
    dv_tx_store(&saved, &s);
    dv_tx_fixed(&fixed);
    /* every switch 0 in this build: every mode locked, the fixed values */
    for (int m = 0; m < DVTX_N; m++) {
        CHECK_EQ(dv_tx_locked(m), 1);
        dv_tx_effective(m, &s, &c);
        CHECK_EQ(lib_memcmp(&c, &fixed, sizeof c), 0);
    }
    CHECK_EQ(dv_tx_locked(-1), 1);
    CHECK_EQ(dv_tx_locked(DVTX_N), 1);
    /* the console's unlock: only when allowed (USB) */
    CHECK_EQ(dv_tx_unlock(DVTX_DMR, 1, 0), -1);
    CHECK_EQ(dv_tx_locked(DVTX_DMR), 1);
    CHECK_EQ(dv_tx_unlock(DVTX_DMR, 1, 1), 0);
    CHECK_EQ(dv_tx_locked(DVTX_DMR), 0);
    dv_tx_effective(DVTX_DMR, &s, &c);
    CHECK_EQ(c.dmr_tg, 3100u);
    /* one mode's unlock leaves the others locked */
    for (int m = 1; m < DVTX_N; m++) {
        CHECK_EQ(dv_tx_locked(m), 1);
        dv_tx_effective(m, &s, &c);
        CHECK_EQ(c.p25_nac, 0x293);
        CHECK_STR(c.m17_dst, "");
    }
    dv_tx_effective(DVTX_DMR, 0, &c);                               /* no settings: fixed */
    CHECK_EQ(c.dmr_tg, 91u);
    /* locking: from anywhere, at once */
    CHECK_EQ(dv_tx_unlock(DVTX_DMR, 0, 0), 0);
    CHECK_EQ(dv_tx_locked(DVTX_DMR), 1);
    dv_tx_effective(DVTX_DMR, &s, &c);
    CHECK_EQ(c.dmr_tg, 91u);
    CHECK_EQ(dv_tx_unlock(DVTX_N, 1, 1), -1);
    CHECK_EQ(dv_tx_unlock(-1, 0, 1), -1);
    CHECK_EQ(dv_tx_unlock(DVTX_M17, 1, 1), 0);
    dv_tx_lock_all();                                               /* power-on */
    CHECK_EQ(dv_tx_locked(DVTX_M17), 1);
    /* names */
    CHECK_EQ(dv_tx_mode_of("DMR"), DVTX_DMR);
    CHECK_EQ(dv_tx_mode_of("nxdn"), DVTX_NXDN);
    CHECK_EQ(dv_tx_mode_of("m17"), DVTX_M17);
    CHECK_EQ(dv_tx_mode_of("m1"), -1);
    CHECK_EQ(dv_tx_mode_of("dstar"), -1);
    CHECK_EQ(dv_tx_mode_of(0), -1);
    CHECK_STR(dv_tx_mode_name(DVTX_YSF), "ysf");
    CHECK_STR(dv_tx_mode_name(9), "");
}

int main(void)
{
    test_fixed();
    test_ranges();
    test_set();
    test_text();
    test_parse();
    test_settings_bytes();
    test_lock();
    return check_done("test_dv_tx");
}
