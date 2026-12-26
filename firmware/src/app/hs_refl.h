/* A P25 or NXDN reflector's call as the hotspot takes it (hs_refl.c): from
 * what the library read in each datagram (shackbox_hsnet.h sbx_hsn_event)
 * to a call with a name and voice frames. No OS, no socket, no vocoder run;
 * hs_net.c and the host tests call it.
 *
 * A P25 stream names its talker only in its fifth voice record (and a call
 * joined in the middle up to a whole superframe later), so a call's first
 * frames are held until the name is there: then the call begins with it,
 * and its held frames play at once. That costs no delay on a call heard
 * from its start (the jitter buffer waits longer than that anyway).
 *
 * Encrypted or not: a P25 frame is given to be heard or sent on ONLY after
 * the stream itself said the voice is clear (its algorithm record, once a
 * superframe, says 0x80; the service options can say "encrypted" but never
 * "clear"). Until then the frames are held, the last superframe of them;
 * said clear, they play; encrypted, or over first, not one does and the
 * call only shows who is talking. A stream that may be another one (a jump,
 * a hole) has to say it again.
 *
 * IMBE between the network and the radio: a reflector's frame is the 88
 * parameter bits alone (11 bytes), the radio's vocoder and transmitter take
 * the frame with its error correction (18 bytes, call_rx.h's codec 3). It
 * is kept as 11 in the buffers and made into 18 where it is used. */
#ifndef HS_REFL_H
#define HS_REFL_H

#include <stdint.h>
#include "shackbox_hsnet.h"

#define HS_IMBE_BITS 11                 /* bytes of an IMBE frame without error correction */
#define HS_IMBE_AIR  18                 /* ... with it */
void hs_imbe_unpack(const uint8_t in[HS_IMBE_BITS], uint8_t out[HS_IMBE_AIR]);
/* errors up to the code's strength corrected; 0, or -1 a frame too damaged:
 * IMBE's silence instead */
int hs_imbe_pack(const uint8_t in[HS_IMBE_AIR], uint8_t out[HS_IMBE_BITS]);

#define HS_RG_HOLD    18                /* frames held for the name: one superframe */
#define HS_RG_HOLD_MS 400

struct hs_rgate {
    uint32_t src, dst;                  /* as read so far; 0 not yet */
    int8_t crypt;                       /* 1 encrypted (to the call's end), 0 the stream said clear, -1 not said */
    uint8_t group;
    uint8_t bits;                       /* a held frame's: 88, 49, 72 */
    uint8_t n;                          /* frames held */
    uint8_t f[HS_RG_HOLD][SBX_HSN_VOICE_BYTES];
    uint8_t seen;                       /* datagrams since the reset (to 255) */
    int8_t next;                        /* the superframe place due, -1 any */
    uint8_t late;                       /* frames dropped in a row */
    uint8_t run;                        /* frames in their place since the stream (perhaps) became another (to 255) */
    uint32_t first_ms;
    uint32_t dropped;                   /* late or doubled frames, counted on */
};
void hs_rg_reset(struct hs_rgate *g);

enum hs_rg_do {
    HSRG_WAIT,                          /* held: not a call yet */
    HSRG_BEGIN,                         /* the call begins now, with the held frames (P25: only once .crypt is 0; else it is shown, no more) */
    HSRG_NONE                           /* an end with nothing before it: no call */
};
/* a datagram while no call is on */
enum hs_rg_do hs_rg_hold(struct hs_rgate *g, const struct sbx_hsn_event *ev, uint32_t now);
/* the time passing while no call is on: 1 what is held begins without a name */
int hs_rg_due(const struct hs_rgate *g, uint32_t now);
/* a datagram of the call on: its IDs taken; the voice frames of @ev, 0 for
 * a doubled or late one. To be played only when hs_rg_clear */
int hs_rg_voice(struct hs_rgate *g, const struct sbx_hsn_event *ev);
#define HS_RG_GAP_MS 200
/* before hs_rg_voice: @gap_ms since the call's last datagram. After a hole
 * a stream that goes on at another place may be another talker's: what the
 * last one said about encryption counts no more */
void hs_rg_gap(struct hs_rgate *g, const struct sbx_hsn_event *ev, uint32_t gap_ms);
/* a P25 call's @n frames of @ev (hs_rg_voice's word) held until it says
 * whether they are clear: the last HS_RG_HOLD */
void hs_rg_keep(struct hs_rgate *g, const struct sbx_hsn_event *ev, int n);

#endif
