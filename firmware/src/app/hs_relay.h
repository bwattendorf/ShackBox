/* The hotspot's RF -> network relay (hs_relay.c): a call the radio's own
 * receivers hear from a handheld, passed on to the linked network with
 * the handheld's IDs. Pure: no OS, no socket; the hotspot task
 * (hotspot.c) feeds it and sends what comes out, the host tests read the
 * packets back with each protocol's parser (tests/test_hs_relay.c).
 * docs/HOTSPOT_FULL.md.
 *
 * Two parts:
 *   - the tap's ring: the voc task (where the RF modes run) puts each
 *     event of an RF call (modes/dv_call.h's begin, IDs, text, end; each
 *     voice frame the modes give the vocoder), the hotspot task takes them.
 *     One writer, one reader, no lock: the index moves after the event is
 *     written. Its memory is lent from the heap by the hotspot task.
 *   - the relay: the call's IDs gathered from those events; at its first
 *     voice frame hs_core.h's hs_route_rf and the floor decide; then the
 *     frames go out through Network Terminal's framer (nt_tx.h) with the
 *     speaker's IDs:
 *       D-STAR -> DExtra  MY1/MY2 the handheld's; RPT1 our call
 *       DMR    -> DMR     the handheld's source ID and talk group (its
 *                         destination for a private call); missing: our
 *                         DMR ID, SETUP's TG
 *       P25    -> P25     the handheld's unit ID and talk group, as DMR's;
 *                         a unit to unit call does not go (closed: hs_core.h
 *                         hs_net_voice)
 *       YSF    -> YSF     the handheld's source call
 *       M17    -> M17     the handheld's source call, to ALL
 *       cross-mode (AMBE+2: DMR, YSF, NXDN, reframed): our DMR ID and
 *                         SETUP's TG to DMR, our call to YSF (a cross-mode
 *                         call carries the operator's own registered ID)
 *       transcoded (XCODE on, another codec, hs_xcode.h; the tap gives the
 *                         frames already in the network's codec): to DMR
 *                         our DMR ID and SETUP's TG; to YSF our call; to
 *                         DExtra and M17 the handheld's call when its mode
 *                         sent one (D-STAR MY, YSF and M17 source), else
 *                         ours (a DMR, NXDN or P25 handheld has only an ID, an
 *                         FM one, hs_fm.h, nothing: always ours)
 * An encrypted DMR call (the receiver's word, call_rx.h CALL_CRYPT) goes to
 * no network, in no codec; found out during a call, the network's ends there.
 * Sending an RF call to the network is not a transmission on the air:
 * nothing here keys the radio. */
#ifndef HS_RELAY_H
#define HS_RELAY_H

#include <stdint.h>
#include "hs_core.h"
#include "nt_tx.h"

/* ------------------------------------------------------------ the tap's ring */
/* HSE_XFAIL (hs_xcode.h's tap): the call's transcoding could not start or
 * stopped; a: hs_core.h HSW_XC_MEM or HSW_XC_SLOW */
enum hs_rf_ev_type { HSE_BEGIN = 1, HSE_IDS, HSE_TEXT, HSE_FRAME, HSE_END, HSE_XFAIL };

#define HSE_DATA 12                     /* a frame (9; Codec 2 8; IMBE 11), or a text field's first 12 */

struct hs_rf_ev {
    uint8_t type;                       /* HSE_* */
    uint8_t a;                          /* BEGIN: call_rx.h CALL_*; IDS: flags; TEXT: field; FRAME: codec */
    uint8_t n;                          /* TEXT, FRAME: bytes in d */
    uint8_t pad;
    uint32_t src, dst;                  /* IDS */
    uint8_t d[HSE_DATA];
};

#define HS_RF_RING 64                   /* events: ~1 s of frames */

struct hs_rf_ring {
    struct hs_rf_ev e[HS_RF_RING];
    volatile uint32_t wr, rd;           /* put, taken, ever */
    volatile uint32_t lost;             /* full: dropped */
};

void hs_rf_ring_init(struct hs_rf_ring *r);
/* the writer: an event; 0 dropped (full) */
int hs_rf_put(struct hs_rf_ring *r, int type, int a, uint32_t src, uint32_t dst, const uint8_t *d, int n);
/* the reader: the next into @e, 1; 0 none */
int hs_rf_get(struct hs_rf_ring *r, struct hs_rf_ev *e);

