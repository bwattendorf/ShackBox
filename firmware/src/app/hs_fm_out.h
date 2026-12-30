/* The hotspot's FM OUT (hs_fm_out.c): a network call's voice on the air in
 * plain FM, for an FM handheld; the way back of hs_fm.h's FM IN.
 * docs/HOTSPOT.md "FM".
 *
 * NOTHING HERE KEYS THE TRANSMITTER. The call goes through hs_air.h as any
 * network call (TX MODE FM: hs_route_net, every check, the ask as
 * TXG_SRC_HOTSPOT, its limits) and its own bench lock (hotspot_tx.h
 * HS_FM_OUT_BENCHED). Once it is on the air, the voc task runs this: it takes
 * the decoded voice (hs_air_take, HSC_PCM: 8 kHz), brings it to an even level
 * and to 48 kHz, and feeds the transmitter's sound line (radio.h
 * radio_tx_audio_feed; the DSP does FM's pre-emphasis, clips at full
 * deviation and adds the TSQL tone or DTCS code). Never the microphone:
 * radio.c refuses, and cuts, an FM transmission of the hotspot's with any
 * other sound source.
 *
 * Its end: when the voice is out, or HS_FMO_END_S before the time asked for
 * is up, our call sign in Morse (the first call, then once HS_FMO_ID_MS
 * have passed since the last), and hs_air lets go when all is sent.
 *
 * Floating point: the voc task only. Pure: tests/test_hs_fm_out.c. */
#ifndef HS_FM_OUT_H
#define HS_FM_OUT_H

#include <stdint.h>
#include "hs_air.h"

#define HS_FMO_N      160               /* 20 ms at 8 kHz */
#define HS_FMO_UP     6                 /* to 48 kHz */
#define HS_FMO_AHEAD  60                /* ms of sound kept ahead of the transmitter */
#define HS_FMO_LEAD   10                /* frames of silence first: the handheld's tone squelch opens */
#define HS_FMO_END_S  12                /* the voice stops this long before the time asked is up: room for the ID */
#define HS_FMO_ID_MS  300000u           /* five minutes: with calls of 2 min at most, always inside ten */
#define HS_FMO_HOLD_MS 500              /* the sound line not running for so long: let go */
#define HS_FMO_TAPS   12                /* the interpolator's taps a phase */

enum hs_fmo_at { HFO_IDLE, HFO_LEAD, HFO_VOICE, HFO_GAP, HFO_ID, HFO_TAIL, HFO_DRAIN, HFO_DONE };

struct hs_fmo {
    uint8_t at;                         /* HFO_* */
    uint8_t id_ever;                    /* an ID was sent since the start (id_ms says when) */
    int left;                           /* frames left of LEAD, GAP, TAIL */
    uint32_t call;                      /* the hs_air call it runs (a->calls) */
    uint32_t begin_ms, id_ms;
    /* the level */
    float peak, gain;
    /* the interpolator */
    float h[HS_FMO_TAPS];               /* the newest first */
    /* the Morse */
    char id[12];
    uint8_t ch, el;                     /* the character, its element */
    uint8_t key;
    int run;                            /* 48 kHz samples left of this mark or space */
    float c, s, env;                    /* the tone, its envelope */
    uint8_t held;                       /* out[] made, not taken yet: the sound line was not running */
    uint32_t held_ms, holds;            /* since when; how often */
    int16_t in[HS_FMO_N];
    int16_t out[HS_FMO_N * HS_FMO_UP];
    uint32_t calls, frames, gaps, ids, cut_long;
};
void hs_fmo_init(struct hs_fmo *o);
/* the voc task, every pass, while hs_air has an FM call on the air (HSA_ON):
 * @me: our call sign; @tot_s: the time asked for; @ahead_ms: the sound not
 * played yet; @put: 48 kHz samples to the transmitter; 0 the line is
 * not running yet (just after it was started: tried again), < 0 it is not ours */
void hs_fmo_run(struct hs_fmo *o, struct hs_air *a, const char *me, int tot_s, uint32_t now_ms,
                int (*ahead_ms)(void), int (*put)(const int16_t *s, int n));
/* a character's Morse, "" none ('A' ".-") */
const char *hs_fmo_morse(char c);

#endif
