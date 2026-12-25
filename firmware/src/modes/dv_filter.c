/* The digital voice modes' receive filters and what was heard: see
 * dv_filter.h. No OS, no hardware: also built on the PC (tests/test_dv_filter.c). */
#include "dv_filter.h"
#include "lib.h"
#include "settings.h"

/* everything played, as before the filters, until the settings are read */
struct dv_filter dv_filter = { -1, 0, 0, 0, -1, 0, -1, { 0 } };
struct dv_heard dv_heard[DVF_N] = {
    { .code = -1 }, { .code = -1 }, { .code = -1 }, { .code = -1 }, { .code = -1 },
};

/* ---- the checks ---- */

int dvf_dmr_ts_ok(const struct dv_filter *f, int ts)
{
    return f->dmr_ts != 1 && f->dmr_ts != 2 ? 1 : ts == f->dmr_ts - 1;
}

int dvf_dmr_cc_ok(const struct dv_filter *f, int cc)
{
    return f->dmr_cc < 0 || cc == f->dmr_cc;
}

int dvf_dmr_tg_on(const struct dv_filter *f)
{
    return f->dmr_tg != 0;
}

int dvf_dmr_lc_ok(const struct dv_filter *f, int group, uint32_t dst)
{
    if (!f->dmr_tg)
        return 1;                       /* ANY: every call, the group list idle */
    if (!group || !dst)
        return 0;
    if (dst == f->dmr_tg)
        return 1;
    for (int i = 0; i < DVF_DMR_GROUP_MORE; i++)
        if (f->dmr_tg_more[i] == dst)
            return 1;
    return 0;
}

int dvf_ysf_ok(const struct dv_filter *f, int dgid)
{
    return f->ysf_dgid <= 0 || dgid == f->ysf_dgid;
}

int dvf_p25_ok(const struct dv_filter *f, int nac)
{
    return f->p25_nac < 0 || f->p25_nac == DVF_P25_NAC_ANY || f->p25_nac == DVF_P25_NAC_ANY + 1
           || nac == f->p25_nac;
}

int dvf_nxdn_ok(const struct dv_filter *f, int ran)
{
    return f->nxdn_ran <= 0 || ran == f->nxdn_ran;
}

int dvf_m17_ok(const struct dv_filter *f, int can)
{
    return f->m17_can < 0 || can == f->m17_can;
}

/* M17's TYPE (bytes 12, 13, big endian): bits 7..10 the CAN */
int dvf_m17_can(const uint8_t *lsf)
{
    return ((lsf[12] & 7) << 1) | (lsf[13] >> 7);
}

/* ---- what was heard ---- */

static struct dv_heard *heard(int mode)
{
    return mode >= 0 && mode < DVF_N ? &dv_heard[mode] : 0;
}

void dvf_heard_code(int mode, int code)
{
    struct dv_heard *h = heard(mode);

    if (h && h->code != code) {
        h->code = code;
        h->seen++;
    }
    if (h)
        h->codes++;                     /* after the code: dvf_dmr_codes */
}

uint32_t dvf_dmr_codes(int *cc)
{
    uint32_t n = ((volatile struct dv_heard *)&dv_heard[DVF_DMR])->codes;

    *cc = dv_heard[DVF_DMR].code;
    return n;
}

void dvf_heard_ts(int ts)
{
    struct dv_heard *h = &dv_heard[DVF_DMR];

    if (h->ts != ts) {
        h->ts = ts;
        h->seen++;
    }
}

void dvf_heard_ids(int mode, int group, uint32_t src, uint32_t dst)
{
    struct dv_heard *h = heard(mode);

    if (h && (!h->ids || h->src != src || h->dst != dst || h->group != !!group)) {
        h->ids = 1;
        h->src = src;
        h->dst = dst;
        h->group = !!group;
        h->seen++;
    }
}

void dvf_heard_call(int mode, int dst, const char *s)
{
    struct dv_heard *h = heard(mode);
    char *to;
    int i;

    if (!h || !s)
        return;
    to = dst ? h->dst_call : h->src_call;
    for (i = 0; i < DVF_CALL_LEN - 1 && s[i]; i++)
        to[i] = s[i] >= 0x20 && s[i] < 0x7F ? s[i] : '?';
    to[i] = 0;
    h->seen++;
}

