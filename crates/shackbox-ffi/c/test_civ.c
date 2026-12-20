/* Host test of the CI-V C interface: a small radio model in C answers
 * frames from a "PC" through sbx_civ_*. */
#include "shackbox_civ.h"
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

struct model {
    uint32_t freq[2];
    int mode[2], data[2], filter[2];
    int tx, rf, cap, tx_enabled;
    int ptt_calls;
    struct sbx_civ_mem mem[10];
    int used[10];
};

static int split_on, vfo_last = -1;
static int vfo_op(void *c, int op) { (void)c; vfo_last = op; return op >= 0 && op <= 3; }
static int get_split(void *c) { (void)c; return split_on; }
static int set_split(void *c, int on) { (void)c; split_on = on; return 1; }

static uint32_t get_freq(void *c, int v) { return ((struct model *)c)->freq[v & 1]; }
static int set_freq(void *c, int v, uint32_t hz) {
    struct model *m = c;
    if (hz < 30000 || hz > 470000000) return 0;
    m->freq[v & 1] = hz;
    return 1;
}
static int get_mode(void *c, int v, int *mode, int *data, int *filter) {
    struct model *m = c;
    *mode = m->mode[v & 1]; *data = m->data[v & 1]; *filter = m->filter[v & 1];
    return 1;
}
static int set_mode(void *c, int v, int mode, int data, int filter) {
    struct model *m = c;
    m->mode[v & 1] = mode;
    if (data >= 0) m->data[v & 1] = data;
    m->filter[v & 1] = filter ? filter : 1;
    return 1;
}
static int transmitting(void *c) { return ((struct model *)c)->tx; }
static int get_rf(void *c) { return ((struct model *)c)->rf; }
static int set_rf(void *c, int l) {
    struct model *m = c;
    m->rf = l > m->cap ? m->cap : l;
    return 1;
}
static int get_s(void *c) { (void)c; return 241; }
static int mem_read(void *c, int g, int ch, struct sbx_civ_mem *out) {
    struct model *m = c;
    if (g != 0 || ch < 0 || ch >= 10) return -1;
    if (!m->used[ch]) return 0;
    *out = m->mem[ch];
    return 1;
}
static int mem_write(void *c, const struct sbx_civ_mem *x) {
    struct model *m = c;
    if (x->group != 0 || x->channel >= 10) return 0;
    m->mem[x->channel] = *x;
    m->used[x->channel] = 1;
    return 1;
}
static int mem_clear(void *c, int g, int ch) {
    struct model *m = c;
    if (g != 0 || ch < 0 || ch >= 10) return 0;
    m->used[ch] = 0;
    return 1;
}

static int xfer(const uint8_t *req, int n, uint8_t *rep) {
    sbx_civ_push(req, n);
    return sbx_civ_read(rep, 600);
}

static const uint8_t OKF[] = {0xFE, 0xFE, 0xE0, 0xA4, 0xFB, 0xFD};
static const uint8_t NGF[] = {0xFE, 0xFE, 0xE0, 0xA4, 0xFA, 0xFD};

