/* Host check of the marine DSC C interface the way the ShackBox firmware
 * would call it: build a call's FSK audio here (from ITU-R M.493, not with
 * the library), lend a work area, push the audio in pieces, and poll the
 * decoded call. Both channels (MF/HF 100 Bd and VHF 1200 Bd) and a distress
 * call are checked, plus the work-area lifecycle and rx_init validation.
 *   make -C crates/shackbox-ffi/c test_dsc && ./test_dsc */
#include "shackbox_dsc.h"
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static int16_t audio[160000];
static int alen;
static double ph;

/* The 10 binary elements of a character: 7 info bits lowest first, then the
 * 3 check bits (count of 0-bits) highest first. 0 = B, 1 = Y. */
static void encode(uint8_t v, uint8_t out[10])
{
    v &= 0x7f;
    int zeros = 0;
    for (int i = 0; i < 7; i++) {
        out[i] = (v >> i) & 1;
        if (((v >> i) & 1) == 0) zeros++;
    }
    for (int i = 0; i < 3; i++) out[7 + i] = (zeros >> (2 - i)) & 1;
}

/* Phase-continuous FSK for one element at the given baud/shift: element 0
 * (B) is the higher tone. */
static void send_elem(uint8_t bit, double baud, double shift)
{
    double rate = 12000.0;
    double f = 1700.0 + (bit == 0 ? shift / 2.0 : -shift / 2.0);
    double per = rate / baud;
    double end = per;
    double t = 0.0;
    while (t < end) {
        audio[alen++] = (int16_t)(8000.0 * sin(ph));
        ph += 2.0 * M_PI * f / rate;
        t += 1.0;
    }
}

static void send_char(uint8_t v, double baud, double shift)
{
    uint8_t b[10];
    encode(v, b);
    for (int i = 0; i < 10; i++) send_elem(b[i], baud, shift);
}

/* Build a call's audio: content = {fs, fs, body..., eos, ecc}. */
static void make_audio(uint8_t fs, const uint8_t *body, int blen, uint8_t eos,
                       double baud, double shift)
{
    uint8_t content[64];
    int n = 0;
    content[n++] = fs;
    content[n++] = fs;
    for (int i = 0; i < blen; i++) content[n++] = body[i];
    content[n++] = eos;
    uint8_t ecc = 0;
    for (int i = 0; i < n; i++) ecc ^= content[i] & 0x7f; /* info chars so far */
    content[n++] = ecc;

    uint8_t dx[80], rx[80];
    int dn = 0, rn = 0;
    for (int i = 0; i < 6; i++) dx[dn++] = 125;
    for (int i = 0; i < n; i++) dx[dn++] = content[i];
    dx[dn++] = 127;
    dx[dn++] = 127;
    static const uint8_t phase_rx[8] = {111, 110, 109, 108, 107, 106, 105, 104};
    for (int i = 0; i < 8; i++) rx[rn++] = phase_rx[i];
    for (int i = 0; i < n; i++) rx[rn++] = content[i];
    CHECK(dn == rn);

    alen = 0;
    ph = 0.0;
    for (int i = 0; i < 2400; i++) audio[alen++] = 0; /* lead silence */
    for (int i = 0; i < 64; i++) send_elem((uint8_t)(i & 1), baud, shift); /* dots */
    for (int i = 0; i < dn; i++) {
        send_char(dx[i], baud, shift);
        send_char(rx[i], baud, shift);
    }
    for (int i = 0; i < 1200; i++) audio[alen++] = 0;
}

static int run(int channel, double baud, double shift,
               uint8_t fs, const uint8_t *body, int blen, uint8_t eos,
               struct sbx_dsc_call *out)
{
    make_audio(fs, body, blen, eos, baud, shift);
    CHECK(sbx_dsc_rx_init(channel, 12000, 1700) == 0);
    for (int i = 0; i < alen; i += 160) {
        int n = (alen - i < 160) ? (alen - i) : 160;
        sbx_dsc_rx_push(audio + i, n);
    }
    return sbx_dsc_rx_poll(out);
}