void dvf_heard_pass(int mode, int passed)
{
    struct dv_heard *h = heard(mode);

    if (!h)
        return;
    if (passed)
        h->passed++;
    else
        h->blocked++;
    h->seen++;
}

/* ---- the settings ---- */

/* the fields' ranges: "any", then lo..hi */
static const struct { int any, lo, hi; } range[DVF_F_N] = {
    [DVF_F_DMR_CC] = { -1, 0, 15 },
    [DVF_F_DMR_TS] = { 0, 1, 2 },
    [DVF_F_DMR_TG] = { 0, 1, (int)DVF_DMR_TG_MAX },
    [DVF_F_YSF_DGID] = { 0, 1, 99 },
    [DVF_F_P25_NAC] = { -1, 0, 0xFFF },
    [DVF_F_NXDN_RAN] = { 0, 1, 63 },
    [DVF_F_M17_CAN] = { -1, 0, 15 },
};

int dvf_any(int field)
{
    return field >= 0 && field < DVF_F_N ? range[field].any : 0;
}

static int fit(int field, int v)
{
    if (field < 0 || field >= DVF_F_N)
        return 0;
    return v >= range[field].lo && v <= range[field].hi ? v : range[field].any;
}

int dvf_get(const struct dv_filter *f, int field)
{
    switch (field) {
    case DVF_F_DMR_CC:   return f->dmr_cc;
    case DVF_F_DMR_TS:   return f->dmr_ts;
    case DVF_F_DMR_TG:   return (int)f->dmr_tg;
    case DVF_F_YSF_DGID: return f->ysf_dgid;
    case DVF_F_P25_NAC:  return f->p25_nac;
    case DVF_F_NXDN_RAN: return f->nxdn_ran;
    case DVF_F_M17_CAN:  return f->m17_can;
    default:             return 0;
    }
}

void dvf_set(struct dv_filter *f, int field, int v)
{
    v = fit(field, v);
    switch (field) {
    case DVF_F_DMR_CC:   f->dmr_cc = v; break;
    case DVF_F_DMR_TS:   f->dmr_ts = v; break;
    case DVF_F_DMR_TG:   f->dmr_tg = (uint32_t)v; break;
    case DVF_F_YSF_DGID: f->ysf_dgid = v; break;
    case DVF_F_P25_NAC:  f->p25_nac = v; break;
    case DVF_F_NXDN_RAN: f->nxdn_ran = v; break;
    case DVF_F_M17_CAN:  f->m17_can = v; break;
    default: break;
    }
}

/* any, lo .. hi as a ring of hi - lo + 2 places */
int dvf_step(int field, int v, int steps)
{
    long long n, k;

    if (field < 0 || field >= DVF_F_N)
        return 0;
    n = (long long)range[field].hi - range[field].lo + 2;
    v = fit(field, v);
    k = v == range[field].any ? 0 : (long long)v - range[field].lo + 1;
    k = ((k + steps) % n + n) % n;
    return k ? (int)(range[field].lo + k - 1) : range[field].any;
}

int dvf_use_heard(struct dv_filter *f, int field, const struct dv_heard *h)
{
    int v;

    switch (field) {
    case DVF_F_DMR_TS:
        if (h->ts != 1 && h->ts != 2)
            return 0;
        v = h->ts;
        break;
    case DVF_F_DMR_TG:
        if (!h->ids || !h->group || !h->dst || h->dst > DVF_DMR_TG_MAX)
            return 0;
        v = (int)h->dst;
        break;
    default:
        if (field < 0 || field >= DVF_F_N || h->code < range[field].lo || h->code > range[field].hi)
            return 0;
        v = h->code;
        break;
    }
    dvf_set(f, field, v);
    return 1;
}

void dvf_text(int field, int v, char *out, int size)
{
    if (size <= 0)
        return;
    v = fit(field, v);
    if (field == DVF_F_DMR_TS && v == 0)
        format(out, size, "BOTH");
    else if (field == DVF_F_YSF_DGID && v == 0)
        format(out, size, "ALL");
    else if (field >= 0 && field < DVF_F_N && v == range[field].any)
        format(out, size, "ANY");
    else if (field == DVF_F_P25_NAC)
        format(out, size, v == DVF_P25_NAC_ANY || v == DVF_P25_NAC_ANY + 1 ? "%03X any" : "%03X", v);
    else
        format(out, size, "%d", v);
}

