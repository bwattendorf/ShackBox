/* dr.c: the DR page's route fields, the transmit refusal for repeater
 * routes. Made-up calls only
 * (N0RPT, N0CALL, K1ABC). */
#include "host.h"
#include "lib.h"
#include "../app/dr.c"

static void test_fields(void)
{
    char ur[9], r1[9], r2[9];

    /* nothing saved: CQ, simplex */
    dr_fields("", "", "", ur, r1, r2);
    CHECK_STR(ur, "CQCQCQ  ");
    CHECK_STR(r1, "DIRECT  ");
    CHECK_STR(r2, "DIRECT  ");
    dr_fields(0, 0, 0, ur, r1, r2);
    CHECK_STR(ur, "CQCQCQ  ");
    CHECK_STR(r1, "DIRECT  ");

    /* a station called simplex: UR kept, still DIRECT */
    dr_fields("K1ABC   ", "", "", ur, r1, r2);
    CHECK_STR(ur, "K1ABC   ");
    CHECK_STR(r1, "DIRECT  ");

    /* a repeater, its gateway saved */
    dr_fields("CQCQCQ  ", "N0RPT  B", "N0RPT  G", ur, r1, r2);
    CHECK_STR(r1, "N0RPT  B");
    CHECK_STR(r2, "N0RPT  G");

    /* R2 not saved: R1's call with G; the 8 bytes not NUL ended */
    {
        char saved[8] = { 'N', '0', 'R', 'P', 'T', ' ', ' ', 'C' };

        dr_fields("", saved, "", ur, r1, r2);
        CHECK_STR(r1, "N0RPT  C");
        CHECK_STR(r2, "N0RPT  G");
    }
    /* "DIRECT" saved in R1 is simplex too */
    dr_fields("", "DIRECT  ", "N0RPT  G", ur, r1, r2);
    CHECK_STR(r2, "DIRECT  ");
}

static void test_split(void)
{
    char c[9], n[9];
    int m = 0;

    CHECK_EQ(dr_split("N0RPT  B", c, &m), 1);
    CHECK_STR(c, "N0RPT");
    CHECK_EQ(m, 'B');
    CHECK_EQ(dr_split("N0RPTAAC", c, &m), 1);
    CHECK_STR(c, "N0RPTAA");
    CHECK_EQ(dr_split("DIRECT  ", c, &m), 0);
    CHECK_EQ(dr_split("N0RPT   ", c, &m), 0);   /* no module */
    CHECK_EQ(dr_split("N0 RPT B", c, &m), 0);
    CHECK_EQ(dr_split("AB     B", c, &m), 0);   /* too short a call */
    CHECK_EQ(dr_split("N0RPT", c, &m), 0);      /* not a whole field */
    CHECK_STR(c, "");

    CHECK_EQ(dr_reflector("REF001C", n, &m), 1);
    CHECK_STR(n, "REF001");
    CHECK_EQ(m, 'C');
    CHECK_EQ(dr_reflector("xrf012 a ", n, &m), 1);
    CHECK_STR(n, "XRF012");
    CHECK_EQ(m, 'A');
    CHECK_EQ(dr_reflector("REF0011C", n, &m), 0);   /* 7 before the module */
    CHECK_EQ(dr_reflector("RE1", n, &m), 0);
    CHECK_EQ(dr_reflector("REF0011", n, &m), 0);    /* no module letter */
    CHECK_EQ(dr_reflector("REF-01C", n, &m), 0);
    CHECK_EQ(dr_reflector(0, n, &m), 0);
}

static void test_tx_block(void)
{
    dr_access_clear();
    /* simplex always passes here (tx_guard decides) */
    CHECK_EQ(dr_tx_block("DIRECT  ", 145500000, 145500000), DR_TX_OK);
    CHECK_EQ(dr_tx_block("", 145500000, 145500000), DR_TX_OK);
    /* a repeater the DR page did not choose: refused */
    CHECK_EQ(dr_tx_block("N0RPT  B", 145250000, 144650000), DR_TX_NOT_CHOSEN);
    /* chosen, with an input offset: locked as shipped, everywhere */
    dr_access_set("N0RPT  B", 145250000, -600000);
    CHECK_EQ(DR_DUP_TX_BENCHED, 0);
    CHECK_EQ(dr_dup_locked(), 1);
    CHECK_EQ(dr_tx_block("N0RPT  B", 145250000, 144650000), DR_TX_DUPLEX);
    CHECK_EQ(dr_tx_block("N0RPT  B", 144650000, 144650000), DR_TX_DUPLEX);
    /* unlocked from the USB console only */
    CHECK_EQ(dr_dup_unlock(1, 0), -1);
    CHECK_EQ(dr_dup_locked(), 1);
    CHECK_EQ(dr_dup_unlock(1, 1), 0);
    /* only from its output to its input, to the hertz: not simplex, not the
     * other way, not with dTX a little off */
    CHECK_EQ(dr_tx_block("N0RPT  B", 145250000, 144650000), DR_TX_OK);
    CHECK_EQ(dr_tx_block("N0RPT  B", 145250000, 145250000), DR_TX_SHIFT);
    CHECK_EQ(dr_tx_block("N0RPT  B", 145250000, 145850000), DR_TX_SHIFT);
    CHECK_EQ(dr_tx_block("N0RPT  B", 145250000, 144650010), DR_TX_SHIFT);
    CHECK_EQ(dr_tx_block("N0RPT  B", 145262500, 144662500), DR_TX_OFF_FREQ);
    CHECK_EQ(dr_tx_block("N0RPT  B", 144650000, 145250000), DR_TX_OFF_FREQ);
    /* another repeater than the one chosen */
    CHECK_EQ(dr_tx_block("N0RPT  C", 145250000, 144650000), DR_TX_NOT_CHOSEN);
    dr_access_set("N0RPT  B", 442000000, 5000000);
    CHECK_EQ(dr_tx_block("N0RPT  B", 442000000, 447000000), DR_TX_OK);
    CHECK_EQ(dr_tx_block("N0RPT  B", 442000000, 437000000), DR_TX_SHIFT);
    CHECK_EQ(dr_dup_unlock(0, 0), 0);
    CHECK_EQ(dr_tx_block("N0RPT  B", 442000000, 447000000), DR_TX_DUPLEX);
    /* a simplex hotspot (no offset): only on its frequency, and only there */
    dr_access_set("N0CALL C", 438012500, 0);
    CHECK_EQ(dr_tx_block("N0CALL C", 438012500, 438012500), DR_TX_OK);
    CHECK_EQ(dr_tx_block("N0CALL C", 438012500, 433012500), DR_TX_SHIFT);
    CHECK_EQ(dr_tx_block("N0CALL C", 438025000, 438025000), DR_TX_OFF_FREQ);
    CHECK_EQ(dr_tx_block("N0RPT  B", 145250000, 144650000), DR_TX_NOT_CHOSEN);
    dr_access_clear();
    CHECK_EQ(dr_tx_block("N0CALL C", 438012500, 438012500), DR_TX_NOT_CHOSEN);
}

int main(void)
{
    test_fields();
    test_split();
    test_tx_block();
    return check_done("test_dr");
}
