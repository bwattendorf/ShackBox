/* A memory channel's extras to and from the radio. See mem_extra.h. */
#include "radio.h"
#include "duplex.h"
#include "mem_extra.h"

/* the shift goes to FM and the digital voice modes (duplex.h), the tone and
 * the width to FM; nothing to the others */
#define mode_fm(m) ((m) == RADIO_FM)
#define mode_shift(m) (mode_fm(m) || RADIO_MODE_DV(m))

int mem_extra_apply(const struct mem_ch *c)
{
    int r = 0, band = duplex_band(c->hz);

    if (mode_shift(c->mode)) {
        if (c->dup == MEM_DUP_SIMPLEX) {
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
}

void mem_extra_vfo_save(struct mem_extra_vfo *v, const struct mem_ch *c)
{
    v->dir = duplex_get();
    v->by_hand = duplex_by_hand();
    v->band = mode_shift(c->mode) ? duplex_band(c->hz) : -1;
    v->offset = v->band >= 0 ? duplex_offset(v->band) : 0;
    v->tone = radio_tone;
    v->fm_filter = mode_fm(radio.mode) ? radio.filter : -1;
}

void mem_extra_vfo_back(const struct mem_extra_vfo *v)
{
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
