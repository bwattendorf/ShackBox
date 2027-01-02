/* The hotspot's network -> RF path (hs_air.c): a call from the network put
 * on the air to the handheld. Pure (no OS): the hotspot task (hotspot.c)
 * runs it with the real radio_tx_ask_at and tx_guard; the host tests with
 * their own (tests/test_hs_air.c). docs/HOTSPOT_FULL.md.
 *
 * It keys ONLY by asking: ops->ask(seconds, TXG_SRC_HOTSPOT, the frequency
 * and mode it checked), radio.h's radio_tx_ask_at, so radio.c refuses it
 * if the radio is elsewhere by the time it would key, and radio.c's tx_guard decides at key-up (Transmit ON, Max
 * TX Power, the band plan and the cellular block, the region, the SWR
 * trip, the watchdog, the TOT, the source's own limits: 2 min a call, 10
 * calls in a row with no RF call heard, 60 an hour). Before asking it
 * refuses by itself, in this order:
 *   HSA_ROUTE      hs_core.h hs_route_net says no (hotspot off, no network,
 *                  RF TX off, the mode not on, another codec, and LAST the
 *                  bench lock: hotspot_tx.h); route_why says which
 *   HSA_TX_OFF     SET > Function > Transmit OFF
 *   HSA_NO_FREQ    no hotspot frequency set (SETUP FREQ)
 *   HSA_NO_ID      the call or ID the TX MODE sends not set (SET > DV My
 *                  Station; me->lacks): radio.c would refuse it as well,
 *                  but only after the channel and the transcoder were taken
 *   HSA_OFF_FREQ   the radio not on it
 *   HSA_RADIO_MODE the radio not in the TX MODE
 *   HSA_RF_BUSY    an RF call being received (half duplex)
 *   HSA_TERMINAL   Network Terminal talking
 *   HSA_BUSY       another transmission on or asked for (a request
 *                  waiting is never put over)
 *   HSA_CHANNEL    somebody else on the channel, or not listened to long
 *                  enough to know (rd->chan, app/chan_clear.h; #308): an
 *                  FM station, a mode not decoded. hotspot.c waits
 *                  HS_CHAN_WAIT_MS for it to clear before it asks here
 *   HSA_FLOOR      the RF side has the channel (its call or hang time)
 *   HSA_XC_MEM     transcoded (XCODE on, another codec): no transcoder
 *                  hook, or the heap has not the room for one. The memory
 *                  is TAKEN here, in the hotspot task, before the ask
 *                  (xc_take: integer code only), so a call that can not be
 *                  transcoded never keys the radio
 * While asked or keyed it lets go (ask 0) at: the network call's end once
 * its frames are out, its frames stopping (HS_FLOOR_LOST_MS), Transmit OFF,
 * the lock shut, RF TX off or the hotspot off, the radio's mode or
 * frequency changed, and it asks no more than its TOT (and never more than
 * HS_AIR_ASK_MAX_S, under tx_guard's 120 s, so radio.c ends it before the
 * source's key-down limit cuts it). Letting go is asked at every poll until
 * the transmitter is off, and never of another's transmission. Asked and not keyed within
 * HS_AIR_REFUSED_MS: refused (ops->refused: radio.c's own reason, kept in sub).
 * hs_air_said is the last one's in words, for the page, the console and the web.
 *
 * The frames: the network's, in a ring here (the hotspot task puts, the
 * voc task takes through modes/dv_feed.h); a transcoded call's (hs_xcode.h)
 * go through the hook xc on the way out, in the voc task, a frame of the
 * network's codec in, one of the radio's out (the encoder's look-ahead
 * frame flushed at the end before letting go); a transcode the CPU guard
 * stops lets go (HSA_XC_SLOW). The transcoder's memory (xc_mem) is taken
 * by hs_air_begin and given back by the hotspot task once the call is over
 * (HSA_IDLE) and the voc task is not inside hs_air_take (voc_in: the voc
 * task marks itself in before it looks at the state; one CPU, so the
 * hotspot task seeing voc_in 0 after HSA_IDLE means the voc task will see
 * HSA_IDLE and not touch it). A stale block is given back first at the
 * next hs_air_begin, so back-to-back calls are not refused for it. The IDs of the transmission in
 * the feed: D-STAR MY the caller, RPT1 / RPT2 our call B / G; DMR the
 * caller's ID and talk group, SETUP's colour code; YSF / M17 the caller. */
#ifndef HS_AIR_H
#define HS_AIR_H

#include <stdint.h>
#include "hs_core.h"
#include "hotspot_tx.h"
#include "dv_feed.h"

#define HS_AIR_RING        32           /* frames: 640 ms */
#define HS_AIR_REFUSED_MS  1000
#define HS_CHAN_CLEAR_MS   300          /* the channel clear this long: pkt_csma.h's own, over the gaps of a voice's words in FM
                                           (its carrier stays) and DMR's 30 ms */
