/* Host check of the NMEA/track-file C interface as the firmware would use
 * it: a made-up GPS stream (open ocean near 10 N 40 W) fed in pieces with a
 * small output array, a jump refused, then file names across midnight.
 *   make -C crates/shackbox-ffi/c test_nmea && ./test_nmea */
#include <stdio.h>
#include <string.h>
#include "shackbox_nmea.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

static int sentence(char *out, const char *body)
{
    unsigned c = 0;
    for (const char *p = body; *p; p++) c ^= (unsigned char)*p;
    return sprintf(out, "$%s*%02X\r\n", body, c);
}

int main(void)
{
    static char text[200000];
    int len = 0;
    char body[160];
    CHECK(sizeof(struct sbx_nmea_fix) == 32);
    /* 120 s at 1 Hz up to 23:59:59, moving north 0.0001 min a second; fix 60
     * is 2 degrees off (a jump). */
    for (int k = 0; k < 120; k++) {
        int s = 23 * 3600 + 59 * 60 + k - 60;  /* from 23:58:00 */
        const char *date = s < 86400 ? "171226" : "181226";
        s %= 86400;
        double min = 30.0 + k * 0.0001 + (k == 60 ? 120.0 : 0.0);
        int deg = 10 + (int)(min / 60);
        min -= 60 * (int)(min / 60);
        sprintf(body, "GNGGA,%02d%02d%02d.00,%02d%07.4f,N,04015.0000,W,1,07,1.1,5.0,M,40.0,M,,",
                s / 3600, s / 60 % 60, s % 60, deg, min);
        len += sentence(text + len, body);
        sprintf(body, "GNRMC,%02d%02d%02d.00,A,%02d%07.4f,N,04015.0000,W,0.4,000.0,%s,,,A",
                s / 3600, s / 60 % 60, s % 60, deg, min, date);
        len += sentence(text + len, body);
    }
    sbx_nmea_init(-1, -1, -1);
    struct sbx_nmea_fix f[4];
    int total = 0, accepted = 0, jumps = 0, off = 0, used;
    uint32_t first_t = 0, last_t = 0;
    while (off < len) {
        int n = sbx_nmea_push((const uint8_t *)text + off, len - off > 500 ? 500 : len - off, &used, f, 4);
        CHECK(n >= 0 && used > 0);
        for (int i = 0; i < n; i++) {
            if (total == 0) first_t = f[i].t;
            last_t = f[i].t;
            total++;
            accepted += f[i].verdict == SBX_NMEA_ACCEPT;
            jumps += f[i].verdict == SBX_NMEA_JUMP;
            CHECK(f[i].flags == (SBX_NMEA_VALID | SBX_NMEA_HAS_ALT) && f[i].alt_dm == 50 && f[i].sats == 7);
            CHECK(f[i].hdop_x100 == 110 && f[i].course_cdeg == 0 && f[i].speed_cms == 21);
        }
        off += used;
    }
    uint32_t c[6];
    sbx_nmea_counts(c);
    printf("fixes %d, accepted %d, jumps %d, first t %u, last t %u; counts lines %u bad %u fixes %u\n",
           total, accepted, jumps, (unsigned)first_t, (unsigned)last_t, (unsigned)c[0], (unsigned)c[1], (unsigned)c[5]);
    CHECK(total == 120 && accepted == 119 && jumps == 1);
    CHECK(first_t == 1797551880u && last_t == 1797551999u);
    CHECK(c[0] == 240 && c[1] == 0 && c[5] == 120);
    CHECK(sbx_nmea_push(NULL, 5, NULL, f, 4) == -1);

    /* Files: 300 byte header, 100 byte points, 1000 byte files. */
    char name[13];
    sbx_gpslog_split_init(1000, 50, 1, 0);
    int files = 0;
    char names[8][13];
    for (uint32_t t = 1797551990u; t < 1797552010u; t++) {
        int r = sbx_gpslog_split_place(t, 100, name);
        CHECK(r == 0 || r == 1);
        if (r == 1) {
            if (files < 8) memcpy(names[files], name, 13);
            files++;
            sbx_gpslog_split_wrote(300);
        }
    }
    for (int i = 0; i < files && i < 8; i++) printf("file %s\n", names[i]);
    CHECK(files == 4);
    CHECK(!strcmp(names[0], "T2612170.GPX") && !strcmp(names[1], "T2612171.GPX"));
    CHECK(!strcmp(names[2], "T2612180.GPX") && !strcmp(names[3], "T2612181.GPX"));
    CHECK(sbx_gpslog_split_place(1, 1, NULL) == -1);
    printf(fails ? "test_nmea: %d FAILED\n" : "test_nmea: ok\n", fails);
    return fails != 0;
}
