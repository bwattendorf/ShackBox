/* AWARDS.BIN's engine core: award counts and the ADIF export, over the
 * tracker in caller-lent memory and a kept copy of the main log's text.
 * Pure wrapping of shackbox_awards.h and shackbox_logsync.h, so the host
 * test (tests/test_awards_app.c) exercises it with no card and no radio.
 * The log is only read here; nothing is written and nothing can transmit. */
#include "awards_work.h"

#include <string.h>

#include "qso_resolve.h"
#include "shackbox_logj.h"

static void *work;                      /* the tracker, lent by the card driver */
static struct qso_seen seen;            /* the cross-file "count once" set */
static int have_table;
static uint32_t table_entities;
static const uint8_t *log_text;         /* the main log's ADIF, kept for the export */
static uint32_t log_len;

uint32_t aw_core_work_size(void)
{
    return sbx_awards_work_size();
}

int aw_core_reset(void *mem, uint32_t len)
{
    work = 0;
    have_table = 0;
    table_entities = 0;
    log_text = 0;
    log_len = 0;
    qso_seen_reset(&seen, 0, 0);         /* deduping off until dedup_reset */
    if (!mem || sbx_awards_work_init(mem, len))
        return -1;
    work = mem;
    return 0;
}

void aw_core_set_log(const uint8_t *text, uint32_t len)
{
    log_text = len ? text : 0;
    log_len = text ? len : 0;
}

uint32_t aw_core_table_size(const uint8_t *cty, uint32_t cty_len, int exact)
{
    return sbx_awards_cty_size(cty, cty_len, exact);
}

int aw_core_table_load(const uint8_t *cty, uint32_t cty_len, int exact, void *mem,
                       uint32_t mem_len, uint32_t *err_line, int *err_kind)
{
    int n;

    have_table = 0;
    table_entities = 0;
    if (!work)
        return SBX_AWARDS_BAD_WORK;
    n = sbx_awards_cty_load(work, cty, cty_len, exact, mem, mem_len, err_line, err_kind);
    if (n >= 0) {
        have_table = 1;
        table_entities = (uint32_t)n;
    }
    return n;
}

int aw_core_have_table(void)
{
    return have_table;
}

uint32_t aw_core_table_entities(void)
{
    return table_entities;
}

uint32_t aw_core_feed(const uint8_t *text, uint32_t len)
{
    if (!work || !text || !len)
        return 0;
    return sbx_awards_add_adif(work, text, len);
}

void aw_core_dedup_reset(uint32_t *mem, uint32_t words)
{
    qso_seen_reset(&seen, mem, words);
}

/* the signature ((call, band, mode group, UTC day), the entry card's dupe
 * key) of one parsed record; 0 when it has no call (then never deduped) */
struct sig_cap {
    uint32_t sig;
    int have;
};

static void sig_cb(const struct sbx_logj_entry *e, void *user)
{
    struct sig_cap *c = user;
    uint32_t sig;

    c->have = 1;
    if (!e->call || !e->call[0]) {
        c->sig = 0;                     /* no call: cannot key, do not dedup */
        return;
    }
    sig = sbx_logj_call_hash32(e->call);
    sig = sig * 16777619u ^ e->date;
    sig = sig * 16777619u ^ (uint32_t)(e->freq_hz ? sbx_logj_band_id(e->freq_hz) : 255);
    sig = sig * 16777619u ^ (uint32_t)(sbx_logj_mode_class(e->mode, e->submode) & 0xff);
    c->sig = sig ? sig : 1;             /* 0 means "no call"; a real 0 -> 1 */
}

static uint32_t rec_sig(const uint8_t *rec, uint32_t n)
{
    struct sig_cap c = { 0, 0 };
    uint8_t line[600];

    sbx_logj_read(rec, n, line, sizeof line, 0, sig_cb, &c, 0);
    return c.have ? c.sig : 0;
}