#define HS_CHAN_WAIT_MS    2000         /* a network call waits this long for it, its first words not sent; then not at all */
#define HS_AIR_ASK_MAX_S   115          /* under TXG_SRC_HOTSPOT's 120 s */

enum hs_air_state { HSA_IDLE, HSA_ASKED, HSA_ON, HSA_ENDING };

enum hs_air_why {
    HSA_OK,
    HSA_ROUTE, HSA_TX_OFF, HSA_NO_FREQ, HSA_OFF_FREQ, HSA_RADIO_MODE, HSA_RF_BUSY, HSA_TERMINAL, HSA_BUSY,
    HSA_FLOOR,
    HSA_REFUSED,        /* asked; tx_guard (radio.c) did not key */
    HSA_SENT,           /* the call on the air to its end */
    HSA_CUT,            /* radio.c ended it first (SWR, TOT, the limit, Transmit OFF) */
    HSA_STOPPED,        /* let go here: Transmit OFF, the lock, RF TX off, XCODE off (a transcoded call), the radio moved, the network lost */
    HSA_XC_MEM,         /* transcoding: no room for the transcoder */
    HSA_XC_SLOW,        /* transcoding: too slow (hs_xcode.h's guard) */
    HSA_NO_ID,          /* no call or ID of ours for the mode (sub: the mode) */
    HSA_DUPLEX,         /* FM OUT: a shift or a split is on (simplex only) */
    HSA_VOIP,           /* FM OUT: AllStarLink or EchoLink is on, never joined to another network */
    HSA_CHANNEL,        /* somebody on the channel, or not known to be clear */
    HSA_WHY_N
};
const char *hs_air_why_text(int why);

/* the radio and tx_guard, as hotspot.c gives them (the tests their own) */
struct hs_air_ops {
    /* radio_tx_ask_at: for this frequency and radio mode only; 0 another's
       request waits: not asked */
    int (*ask)(int seconds, int src, uint32_t hz, int radio_mode);
    int (*keyed_src)(void);             /* tx_guard_keyed_src: -1 not keyed */
    int (*tx_enabled)(void);            /* tx_guard_enabled */
    /* why radio.c did not key the last ask to transmit: TXG_*, 0 not known
       (not refused, or not looked at yet); may be 0 */
    int (*refused)(void);
};

/* the radio now */
struct hs_air_radio {
    int mode;                           /* HSM_* the radio is in; -1 not a DV mode */
    int radio_mode;                     /* its own number for it (RADIO_*) */
    uint32_t hz;
    int rf_busy;                        /* an RF call being received */
    int nt_talking;
    int other_tx;                       /* a transmission not ours on or asked for */
    int duplex;                         /* it would send elsewhere than it receives (FM OUT) */
    int voip;                           /* AllStarLink or EchoLink is on (FM OUT) */
    int chan;                           /* drivers/chan_listen.h CHAN_L_*: CHAN_L_FREE, or nothing is sent */
};

/* the network's call */
struct hs_air_call {
    char call[12];                      /* D-STAR MY1, YSF / M17 source; "" none */
    char sfx[5];
    uint32_t src, dst;                  /* DMR IDs */
    uint8_t priv;
};

/* who we are on the air */
struct hs_air_me {
    char call[9];                       /* our call (D-STAR RPT1/RPT2) */
    uint8_t cc;                         /* DMR colour code */
    uint32_t rx_hz;                     /* SETUP FREQ: 0 none */
    int tot_s;                          /* SETUP TOT */
    uint8_t lacks;                      /* HSM_BIT()s: the modes whose call or ID is not set (hs_air_lacks) */
};

struct hs_air;
#define HS_AIR_FRAME 18                 /* bytes of the longest frame taken (P25's IMBE) */
#define HS_AIR_NET_FRAME 11             /* bytes a network frame takes in the ring: IMBE's 11 (hs_refl.h) ... */
#define HS_AIR_NET_9     9              /* ... the other codecs' (AMBE+2, D-STAR; Codec 2's 8 and 1) */

/* the transcoding hook (the voc task; hs_xcode.h hs_xc_air): a frame of
 * the network's codec @in, @n bytes (HS_AIR_NET_9; IMBE HS_AIR_FRAME, its
 * error correction put back: a codec with a longer frame than given takes
 * it as lost, never reads past it; @in 0: the call's
 * end, flush) -> one of the radio's in @out (HS_AIR_FRAME bytes): its
 * length, 0 none yet, or -HSA_XC_* stopped. A new call is a new a->calls;
 * its memory is a->xc_mem. */
typedef int (*hs_air_xc_fn)(struct hs_air *a, const uint8_t *in, int n, uint8_t *out);

