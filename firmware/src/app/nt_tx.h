/* Network Terminal mode's transmit framing (nt_tx.c): the operator's
 * encoded voice frames (one every 20 ms, from the microphone through the
 * network's own encoder) into the network's packets, sent through a
 * callback. No OS, no socket: the hotspot task (hotspot.c) sends what
 * comes out, the host tests read it back with each protocol's own parser
 * (tests/test_nt_tx.c, test_nt_net.c). docs/NET_TERMINAL.md.
 *
 * The framing is hs_frame.h's (the radio's own layer 2 for each mode) and
 * the packets each protocol's builders (dextra.h dsvt_*, hbp.h hbp_dmrd,
 * ysfnet.h ysfn_data, m17net.h m17n_stream), from the published
 * descriptions docs/PROVENANCE.md names:
 *   DExtra  a DSVT header (RPT2 the reflector and module, RPT1 our call
 *           with DEXTRA_LOCAL_MOD, UR CQCQCQ, MY our call), then a DSVT
 *           voice packet each frame (counter 0..20, slow data), the last
 *           with DSVT_LAST;
 *   DMR     a DMRD voice LC header (data sync, data type 1), a voice
 *           burst each 3 frames (A with the voice sync), the terminator
 *           with LC (data type 2); slot, source, talk group, our
 *           repeater ID, one stream ID a talk, the packet counter;
 *   YSF     a YSFD header frame, a V/D mode 2 frame each 5 frames, the
 *           terminator frame with the end bit;
 *   M17     a stream packet each 2 frames (Codec 2 3200), the last with
 *           M17N_LAST;
 *   P25     (the relay only, and closed: hs_core.h hs_net_voice) the start
 *           record, a voice record each frame (18 a superframe), the end
 *           byte, all made by the library (shackbox_hsnet.h sbx_p25_build).
 * Nothing is sent until the first frame (a PTT too short to give one
 * sends nothing at all). Each packet that carries the stream's last-frame
 * flag (DExtra, M17) is held back one frame so the flag can be set. */
#ifndef NT_TX_H
#define NT_TX_H

#include <stdint.h>
#include "hs_frame.h"

#define NT_PKT_MAX 160                  /* the longest sent: YSFD, 155 */

struct nt_tx_ctx {
    uint8_t net;                        /* hs_core.h HSN_DEXTRA, HSN_DMR, HSN_YSF, HSN_M17 */
    char call[12];                      /* our call sign */
    char ref[7];                        /* DExtra: "XRF012" */
    char mod;                           /* DExtra: its module 'A'..'Z' */
    uint32_t src, dst, rptr;            /* DMR (P25: the first two): our DMR ID, the talk group, our repeater (hotspot) ID */
    uint8_t slot, cc;                   /* DMR: 1 or 2; colour code */
    char dst_call[11];                  /* YSF / M17: the destination, "" ALL */
    /* the speaker, when it is not us (an RF call the hotspot relays,
       hs_relay.h): D-STAR MY1 and MY2 (RPT1 stays our call), the YSF and
       M17 source; "" (Terminal): our call */
    char my[12];
    char my2[5];
    uint8_t priv;                       /* DMR: 1 a private call to dst (a relayed handheld's); 0 the talk group */
};

typedef void (*nt_send_fn)(void *arg, const uint8_t *p, int n);

struct nt_tx {
    struct nt_tx_ctx x;
    uint32_t stream;                    /* this talk's stream ID */
    uint8_t started;                    /* the start sent */
    uint8_t dead;                       /* DExtra: no header could be made (call, reflector): nothing sent */
    uint8_t seq;                        /* DMR packet counter; YSF frame counter */
    uint8_t have_pend;                  /* DExtra / M17: a packet's content held back */
    uint8_t pend[16];
    uint16_t pend_fn;
    union {
        struct hs_dmr_tx d;
        struct hs_ysf_tx y;
        struct hs_m17_tx m;
        struct hs_dstar_tx s;
    } f;
    uint8_t buf[HS_YSF_FRAME];          /* a burst or a frame being made */
    uint8_t buf2[HS_YSF_FRAME];
    uint8_t pkt[NT_PKT_MAX];
    uint32_t frames, packets;
};

/* what makes P25's packets (sbx_p25_build), set by hs_net_init; 0: none
 * go (the host tests of this file alone do not link the library) */
extern int (*nt_tx_p25_build)(int slot, const uint8_t *voice, uint32_t source, uint32_t tg, uint8_t *out, int cap);

/* a talk to @x's network, stream ID @stream (any number: each protocol
 * takes the bits it has) */
void nt_tx_begin(struct nt_tx *t, const struct nt_tx_ctx *x, uint32_t stream);
/* a voice frame (9 bytes; Codec 2 8; IMBE 11, hs_refl.h): the packets it completes sent */
void nt_tx_frame(struct nt_tx *t, const uint8_t *f, nt_send_fn send, void *arg);
/* the talk's end: what is held, padded, and the end sent */
void nt_tx_end(struct nt_tx *t, nt_send_fn send, void *arg);

#endif
