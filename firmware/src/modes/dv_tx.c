/* The DV modes' transmit settings: see dv_tx.h */
#include <stdint.h>
#include "dv_tx.h"
#include "radio.h"
#include "settings.h"

static const char *const mode_names[DVTX_N] = { "dmr", "ysf", "p25", "nxdn", "m17" };
/* each mode's switch at power-on (dv_tx.h) */
static const uint8_t bench[DVTX_N] = {
    DV_TX_BENCH_DMR, DV_TX_BENCH_YSF, DV_TX_BENCH_P25, DV_TX_BENCH_NXDN, DV_TX_BENCH_M17,
};
/* open or locked: the switch, then the console's lock and unlock; not saved */
static volatile uint8_t unlocked[DVTX_N] = {
    DV_TX_BENCH_DMR, DV_TX_BENCH_YSF, DV_TX_BENCH_P25, DV_TX_BENCH_NXDN, DV_TX_BENCH_M17,
};

static const int8_t field_mode[DVTX_F_N] = {
    [DVTX_F_DMR_TG] = DVTX_DMR, [DVTX_F_DMR_CONTACT] = DVTX_DMR, [DVTX_F_DMR_CC] = DVTX_DMR,
    [DVTX_F_YSF_DGID] = DVTX_YSF, [DVTX_F_YSF_DST] = DVTX_YSF,
    [DVTX_F_P25_NAC] = DVTX_P25, [DVTX_F_P25_TG] = DVTX_P25,
    [DVTX_F_NXDN_RAN] = DVTX_NXDN, [DVTX_F_NXDN_GRP] = DVTX_NXDN,
    [DVTX_F_M17_CAN] = DVTX_M17, [DVTX_F_M17_DST] = DVTX_M17,
};

int dv_tx_field_mode(int f)
{
    return f >= 0 && f < DVTX_F_N ? field_mode[f] : -1;
}

int dv_tx_field_text(int f)
{
    return f == DVTX_F_YSF_DST || f == DVTX_F_M17_DST;
}

void dv_tx_fixed(struct dv_tx_cfg *c)
{
    uint8_t *p = (uint8_t *)c;

    for (unsigned i = 0; i < sizeof *c; i++)
        p[i] = 0;
    c->dmr_tg = DV_TX_DMR_TG_FIXED;
    c->dmr_cc = DV_TX_DMR_CC_FIXED;
    c->ysf_dgid = DV_TX_YSF_DGID_FIXED;
    c->p25_nac = DV_TX_P25_NAC_FIXED;
    c->p25_tg = DV_TX_P25_TG_FIXED;
    c->nxdn_ran = DV_TX_NXDN_RAN_FIXED;
    c->nxdn_grp = DV_TX_NXDN_GRP_FIXED;
    c->m17_can = DV_TX_M17_CAN_FIXED;
}

int dv_tx_ok(int f, uint32_t v)
{
    switch (f) {
    case DVTX_F_DMR_TG:      return v >= 1 && v <= DV_TX_DMR_ID_MAX;
    case DVTX_F_DMR_CONTACT: return v <= DV_TX_DMR_ID_MAX;      /* 0: none, the group call */
    case DVTX_F_DMR_CC:      return v <= DV_TX_DMR_CC_MAX;
    case DVTX_F_YSF_DGID:    return v <= DV_TX_YSF_DGID_MAX;
    case DVTX_F_P25_NAC:     return v <= DV_TX_P25_NAC_MAX && v != 0xF7E && v != 0xF7F;
    case DVTX_F_P25_TG:      return v >= 1 && v <= DV_TX_P25_TG_MAX;
    case DVTX_F_NXDN_RAN:    return v <= DV_TX_NXDN_RAN_MAX;
    case DVTX_F_NXDN_GRP:    return v >= 1 && v <= DV_TX_NXDN_GRP_MAX;
    case DVTX_F_M17_CAN:     return v <= DV_TX_M17_CAN_MAX;
    default:                 return 0;
    }
}