struct hs_air {
    volatile uint8_t state;             /* HSA_* state */
    uint8_t why, route_why;             /* the last refusal or end; HSW_* for HSA_ROUTE */
    uint8_t sub;                        /* HSA_REFUSED: radio.c's reason, TXG_* (0 not known); HSA_NO_ID: HSM_* */
    uint8_t codec, mode;                /* the frames' codec on the air; the mode on the air (HSM_*) */
    uint8_t net_ended;
    volatile uint8_t cut;               /* hs_air_cut: nothing more of this call to the transmitter */
    uint8_t net_codec;                  /* the network's frames' codec (the ring's) */
    uint8_t xc_on;                      /* 1: transcoded (net_codec -> codec) */
    volatile uint8_t xc_why;            /* the voc task: HSA_XC_* the transcoder stopped on; 0 running */
    volatile uint8_t xc_done;           /* the voc task: the flush at the end is out */
    volatile uint8_t fm_done;           /* the voc task: FM OUT's voice and call sign are out (hs_fm_out.h) */
    hs_air_xc_fn xc;                    /* the task's hook (kept by hs_air_init); 0 none */
    /* the task's (kept by hs_air_init), called in hs_air_begin before the
       ask: the memory for a transcoder @from -> @to (HSC_*), 0 no room
       (heap_room + pvPortMalloc: integer code only); and its giving back */
    void *(*xc_take)(int from, int to);
    void (*xc_give)(void *p);
    void *volatile xc_mem;              /* lent for the call (or the last one's, not given back yet) */
    uint16_t xc_pair;                   /* xc_mem's codecs, from << 8 | to (its size: hs_xc_size) */
    volatile uint8_t voc_in;            /* the voc task inside hs_air_take */
    struct dv_feed feed;
    uint8_t ring[HS_AIR_RING][HS_AIR_NET_FRAME];
    volatile uint32_t wr, rd;
    uint32_t asked_ms, frame_ms;
    uint32_t calls, keyed, refused, frames, dropped, underruns, xcoded, xc_refused;
};

void hs_air_init(struct hs_air *a);
/* the last refusal or end in words, radio.c's own reason with it (a text
 * that stays; English): "no P25 ID (SET > DV My Station)". @guard:
 * tx_guard_why_text(a->sub), said for HSA_REFUSED */
const char *hs_air_said(const struct hs_air *a, const char *guard);
/* the modes (HSM_BIT()s) with nothing to send as ours: SET > DV My Station's
 * MY CALL for D-STAR, YSF and M17, else the mode's ID; as app/menu_ui.c
 * menu_ui_tx_missing, which radio.c asks */
uint8_t hs_air_lacks(const char *my_call, uint32_t dmr, uint32_t nxdn, uint32_t p25);
/* a network call begins (its mode: the network's): HSA_OK asked, else why not */
int hs_air_begin(struct hs_air *a, const struct hs_cfg *cfg, const struct hs_air_radio *rd, const struct hs_air_me *me,
                 struct hs_floor *fl, const struct hs_air_call *c, const struct hs_air_ops *ops, uint32_t now);
/* the call was over while it waited for a clear channel: not sent, and why */
void hs_air_not_clear(struct hs_air *a);
/* a frame of it, due now (the jitter buffer's pace) */
void hs_air_frame(struct hs_air *a, const uint8_t *f, struct hs_floor *fl, uint32_t now);
/* its end from the network */
void hs_air_end(struct hs_air *a);
/* the call is not to be heard after all (it is encrypted): from now on not
 * one frame of it is given to the transmitter, waiting here or in the
 * transcoder, and the next hs_air_poll lets go */
void hs_air_cut(struct hs_air *a);
/* every tick: keyed, refused, ended, let go */
void hs_air_poll(struct hs_air *a, const struct hs_cfg *cfg, const struct hs_air_radio *rd, const struct hs_air_me *me,
                 struct hs_floor *fl, const struct hs_air_ops *ops, uint32_t now);
/* 1 while asked or on the air (the speaker then plays nothing of it) */
int hs_air_busy(const struct hs_air *a);
/* 1 if a D-STAR transmission by tx_guard source @src carries the
 * hotspot's own header (RPT1/RPT2 its call, modules B and G, set in
 * hs_air_begin), not the operator's DR route: only TXG_SRC_HOTSPOT. So
 * D-STAR's DR route check (app/dr_ui.c dr_ui_tx_missing, radio.c's
 * radio_tx_check) is not asked of it; every other check holds (#109 A6) */
int hs_air_own_header(int src);
/* the voc task, through the feed: the next frame of @codec into @f
 * (HS_AIR_FRAME bytes; HSC_PCM, FM OUT's, 320: hs_fm_out.c), 1; 0 none */
int hs_air_take(struct hs_air *a, int codec, uint8_t *f);

/* the bench lock: hotspot_tx.h hotspot_tx_unlocked(), hotspot_tx_unlock() */

#endif
