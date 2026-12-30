/* The hotspot's FM side (hs_fm.c): a plain FM handheld's voice to the linked
 * digital network, an "analog bridge". docs/HOTSPOT.md "FM".
 *
 * An FM call has no begin, no end and no name: the tone squelch makes them.
 * It opens: a call begins (after HS_FM_OPEN_MS, with the sound from a little
 * before); it closes: the call ends (after HS_FM_HANG_MS). What comes out are
 * the events of any RF call (hs_relay.h HSE_*, mode HS_CALL_FM), its frames
 * 20 ms of sound (HSC_PCM), which the tap's transcoder (hs_xcode.h) turns
 * into the network's codec. So everything after it is as for a D-STAR or DMR
 * handheld: RELAY, XCODE, the floor, our own call and ID to the network.
 *
 * What an open FM squelch may hear is not only the operator's handheld, and
 * a network is no place for a weather station or a repeater's traffic. So
 * nothing goes unless ALL of hs_fm_why's conditions hold: FM IN is ON, RF
 * MODE is FIXED, the radio is in FM on SETUP's own FREQ, simplex, and its
 * tone squelch is TSQL or DTCS. A talk is HS_FM_TALK_MS at most; the next
 * one only after the squelch closed.
 *
 * NOTHING HERE KEYS THE TRANSMITTER, and nothing from the network comes back
 * this way.
 *
 * hs_fm_sample: any one task (the radio's), integers only. hs_fm_run: the voc
 * task (floating point). Pure: tests/test_hs_fm.c. */
#ifndef HS_FM_H
#define HS_FM_H

#include <stdint.h>
#include "hs_core.h"

#define HS_FM_N       160               /* samples a frame, 8 kHz (hs_xcode.h HS_XC_N) */
#define HS_FM_RING    4096              /* 256 ms at 16 kHz */
#define HS_FM_PRE     2400              /* 150 ms: the sound kept from before a call */
#define HS_FM_OPEN_MS 60                /* open this long: a call (the tone gate took its 150 ms before) */
#define HS_FM_HANG_MS 300               /* closed this long: its end (a flutter does not cut it) */
#define HS_FM_TALK_MS 180000u           /* a talk at most */
#define HS_FM_DRY_MS  500u              /* no sound from the receiver that long: its end */

enum hs_fm_why {
    HFM_OK,
    HFM_OFF,            /* FM IN off */
    HFM_LINK_OFF,       /* the hotspot (LINK) off */
    HFM_AUTO,           /* RF MODE is AUTO: it would leave FM */
    HFM_NOT_FM,         /* the radio is not in FM */
    HFM_NO_FREQ,        /* no FREQ in SETUP */
    HFM_OFF_FREQ,       /* the radio is not on it */
    HFM_DUPLEX,         /* a shift or a split: not a simplex hotspot */
    HFM_NO_TONE,        /* the tone squelch is not on */
    HFM_VOIP,           /* AllStarLink or EchoLink is on: never joined to another network */
    HFM_KEYED,          /* the radio transmits */
    HFM_N
};

/* the radio now, and the hotspot's settings (the hotspot task looks) */
struct hs_fm_in {
    int on;                             /* FM IN */
    int link;                           /* the hotspot (LINK) on */
    int rf_auto;                        /* RF MODE AUTO */
    uint32_t set_hz;                    /* SETUP's FREQ, 0 none */
    uint32_t hz, tx_hz;                 /* where it receives, where it would send */
    int fm;                             /* it is in FM */
    int tone_sql;                       /* TSQL or DTCS */
    int keyed;                          /* transmitting, or about to */
    int voip;                           /* AllStarLink or EchoLink is on */
};
int hs_fm_why(const struct hs_fm_in *in);
const char *hs_fm_why_text(int why);

enum hs_fm_state { HFS_IDLE, HFS_OPENING, HFS_TALK, HFS_LONG };

struct hs_fm {
    int16_t x[HS_FM_RING];              /* 16 kHz */
    volatile uint32_t wr;
    uint32_t rd, from;                  /* from: nothing before it is this time's */
    volatile uint8_t state;             /* HFS_* */
    uint32_t begin_ms, open_ms, sound_ms;
    float z[5][2];                      /* the filters */
    int16_t f[HS_FM_N];
    int n;
    uint32_t calls, too_long, frames, lost;
};
typedef int (*hs_fm_put_fn)(void *arg, int type, int a, uint32_t src, uint32_t dst, const uint8_t *d, int n);
void hs_fm_init(struct hs_fm *h);
/* a sample of the receive audio, 16 kHz */
void hs_fm_sample(struct hs_fm *h, int16_t s);
/* every pass of the voc task: the call's events through @put. @ok: hs_fm_why
 * said HFM_OK and nothing keys; @open: the squelch, the tone's with it */
void hs_fm_run(struct hs_fm *h, int ok, int open, uint32_t now_ms, hs_fm_put_fn put, void *arg);

#endif
