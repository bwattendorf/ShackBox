/* Host check of the time-zone C interface the way the ShackBox firmware
 * would call it: the table read from a file through the callbacks, the
 * zone of a few places, the offset on given UTC dates, and a damaged copy
 * refused.
 *   make -C crates/shackbox-ffi/c test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "shackbox_tz.h"

static uint8_t *data;
static uint32_t len;

static uint32_t size_cb(void *ctx) { (void)ctx; return len; }
static uint32_t read_cb(void *ctx, uint32_t off, uint8_t *buf, uint32_t n)
{
    (void)ctx;
    if (off >= len) return 0;
    if (n > len - off) n = len - off;
    memcpy(buf, data + off, n);
    return n;
}

int main(void)
{
    FILE *f = fopen("../../tz/data/TZ.BIN", "rb");
    if (!f) { printf("FAIL tz: no table\n"); return 1; }
    data = malloc(400000);
    len = (uint32_t)fread(data, 1, 400000, f);
    fclose(f);
    struct sbx_tzsrc src = { size_cb, read_cb, 0 };
    struct sbx_tz_zone z;
    if (sbx_tz_lookup(&src, 0, 0, &z) != -5) return 2;
    if (sbx_tz_open(&src) != 0) { printf("FAIL tz: open\n"); return 3; }

    /* Providence RI, Phoenix, Sydney. */
    struct { int32_t lat, lon, std, rule; } p[] = {
        { 41820000, -71410000, -300, SBX_TZ_RULE_US },
        { 33450000, -112070000, -420, SBX_TZ_RULE_NONE },
        { -33870000, 151210000, 600, SBX_TZ_RULE_AU },
    };
    for (int i = 0; i < 3; i++) {
        if (sbx_tz_lookup(&src, p[i].lat, p[i].lon, &z) || z.std_min != p[i].std || z.rule != p[i].rule) {
            printf("FAIL tz: place %d gave %d %d\n", i, z.std_min, z.rule);
            return 4;
        }
    }
    /* Providence on 17 Dec 2026 18:00 UTC and 1 Jul 2027 12:00 UTC. */
    struct sbx_tz_offset o;
    sbx_tz_lookup(&src, p[0].lat, p[0].lon, &z);
    if (sbx_tz_offset(&z, 1797530400LL, &o) || o.minutes != -300 || o.dst) return 5;
    if (sbx_tz_offset(&z, 1814443200LL, &o) || o.minutes != -240 || !o.dst || !o.known) return 6;
    struct sbx_tz_zone bad = { 5000, 1 };
    if (sbx_tz_offset(&bad, 0, &o) != -1) return 7;

    data[len / 2] ^= 0x55;
    if (sbx_tz_open(&src) != -2) { printf("FAIL tz: damaged copy accepted\n"); return 8; }
    printf("PASS tz: %u-byte table, Providence EST/EDT, Phoenix MST, Sydney AEST; damage refused\n", len);
    free(data);
    return 0;
}
