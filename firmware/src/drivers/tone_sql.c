/* FM's tone squelch, the ARM's side (tone_sql.h) */
#include "tone_sql.h"
#include "lib.h"

/* the 50 tones (the EIA list less 150.0 Hz), as src/dsp/tonesq.c's
 * tsq_ctcss_dhz and crates/tonesq's CTCSS_DHZ (docs/PROVENANCE.md);
 * tests/test_tone.c checks the two lists are the same */
const uint16_t tone_ctcss_dhz[TONE_CTCSS_N] = {
    670, 693, 719, 744, 770, 797, 825, 854, 885, 915,
    948, 974, 1000, 1035, 1072, 1109, 1148, 1188, 1230, 1273,
    1318, 1365, 1413, 1462, 1514, 1567, 1598, 1622, 1655, 1679,
    1713, 1738, 1773, 1799, 1835, 1862, 1899, 1928, 1966, 1995,
    2035, 2065, 2107, 2181, 2257, 2291, 2336, 2418, 2503, 2541,
};

/* the 104 DCS codes radios offer, crates/tonesq's DCS_CODES (Icom's own
 * DTCS table, docs/PROVENANCE.md) */
const uint16_t tone_dcs_codes[TONE_DCS_N] = {
    0023, 0025, 0026, 0031, 0032, 0036, 0043, 0047, 0051, 0053,
    0054, 0065, 0071, 0072, 0073, 0074, 0114, 0115, 0116, 0122,
    0125, 0131, 0132, 0134, 0143, 0145, 0152, 0155, 0156, 0162,
    0165, 0172, 0174, 0205, 0212, 0223, 0225, 0226, 0243, 0244,
    0245, 0246, 0251, 0252, 0255, 0261, 0263, 0265, 0266, 0271,
    0274, 0306, 0311, 0315, 0325, 0331, 0332, 0343, 0346, 0351,
    0356, 0364, 0365, 0371, 0411, 0412, 0413, 0423, 0431, 0432,
    0445, 0446, 0452, 0454, 0455, 0462, 0464, 0465, 0466, 0503,
    0506, 0516, 0523, 0526, 0532, 0546, 0565, 0606, 0612, 0624,
    0627, 0631, 0632, 0654, 0662, 0664, 0703, 0712, 0723, 0731,
    0732, 0734, 0743, 0754,
};

int tone_dcs_index(int code)
{
    for (int i = 0; i < TONE_DCS_N; i++)
        if (tone_dcs_codes[i] == code)
            return i;
    return -1;
}

void tone_cfg_load(struct tone_cfg *c, uint8_t mode, uint8_t ctcss1, uint16_t dcs, uint8_t inv)
{
    c->mode = mode == TONE_SAVED_TONE ? TONE_TONE : mode == TONE_SAVED_TSQL ? TONE_TSQL
            : mode == TONE_SAVED_DTCS ? TONE_DTCS : TONE_OFF;
    c->ctcss = ctcss1 >= 1 && ctcss1 <= TONE_CTCSS_N ? ctcss1 - 1 : TONE_CTCSS_DEFAULT;
    c->dcs = tone_dcs_index(dcs) >= 0 ? dcs : TONE_DCS_DEFAULT;
    c->dcs_inv = inv == TONE_SAVED_INV;
}

void tone_cfg_store(const struct tone_cfg *c, uint8_t *mode, uint8_t *ctcss1, uint16_t *dcs, uint8_t *inv)
{
    static const uint8_t saved[TONE_MODES] = { 0, TONE_SAVED_TONE, TONE_SAVED_TSQL, TONE_SAVED_DTCS };

    *mode = c->mode > TONE_OFF && c->mode < TONE_MODES ? saved[c->mode] : 0;
    *ctcss1 = c->ctcss >= 0 && c->ctcss < TONE_CTCSS_N ? (uint8_t)(c->ctcss + 1) : 0;
    *dcs = tone_dcs_index(c->dcs) >= 0 ? (uint16_t)c->dcs : 0;
    *inv = c->dcs_inv ? TONE_SAVED_INV : 0;
}

static int ctcss_ok(const struct tone_cfg *c)
{
    return c->ctcss >= 0 && c->ctcss < TONE_CTCSS_N;
}

uint32_t tone_word(const struct tone_cfg *c, int burst)
{
    uint32_t w = 0x5C000000u | (burst ? 1u << 19 : 0);

    if ((c->mode == TONE_TONE || c->mode == TONE_TSQL) && ctcss_ok(c)) {
        w |= 1u << 22 | tone_ctcss_dhz[c->ctcss];       /* CTCSS sent */
        if (c->mode == TONE_TSQL)
            w |= 1u << 21;                              /* and decoded */
    } else if (c->mode == TONE_DTCS && tone_dcs_index(c->dcs) >= 0) {
        w |= 2u << 22 | 1u << 20 | (c->dcs_inv ? 1u << 9 : 0) | (uint32_t)c->dcs;
    }
    return w;
}

