/* Host check of the receive-group-filter C interface the way the
 * ShackBox firmware would call it: configure each filter, push decoded
 * destinations (P25 talk-groups and units, NXDN RAN/groups, D-STAR UR
 * fields and a raw header built here) and check the pass/held codes and
 * the reason strings.
 *   make -C crates/shackbox-ffi/c test */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "shackbox_rxgrp.h"

#define FAIL(n) do { printf("test_rxgrp: fail %d\n", n); return n; } while (0)

/* CRC-16/X.25 as the D-STAR header uses (init 0xFFFF, poly 0x8408
 * reflected, final complement). Our own code, matching crates/dstar-dr. */
static uint16_t crc_x25(const uint8_t *d, int n)
{
    uint16_t c = 0xFFFF;
    for (int i = 0; i < n; i++) {
        c ^= d[i];
        for (int b = 0; b < 8; b++)
            c = (c & 1) ? (uint16_t)((c >> 1) ^ 0x8408) : (uint16_t)(c >> 1);
    }
    return (uint16_t)~c;
}

/* Build a 41-byte radio header with UR set to `ur` (8 chars). */
static void build_header(uint8_t h[41], const char *ur)
{
    memset(h, 0, 41);
    memset(h + 3, ' ', 36);              /* rpt2, rpt1, ur, my, suffix */
    memcpy(h + 3, "W1XYZ  G", 8);        /* rpt2 */
    memcpy(h + 11, "W1XYZ  B", 8);       /* rpt1 */
    memcpy(h + 19, ur, 8);               /* ur   */
    memcpy(h + 27, "W1SND   ", 8);       /* my   */
    uint16_t c = crc_x25(h, 39);
    h[39] = (uint8_t)(c & 0xFF);
    h[40] = (uint8_t)(c >> 8);
}

