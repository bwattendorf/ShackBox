/* A memory channel's extras to and from the radio. See mem_extra.h. */
#include "radio.h"
#include "duplex.h"
#include "dr.h"
#include "dv_cs.h"
#include <string.h>
#include "settings.h"
#include "tx_guard.h"
#include "txfreq.h"
#include "mem_extra.h"

/* the shift goes to FM and the digital voice modes (duplex.h), the tone and
 * the width to FM; nothing to the others */
#define mode_fm(m) ((m) == RADIO_FM)
#define mode_shift(m) (mode_fm(m) || RADIO_MODE_DV(m))

/* SPLIT and D-STAR's route in the settings, at once */
struct put {
    const struct mem_ch *c;             /* its route; 0 @v's */
    const struct mem_extra_vfo *v;
};

static void put_cs(char to[8], const char *v)
{
    for (int i = 0, end = 0; i < 8; i++) {
        end |= !v[i];
        to[i] = end ? 0 : v[i];
    }
}

static int put_set(struct settings *s, void *arg)
{
    const struct put *p = arg;

    txfreq_store(s);
    if (p->v) {
        memcpy(s->dv_ur, p->v->ur, 8);
        memcpy(s->dv_r1, p->v->r1, 8);
        memcpy(s->dv_r2, p->v->r2, 8);
    } else if (p->c->mode == RADIO_DV && p->c->ur[0]) {
        put_cs(s->dv_ur, p->c->ur);
        put_cs(s->dv_r1, p->c->r1);
        put_cs(s->dv_r2, p->c->r2);
    }
    return 1;
}

int mem_extra_busy(void)
{
    return radio_tx.on;
}

int mem_extra_apply(const struct mem_ch *c)
{
    struct put p = { .c = c };
    int r = 0, band = duplex_band(c->hz), split = c->dup == MEM_DUP_SPLIT;

    /* SPLIT is the channel's, on or off: never the last one's frequency */
    txfreq_set_split(0);
    if (split) {
        if (txfreq_set_split_hz(c->offset))
            r = -1;
        else
            txfreq_set_split(1);
    }
    if (mode_shift(c->mode)) {
        if (c->dup == MEM_DUP_SIMPLEX || split) {
            duplex_clear();             /* a pick, not "simplex by hand": Auto Repeater goes on */
        } else if (band < 0 || duplex_set_offset(band, c->offset)) {    /* 0: the band's default */
            duplex_clear();             /* never with the last channel's offset */
            r = -1;
        } else {
            duplex_set(c->dup);         /* MEM_DUP_* are DUP_* */
        }
    }
    if (mode_fm(c->mode)) {
        /* the tone or code it does not use stays the operator's */
        radio_tone.mode = c->tmode;
        if (c->tmode == TONE_TONE || c->tmode == TONE_TSQL)
            radio_tone.ctcss = c->ctcss;
        if (c->tmode == TONE_DTCS) {
            radio_tone.dcs = c->dcs;
            radio_tone.dcs_inv = c->dcs_inv;
        }
        if (radio_filter_count(RADIO_FM) >= 2)
            radio_want_filter = c->narrow ? 1 : 0;
    }
    settings_update(put_set, &p);
    if (c->mode == RADIO_DV && c->ur[0] && c->r1[0]) {
        /* chosen, as the DR page chooses it, with where it listens: a
         * repeater with its input elsewhere is refused at a key-up (dr.h) */
        int dir = duplex_dir_at(c->mode, c->hz, 0);
        int32_t by = (int32_t)duplex_offset_at(c->hz);

        dr_access_set(c->r1, c->hz, split ? (int32_t)(c->offset - c->hz) : dir == DUP_MINUS ? -by : dir == DUP_PLUS ? by : 0);
    }
    return r;
}

