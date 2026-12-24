/* Host test of the digital-voice directory C interface. Builds a small
 * DVDIR.BIN in C (same format as crates/dvdir and tools/dvdir_fetch.py),
 * then drives the reader, filter, nearest and favourites over the C ABI. */
#include "shackbox_dvdir.h"
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

#define HLEN 16
#define RLEN 132

static uint32_t crc32(const uint8_t *data, size_t n) {
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        c ^= data[i];
        for (int k = 0; k < 8; k++)
            c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
    }
    return ~c;
}

static void put32(uint8_t *b, uint32_t v) { b[0]=v; b[1]=v>>8; b[2]=v>>16; b[3]=v>>24; }
static void put16(uint8_t *b, uint16_t v) { b[0]=v; b[1]=v>>8; }

/* Write one record. kind, number, port, flags(module), lat, lon, text. */
static void rec(uint8_t *r, int kind, int supported, uint32_t number, uint16_t port,
                uint16_t flags, int32_t lat, int32_t lon,
                const char *name, const char *host, const char *loc) {
    memset(r, 0, RLEN);
    r[0] = (uint8_t)kind;
    r[1] = (uint8_t)supported;
    put32(r + 4, number);
    put16(r + 8, port);
    put16(r + 10, flags);
    put32(r + 12, (uint32_t)lat);
    put32(r + 16, (uint32_t)lon);
    strncpy((char *)r + 20, name, 24);
    strncpy((char *)r + 44, host, 64);
    strncpy((char *)r + 108, loc, 24);
}

#define POS_NONE ((int32_t)0x80000000)