int dvf_group_parse(struct dv_filter *f, const char *text)
{
    uint32_t got[DVF_DMR_GROUP_MORE] = { 0 };
    int n = 0;
    const char *p = text ? text : "";

    while (*p == ' ')
        p++;
    if (p[0] == '-' && (!p[1] || p[1] == ' ')) {    /* "-": none */
        for (p++; *p == ' '; p++)
            ;
        if (*p)
            return -1;
    }
    while (*p) {
        uint32_t v = 0;
        int digits = 0;

        while (*p >= '0' && *p <= '9') {
            if (++digits > 8)
                return -1;              /* longer than any 24-bit ID */
            v = v * 10 + (uint32_t)(*p++ - '0');
        }
        if (!digits || !v || v > DVF_DMR_TG_MAX || n >= DVF_DMR_GROUP_MORE)
            return -1;
        if (*p && *p != ' ' && *p != '/')
            return -1;
        got[n++] = v;
        while (*p == ' ' || *p == '/')
            p++;
    }
    for (int i = 0; i < DVF_DMR_GROUP_MORE; i++)
        f->dmr_tg_more[i] = got[i];
    return 0;
}

int dvf_group_count(const struct dv_filter *f)
{
    int n = 0;

    for (int i = 0; i < DVF_DMR_GROUP_MORE; i++)
        n += f->dmr_tg_more[i] != 0;
    return n;
}

void dvf_group_text(const struct dv_filter *f, char *out, int size)
{
    int at = 0;

    if (size <= 0)
        return;
    out[0] = 0;
    for (int i = 0; i < DVF_DMR_GROUP_MORE; i++) {
        if (!f->dmr_tg_more[i])
            continue;
        format(out + at, size - at, at ? " %lu" : "%lu", (unsigned long)f->dmr_tg_more[i]);
        at = (int)strlen(out);
        if (at >= size - 1)
            break;
    }
    if (!out[0])
        format(out, size, "-");
}

_Static_assert(sizeof((struct settings *)0)->dv_dmr_tg_more == DVF_DMR_GROUP_MORE * sizeof(uint32_t),
               "the settings hold the whole RX group list");

/* the settings keep "any" as 0: CC, NAC and CAN one up */
void dvf_load(struct dv_filter *f, const struct settings *s)
{
    dvf_set(f, DVF_F_DMR_CC, s->dv_dmr_cc ? s->dv_dmr_cc - 1 : -1);
    dvf_set(f, DVF_F_DMR_TS, s->dv_dmr_ts);
    dvf_set(f, DVF_F_DMR_TG, s->dv_dmr_tg <= DVF_DMR_TG_MAX ? (int)s->dv_dmr_tg : 0);
    dvf_set(f, DVF_F_YSF_DGID, s->dv_ysf_dgid);
    dvf_set(f, DVF_F_P25_NAC, s->dv_p25_nac ? s->dv_p25_nac - 1 : -1);
    dvf_set(f, DVF_F_NXDN_RAN, s->dv_nxdn_ran);
    dvf_set(f, DVF_F_M17_CAN, s->dv_m17_can ? s->dv_m17_can - 1 : -1);
    for (int i = 0, n = 0; i < DVF_DMR_GROUP_MORE; i++) {   /* the group list, empty places dropped */
        uint32_t v = s->dv_dmr_tg_more[i];

        f->dmr_tg_more[i] = 0;
        if (v && v <= DVF_DMR_TG_MAX)
            f->dmr_tg_more[n++] = v;
    }
}

void dvf_store(const struct dv_filter *f, struct settings *s)
{
    s->dv_dmr_cc = (uint8_t)(f->dmr_cc < 0 ? 0 : f->dmr_cc + 1);
    s->dv_dmr_ts = (uint8_t)f->dmr_ts;
    s->dv_dmr_tg = f->dmr_tg;
    s->dv_ysf_dgid = (uint8_t)f->ysf_dgid;
    s->dv_p25_nac = (uint16_t)(f->p25_nac < 0 ? 0 : f->p25_nac + 1);
    s->dv_nxdn_ran = (uint8_t)f->nxdn_ran;
    s->dv_m17_can = (uint8_t)(f->m17_can < 0 ? 0 : f->m17_can + 1);
    for (int i = 0; i < DVF_DMR_GROUP_MORE; i++)
        s->dv_dmr_tg_more[i] = f->dmr_tg_more[i] <= DVF_DMR_TG_MAX ? f->dmr_tg_more[i] : 0;
}
