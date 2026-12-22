/* Host test of the P25 trunk follower's C interface (shackbox_p25t.h).
 * The frames below were made by the crate's test-only encoder
 * (crates/p25trunk/tests/common): made-up NAC 0x123, system 0x2C1, WACN
 * 0xBEE00, talkgroups 100 and 200. They are sent here as plain 4-level
 * symbols, 5 samples each (+-600 / +-1800 Hz, 5 units a Hz). Nothing
 * transmits. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "shackbox_p25t.h"

/* 360 dibits */
static const uint8_t CC_FRAME[90] = {
    0x55, 0x75, 0xf5, 0xff, 0x77, 0xff, 0x12, 0x37, 0xb7, 0x40, 0x45, 0x37,
    0x98, 0x20, 0x08, 0x8b, 0x8b, 0x0b, 0x9e, 0x1a, 0x35, 0xf2, 0xc2, 0x2d,
    0x21, 0xca, 0x97, 0x6c, 0x80, 0x89, 0xc5, 0xfa, 0x47, 0x38, 0x80, 0x8b,
    0xea, 0x02, 0x17, 0x32, 0x52, 0xd4, 0x24, 0xe2, 0x01, 0xab, 0xbc, 0x89,
    0x18, 0x97, 0x08, 0xc6, 0x98, 0x8b, 0x89, 0x22, 0xe2, 0x5a, 0x94, 0x2c,
    0x62, 0x1c, 0x2d, 0x0a, 0xb0, 0x48, 0x88, 0xbb, 0x08, 0x63, 0x8d, 0x65,
    0x22, 0xc2, 0x2d, 0x2a, 0x5f, 0x82, 0x22, 0xec, 0x27, 0xca, 0xbe, 0xec,
    0x88, 0x88, 0x0b, 0x89, 0x2c, 0x0d,
};
/* 180 dibits */
static const uint8_t ENC_FRAME[45] = {
    0x55, 0x75, 0xf5, 0xff, 0x77, 0xff, 0x12, 0x37, 0xb7, 0x40, 0x45, 0x37,
    0x98, 0x20, 0x04, 0xb0, 0x8a, 0x7f, 0x21, 0x8a, 0xf2, 0x92, 0xec, 0x22,
    0x52, 0xa5, 0x77, 0x88, 0x8b, 0xb0, 0x84, 0xab, 0xf6, 0x48, 0x88, 0xb7,
    0x29, 0x24, 0x69, 0x20, 0x00, 0x00, 0x00, 0x00, 0x03,
};
/* 864 dibits */
static const uint8_t LDU_FRAME[216] = {
    0x55, 0x75, 0xf5, 0xff, 0x77, 0xff, 0x12, 0x35, 0x1b, 0x1a, 0xcb, 0x04,
    0x3e, 0x9e, 0x82, 0xb8, 0x31, 0xd3, 0x5a, 0x78, 0x43, 0x23, 0x63, 0x97,
    0xcb, 0x15, 0x83, 0xfe, 0x52, 0x01, 0x9b, 0x52, 0xd2, 0x1b, 0xca, 0xe9,
    0x07, 0xf5, 0x11, 0x14, 0x26, 0x57, 0x60, 0xb0, 0x75, 0xa0, 0xa2, 0xdf,
    0xc0, 0xf6, 0x7b, 0xfd, 0x97, 0x19, 0x41, 0x03, 0x87, 0x2b, 0x5a, 0x89,
    0x18, 0x90, 0x0f, 0x6a, 0x71, 0x56, 0x89, 0x17, 0xc2, 0xca, 0x36, 0x09,
    0x78, 0xad, 0x36, 0x14, 0xdc, 0xef, 0x6d, 0xe2, 0xb5, 0xb2, 0xe5, 0x59,
    0xc3, 0xc4, 0x7a, 0x5b, 0x0b, 0x1f, 0xc7, 0x61, 0x27, 0xa3, 0xb2, 0x3d,
    0xa0, 0x36, 0x6b, 0xed, 0xf9, 0x79, 0x82, 0x94, 0x45, 0xad, 0xdb, 0x1f,
    0x95, 0xe5, 0x1f, 0xe5, 0x7e, 0x5d, 0x32, 0xf0, 0xf7, 0xd4, 0x9a, 0xf3,
    0x4c, 0x62, 0xd6, 0x20, 0x78, 0xed, 0x17, 0x35, 0x36, 0x9b, 0x69, 0xd5,
    0xca, 0xda, 0x67, 0x7b, 0x0f, 0x53, 0x23, 0xa9, 0x71, 0x5f, 0xe3, 0xdd,
    0x76, 0x65, 0x31, 0xa7, 0x08, 0xc1, 0x27, 0x73, 0xef, 0x80, 0xc5, 0xce,
    0x04, 0xf8, 0x75, 0x35, 0x7c, 0x19, 0x98, 0xb5, 0x7f, 0xab, 0x53, 0x95,
    0xa7, 0x0c, 0xef, 0x26, 0x49, 0xe8, 0xf5, 0xf1, 0xce, 0x1d, 0x67, 0x41,
    0xbc, 0xf4, 0xd2, 0x15, 0xe6, 0x2b, 0x02, 0x57, 0x29, 0x7e, 0x97, 0x42,
    0xf9, 0x23, 0x33, 0x8b, 0x7b, 0xc7, 0xe9, 0x30, 0x93, 0x6a, 0x34, 0x79,
    0x84, 0x12, 0xb5, 0xef, 0x90, 0xbf, 0x25, 0xd5, 0x30, 0xf5, 0x9c, 0x73,
};
/* 72 dibits */
static const uint8_t TDU_FRAME[18] = {
    0x55, 0x75, 0xf5, 0xff, 0x77, 0xff, 0x12, 0x33, 0x77, 0x3c, 0xdc, 0xbe,
    0x48, 0xc8, 0xc0, 0x00, 0x00, 0x03,
};

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