int main(void)
{
    /* ---- P25 talk-group filter ---- */
    sbx_rxgrp_p25_reset();
    if (sbx_rxgrp_p25_count() != 0) FAIL(1);
    /* Empty: every group held. */
    if (sbx_rxgrp_p25_check(1, 100) != SBX_RXGRP_HELD_GROUP) FAIL(2);

    if (!sbx_rxgrp_p25_add_group(1) || !sbx_rxgrp_p25_add_group(100) ||
        !sbx_rxgrp_p25_add_group(3100)) FAIL(3);
    if (sbx_rxgrp_p25_count() != 3) FAIL(4);
    if (sbx_rxgrp_p25_add_group(100) != 0) FAIL(5);          /* dup */
    if (sbx_rxgrp_p25_group(1) != 100 || sbx_rxgrp_p25_group(3) != -1) FAIL(6);

    if (sbx_rxgrp_p25_check(1, 1) != SBX_RXGRP_PASS) FAIL(7);
    if (sbx_rxgrp_p25_check(1, 100) != SBX_RXGRP_PASS) FAIL(8);
    if (sbx_rxgrp_p25_check(1, 2) != SBX_RXGRP_HELD_GROUP) FAIL(9);

    /* Private call: held until our ID is set, then only to us. */
    if (sbx_rxgrp_p25_check(0, 777) != SBX_RXGRP_HELD_UNIT) FAIL(10);
    sbx_rxgrp_p25_set_our_id(777);
    if (sbx_rxgrp_p25_check(0, 777) != SBX_RXGRP_PASS) FAIL(11);
    if (sbx_rxgrp_p25_check(0, 778) != SBX_RXGRP_HELD_UNIT) FAIL(12);

    /* ANY passes all groups, but never another radio's private call. */
    sbx_rxgrp_p25_set_any(1);
    if (sbx_rxgrp_p25_check(1, 2) != SBX_RXGRP_PASS) FAIL(13);
    if (sbx_rxgrp_p25_check(1, 999999) != SBX_RXGRP_PASS) FAIL(14);
    if (sbx_rxgrp_p25_check(0, 778) != SBX_RXGRP_HELD_UNIT) FAIL(15);

    /* Fill to the cap. */
    sbx_rxgrp_p25_reset();
    for (uint32_t i = 0; i < SBX_RXGRP_MAX_GROUPS; i++)
        if (!sbx_rxgrp_p25_add_group(200 + i)) FAIL(16);
    if (sbx_rxgrp_p25_add_group(9999) != 0) FAIL(17);        /* full */
    if (sbx_rxgrp_p25_count() != SBX_RXGRP_MAX_GROUPS) FAIL(18);

    /* ---- NXDN RAN / group filter ---- */
    sbx_rxgrp_nxdn_reset();
    if (sbx_rxgrp_nxdn_ran() != -1) FAIL(19);                /* any */
    if (!sbx_rxgrp_nxdn_add_group(400)) FAIL(20);
    sbx_rxgrp_nxdn_set_our_id(50);
    if (!sbx_rxgrp_nxdn_set_ran(5)) FAIL(21);
    if (sbx_rxgrp_nxdn_ran() != 5) FAIL(22);

    if (sbx_rxgrp_nxdn_check(5, 1, 400) != SBX_RXGRP_PASS) FAIL(23);
    if (sbx_rxgrp_nxdn_check(5, 1, 401) != SBX_RXGRP_HELD_GROUP) FAIL(24);
    if (sbx_rxgrp_nxdn_check(5, 0, 50) != SBX_RXGRP_PASS) FAIL(25);
    if (sbx_rxgrp_nxdn_check(5, 0, 51) != SBX_RXGRP_HELD_UNIT) FAIL(26);
    /* Wrong RAN: held before the group, even for an allowed group. */
    if (sbx_rxgrp_nxdn_check(6, 1, 400) != SBX_RXGRP_HELD_RAN) FAIL(27);
    if (sbx_rxgrp_nxdn_check(0, 0, 50) != SBX_RXGRP_HELD_RAN) FAIL(28);

    /* Out-of-range RAN rejected, old one kept. */
    if (sbx_rxgrp_nxdn_set_ran(64) != 0) FAIL(29);
    if (sbx_rxgrp_nxdn_ran() != 5) FAIL(30);
    /* RAN 0 is a real RAN. */
    if (!sbx_rxgrp_nxdn_set_ran(0)) FAIL(31);
    if (sbx_rxgrp_nxdn_check(0, 1, 400) != SBX_RXGRP_PASS) FAIL(32);
    if (sbx_rxgrp_nxdn_check(1, 1, 400) != SBX_RXGRP_HELD_RAN) FAIL(33);
    /* Back to any RAN. */
    if (!sbx_rxgrp_nxdn_set_ran(-1)) FAIL(34);
    if (sbx_rxgrp_nxdn_check(9, 1, 400) != SBX_RXGRP_PASS) FAIL(35);

    /* ---- D-STAR DSQL ---- */
    sbx_rxgrp_dsql_reset();
    /* Off: everything passes. */
    if (sbx_rxgrp_dsql_check_ur("W9ZZZ") != SBX_RXGRP_PASS) FAIL(36);
    if (sbx_rxgrp_dsql_set_my("W1ABC") != 1) FAIL(37);
    if (sbx_rxgrp_dsql_set_my("") != 0) FAIL(38);            /* bad */
    if (sbx_rxgrp_dsql_set_my("TOOLONGCALL") != 0) FAIL(39); /* bad */
    sbx_rxgrp_dsql_set_on(1);
    /* On: only our call. */
    if (sbx_rxgrp_dsql_check_ur("W1ABC") != SBX_RXGRP_PASS) FAIL(40);
    if (sbx_rxgrp_dsql_check_ur("w1abc") != SBX_RXGRP_PASS) FAIL(41); /* case */
    if (sbx_rxgrp_dsql_check_ur("W9ZZZ") != SBX_RXGRP_HELD_DSQL) FAIL(42);
    if (sbx_rxgrp_dsql_check_ur("CQCQCQ") != SBX_RXGRP_HELD_DSQL) FAIL(43);
    /* CQ opens only when allowed. */
    sbx_rxgrp_dsql_set_open_on_cq(1);
    if (sbx_rxgrp_dsql_check_ur("CQCQCQ") != SBX_RXGRP_PASS) FAIL(44);
    if (sbx_rxgrp_dsql_check_ur("W9ZZZ") != SBX_RXGRP_HELD_DSQL) FAIL(45);

    /* Raw header: addressed to us passes, to another held, junk is -1. */
    uint8_t h[41];
    build_header(h, "W1ABC   ");
    if (sbx_rxgrp_dsql_check_header(h, 41) != SBX_RXGRP_PASS) FAIL(46);
    build_header(h, "W9ZZZ   ");
    if (sbx_rxgrp_dsql_check_header(h, 41) != SBX_RXGRP_HELD_DSQL) FAIL(47);
    h[0] ^= 0xFF; /* break the CRC coverage */
    if (sbx_rxgrp_dsql_check_header(h, 41) != -1) FAIL(48);
    if (sbx_rxgrp_dsql_check_header(h, 10) != -1) FAIL(49);  /* short */
    if (sbx_rxgrp_dsql_check_header(0, 41) != -1) FAIL(50);  /* null */

    /* ---- reason strings ---- */
    if (strcmp(sbx_rxgrp_reason(SBX_RXGRP_PASS), "") != 0) FAIL(51);
    if (strcmp(sbx_rxgrp_reason(SBX_RXGRP_HELD_GROUP), "group not in list") != 0) FAIL(52);
    if (strcmp(sbx_rxgrp_reason(SBX_RXGRP_HELD_UNIT), "private call, not for us") != 0) FAIL(53);
    if (strcmp(sbx_rxgrp_reason(SBX_RXGRP_HELD_RAN), "wrong RAN") != 0) FAIL(54);
    if (strcmp(sbx_rxgrp_reason(SBX_RXGRP_HELD_DSQL), "not addressed to our call") != 0) FAIL(55);
    if (strcmp(sbx_rxgrp_reason(99), "") != 0) FAIL(56);

    printf("test_rxgrp: ok\n");
    return 0;
}