int tone_matches(const struct tone_cfg *c, int reading)
{
    if (c->mode == TONE_TSQL)
        return !(reading & 1 << 14) && ctcss_ok(c) && (reading & 0x3F) == c->ctcss + 1;
    if (c->mode == TONE_DTCS)       /* the decoder looks for the code asked: the same code back */
        return (reading & 1 << 14) && (reading & 1 << 13) &&
               (reading & 0x3FF) == ((c->dcs_inv ? 1 << 9 : 0) | c->dcs);
    return 0;
}

int tone_shut_now(const struct tone_cfg *c, int reading)
{
    if (c->mode == TONE_TSQL)
        return !(reading & 1 << 14) && (reading & 1 << 6);
    if (c->mode == TONE_DTCS)
        return (reading & 1 << 14) && (reading & 1 << 12);
    return 0;
}

int tone_scan_ok(const struct tone_cfg *c)
{
    return c->mode != TONE_DTCS;
}

uint32_t tone_word_scan(uint32_t w)
{
    return w & 1u << 20 ? w : w | 1u << 21;     /* DCS decoding: left as it is */
}

void tone_scan_reset(struct tone_scan *s)
{
    s->cand = s->found = -1;
    s->since = 0;
}

int tone_scan_step(struct tone_scan *s, int reading, uint32_t now_ms)
{
    int t = !(reading & 1 << 14) ? (reading & 0x3F) - 1 : -1;

    if (t >= TONE_CTCSS_N)
        t = -1;
    if (t != s->cand) {
        s->cand = t;
        s->since = now_ms;
    }
    if (t >= 0 && now_ms - s->since >= TONE_SCAN_MS)
        s->found = t;
    return s->found;
}

void tone_gate_reset(struct tone_gate *g)
{
    g->open = 0;
    g->matching = 0;
    g->since = 0;
}

int tone_gate(struct tone_gate *g, const struct tone_cfg *c, int reading, uint32_t now_ms)
{
    int m;

    if (c->mode != TONE_TSQL && c->mode != TONE_DTCS) {
        tone_gate_reset(g);
        return 1;
    }
    if (tone_shut_now(c, reading)) {
        g->open = g->matching = 0;
        g->since = now_ms;
        return 0;
    }
    m = tone_matches(c, reading);
    if (m != g->matching) {
        g->matching = m;
        g->since = now_ms;
    }
    if (m && !g->open && now_ms - g->since >= TONE_OPEN_MS)
        g->open = 1;
    else if (!m && g->open && now_ms - g->since >= TONE_CLOSE_MS)
        g->open = 0;
    return g->open;
}

const char *tone_mode_name(int mode)
{
    static const char *const names[TONE_MODES] = { "OFF", "TONE", "TSQL", "DTCS" };

    return mode > TONE_OFF && mode < TONE_MODES ? names[mode] : names[TONE_OFF];
}

void tone_tag(const struct tone_cfg *c, char *buf, int n)
{
    int t = ctcss_ok(c) ? tone_ctcss_dhz[c->ctcss] : 0;

    if (n <= 0)
        return;
    buf[0] = 0;
    if (c->mode == TONE_TONE)
        format(buf, n, "T %d.%d", t / 10, t % 10);
    else if (c->mode == TONE_TSQL)
        format(buf, n, "TSQL %d.%d", t / 10, t % 10);
    else if (c->mode == TONE_DTCS)
        format(buf, n, "DTCS %d%d%d%c", c->dcs >> 6 & 7, c->dcs >> 3 & 7, c->dcs & 7,    /* octal: lib's format has no %o */
               c->dcs_inv ? 'R' : 'N');
}

void tone_tag_short(const struct tone_cfg *c, char *buf, int n)
{
    if (c->mode == TONE_TSQL || c->mode == TONE_DTCS) {
        if (n > 0)
            format(buf, n, "%s", tone_mode_name(c->mode));
    } else {
        tone_tag(c, buf, n);
    }
}

uint32_t tone_tx_id(const struct tone_cfg *c, int narrow, int digital)
{
    uint32_t id = 0x80000000u | (narrow ? 0x40000000u : 0);

    if (digital || c->mode == TONE_OFF)
        return id;
    if (c->mode == TONE_DTCS)
        return id | 0x20000000u | (c->dcs_inv ? 0x10000u : 0) | ((uint32_t)c->dcs & 0xFFFFu);
    return id | 0x10000000u |
           (c->ctcss >= 0 && c->ctcss < TONE_CTCSS_N ? tone_ctcss_dhz[c->ctcss] : 0xFFFFu);
}