_Static_assert(sizeof(struct sbx_p25t_tune) == 12, "tune size");
_Static_assert(sizeof(struct sbx_p25t_event) == 40, "event size");
_Static_assert(sizeof(struct sbx_p25t_status) == 52, "status size");

/* the "radio": what frequency it is on and the time */
static uint32_t now;

static int send(const uint8_t *packed, int ndibits, int16_t sign)
{
    static const int16_t lv[4] = { 3000, 9000, -3000, -9000 };
    int16_t buf[5];
    int frames = 0;
    for (int i = 0; i < ndibits; i++) {
        int d = (packed[i / 4] >> (6 - 2 * (i % 4))) & 3;
        for (int k = 0; k < 5; k++) buf[k] = (int16_t)(sign * lv[d]);
        frames += sbx_p25t_rx(buf, 5, now);
        if (i % 24 == 23) now += 5; /* 24 symbols = 5 ms */
    }
    return frames;
}

static void quiet(int ms)
{
    int16_t z[24] = { 0 };
    for (int i = 0; i < ms; i++) { sbx_p25t_rx(z, 24, now); now++; }
}

static int count_events(int kind, struct sbx_p25t_event *last)
{
    struct sbx_p25t_event e;
    int n = 0;
    while (sbx_p25t_event(&e)) {
        if (e.kind == kind) { n++; if (last) *last = e; }
    }
    return n;
}