int main(void)
{
    static uint8_t work[16384];
    uint32_t need = sbx_dsc_work_size();
    CHECK(need > 0 && need <= sizeof(work));

    /* Calls before an area is lent do nothing. */
    CHECK(sbx_dsc_rx_init(SBX_DSC_MF, 12000, 1700) == -1);

    CHECK(sbx_dsc_work_init(work, (uint32_t)sizeof(work)) == 0);
    CHECK(sbx_dsc_work_init(work, (uint32_t)sizeof(work)) == -3); /* already lent */

    /* rx_init validation. */
    CHECK(sbx_dsc_rx_init(2, 12000, 1700) == -1);       /* bad channel */
    CHECK(sbx_dsc_rx_init(SBX_DSC_MF, 0, 1700) == -1);  /* bad rate */
    CHECK(sbx_dsc_rx_init(SBX_DSC_MF, 44100, 1700) == -1);
    CHECK(sbx_dsc_rx_init(SBX_DSC_MF, 12000, 1700) == 0);

    /* Nothing waiting yet. */
    {
        struct sbx_dsc_call c;
        CHECK(sbx_dsc_rx_poll(&c) == 0);
    }

    /* An individual routine call on MF/HF. address 316 123 456 0,
     * self 338 654 321 0, J3E telephony. */
    {
        const uint8_t body[] = {31, 61, 23, 45, 60, 100, 33, 86, 54, 32, 10,
                                109, 100, 126, 126};
        struct sbx_dsc_call c;
        memset(&c, 0, sizeof(c));
        CHECK(run(SBX_DSC_MF, 100.0, 170.0, 120, body, (int)sizeof(body), 127, &c) == 1);
        CHECK(c.format == 120);
        CHECK(c.ecc_ok == 1);
        CHECK(c.has_address == 1);
        const uint8_t addr[9] = {3, 1, 6, 1, 2, 3, 4, 5, 6};
        CHECK(memcmp(c.address, addr, 9) == 0);
        const uint8_t self[9] = {3, 3, 8, 6, 5, 4, 3, 2, 1};
        CHECK(c.has_self_id == 1 && memcmp(c.self_id, self, 9) == 0);
        CHECK(c.telecommand1 == 109);
        CHECK(c.category == 100);
        CHECK(c.lost == 0);
        CHECK(sbx_dsc_rx_calls() == 1);
        CHECK(sbx_dsc_rx_poll(&c) == 0); /* only one call */
    }

    /* The same call on VHF channel 70 (1200 Bd, 800 Hz shift). */
    {
        const uint8_t body[] = {31, 61, 23, 45, 60, 100, 33, 86, 54, 32, 10,
                                109, 100, 126, 126};
        struct sbx_dsc_call c;
        memset(&c, 0, sizeof(c));
        CHECK(run(SBX_DSC_VHF, 1200.0, 800.0, 120, body, (int)sizeof(body), 127, &c) == 1);
        const uint8_t addr[9] = {3, 1, 6, 1, 2, 3, 4, 5, 6};
        CHECK(c.has_address == 1 && memcmp(c.address, addr, 9) == 0);
    }

    /* A distress call: sinking, NW 41 12 / 070 31, 1345 UTC. */
    {
        const uint8_t body[] = {33, 86, 54, 32, 10, 105, 14, 11, 20, 70, 31,
                                13, 45, 100};
        struct sbx_dsc_call c;
        memset(&c, 0, sizeof(c));
        CHECK(run(SBX_DSC_MF, 100.0, 170.0, 112, body, (int)sizeof(body), 127, &c) == 1);
        CHECK(c.format == 112);
        CHECK(c.nature == 105);
        CHECK(c.position == 1 && c.quadrant == 1 && c.lat_deg == 41 && c.lon_deg == 70);
        CHECK(c.have_time == 1 && c.hour == 13 && c.minute == 45);
        const uint8_t self[9] = {3, 3, 8, 6, 5, 4, 3, 2, 1};
        CHECK(memcmp(c.self_id, self, 9) == 0);
    }

    sbx_dsc_work_done();
    /* After done, calls do nothing. */
    CHECK(sbx_dsc_rx_init(SBX_DSC_MF, 12000, 1700) == -1);

    if (fails == 0) printf("test_dsc: all checks passed\n");
    else printf("test_dsc: %d FAILED\n", fails);
    return fails ? 1 : 0;
}