/* ------------------------------------------------------------ the relay */
struct hs_rf_call {
    int8_t mode;                        /* HSM_*; -1 none */
    uint8_t group;                      /* DMR: a group call */
    uint32_t src, dst;                  /* DMR / NXDN IDs; 0 none */
    char call[12];                      /* D-STAR MY1, YSF / M17 source; "" none */
    char sfx[5];                        /* D-STAR MY2 */
    uint8_t crypt;                      /* the receiver said encrypted (call_rx.h CALL_CRYPT) */
};

enum hs_relay_state { HSRL_IDLE, HSRL_HEARD, HSRL_SENDING, HSRL_REFUSED };

struct hs_relay {
    struct nt_tx t;
    struct hs_rf_call c;
    uint8_t state;                      /* HSRL_* */
    uint8_t why;                        /* hs_core.h HSW_*: the last call's decision */
    uint8_t to_mode;                    /* HSM_* it went out in */
    uint8_t codec;                      /* hs_core.h HSC_* of the frames it sends (the network's) */
    uint8_t xcoded;                     /* 1: the call is transcoded (HSR_TRANSCODE) */
    uint32_t frame_ms;                  /* its last frame sent */
    uint32_t tap_id;                    /* the tap's number for the call (its HSE_BEGIN's src) */
    uint32_t calls, sent, refused, frames, xcoded_calls;
};

void hs_relay_init(struct hs_relay *r);
/* who we are and where the network is (hotspot.c's nt_tx_ctx, as
 * Terminal's): @me; the speaker's IDs into @out for network @net.
 * HSW_OK, or HSW_NO_ID */
int hs_relay_ctx(const struct nt_tx_ctx *me, const struct hs_rf_call *c, struct nt_tx_ctx *out);
/* an event of the tap. The first voice frame decides: @cfg, @linked, the
 * floor @fl at @now (taken for the RF side, or refused), @me, @stream
 * (any number, one a call). Frames of a call going out are sent through
 * @send; the end sends the network's end. Returns 1 when the hotspot's
 * RF side heard a call begin (a "reply" for tx_guard's tries), else 0. */
int hs_relay_event(struct hs_relay *r, const struct hs_rf_ev *e, const struct hs_cfg *cfg, int linked,
                   struct hs_floor *fl, uint32_t now, const struct nt_tx_ctx *me, uint32_t stream,
                   nt_send_fn send, void *arg);
/* the floor's time passing with the call's frames stopped (the receiver
 * lost it with no end): ended as if its end came */
void hs_relay_lost(struct hs_relay *r, struct hs_floor *fl, uint32_t now, nt_send_fn send, void *arg);

/* every tick: a call going out with no frame for HS_FLOOR_LOST_MS is ended on
 * the network and the floor let go, as if its end came. @call_on: the
 * receiver still has it (a DMR call that has to say again that it is clear):
 * then it is only heard again, and its next frame decides anew, as another
 * call to the network (give it another @stream). Returns 1 when it ended it */
int hs_relay_tick(struct hs_relay *r, struct hs_floor *fl, uint32_t now, int call_on, nt_send_fn send, void *arg);

/* the call heard, before its first voice frame decided, turned away by the
 * caller (@why HSW_*: another network's call has the channel) */
void hs_relay_refuse(struct hs_relay *r, int why);

/* The tap's word (hs_xcode.h hs_xtap_want) @want, its codec taken away
 * (HS_XTAP_ON kept) when a new transcoded call would be refused anyway:
 * no IDs to send it with (@me), or the floor @fl the network's (its call,
 * the hotspot keying, or its hang time) at @now. So the voc task lends no
 * transcoder for a call the relay will not send. */
uint32_t hs_relay_xc_want(uint32_t want, const struct nt_tx_ctx *me, struct hs_floor *fl, uint32_t now);
/* the tap's number of the call the relay refused (hs_xtap stop_id: its
 * transcoder stops), 0 none */
uint32_t hs_relay_tap_stop(const struct hs_relay *r);

#endif
