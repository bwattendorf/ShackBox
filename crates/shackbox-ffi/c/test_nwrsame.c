/* Host check of the NOAA Weather Radio SAME C interface the way the
 * ShackBox firmware would call it: build a header's AFSK audio here (from
 * 47 CFR 11.31, not with the library) with its preamble and three copies,
 * push it in 20 ms pieces and take the decoded message; then the county
 * filter, the EOM, and the expiry helper. The struct layout is checked
 * against what the Rust side expects. Receive only.
 *   make -C crates/shackbox-ffi/c test_nwrsame && ./test_nwrsame */
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "shackbox_nwrsame.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define RATE 12000
static int16_t audio[RATE * 6];
static int alen;
static double ph;

static void emit_bit(int one)
{
    double f = one ? 2083.3 : 1562.5;
    double per = (double)RATE / 520.833333;
    static double t;
    double end = t + per;
    while (t < end) {
        ph += 2.0 * M_PI * f / RATE;
        audio[alen++] = (int16_t)(8000.0 * sin(ph));
        t += 1.0;
    }
}

/* One byte, least-significant bit first (11.31(c)). */
static void send_byte(uint8_t v)
{
    for (int k = 0; k < 8; k++) emit_bit((v >> k) & 1);
}

static void burst(const char *msg)
{
    for (int i = 0; i < 16; i++) send_byte(0xAB); /* preamble */
    for (const char *p = msg; *p; p++) send_byte((uint8_t)*p);
}

static void transmission(const char *msg)
{
    alen = 0;
    ph = 0.0;
    for (int i = 0; i < RATE / 20; i++) audio[alen++] = 0; /* 50 ms silence */
    for (int i = 0; i < 3; i++) burst(msg);
    for (int i = 0; i < RATE / 10; i++) audio[alen++] = 0; /* 100 ms silence */
}

static void push_all(void)
{
    for (int i = 0; i < alen; i += 240)
        sbx_nwr_push(audio + i, alen - i < 240 ? alen - i : 240);
    sbx_nwr_flush();
}

int main(void)
{
    if (sizeof(struct sbx_nwr_msg) != 160 || offsetof(struct sbx_nwr_msg, org) != 4
        || offsetof(struct sbx_nwr_msg, event) != 8 || offsetof(struct sbx_nwr_msg, station) != 12
        || offsetof(struct sbx_nwr_msg, purge_min) != 24 || offsetof(struct sbx_nwr_msg, locations) != 32
        || offsetof(struct sbx_nwr_msg, seq) != 156 || sizeof(struct sbx_nwr_counts) != 24) {
        printf("FAIL: struct layout (sizeof msg %zu)\n", sizeof(struct sbx_nwr_msg));
        return 1;
    }

    if (sbx_nwr_init(7000) != -1 || sbx_nwr_init(RATE) != 0) {
        printf("FAIL: init\n");
        return 2;
    }

    /* A tornado warning for two counties. */
    const char *hdr = "ZCZC-WXR-TOR-039173-139069+0030-1822115-KGRR/NWS-";
    transmission(hdr);
    push_all();

    struct sbx_nwr_msg m;
    char text[SBX_NWR_TEXT_MAX + 1];
    if (sbx_nwr_take(&m, text, sizeof text) != 1 || m.kind != 1 || strcmp((char *)m.org, "WXR")
        || strcmp((char *)m.event, "TOR") || strcmp((char *)m.station, "KGRR/NWS")
        || m.loc_count != 2 || m.locations[0] != 39173 || m.locations[1] != 139069
        || m.purge_min != 30 || m.issue_day != 182 || m.issue_hour != 21 || m.issue_min != 15
        || m.for_me != 1 /* no filter set yet */ || strcmp(text, hdr)) {
        printf("FAIL: header: org %s event %s station %s locs %u for_me %u text %s\n",
               m.org, m.event, m.station, m.loc_count, m.for_me, text);
        return 3;
    }
    if (sbx_nwr_take(&m, text, sizeof text) != 0) {
        printf("FAIL: a lone alert should leave the queue empty\n");
        return 4;
    }

    /* County filter: a county in the header -> for_me; one not in it -> not. */
    uint32_t mine[1] = {39069};
    if (sbx_nwr_set_counties(mine, 1) != 1) {
        printf("FAIL: set_counties\n");
        return 5;
    }
    transmission(hdr);
    push_all();
    if (sbx_nwr_take(&m, NULL, 0) != 1 || m.for_me != 1) {
        printf("FAIL: county in header should be for_me (%u)\n", m.for_me);
        return 6;
    }
    uint32_t other[1] = {12086};
    sbx_nwr_set_counties(other, 1);
    transmission(hdr);
    push_all();
    if (sbx_nwr_take(&m, NULL, 0) != 1 || m.for_me != 0) {
        printf("FAIL: county not in header should not be for_me (%u)\n", m.for_me);
        return 7;
    }
    sbx_nwr_set_counties(NULL, 0); /* clear the filter */

    /* End Of Message. */
    transmission("NNNN");
    push_all();
    if (sbx_nwr_take(&m, text, sizeof text) != 1 || m.kind != 2) {
        printf("FAIL: EOM (kind %u)\n", m.kind);
        return 8;
    }

    struct sbx_nwr_counts c;
    sbx_nwr_counts(&c);
    if (c.alerts != 3 || c.eoms != 1) {
        printf("FAIL: counts alerts %u eoms %u\n", c.alerts, c.eoms);
        return 9;
    }

    /* The 1050 Hz tone is not present in a header; just that the call works. */
    (void)sbx_nwr_tone();
    (void)sbx_nwr_level();

    /* Expiry: 182 day 21:15 + 1:00 -> 183 day 22:15; + 3:00 across midnight. */
    uint16_t day;
    uint8_t hh, mm;
    sbx_nwr_expiry(182, 21, 15, 60, 365, &day, &hh, &mm);
    if (day != 182 || hh != 22 || mm != 15) {
        printf("FAIL: expiry same day %u %u:%u\n", day, hh, mm);
        return 10;
    }
    sbx_nwr_expiry(182, 23, 30, 60, 365, &day, &hh, &mm);
    if (day != 183 || hh != 0 || mm != 30) {
        printf("FAIL: expiry across midnight %u %u:%u\n", day, hh, mm);
        return 11;
    }
    sbx_nwr_expiry(365, 23, 30, 120, 365, &day, &hh, &mm);
    if (day != 1 || hh != 1 || mm != 30) {
        printf("FAIL: expiry across year end %u %u:%u\n", day, hh, mm);
        return 12;
    }

    printf("PASS nwrsame: WXR TOR for 2 counties voted from 3 copies; county "
           "filter; NNNN EOM; expiry\n");
    return 0;
}
