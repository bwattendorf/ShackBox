/* A memory channel's extras to and from the radio (memory.h struct mem_ch;
 * MEMEXT.CSV): its repeater shift or split, tone/squelch, FM-N width and
 * D-STAR route, the way the
 * operator would set them by hand. The receive side and the settings only,
 * never the keying (tx_guard still decides at a key-up). For the MEMORY
 * page and the microphone's V/M key. */
#ifndef MEM_EXTRA_H
#define MEM_EXTRA_H

#include "dr.h"
#include "memory.h"
#include "tone_sql.h"

/* what V/M puts back when it returns to the VFO */
struct mem_extra_vfo {
    int dir, by_hand;                   /* duplex_get(), duplex_by_hand() */
    int band;                           /* the memory's band, its offset was changed; -1 none */
    uint32_t offset;                    /* that band's before */
    struct tone_cfg tone;
    int fm_filter;                      /* FM's filter before; -1 not on FM */
    int split;                          /* SPLIT, and its frequency */
    uint32_t split_hz;
    char ur[8], r1[8], r2[8];           /* D-STAR's route as the settings hold it, */
    struct dr_access access;            /* and the repeater chosen */
};

/* @c's extras to the radio, after radio_request() (off a code plug channel
 * first: cp_tune_leave, or its own settings would go over them). SPLIT goes
 * off when the channel has none. -1: the channel's offset
 * is not one the radio can set; its shift is then left out (0 otherwise) */
int mem_extra_apply(const struct mem_ch *c);
/* 1 while the radio transmits: a shift or split is not for a transmission
 * under way, so neither a channel nor a repeater is tuned to then */
int mem_extra_busy(void);
/* the shift, tone and width the radio is using now into @c (its hz and mode
 * set), to store with it: Auto Repeater's shift too, so it is recalled the same */
void mem_extra_capture(struct mem_ch *c);
/* the VFO's, before @c is recalled over it; and back */
void mem_extra_vfo_save(struct mem_extra_vfo *v, const struct mem_ch *c);
void mem_extra_vfo_back(const struct mem_extra_vfo *v);
/* before _back: what the operator changed by hand since @c's extras went in
 * is his. @put: _save again, right after that; every field that is not so now
 * goes into @v as it is now */
void mem_extra_vfo_keep(struct mem_extra_vfo *v, const struct mem_extra_vfo *put, const struct mem_ch *c);

#endif
