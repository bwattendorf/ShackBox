/* Host check of the IL2P C interface the way the ShackBox firmware would
 * call it: encode the IL2P specification's example frames and compare
 * with its printed packets, receive them back as line bits and as NRZI
 * bits, repair bad bytes, and see a long type 0 frame through. The
 * struct layouts are checked too.
 *   make -C crates/shackbox-ffi/c test_il2p && ./test_il2p */
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "shackbox_il2p.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* The specification's examples (typed from it): AX.25 frame, IL2P bytes
 * after the sync word with the trailing CRC. */
static const uint8_t ax_s[] = { 0x96,0x82,0x64,0x88,0x8A,0xAE,0xE4,0x96,0x96,0x68,0x90,0x8A,0x94,0x6F,0x81 };
static const uint8_t il_s[] = { 0x26,0x57,0x4D,0x57,0xF1,0xD2,0xA8,0xF0,0x6A,0xF2,0x7B,0xAD,0x23,0xBD,0xC0,0x7F,0x00,0x1D,0x2B };
static const uint8_t ax_u[] = { 0x86,0xA2,0x40,0x40,0x40,0x40,0x60,0x96,0x96,0x68,0x90,0x8A,0x94,0xFF,0x03,0xF0 };
static const uint8_t il_u[] = { 0x6A,0xEA,0x9C,0xC2,0x01,0x11,0xFC,0x14,0x1F,0xDA,0x6E,0xF2,0x53,0x91,0xBD,0x47,0x6C,0x54,0x54 };
static const uint8_t ax_i[] = { 0x96,0x82,0x64,0x88,0x8A,0xAE,0xE4,0x96,0x96,0x68,0x90,0x8A,0x94,0x65,0xB8,0xCF,
                                0x30,0x31,0x32,0x33,0x34,0x35,0x36,0x37,0x38 };
static const uint8_t il_i[] = { 0x26,0x13,0x6D,0x02,0x8C,0xFE,0xFB,0xE8,0xAA,0x94,0x2D,0x6A,0x34,0x43,0x35,0x3C,
                                0x69,0x9F,0x0C,0x75,0x5A,0x38,0xA1,0x7F,0xA5,0xDA,0xD8,0xF6,0xEA,0x57,0x37,0x3D,
                                0xB1,0x2A,0xB0,0xDE,0x44,0xA8,0x20,0xD0,0x1D,0x5A,0x2B,0x38 };

static struct sbx_il2p_event last;
static int nev;
static uint8_t got[SBX_IL2P_FRAME_MAX];
static int got_len;
static int prev_line;

static void bit(int b, int nrzi)
{
    struct sbx_il2p_event e;
    int k;
    if (nrzi) {
        k = sbx_il2p_rx_nrzi_bit(b == prev_line, &e);
        prev_line = b;
    } else {
        k = sbx_il2p_rx_bit(b, &e);
    }
    if (k) {
        CHECK(k == e.kind);
        last = e;
        nev++;
        if (k == 1) got_len = sbx_il2p_rx_frame(got, e.len, sizeof got);
    }
}

static void send(const uint8_t *p, int n, int nrzi, int invert)
{
    nev = 0;
    got_len = 0;
    for (int i = 0; i < 4 + n + 2; i++) {
        uint8_t byte = (i < 4 || i >= 4 + n) ? 0x55 : p[i - 4];
        for (int k = 7; k >= 0; k--) bit(((byte >> k) & 1) ^ invert, nrzi);
    }
}

static void example(const uint8_t *ax, int axn, const uint8_t *il, int iln)
{
    uint8_t out[SBX_IL2P_OUT_MAX];
    int n = sbx_il2p_encode(ax, axn, 1, out, sizeof out);
    CHECK(n == 3 + iln);
    CHECK(out[0] == 0xF1 && out[1] == 0x5E && out[2] == 0x48);
    CHECK(memcmp(out + 3, il, (size_t)iln) == 0);
    for (int nrzi = 0; nrzi < 2; nrzi++) {
        send(out, n, nrzi, 0);
        CHECK(nev == 1 && last.kind == 1 && last.type1 == 1 && last.len == axn);
        CHECK(got_len == axn && memcmp(got, ax, (size_t)axn) == 0);
    }
}

int main(void)
{
    CHECK(sizeof(struct sbx_il2p_event) == 8);
    CHECK(offsetof(struct sbx_il2p_event, corrected) == 4);
    CHECK(sizeof(struct sbx_il2p_counts) == 24);

    sbx_il2p_rx_init(1, -1);
    example(ax_s, sizeof ax_s, il_s, sizeof il_s);
    example(ax_u, sizeof ax_u, il_u, sizeof il_u);
    example(ax_i, sizeof ax_i, il_i, sizeof il_i);

    /* A long frame with a digipeater (type 0), damaged and upside down. */
    static uint8_t f[700], out[SBX_IL2P_OUT_MAX];
    memcpy(f, ax_u, 14);
    f[13] &= 0xFE;                 /* a digipeater follows */
    const char *digi = "WIDE2 ";
    for (int i = 0; i < 6; i++) f[14 + i] = (uint8_t)(digi[i] << 1);
    f[20] = 0x60 | (2 << 1) | 1;
    f[21] = 0x03;
    f[22] = 0xF0;
    for (int i = 23; i < 700; i++) f[i] = (uint8_t)(i * 7);
    int n = sbx_il2p_encode(f, 700, 1, out, sizeof out);
    CHECK(n == 3 + 15 + 700 + 3 * 16 + 4);
    for (int i = 0; i < 8; i++) out[20 + i * 30] ^= 0x5A;
    send(out, n, 0, 1);
    CHECK(nev == 1 && last.kind == 1 && last.type1 == 0 && last.inverted == 1);
    CHECK(last.corrected == 8 && got_len == 700 && memcmp(got, f, 700) == 0);

    CHECK(sbx_il2p_encode(f, 10, 0, out, sizeof out) == -3);
    CHECK(sbx_il2p_encode(f, 700, 0, out, 100) == -4);

    struct sbx_il2p_counts c;
    sbx_il2p_counts(&c);
    CHECK(c.frames == 7 && c.corrected_bytes == 8 && c.bad_crcs == 0);

    if (fails) {
        printf("test_il2p: %d failed\n", fails);
        return 1;
    }
    printf("test_il2p: ok\n");
    return 0;
}