int main(void) {
    CHECK(sizeof(struct sbx_dv_entry) == 156);
    CHECK(offsetof(struct sbx_dv_entry, name) == 40);
    CHECK(offsetof(struct sbx_dv_entry, host) == 65);
    CHECK(offsetof(struct sbx_dv_entry, loc) == 130);

    /* Build a 4-entry directory: a YSF reflector, an XRF (supported), a REF
     * (not supported), and a D-STAR repeater with a position. */
    uint8_t buf[HLEN + 5 * RLEN + 4];
    memset(buf, 0, sizeof buf);
    memcpy(buf, "SBDV", 4);
    buf[4] = 1;                 /* version */
    put32(buf + 8, 1765000000); /* built_unix */
    put32(buf + 12, 5);         /* count */
    rec(buf + HLEN + 0 * RLEN, SBX_DV_YSF, 1, 12345, 42000, 0, POS_NONE, POS_NONE,
        "TEST ROOM", "ysf.example.org", "Testland");
    rec(buf + HLEN + 1 * RLEN, SBX_DV_XRF, 1, 0, 0, 0, POS_NONE, POS_NONE,
        "XRF999", "xrf.example.org", "");
    rec(buf + HLEN + 2 * RLEN, SBX_DV_REF, 0, 0, 0, 0, POS_NONE, POS_NONE,
        "REF001", "ref.example.org", "");
    rec(buf + HLEN + 3 * RLEN, SBX_DV_REPEATER, 1, 145670, 0, (uint16_t)'B',
        420000000, -715000000, "W1ABC", "w1abc.example.org", "Anytown");
    /* An FCS room: carried, not supported, no host (derived from the id). */
    rec(buf + HLEN + 4 * RLEN, SBX_DV_FCS, 0, 199, 0, 0, POS_NONE, POS_NONE,
        "FCS00199", "", "Test Room");
    put32(buf + HLEN + 5 * RLEN, crc32(buf, HLEN + 5 * RLEN));

    CHECK(sbx_dvdir_open((const char *)buf, (int)sizeof buf) == 5);
    CHECK(sbx_dvdir_count() == 5);
    CHECK(sbx_dvdir_built_unix() == 1765000000u);

    struct sbx_dv_entry e;
    CHECK(sbx_dvdir_get(0, &e) == 0);
    CHECK(e.kind == SBX_DV_YSF && e.number == 12345 && e.port == 42000);
    CHECK(!strcmp(e.name, "TEST ROOM") && !strcmp(e.host, "ysf.example.org"));
    CHECK(!strcmp(e.loc, "Testland") && e.has_pos == 0);

    CHECK(sbx_dvdir_get(1, &e) == 0 && e.kind == SBX_DV_XRF && e.supported == 1);
    CHECK(sbx_dvdir_get(2, &e) == 0 && e.kind == SBX_DV_REF && e.supported == 0);
    CHECK(sbx_dvdir_get(3, &e) == 0 && e.module == 'B' && e.has_pos == 1 && e.number == 145670);
    CHECK(sbx_dvdir_get(4, &e) == 0 && e.kind == SBX_DV_FCS && e.supported == 0);
    CHECK(!strcmp(e.name, "FCS00199") && e.number == 199 && !strcmp(e.host, ""));
    CHECK(sbx_dvdir_get(5, &e) == -1);

    /* A single-byte corruption is refused. */
    uint8_t bad[sizeof buf];
    memcpy(bad, buf, sizeof buf);
    bad[HLEN + 5] ^= 0xFF;
    CHECK(sbx_dvdir_open((const char *)bad, (int)sizeof bad) == -1);
    CHECK(sbx_dvdir_count() == 0);
    /* Reopen the good one. */
    CHECK(sbx_dvdir_open((const char *)buf, (int)sizeof buf) == 5);

    /* Filter: name substring, any kind. */
    CHECK(sbx_dvdir_filter(0, "xrf", 3, NULL, 0, 0) == 1);
    CHECK(sbx_dvdir_filtered_get(0, &e) == 0 && e.kind == SBX_DV_XRF);
    CHECK(sbx_dvdir_filtered_index(0) == 1);
    /* Filter by kind mask: only D-STAR reflectors, supported only. */
    uint32_t dstar = SBX_DV_BIT(SBX_DV_XRF) | SBX_DV_BIT(SBX_DV_REF) | SBX_DV_BIT(SBX_DV_DCS);
    CHECK(sbx_dvdir_filter(dstar, NULL, 0, NULL, 0, 1) == 1); /* REF dropped */
    /* Country substring. */
    CHECK(sbx_dvdir_filter(0, NULL, 0, "testland", 8, 0) == 1);
    /* No match. */
    CHECK(sbx_dvdir_filter(0, "zzz", 3, NULL, 0, 0) == 0);

    /* Nearest D-STAR repeaters to near W1ABC. */
    CHECK(sbx_dvdir_nearest(421000000, -716000000) == 1);
    CHECK(sbx_dvdir_nearest_get(0, &e) == 0 && !strcmp(e.name, "W1ABC"));
    CHECK(e.dist_m > 0 && e.dist_m < 200000);
    CHECK(sbx_dvdir_nearest_get(1, &e) == -1);

    /* Favourites: star the YSF (index 0) and the repeater (index 3). */
    CHECK(sbx_dvfav_contains(0) == 0);
    CHECK(sbx_dvfav_toggle(0) == 1);
    CHECK(sbx_dvfav_toggle(3) == 1);
    CHECK(sbx_dvfav_count() == 2);
    CHECK(sbx_dvfav_contains(0) == 1 && sbx_dvfav_contains(1) == 0);
    CHECK(sbx_dvfav_toggle(0) == 0); /* unstar */
    CHECK(sbx_dvfav_count() == 1);
    CHECK(sbx_dvfav_toggle(0) == 1); /* re-star */

    /* Write the favourites file, clear, reload, and check it survived. */
    char favbuf[1024];
    int w = sbx_dvfav_write(favbuf, (int)sizeof favbuf);
    CHECK(w > 0);
    sbx_dvfav_clear();
    CHECK(sbx_dvfav_count() == 0);
    CHECK(sbx_dvfav_load(favbuf, w) == 2);
    CHECK(sbx_dvfav_contains(0) == 1 && sbx_dvfav_contains(3) == 1);
    /* A corrupt favourites file is refused. */
    favbuf[w - 1] ^= 0x01;
    CHECK(sbx_dvfav_load(favbuf, w) == -1);
    CHECK(sbx_dvfav_count() == 0);

    if (fails) { printf("test_dvdir: %d failed\n", fails); return 1; }
    printf("test_dvdir: ok\n");
    return 0;
}
