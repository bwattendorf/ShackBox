/* Host test of shackbox_codeplug.h: open the Rust golden CODEPLUG.BIN
 * (crates/codeplug/tests/golden/own.bin, made-up data) through a block
 * callback and look things up, as the firmware will. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "shackbox_codeplug.h"

static int fails;
#define CHECK(c)                                                    \
    do {                                                            \
        if (!(c)) {                                                 \
            fprintf(stderr, "%s:%d: FAIL %s\n", __FILE__, __LINE__, #c); \
            fails++;                                                \
        }                                                           \
    } while (0)

struct file {
    uint8_t *b;
    size_t n;
};

static int rd(void *ctx, uint32_t block, uint8_t *buf)
{
    struct file *f = ctx;
    size_t at = (size_t)block * 512;
    if (at + 512 > f->n)
        return 0;
    memcpy(buf, f->b + at, 512);
    return 1;
}

int main(void)
{
    FILE *fp = fopen("../../codeplug/tests/golden/own.bin", "rb");
    if (!fp) {
        fprintf(stderr, "own.bin not found (run from crates/shackbox-ffi/c)\n");
        return 1;
    }
    struct file f = {0};
    f.b = malloc(1 << 20);
    f.n = fread(f.b, 1, 1 << 20, fp);
    fclose(fp);
    CHECK(f.n > 512 && f.n % 512 == 0);

    uint32_t len = sbx_cp_size();
    CHECK(len > 512 && len < 1200);
    uint8_t *mem = malloc(len + 3);
    void *m = mem + 3; /* any alignment */

    CHECK(sbx_cp_open(m, len - 1, rd, &f) == SBX_CP_SMALL);
    CHECK(sbx_cp_open(NULL, len, rd, &f) == SBX_CP_NULL);
    CHECK(sbx_cp_channel(m, 1, NULL) == SBX_CP_NOT_OPEN);
    CHECK(sbx_cp_open(m, len, rd, &f) == 0);
    CHECK(sbx_cp_verify(m) == 0);
    CHECK(sbx_cp_count(m, SBX_CP_S_CHANNELS) == 15);

    struct sbx_cp_channel c;
    CHECK(sbx_cp_channel(m, 4, &c) == 1);
    CHECK(strcmp(c.name, "Q1RPT REF") == 0);
    CHECK(strcmp(c.dest_text, "REF999 C") == 0);
    CHECK(c.dest_kind == SBX_CP_KIND_REFLECTOR && c.module == 'C' && c.dest_id == 999);
    CHECK(strcmp(c.rpt1, "Q1RPT  B") == 0 && strcmp(c.site, "Q1RPT") == 0);
    CHECK(c.rx_hz == 145130000u && c.tx_hz == 144530000u);
    CHECK(sbx_cp_channel(m, 1, &c) == 1);
    CHECK(c.tx_sq_kind == SBX_CP_SQ_TONE && c.tx_sq_value == 1000);
    CHECK(c.lat_e6 == 10500000 && c.lon_e6 == -30250000 && (c.flags & SBX_CP_FLAG_POS));
    CHECK(c.tx_rule == SBX_CP_RULE_FREE);
    CHECK(sbx_cp_channel(m, 4, &c) == 1 && c.tx_rule == SBX_CP_RULE_ALWAYS);
    CHECK(sbx_cp_channel(m, 2, &c) == 1);
    CHECK(c.tx_rule == SBX_CP_RULE_CC_FREE);
    CHECK(c.mode == 9 && c.code_a == 1 && c.code_b == 2 && c.rxgroup == 0);
    CHECK(sbx_cp_channel(m, 11, &c) == 1 && (c.flags & SBX_CP_FLAG_TX_OFF) && c.tx_hz == 0);
    CHECK(sbx_cp_channel(m, 14, &c) == 0);

    struct sbx_cp_dest d;
    CHECK(sbx_cp_dest(m, 9, SBX_CP_KIND_GROUP, 9, &d) == 1 && strcmp(d.name, "Local 9") == 0);
    CHECK(sbx_cp_dest(m, 10, SBX_CP_KIND_REFLECTOR, 99999, &d) == 1 && d.port == 62500);
    CHECK(strcmp(d.host, "fcs.example.invalid") == 0 && strcmp(d.network, "FCS") == 0);

    struct sbx_cp_person p;
    CHECK(sbx_cp_person_by_id(m, SBX_CP_ID_DMR, 9990004, &p) == 1);
    CHECK(strcmp(p.call, "Q1AAA") == 0 && p.n_dmr == 3 && strcmp(p.name, "Alpha Tester") == 0);
    CHECK(sbx_cp_person_by_id(m, SBX_CP_ID_NXDN, 12345, &p) == 1 && strcmp(p.call, "Q1BBB") == 0);
    CHECK(sbx_cp_person_by_id(m, SBX_CP_ID_P25, 1234567, &p) == 1 && strcmp(p.call, "Q2CCC") == 0);
    CHECK(sbx_cp_person_by_id(m, SBX_CP_ID_DMR, 1, &p) == 0);
    CHECK(sbx_cp_person_by_call(m, "W1BAW", &p) == 1 && p.dmr1 == 3176424u);
    CHECK(sbx_cp_person_by_call(m, "W1BA", &p) == 0);
    CHECK(sbx_cp_person_by_call(m, "TOOLONGCALLSIGN", &p) == 0);
    struct sbx_cp_person list[3];
    CHECK(sbx_cp_people_by_call(m, "Q", 0, list, 3) == 3);
    CHECK(strcmp(list[2].call, "Q2CCC") == 0);
    CHECK(sbx_cp_people_by_call(m, "Q", 2, list, 3) == 2);

    struct sbx_cp_site s;
    CHECK(sbx_cp_site(m, "Q1RPT", &s) == 1 && s.n == 4 && s.has_pos);
    CHECK(sbx_cp_site_channel(m, &s, 3) == 4);
    CHECK(sbx_cp_site_channel(m, &s, 4) < 0);

    struct sbx_cp_zone z;
    CHECK(sbx_cp_zone(m, 1, &z) == 1 && strcmp(z.name, "Digital") == 0 && z.n == 4);
    CHECK(sbx_cp_zone_channel(m, &z, 0) == 5);
    CHECK(sbx_cp_zone(m, 9, &z) == 0);

    struct sbx_cp_near nr[3];
    CHECK(sbx_cp_near(m, 10400000, -30300000, 1, nr, 3) == 3);
    CHECK(nr[0].ch == 1 && nr[0].km < 15);

    uint32_t before = sbx_cp_reads(m);
    sbx_cp_done(m);
    CHECK(sbx_cp_channel(m, 1, &c) == SBX_CP_NOT_OPEN);
    CHECK(before > 0);

    /* damaged files are refused with a reason */
    f.b[f.n - 3] ^= 1;
    CHECK(sbx_cp_open(m, len, rd, &f) == 0);
    CHECK(sbx_cp_verify(m) == SBX_CP_BAD_CRC);
    sbx_cp_done(m);
    f.b[0] = 'X';
    CHECK(sbx_cp_open(m, len, rd, &f) == SBX_CP_BAD_MAGIC);
    CHECK(strcmp(sbx_cp_bad_text(SBX_CP_BAD_MAGIC), "not a code plug file") == 0);
    CHECK(strcmp(sbx_cp_bad_text(-SBX_CP_BAD_CRC), "code plug damaged (CRC)") == 0);
    CHECK(sbx_cp_open(m, len, NULL, &f) == SBX_CP_BAD_READ);

    free(mem);
    free(f.b);
    if (fails) {
        fprintf(stderr, "test_codeplug: %d failed\n", fails);
        return 1;
    }
    printf("test_codeplug: ok\n");
    return 0;
}
