/* VOX (ShackBox, #118): the decision alone, so it runs under the host
 * tests (tests/test_vox.c). The microphone's level and the speaker's come
 * from our SHARC program (dsp/voxlvl.c, in their own status word while
 * VOX is on: dsp/armlink.h); radio.c's file_word() hands them here, its
 * tx_poll() asks vox_poll() every poll and keys only through tx_guard, as
 * TXG_SRC_VOX (tx_guard.h: Transmit ON, PTT Lock, the band plan, the
 * voice modes only, the TOT, the SWR trip and the heartbeat all hold).
 *
 * The danger is keying by accident (the room, the speaker, a stuck
 * reading), so:
 *   - VOX is OFF at every power-on and vox_init(), and never saved ON
 *     (as Transmit): the VOX key turns it on, and only with Transmit ON in
 *     a voice mode (vox_set_on);
 *   - it keys only when the microphone is at the threshold or above in
 *     VOX_ATTACK_N readings running (one click is not speech), and the
 *     threshold comes from VOX GAIN: 0 % at -10 dBFS (a shout), 100 % at
 *     -50 dBFS, 50 % (stock's default) at -30 dBFS;
 *   - ANTI VOX (not 0 %): the microphone must also be over the speaker's
 *     level plus an offset, -30 dB at 1 % to +10 dB at 100 % (-10 dB at
 *     stock's 50 %), so the speaker's sound picked up by the microphone
 *     does not key it; 0 % is no anti-VOX;
 *   - keyed, it lets go once the microphone has been under the threshold
 *     less VOX_HYST for VOX DELAY running (0.0 .. 2.0 s, 0.2 s stock's
 *     default);
 *   - no reading for VOX_STALE_MS (our DSP program not there, the link
 *     stopped): never keys, and a VOX transmission lets go at once and VOX
 *     goes OFF;
 *   - radio.c turns VOX OFF (vox_off) whenever a transmission VOX keyed
 *     is cut by anything else (the TOT, Transmit OFF, a latch, the band
 *     plan) or refused: nothing lets go of a PTT here, so the TOT's latch
 *     would clear at once and the same sound key it again.
 * Any task may turn it off; the radio task alone polls. */
#ifndef VOX_H
#define VOX_H

#include <stdint.h>

/* the levels: 0.5 dB a unit, 255 full scale (0 dBFS), 0 at -127.5 dBFS
 * and under; VOX_LEVEL_NONE none */
#define VOX_LEVEL_NONE (-1)
#define VOX_LEVEL_FULL 255

#define VOX_GAIN_DEFAULT 50             /* %, stock's */
#define VOX_ANTI_DEFAULT 50             /* %, stock's */
#define VOX_DELAY_DEFAULT 2             /* x 0.1 s: 0.2 s, stock's */
#define VOX_DELAY_MAX 20                /* 2.0 s, stock's */
#define VOX_ATTACK_N 2                  /* readings in a row at the threshold to key */
#define VOX_HYST 6                      /* 3 dB under the threshold still holds it */
#define VOX_STALE_MS 250                /* no reading this long: none */

/* the SHARC's levels on and off (dsp/voxlvl.h, dsp/armlink.h): radio.c
   sends these alone, as VOX goes on and off; the answer is the status
   word 2A 00 mm ss (VOX_LVL_IS, mm the mic's level, ss the speaker's) */
#define VOX_LVL_ON_WORD 0x5B000001u
#define VOX_LVL_OFF_WORD 0x5B000000u
#define VOX_LVL_IS(w) (((w) & 0xFF000000u) == 0x2A000000u)

/* the poll's answer */
enum {
    VOX_IDLE,                           /* nothing to do (off, or quiet) */
    VOX_KEY,                            /* key up now (TXG_SRC_VOX), it is speech */
    VOX_HOLD,                           /* keyed: keep it on */
    VOX_UNKEY                           /* keyed: let go now */
};

/* power-on: OFF, the settings' defaults, no reading */
void vox_init(void);

/* the VOX key. @on 1: on only with @tx_on (Transmit ON) and @voice_ok
 * (tx_guard_vox_mode for the mode now); 0 done, else TXG_TX_OFF or
 * TXG_VOX_MODE (tx_guard.h) and it stays OFF. @on 0: off, 0. */
int vox_set_on(int on, int tx_on, int voice_ok);
int vox_on(void);
/* off from anywhere, @why for the screen ("" none): vox_why() has it
 * until VOX is turned on again */
void vox_off(const char *why);
const char *vox_why(void);

/* VOX GAIN and ANTI VOX 0..100 %, VOX DELAY 0..VOX_DELAY_MAX (x 0.1 s);
 * out of range: held to it */
void vox_set_gain(int pct);
void vox_set_anti(int pct);
void vox_set_delay(int d10);
int vox_gain(void);
int vox_anti(void);
int vox_delay(void);
/* the threshold for @gain, in the levels' units; the anti-VOX offset for
 * @anti (units over the speaker's level), only for @anti 1..100 */
int vox_threshold(int gain);
int vox_anti_offset(int anti);

/* the saved bytes (settings.h vox_gain, vox_anti, vox_delay: the value
 * + 1, 0 the default, so an older file reads the defaults) and back */
int vox_gain_of(int saved);
int vox_anti_of(int saved);
int vox_delay_of(int saved);
int vox_saved(int value);               /* @value + 1 */
/* SET > Function's steps: VOX GAIN / ANTI VOX the next ten after @pct,
 * round to 0; VOX DELAY the next of 0 1 2 3 5 7 10 15 20 (x 0.1 s) after
 * @d10, round to 0 */
int vox_next_pct(int pct);
int vox_next_delay(int d10);

/* a reading from the SHARC: the microphone's and the speaker's levels
 * (0..255, or VOX_LEVEL_NONE) */
void vox_levels(int mic, int spk);

/* The radio task, every poll: @ms since the last; @keyed 1 while the
 * transmission VOX keyed is on. VOX_* above. */
int vox_poll(uint32_t ms, int keyed);

#endif