uint32_t aw_core_feed_once(const uint8_t *text, uint32_t len)
{
    uint32_t s = 0, fed = 0;

    if (!work || !text || !len)
        return 0;
    while (s < len) {
        uint32_t e = qso_rec_end(text, len, s);
        if (!e)
            break;
        uint32_t sig = rec_sig(&text[s], e - s);
        if (!sig || qso_seen_add(&seen, sig))   /* unkeyable, or new */
            fed += sbx_awards_add_adif(work, &text[s], e - s);
        s = e;
    }
    return fed;
}

void aw_core_totals(uint32_t *counted, uint32_t *skipped, uint32_t *overflow)
{
    uint32_t c = 0, s = 0, o = 0;

    if (work)
        o = sbx_awards_totals(work, &c, &s);
    if (counted)
        *counted = c;
    if (skipped)
        *skipped = s;
    if (overflow)
        *overflow = o;
}

uint32_t aw_core_count(uint32_t award, uint32_t slot, int confirmed)
{
    return work ? sbx_awards_count(work, award, slot, confirmed) : 0;
}

uint32_t aw_core_goal(uint32_t award, uint32_t slot)
{
    return sbx_awards_goal(award, slot);
}

uint32_t aw_core_dxcc_count(uint32_t slot, int confirmed, int deleted)
{
    return work ? sbx_awards_dxcc_count(work, slot, confirmed, deleted) : 0;
}

int aw_core_needed(uint32_t award, uint32_t slot, int confirmed, uint32_t n, char *out,
                   uint32_t cap)
{
    if (!work || !out || !cap)
        return 0;
    out[0] = 0;
    if (award == SBX_AWARD_DXCC) {
        /* the shipped enumeration, so no prefix table is needed */
        uint32_t code = sbx_awards_dxcc_needed(work, slot, confirmed, n);
        if (!code)
            return 0;
        if (sbx_awards_dxcc_name(code, out, cap) < 0) {
            /* a code with no name: show the number */
            if (cap >= 8) {
                out[0] = '#';
                uint32_t v = code, i = 1;
                char d[6];
                int k = 0;
                do {
                    d[k++] = (char)('0' + v % 10);
                    v /= 10;
                } while (v && k < (int)sizeof d);
                while (k && i + 1 < cap)
                    out[i++] = d[--k];
                out[i] = 0;
            }
        }
        return 1;
    }
    if (award == SBX_AWARD_WAS || award == SBX_AWARD_WAZ)
        return sbx_awards_needed(work, award, slot, confirmed, n, out, cap) >= 0;
    return 0;
}

uint32_t aw_core_to_export(uint32_t since, uint8_t *scratch, uint32_t cap)
{
    sbx_logsync_exported res;

    if (!log_text || !log_len || !scratch || !cap)
        return 0;
    memset(&res, 0, sizeof res);
    /* One pass: the records that fit plus those still remaining is the
     * whole count above the marker (the buffer holds at least one record). */
    if (sbx_logsync_export_adif(log_text, log_len, since, scratch, cap, &res) < 0)
        return 0;
    return res.records + res.remaining;
}

int aw_core_export(uint32_t since, uint8_t *out, uint32_t cap, uint32_t *through,
                   uint32_t *remaining, uint32_t *bytes, int *err)
{
    sbx_logsync_exported res;
    int r;

    if (through)
        *through = since;
    if (remaining)
        *remaining = 0;
    if (bytes)
        *bytes = 0;
    if (err)
        *err = 0;
    if (!log_text || !log_len)
        return 0;
    memset(&res, 0, sizeof res);
    r = sbx_logsync_export_adif(log_text, log_len, since, out, cap, &res);
    if (r < 0) {
        if (err)
            *err = r;
        return -1;
    }
    if (through)
        *through = res.through;
    if (remaining)
        *remaining = res.remaining;
    if (bytes)
        *bytes = res.bytes;
    return (int)res.records;
}