uint32_t dv_tx_get(const struct dv_tx_cfg *c, int f)
{
    switch (f) {
    case DVTX_F_DMR_TG:      return c->dmr_tg;
    case DVTX_F_DMR_CONTACT: return c->dmr_contact;
    case DVTX_F_DMR_CC:      return c->dmr_cc;
    case DVTX_F_YSF_DGID:    return c->ysf_dgid;
    case DVTX_F_P25_NAC:     return c->p25_nac;
    case DVTX_F_P25_TG:      return c->p25_tg;
    case DVTX_F_NXDN_RAN:    return c->nxdn_ran;
    case DVTX_F_NXDN_GRP:    return c->nxdn_grp;
    case DVTX_F_M17_CAN:     return c->m17_can;
    default:                 return 0;
    }
}

int dv_tx_set(struct dv_tx_cfg *c, int f, uint32_t v)
{
    if (!dv_tx_ok(f, v))
        return -1;
    switch (f) {
    case DVTX_F_DMR_TG:      c->dmr_tg = v; break;
    case DVTX_F_DMR_CONTACT: c->dmr_contact = v; break;
    case DVTX_F_DMR_CC:      c->dmr_cc = (uint8_t)v; break;
    case DVTX_F_YSF_DGID:    c->ysf_dgid = (uint8_t)v; break;
    case DVTX_F_P25_NAC:     c->p25_nac = (uint16_t)v; break;
    case DVTX_F_P25_TG:      c->p25_tg = (uint16_t)v; break;
    case DVTX_F_NXDN_RAN:    c->nxdn_ran = (uint8_t)v; break;
    case DVTX_F_NXDN_GRP:    c->nxdn_grp = (uint16_t)v; break;
    default:                 c->m17_can = (uint8_t)v; break;
    }
    return 0;
}

static char upper(char ch)
{
    return ch >= 'a' && ch <= 'z' ? (char)(ch - 'a' + 'A') : ch;
}

/* "ALL", any case */
static int is_all(const char *t)
{
    return upper(t[0]) == 'A' && upper(t[1]) == 'L' && upper(t[2]) == 'L' && !t[3];
}

/* a destination's characters: YSF A-Z 0-9 / -, M17 those and '.' (its
 * base-40 alphabet); not empty, at most @max; trailing spaces cut */