int main(void)
{
    struct sbx_p25t_tune t;
    struct sbx_p25t_status st;
    struct sbx_p25t_event ev;
    uint32_t base, sp;

    sbx_p25t_init();
    CHECK(sbx_p25t_cc_add(853000000) == 1);
    CHECK(sbx_p25t_cc_add(870000000) == 0);      /* cellular: refused */
    CHECK(sbx_p25t_cc_add(0) == 0);
    CHECK(sbx_p25t_tg_add(100, 5, 0) == 1);
    CHECK(sbx_p25t_tg_add(200, 9, 0) == 1);
    CHECK(sbx_p25t_tg_add(70000, 1, 0) == 0);    /* not a 16-bit group */
    CHECK(sbx_p25t_rx(NULL, 10, 0) == 0);
    CHECK(sbx_p25t_poll(0, &t) == 0);            /* not started */

    now = 1000;
    sbx_p25t_start(now);
    CHECK(sbx_p25t_poll(now, &t) == 1);
    CHECK(t.kind == SBX_P25T_TUNE_CONTROL && t.freq_hz == 853000000);

    /* the control channel: identifier, network status, grant for 100 */
    quiet(20);
    CHECK(send(CC_FRAME, 360, 1) == 4);          /* NID + 3 TSBKs */
    CHECK(sbx_p25t_iden(1, &base, &sp) == 1);
    CHECK(base == 851006250 && sp == 12500);
    CHECK(sbx_p25t_poll(now, &t) == 1);
    CHECK(t.kind == SBX_P25T_TUNE_VOICE && t.tg == 100 && t.src == 0xABCD);
    CHECK(t.freq_hz == 851006250 + 5 * 12500);
    sbx_p25t_status(&st);
    CHECK(st.state == 3 && st.nac == 0x123 && st.sysid == 0x2C1 && st.wacn == 0xBEE00);
    CHECK(st.tsbk_ok == 3 && st.tsbk_bad == 0);
    CHECK(count_events(SBX_P25T_EV_GRANT, &ev) == 1);
    CHECK(ev.tg == 100 && ev.freq_hz == t.freq_hz && ev.channel == 0x1005);

    /* the voice channel: a voice frame, then the terminator and hang */
    quiet(10);
    CHECK(send(LDU_FRAME, 864, 1) >= 1);
    CHECK(sbx_p25t_poll(now, &t) == 0);
    CHECK(count_events(SBX_P25T_EV_CALL_START, NULL) == 1);
    send(TDU_FRAME, 72, 1);
    sbx_p25t_status(&st);
    CHECK(st.state == 4);
    quiet(1990);
    CHECK(sbx_p25t_poll(now, &t) == 0);
    quiet(20);
    CHECK(sbx_p25t_poll(now, &t) == 1 && t.kind == SBX_P25T_TUNE_CONTROL);
    CHECK(count_events(SBX_P25T_EV_CALL_END, &ev) == 1 && ev.flags == 1);

    /* an encrypted grant (inverted discriminator this time): not followed */
    quiet(20);
    CHECK(send(ENC_FRAME, 180, -1) == 2);
    CHECK(sbx_p25t_poll(now, &t) == 0);
    CHECK(count_events(SBX_P25T_EV_ENCRYPTED, &ev) == 1 && ev.tg == 200);

    /* a clear grant, then the voice decoder reports an encrypted header */
    quiet(20);
    send(CC_FRAME, 360, 1);
    CHECK(sbx_p25t_poll(now, &t) == 1 && t.kind == SBX_P25T_TUNE_VOICE);
    send(LDU_FRAME, 864, 1);
    sbx_p25t_voice_algid(0x84, 0x10, now);
    CHECK(sbx_p25t_poll(now, &t) == 1 && t.kind == SBX_P25T_TUNE_CONTROL);
    CHECK(count_events(SBX_P25T_EV_ENCRYPTED, &ev) == 1 && ev.flags == 0x84 && ev.kid == 0x10);
    sbx_p25t_status(&st);
    CHECK(st.encrypted == 2);

    /* silence: control channel lost after 3 s, hunting the list */
    quiet(3100);
    CHECK(sbx_p25t_poll(now, &t) == 1 && t.freq_hz == 853000000);
    CHECK(count_events(SBX_P25T_EV_CC_LOST, NULL) == 1);
    sbx_p25t_stop();
    quiet(5000);
    CHECK(sbx_p25t_poll(now, &t) == 0);

    /* receive-range guard: a VHF/UHF radio that cannot reach 700/800 MHz */
    sbx_p25t_init();
    CHECK(sbx_p25t_rx_range_add(420000000, 450000000) == 1);
    CHECK(sbx_p25t_rx_range_add(144000000, 148000000) == 1);
    CHECK(sbx_p25t_cc_add(853000000) == 0);      /* outside the receive ranges */
    CHECK(sbx_p25t_cc_add(445000000) == 1);      /* inside */
    CHECK(sbx_p25t_cc_add(446000000) == 1);
    sbx_p25t_rx_range_clear();                   /* unrestricted again */
    CHECK(sbx_p25t_cc_add(853000000) == 1);      /* now allowed */
    CHECK(sbx_p25t_cc_add(870000000) == 0);      /* cellular: still blocked */

    printf("p25t: %s (%d failures)\n", fails ? "FAILED" : "ok", fails);
    return fails != 0;
}
