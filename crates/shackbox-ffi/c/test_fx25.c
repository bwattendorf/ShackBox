/* Host check of the FX.25 C interface the way the ShackBox firmware would
 * call it: build an AX.25 UI frame here, encode it, check the tag against
 * the specification's Gold-code rule (worked out here, not by the
 * library), send it as bits with flags around it, then damage bytes within
 * and beyond the repair limit. The struct layouts are checked too.
 *   make -C crates/shackbox-ffi/c test_fx25 && ./test_fx25 */
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "shackbox_fx25.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* An address field: 6 characters padded with spaces, shifted left one
 * bit, then the SSID byte. */
static void addr(uint8_t *p, const char *call, int ssid, int last)
{
    size_t n = strlen(call);
    for (int i = 0; i < 6; i++) p[i] = (uint8_t)(((size_t)i < n ? call[i] : ' ') << 1);
    p[6] = (uint8_t)(0x60 | (ssid << 1) | (last ? 1 : 0));
}

static int ui(uint8_t *f, const char *info)
{
    addr(f, "APZ705", 0, 0);
    addr(f + 7, "W1BAW", 9, 1);
    f[14] = 0x03;
    f[15] = 0xF0;
    size_t n = strlen(info);
    memcpy(f + 16, info, n);
    return 16 + (int)n;
}

/* The tag by the specification's rule: LFSR x^6+x^5 seeded 0x3F XOR LFSR
 * x^6+x^5+x^3+x^2 seeded with the tag number, a zero bit first. */
static unsigned long long gold(int index)
{
    unsigned a = 0x3F, b = (unsigned)index & 0x3F;
    unsigned long long v = 0;
    for (int i = 0; i < 63; i++) {
        v |= (unsigned long long)(((a ^ b) >> 5) & 1) << (i + 1);
        unsigned fa = ((a >> 5) ^ (a >> 4)) & 1;
        unsigned fb = ((b >> 5) ^ (b >> 4) ^ (b >> 2) ^ (b >> 1)) & 1;
        a = ((a << 1) | fa) & 0x3F;
        b = ((b << 1) | fb) & 0x3F;
    }
    return v;
}

static struct sbx_fx25_event evs[8];
static int nev;

static void send_byte(uint8_t byte)
{
    for (int i = 0; i < 8; i++) {
        struct sbx_fx25_event e;
        int k = sbx_fx25_rx_bit((byte >> i) & 1, &e);
        if (k) {
            CHECK(k == e.kind);
            if (nev < 8) evs[nev++] = e;
        }
    }
}

static void send(const uint8_t *p, int n)
{
    nev = 0;
    for (int i = 0; i < 4; i++) send_byte(0x7E);
    for (int i = 0; i < n; i++) send_byte(p[i]);
    for (int i = 0; i < 2; i++) send_byte(0x7E);
}

int main(void)
{
    CHECK(sizeof(struct sbx_fx25_event) == 8);
    CHECK(offsetof(struct sbx_fx25_event, len) == 4);
    CHECK(sizeof(struct sbx_fx25_counts) == 20);

    uint8_t frame[256], out[SBX_FX25_OUT_MAX], got[256];
    int flen = ui(frame, "=4337.88N/07019.50W-FX.25 from C");
    int n = sbx_fx25_encode(frame, flen, 32, out, sizeof out);
    CHECK(n > 8);
    /* 48 frame bytes stuffed and flagged fit 64: tag 7, RS(96,64). */
    CHECK(n == 8 + 96);
    unsigned long long tag = 0;
    for (int i = 0; i < 8; i++) tag |= (unsigned long long)out[i] << (8 * i);
    CHECK(tag == gold(7));
    CHECK(out[8] == 0x7E);

    CHECK(sbx_fx25_encode(frame, flen, 20, out, sizeof out) == -1);
    CHECK(sbx_fx25_encode(frame, 10, 32, out, sizeof out) == -3);
    CHECK(sbx_fx25_encode(frame, flen, 32, out, 50) == -4);
    int mx = sbx_fx25_max_frame(64);
    CHECK(mx > 100 && mx < 191);
    memset(frame + 16, 0xFF, sizeof frame - 16);
    CHECK(sbx_fx25_encode(frame, 200, 64, out, sizeof out) == -2);
    flen = ui(frame, "=4337.88N/07019.50W-FX.25 from C");
    n = sbx_fx25_encode(frame, flen, 32, out, sizeof out);

    sbx_fx25_rx_init(-1);
    /* Clean: one plain frame. */
    send(out, n);
    CHECK(nev == 1 && evs[0].kind == 1 && evs[0].len == flen);
    CHECK(sbx_fx25_rx_frame(got, evs[0].len, sizeof got) == flen);
    CHECK(memcmp(got, frame, (size_t)flen) == 0);

    /* 16 bad bytes (the limit for 32 check bytes), some in the frame. */
    uint8_t bad[SBX_FX25_OUT_MAX];
    memcpy(bad, out, (size_t)n);
    for (int i = 0; i < 16; i++) bad[8 + 2 + i * 6] ^= (uint8_t)(0x11 * (i + 1));
    send(bad, n);
    CHECK(nev == 1 && evs[0].kind == 2 && evs[0].tag == 7 && evs[0].corrected == 16);
    memset(got, 0, sizeof got);
    CHECK(sbx_fx25_rx_frame(got, evs[0].len, sizeof got) == flen);
    CHECK(memcmp(got, frame, (size_t)flen) == 0);

    /* 17: beyond the limit, failed. */
    bad[8 + 95] ^= 0x01;
    send(bad, n);
    CHECK(nev == 1 && evs[0].kind == 3 && evs[0].tag == 7);

    /* Tag with 8 bits wrong: still found. */
    memcpy(bad, out, (size_t)n);
    bad[1] ^= 0xFF;
    bad[9] ^= 0x01;
    send(bad, n);
    CHECK(nev == 1 && evs[0].kind == 2 && evs[0].corrected == 1);

    struct sbx_fx25_counts c;
    sbx_fx25_counts(&c);
    /* The clean block is decoded too (and not given twice). */
    CHECK(c.tags == 4 && c.frames == 3 && c.uncorrectable == 1);
    CHECK(c.corrected_bytes == 17);

    if (fails) {
        printf("test_fx25: %d failed\n", fails);
        return 1;
    }
    printf("test_fx25: ok\n");
    return 0;
}