static int dst_ok(const char *t, int max, int m17, int *len)
{
    int n = 0;

    while (t[n])
        n++;
    while (n > 0 && t[n - 1] == ' ')
        n--;
    if (n < 1 || n > max)
        return 0;
    for (int i = 0; i < n; i++) {
        char ch = upper(t[i]);

        if (!((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '/' || ch == '-' ||
              (m17 && ch == '.')))
            return 0;
    }
    *len = n;
    return 1;
}

int dv_tx_set_text(struct dv_tx_cfg *c, int f, const char *text)
{
    char *to;
    int max, n = 0;

    if (!dv_tx_field_text(f) || !text)
        return -1;
    to = f == DVTX_F_YSF_DST ? c->ysf_dst : c->m17_dst;
    max = f == DVTX_F_YSF_DST ? DV_TX_YSF_DST_LEN : DV_TX_M17_DST_LEN;
    if (!text[0] || is_all(text)) {
        for (int i = 0; i <= max; i++)
            to[i] = 0;
        return 0;
    }
    if (!dst_ok(text, max, f == DVTX_F_M17_DST, &n))
        return -1;
    for (int i = 0; i <= max; i++)
        to[i] = i < n ? upper(text[i]) : 0;
    return 0;
}

int dv_tx_parse(int f, const char *text, uint32_t *v)
{
    uint32_t x = 0;
    int n = 0, hex = f == DVTX_F_P25_NAC;

    if (!text || dv_tx_field_text(f) || dv_tx_field_mode(f) < 0)
        return -1;
    for (; text[n]; n++) {
        char ch = upper(text[n]);
        int d = ch >= '0' && ch <= '9' ? ch - '0' : hex && ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1;

        if (d < 0 || n >= 8)
            return -1;
        x = x * (hex ? 16u : 10u) + (uint32_t)d;
    }
    if (!n || !dv_tx_ok(f, x))
        return -1;
    *v = x;
    return 0;
}

/* @v in decimal or (@hex) 3 hex digits into @out */
static void number(uint32_t v, int hex, char *out, int size)
{
    char t[12];
    int n = 0, i = 0;

    if (hex) {
        for (int k = 8; k >= 0; k -= 4) {
            int d = (int)(v >> k & 15);

            t[n++] = (char)(d < 10 ? '0' + d : 'A' + d - 10);
        }
    } else {
        do {
            t[n++] = (char)('0' + v % 10);
            v /= 10;
        } while (v && n < (int)sizeof t);
        for (int a = 0, b = n - 1; a < b; a++, b--) {
            char ch = t[a];

            t[a] = t[b];
            t[b] = ch;
        }
    }
    for (; i < n && i < size - 1; i++)
        out[i] = t[i];
    out[i] = 0;
}

static void copy(char *out, int size, const char *s)
{
    int i = 0;

    for (; s[i] && i < size - 1; i++)
        out[i] = s[i];
    out[i] = 0;
}

void dv_tx_text(const struct dv_tx_cfg *c, int f, char *out, int size)
{
    if (size <= 0)
        return;
    if (dv_tx_field_text(f)) {
        const char *d = f == DVTX_F_YSF_DST ? c->ysf_dst : c->m17_dst;

        copy(out, size, d[0] ? d : "ALL");
    } else if (f == DVTX_F_DMR_CONTACT && !c->dmr_contact) {
        copy(out, size, "-");
    } else if (dv_tx_field_mode(f) >= 0) {
        number(dv_tx_get(c, f), f == DVTX_F_P25_NAC, out, size);
    } else {
        out[0] = 0;
    }
}

/* a saved text field (@n bytes, NUL padded, all 0 not set) into @f */
static void load_text(struct dv_tx_cfg *c, int f, const char *saved, int n)
{
    char t[16];
    int i = 0;

    for (; i < n && i < (int)sizeof t - 1 && saved[i]; i++)
        t[i] = saved[i];
    t[i] = 0;
    if (dv_tx_set_text(c, f, t))
        dv_tx_set_text(c, f, "");       /* damaged: ALL, the fixed value */
}

void dv_tx_load(struct dv_tx_cfg *c, const struct settings *s)
{
    dv_tx_fixed(c);
    /* each 0 is "not saved": the fixed value. Those kept + 1 (0 a value) */
    if (s->dvtx_dmr_tg)
        dv_tx_set(c, DVTX_F_DMR_TG, s->dvtx_dmr_tg);
    dv_tx_set(c, DVTX_F_DMR_CONTACT, s->dvtx_dmr_contact);
    if (s->dvtx_dmr_cc)
        dv_tx_set(c, DVTX_F_DMR_CC, s->dvtx_dmr_cc - 1u);
    if (s->dvtx_ysf_dgid)
        dv_tx_set(c, DVTX_F_YSF_DGID, s->dvtx_ysf_dgid - 1u);
    if (s->dvtx_p25_nac)
        dv_tx_set(c, DVTX_F_P25_NAC, s->dvtx_p25_nac - 1u);
    if (s->dvtx_p25_tg)
        dv_tx_set(c, DVTX_F_P25_TG, s->dvtx_p25_tg);
    if (s->dvtx_nxdn_ran)
        dv_tx_set(c, DVTX_F_NXDN_RAN, s->dvtx_nxdn_ran - 1u);
    if (s->dvtx_nxdn_grp)
        dv_tx_set(c, DVTX_F_NXDN_GRP, s->dvtx_nxdn_grp);
    if (s->dvtx_m17_can)
        dv_tx_set(c, DVTX_F_M17_CAN, s->dvtx_m17_can - 1u);
    load_text(c, DVTX_F_YSF_DST, s->dvtx_ysf_dst, (int)sizeof s->dvtx_ysf_dst);
    load_text(c, DVTX_F_M17_DST, s->dvtx_m17_dst, (int)sizeof s->dvtx_m17_dst);
}

void dv_tx_store(const struct dv_tx_cfg *c, struct settings *s)
{
    s->dvtx_dmr_tg = c->dmr_tg;
    s->dvtx_dmr_contact = c->dmr_contact;
    s->dvtx_dmr_cc = (uint8_t)(c->dmr_cc + 1);
    s->dvtx_ysf_dgid = (uint8_t)(c->ysf_dgid + 1);
    s->dvtx_p25_nac = (uint16_t)(c->p25_nac + 1);
    s->dvtx_p25_tg = c->p25_tg;
    s->dvtx_nxdn_ran = (uint8_t)(c->nxdn_ran + 1);
    s->dvtx_nxdn_grp = c->nxdn_grp;
    s->dvtx_m17_can = (uint8_t)(c->m17_can + 1);
    for (int i = 0; i < (int)sizeof s->dvtx_ysf_dst; i++)
        s->dvtx_ysf_dst[i] = c->ysf_dst[i];
    for (int i = 0; i < (int)sizeof s->dvtx_m17_dst; i++)
        s->dvtx_m17_dst[i] = c->m17_dst[i];
}

const char *dv_tx_mode_name(int mode)
{
    return mode >= 0 && mode < DVTX_N ? mode_names[mode] : "";
}

int dv_tx_mode_of(const char *name)
{
    for (int m = 0; name && m < DVTX_N; m++) {
        const char *a = name, *b = mode_names[m];

        while (*a && *b && upper(*a) == upper(*b))
            a++, b++;
        if (!*a && !*b)
            return m;
    }
    return -1;
}

int dv_tx_locked(int mode)
{
    return mode < 0 || mode >= DVTX_N || !unlocked[mode];
}

int dv_tx_unlock(int mode, int on, int allowed)
{
    if (mode < 0 || mode >= DVTX_N)
        return -1;
    if (!on) {
        unlocked[mode] = 0;
        return 0;
    }
    if (!allowed)
        return -1;
    unlocked[mode] = 1;
    return 0;
}

void dv_tx_lock_all(void)
{
    for (int m = 0; m < DVTX_N; m++)
        unlocked[m] = bench[m];         /* as at power-on */
}

void dv_tx_effective(int mode, const struct settings *s, struct dv_tx_cfg *out)
{
    if (dv_tx_locked(mode) || !s)
        dv_tx_fixed(out);
    else
        dv_tx_load(out, s);
}

int dv_tx_of_radio(int rmode)
{
    switch (rmode) {
    case RADIO_DMR:    return DVTX_DMR;
    case RADIO_YSF:    return DVTX_YSF;
    case RADIO_P25:    return DVTX_P25;
    case RADIO_NXDN48:
    case RADIO_NXDN96: return DVTX_NXDN;
    case RADIO_M17:    return DVTX_M17;
    default:           return -1;
    }
}

/* FNV-1a */
static uint32_t mix(uint32_t h, uint32_t v)
{
    for (int i = 0; i < 4; i++, v >>= 8)
        h = (h ^ (v & 0xFF)) * 16777619u;
    return h;
}

uint32_t dv_tx_id(int rmode, const struct dv_tx_cfg *c)
{
    uint32_t h = mix(2166136261u, (uint32_t)rmode);

    switch (rmode) {
    case RADIO_DMR:
        h = mix(h, c->dmr_cc);
        h = mix(mix(h, c->dmr_contact != 0), c->dmr_contact ? c->dmr_contact : c->dmr_tg);
        break;
    case RADIO_YSF:
        h = mix(h, c->ysf_dgid);
        break;
    case RADIO_P25:
        h = mix(mix(h, c->p25_nac), c->p25_tg);
        break;
    case RADIO_NXDN48:
    case RADIO_NXDN96:
        h = mix(mix(h, c->nxdn_ran), c->nxdn_grp);
        break;
    case RADIO_M17:
        h = mix(h, c->m17_can);
        for (unsigned i = 0; i < sizeof c->m17_dst && c->m17_dst[i]; i++)
            h = mix(h, (uint8_t)c->m17_dst[i]);
        break;
    default:
        return 0;
    }
    return h <= DV_TX_ID_NONE ? h + 2 : h;
}

uint32_t dv_tx_sends(int rmode, const struct settings *s)
{
    int m = dv_tx_of_radio(rmode);
    struct dv_tx_cfg c;

    if (m < 0)
        return 0;
    dv_tx_effective(m, s, &c);
    return dv_tx_id(rmode, &c);
}