int main(void) {
    struct model m = {{14074000, 7074000}, {1, 1}, {1, 0}, {1, 2}, 0, 2, 2, 0, 0, {{0}}, {0}};
    struct sbx_civ_ops ops = {&m, get_freq, set_freq, get_mode, set_mode, transmitting, get_rf, set_rf, get_s,
                              mem_read, mem_write, mem_clear, vfo_op, get_split, set_split};
    uint8_t r[600];
    int n;

    CHECK(sbx_civ_init(0) == -1);
    CHECK(sbx_civ_init(0xFE) == -1);
    CHECK(sbx_civ_init(SBX_CIV_IC705_ADDR) == 0);

    /* No callbacks yet: NG. */
    { uint8_t q[] = {0xFE, 0xFE, 0xA4, 0xE0, 0x03, 0xFD};
      n = xfer(q, sizeof q, r); CHECK(n == 6 && !memcmp(r, NGF, 6)); }
    sbx_civ_set_ops(&ops);

    /* Read frequency. */
    { uint8_t q[] = {0xFE, 0xFE, 0xA4, 0xE0, 0x03, 0xFD};
      uint8_t want[] = {0xFE, 0xFE, 0xE0, 0xA4, 0x03, 0x00, 0x40, 0x07, 0x14, 0x00, 0xFD};
      n = xfer(q, sizeof q, r); CHECK(n == 11 && !memcmp(r, want, 11)); }
    /* Set 145.500 MHz FM. */
    { uint8_t q[] = {0xFE, 0xFE, 0xA4, 0xE0, 0x05, 0x00, 0x00, 0x50, 0x45, 0x01, 0xFD};
      n = xfer(q, sizeof q, r); CHECK(n == 6 && !memcmp(r, OKF, 6)); CHECK(m.freq[0] == 145500000); }
    { uint8_t q[] = {0xFE, 0xFE, 0xA4, 0xE0, 0x06, 0x05, 0x01, 0xFD};
      n = xfer(q, sizeof q, r); CHECK(n == 6 && !memcmp(r, OKF, 6)); CHECK(m.mode[0] == SBX_CIV_FM); }
    /* Mode read. */
    { uint8_t q[] = {0xFE, 0xFE, 0xA4, 0xE0, 0x04, 0xFD};
      uint8_t want[] = {0xFE, 0xFE, 0xE0, 0xA4, 0x04, 0x05, 0x01, 0xFD};
      n = xfer(q, sizeof q, r); CHECK(n == 8 && !memcmp(r, want, 8)); }
    /* PTT: read OK, set refused. */
    { uint8_t q[] = {0xFE, 0xFE, 0xA4, 0xE0, 0x1C, 0x00, 0xFD};
      uint8_t want[] = {0xFE, 0xFE, 0xE0, 0xA4, 0x1C, 0x00, 0x00, 0xFD};
      n = xfer(q, sizeof q, r); CHECK(n == 8 && !memcmp(r, want, 8)); }
    { uint8_t q[] = {0xFE, 0xFE, 0xA4, 0xE0, 0x1C, 0x00, 0x01, 0xFD};
      n = xfer(q, sizeof q, r); CHECK(n == 6 && !memcmp(r, NGF, 6)); CHECK(m.tx == 0); }
    /* Setting write (would be where a transmit switch lives): refused. */
    { uint8_t q[] = {0xFE, 0xFE, 0xA4, 0xE0, 0x1A, 0x05, 0x01, 0x23, 0x01, 0xFD};
      n = xfer(q, sizeof q, r); CHECK(n == 6 && !memcmp(r, NGF, 6)); }
    /* User TX band edges: refused. */
    { uint8_t q[] = {0xFE, 0xFE, 0xA4, 0xE0, 0x1E, 0x03, 0x01, 0xFD};
      n = xfer(q, sizeof q, r); CHECK(n == 6 && !memcmp(r, NGF, 6)); }
    /* RF POWER 0255 -> clamped to the cap by the callback. */
    { uint8_t q[] = {0xFE, 0xFE, 0xA4, 0xE0, 0x14, 0x0A, 0x02, 0x55, 0xFD};
      n = xfer(q, sizeof q, r); CHECK(n == 6 && !memcmp(r, OKF, 6)); CHECK(m.rf == m.cap); CHECK(m.cap == 2); }
    { uint8_t q[] = {0xFE, 0xFE, 0xA4, 0xE0, 0x14, 0x0A, 0xFD};
      uint8_t want[] = {0xFE, 0xFE, 0xE0, 0xA4, 0x14, 0x0A, 0x00, 0x02, 0xFD};
      n = xfer(q, sizeof q, r); CHECK(n == 9 && !memcmp(r, want, 9)); }
    /* S-meter 241 -> 02 41. */
    { uint8_t q[] = {0xFE, 0xFE, 0xA4, 0xE0, 0x15, 0x02, 0xFD};
      uint8_t want[] = {0xFE, 0xFE, 0xE0, 0xA4, 0x15, 0x02, 0x02, 0x41, 0xFD};
      n = xfer(q, sizeof q, r); CHECK(n == 9 && !memcmp(r, want, 9)); }

    /* Memory: blank, write, read back byte for byte, clear. */
    { uint8_t q[] = {0xFE, 0xFE, 0xA4, 0xE0, 0x1A, 0x00, 0x00, 0x00, 0x00, 0x03, 0xFD};
      n = xfer(q, sizeof q, r); CHECK(n == 12 && r[10] == 0xFF); }
    {
        uint8_t q[5 + 1 + 68 + 1] = {0xFE, 0xFE, 0xA4, 0xE0, 0x1A, 0x00};
        uint8_t *b = q + 6;
        memset(b, ' ', 68);
        b[0] = 0x00; b[1] = 0x00; b[2] = 0x00; b[3] = 0x03; b[4] = 0x00;
        b[5] = 0x00; b[6] = 0x00; b[7] = 0x52; b[8] = 0x46; b[9] = 0x01;   /* 146.520 MHz */
        b[10] = 0x05; b[11] = 0x01; b[12] = 0x00;
        for (int i = 13; i < 28; i++) b[i] = (uint8_t)(i - 13);           /* tones etc. */
        memcpy(b + 52, "NATIONAL SIMPLEX", 16);
        q[sizeof q - 1] = 0xFD;
        n = xfer(q, sizeof q, r); CHECK(n == 6 && !memcmp(r, OKF, 6));
        CHECK(m.used[3] && m.mem[3].freq_hz == 146520000 && m.mem[3].mode == SBX_CIV_FM);
        CHECK(m.mem[3].tones[0] == 0 && m.mem[3].tones[14] == 14);
        CHECK(!memcmp(m.mem[3].name, "NATIONAL SIMPLEX", 16));
        uint8_t rq[] = {0xFE, 0xFE, 0xA4, 0xE0, 0x1A, 0x00, 0x00, 0x00, 0x00, 0x03, 0xFD};
        n = xfer(rq, sizeof rq, r);
        CHECK(n == (int)sizeof q);
        CHECK(!memcmp(r + 6, b, 68));
    }
    { uint8_t q[] = {0xFE, 0xFE, 0xA4, 0xE0, 0x1A, 0x00, 0x00, 0x00, 0x00, 0x03, 0xFF, 0xFD};
      n = xfer(q, sizeof q, r); CHECK(n == 6 && !memcmp(r, OKF, 6)); CHECK(!m.used[3]); }

    /* VFO B, split on, split read. */
    { uint8_t q[] = {0xFE, 0xFE, 0xA4, 0xE0, 0x07, 0x01, 0xFD};
      n = xfer(q, sizeof q, r); CHECK(n == 6 && !memcmp(r, OKF, 6)); CHECK(vfo_last == 1); }
    { uint8_t q[] = {0xFE, 0xFE, 0xA4, 0xE0, 0x0F, 0x01, 0xFD};
      n = xfer(q, sizeof q, r); CHECK(n == 6 && !memcmp(r, OKF, 6)); CHECK(split_on == 1); }
    { uint8_t q[] = {0xFE, 0xFE, 0xA4, 0xE0, 0x0F, 0xFD};
      uint8_t want[] = {0xFE, 0xFE, 0xE0, 0xA4, 0x0F, 0x01, 0xFD};
      n = xfer(q, sizeof q, r); CHECK(n == 7 && !memcmp(r, want, 7)); }

    /* Collision mid-frame: nothing answered, counted. */
    { uint8_t q[] = {0xFE, 0xFE, 0xA4, 0xE0, 0x05, 0xFC, 0xFC, 0xFC};
      n = xfer(q, sizeof q, r); CHECK(n == 0); }
    /* Our own echo is ignored. */
    { uint8_t q[] = {0xFE, 0xFE, 0xA4, 0xA4, 0x03, 0xFD};
      n = xfer(q, sizeof q, r); CHECK(n == 0); }
    /* Transceive. */
    CHECK(sbx_civ_transceive_freq(7074000) == 0);
    { uint8_t want[] = {0xFE, 0xFE, 0x00, 0xA4, 0x00, 0x00, 0x40, 0x07, 0x07, 0x00, 0xFD};
      n = sbx_civ_read(r, 600); CHECK(n == 11 && !memcmp(r, want, 11)); }
    CHECK(sbx_civ_transceive_mode(0x42, 1) == -1);

    /* Stock's service block 1A D0..EF: NG for every sub, no callback. */
    for (int sub = 0xD0; sub <= 0xEF; sub++) {
        uint8_t q[] = {0xFE, 0xFE, 0xA4, 0xE0, 0x1A, (uint8_t)sub, 0x00, 0xFD};
        n = xfer(q, sizeof q, r); CHECK(n == 6 && !memcmp(r, NGF, 6));
        CHECK(sbx_civ_forbidden(0x1A, q + 5, 2) > 0);
        CHECK(sbx_civ_forbidden(0x1A, q + 5, 1) > 0);
    }
    { uint8_t s0[] = {0xCF, 0x00}, s1[] = {0xF0, 0x00}, rd[] = {0x00};
      CHECK(sbx_civ_forbidden(0x1A, s0, 2) == 0);
      CHECK(sbx_civ_forbidden(0x1A, s1, 2) == 0);
      CHECK(sbx_civ_forbidden(0x03, NULL, 0) == 0);
      CHECK(sbx_civ_forbidden(0x1C, rd, 1) == 0);
      uint8_t ptt[] = {0x00, 0x01};
      CHECK(sbx_civ_forbidden(0x1C, ptt, 2) > 0); }

    struct sbx_civ_counts c;
    sbx_civ_counts(&c);
    CHECK(c.refused == 3 + 32);
    CHECK(c.collisions == 1);
    CHECK(c.ignored == 1);
    CHECK(m.tx == 0 && m.tx_enabled == 0 && m.cap == 2);

    if (fails) { printf("test_civ: %d failed\n", fails); return 1; }
    printf("test_civ: ok (%u frames, %u ok, %u refused, %u unsupported)\n", c.frames, c.ok, c.refused, c.unsupported);
    return 0;
}