void mem_extra_capture(struct mem_ch *c)
{
    int fm = mode_fm(c->mode), dir = mode_shift(c->mode) ? duplex_dir_at(c->mode, c->hz, 0) : DUP_SIMPLEX;

    c->dup = (uint8_t)dir;
    c->offset = dir != DUP_SIMPLEX ? duplex_offset_at(c->hz) : 0;
    c->tmode = (uint8_t)(fm ? radio_tone.mode : TONE_OFF);
    c->ctcss = (uint8_t)(fm ? radio_tone.ctcss : 0);
    c->dcs = (uint16_t)(fm ? radio_tone.dcs : 0);
    c->dcs_inv = (uint8_t)(fm ? radio_tone.dcs_inv : 0);
    c->narrow = fm && radio_filter_count(RADIO_FM) >= 2 && radio.filter >= 1;
    c->ext_keep = 0;                    /* re-stored: a fresh MEMEXT line */
    if (txfreq_split() && txfreq_split_hz() &&      /* SPLIT, where it would transmit from here */
        (tx_guard_band_of(txfreq_split_hz(), txfreq_split_hz()) == tx_guard_band_of(c->hz, c->hz) ||
         tx_guard_same_band(c->hz, txfreq_split_hz()) ||
         txfreq_cross(c->hz, txfreq_split_hz()))) {
        c->dup = MEM_DUP_SPLIT;
        c->offset = txfreq_split_hz();
    }
    memset(c->ur, 0, sizeof c->ur);
    memset(c->r1, 0, sizeof c->r1);
    memset(c->r2, 0, sizeof c->r2);
    if (c->mode == RADIO_DV) {          /* MENU > DV > CS's route */
        struct settings s;

        settings_get(&s);
        dv_cs_field(s.dv_ur, 8, c->ur);
        dv_cs_field(s.dv_r1, 8, c->r1);
        dv_cs_field(s.dv_r2, 8, c->r2);
        if (!c->ur[0])
            dv_cs_take(DV_CS_UR, "CQCQCQ", c->ur);
        if (dv_cs_pair(c->r1, c->r2))
            c->r2[0] = 0;               /* as the header leaves it out (dv_cs_header) */
    }
}

void mem_extra_vfo_save(struct mem_extra_vfo *v, const struct mem_ch *c)
{
    struct settings s;

    settings_get(&s);
    memcpy(v->ur, s.dv_ur, 8);
    memcpy(v->r1, s.dv_r1, 8);
    memcpy(v->r2, s.dv_r2, 8);
    dr_access_get(&v->access);
    v->split = txfreq_split();
    v->split_hz = txfreq_split_hz();
    v->dir = duplex_get();
    v->by_hand = duplex_by_hand();
    v->band = mode_shift(c->mode) ? duplex_band(c->hz) : -1;
    v->offset = v->band >= 0 ? duplex_offset(v->band) : 0;
    v->tone = radio_tone;
    v->fm_filter = mode_fm(radio.mode) ? radio.filter : -1;
}

void mem_extra_vfo_back(const struct mem_extra_vfo *v)
{
    struct put p = { .v = v };

    txfreq_set_split(0);
    if (v->split_hz)
        txfreq_set_split_hz(v->split_hz);
    txfreq_set_split(v->split && v->split_hz);
    settings_update(put_set, &p);
    dr_access_put(&v->access);
    if (v->band >= 0)
        duplex_set_offset(v->band, v->offset);
    if (v->dir != DUP_SIMPLEX || v->by_hand)
        duplex_set(v->dir);
    else
        duplex_clear();
    radio_tone = v->tone;
    if (v->fm_filter >= 0)
        radio_want_filter = v->fm_filter;
}

void mem_extra_vfo_keep(struct mem_extra_vfo *v, const struct mem_extra_vfo *put, const struct mem_ch *c)
{
    struct mem_extra_vfo now;

    mem_extra_vfo_save(&now, c);
    if (now.dir != put->dir || now.by_hand != put->by_hand) {
        v->dir = now.dir;
        v->by_hand = now.by_hand;
    }
    if (now.offset != put->offset)
        v->offset = now.offset;
    if (now.split != put->split || now.split_hz != put->split_hz) {
        v->split = now.split;
        v->split_hz = now.split_hz;
    }
    if (now.tone.mode != put->tone.mode)
        v->tone.mode = now.tone.mode;
    if (now.tone.ctcss != put->tone.ctcss)
        v->tone.ctcss = now.tone.ctcss;
    if (now.tone.dcs != put->tone.dcs || now.tone.dcs_inv != put->tone.dcs_inv) {
        v->tone.dcs = now.tone.dcs;
        v->tone.dcs_inv = now.tone.dcs_inv;
    }
    if (memcmp(now.ur, put->ur, 8))
        memcpy(v->ur, now.ur, 8);
    if (memcmp(now.r1, put->r1, 8))
        memcpy(v->r1, now.r1, 8);
    if (memcmp(now.r2, put->r2, 8))
        memcpy(v->r2, now.r2, 8);
    if (now.access.set != put->access.set || now.access.out_hz != put->access.out_hz ||
        now.access.offset_hz != put->access.offset_hz || memcmp(now.access.rpt1, put->access.rpt1, sizeof now.access.rpt1))
        v->access = now.access;
    if (v->fm_filter >= 0 && mode_fm(c->mode) && now.fm_filter >= 0 && now.fm_filter != (c->narrow ? 1 : 0))
        v->fm_filter = now.fm_filter;   /* (the one asked for is not in yet at _save) */
}
