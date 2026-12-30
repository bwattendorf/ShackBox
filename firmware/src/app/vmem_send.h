/* Voice memory SEND (vmem_send.c): a voice memory (vmem.h) played into
 * the transmitter, from the VOICE MEM page's SEND key, on the shared
 * transmit path (gen_tx.h) as AUDIO: the clip's 8 kHz speech made 12 kHz
 * (up 3, a 60-tap Kaiser-windowed low-pass at 24 kHz, flat to 3 kHz,
 * 45 dB down by 4.4 kHz; down 2), at a level set from the clip's own peak.
 *
 * NOT BENCH-TESTED, and it cannot transmit in this build: speech needs the
 * ARM's sound as the transmit audio (the SHARC's source 4), compiled off
 * (radio.h TX_AUDIO_ARM_ENABLED 0) until src/dsp/TX_AUDIO.md's bench
 * checks pass; gen_tx refuses every AUDIO start until then. After that it
 * is still locked by GEN_TX_BENCH_VMEM (gen_tx.h) until its own bench
 * check (docs/TX_STATUS.md: level, splatter, deviation in FM).
 *
 * Only clips recorded from the radio's microphone (REC MIC, vmem.h
 * VMEM_SRC_MIC) are sent; a clip of the RECEIVE audio is refused, at the
 * key (vmem_send_rx_clip) and again when it is read (vmem.c send_begin):
 * sending another station's signal again is not the operator's own
 * transmission (47 CFR 97.113(e) and (f) limit retransmission).
 *
 * How it sends: SEND (the operator's touch) arms the voice memory
 * (gen_tx_arm) and asks vmem.c for the clip (VMW_SEND): read from the
 * card, its check (CRC) proved and its peak found by decoding it once
 * before anything is keyed (vmem.c send_begin). Once vmem.c holds it
 * ready (VM_SEND), vmem_send_poll starts gen_tx (USB, LSB, AM or FM,
 * TXG_SRC_VMEM's limits) with the radio's frequency and mode then;
 * gen_tx sends VMEM_SEND_LEAD_MS of silence, the clip, VMEM_SEND_TAIL_MS,
 * and lets go. One SEND, one clip; disarmed after, and vmem.c back to
 * idle. SEND again (STOP) or closing the page ends it. A clip is at most
 * VMEM_SECONDS (20 s). */
#ifndef VMEM_SEND_H
#define VMEM_SEND_H
#include "gen_tx.h"                     /* GEN_TX_WHY_END */

#include <stdint.h>

#define VMEM_SEND_ASK_S   22            /* a clip (20 s) with its lead and tail */
#define VMEM_SEND_LEAD_MS 100
#define VMEM_SEND_TAIL_MS 50
#define VMEM_SEND_LOAD_MS 5000          /* the card's read and the check: longer, given up */
#define VMEM_SEND_FIR_N   60            /* the 8 to 12 kHz filter's taps at 24 kHz */

/* The gui task, SEND: send slot @slot (0..7). TXG_OK: asked (the clip is
 * read; vmem_send_poll starts it); else why not, nothing asked:
 * TXG_TX_OFF (first), TXG_LOCKED (the bench switch; a SEND already under
 * way; something else transmitting; no such slot; the page's memory not
 * there), TXG_NO_OPERATOR. */
int vmem_send_key(int slot);
/* the gui task, often while the page is open: TXG_OK nothing new, else
 * why the start was refused once the clip was read (TXG_LOCKED: the
 * ARM's sound compiled off, or something else on the air; TXG_NO_MODE;
 * TXG_OUT_OF_BAND), or VMEM_SEND_UNREADABLE: the clip could not be read or checked
 * (vmem's note says why) */
/* the clip could not be read or checked: past gen_tx's own refusals, so
 * never one of them (it was TXG_WHY_N, now GEN_TX_NOT_ARMED) */
#define VMEM_SEND_UNREADABLE GEN_TX_WHY_END
int vmem_send_poll(void);
void vmem_send_stop(void);              /* STOP, or the page closed */
int vmem_send_busy(void);               /* asked or on the air, until gen_tx has let go */
/* the radio task, after dv_send_poll: in D-STAR the clip goes to the DV
 * encoder in place of the microphone (dv_send.h, TXG_SRC_DVMEM's limits) */
void vmem_send_dv_feed(void);
int vmem_send_locked(void);             /* its bench switch (or the console) still locks it */
/* the gui task: 1 if slot @slot holds received audio (not the
 * microphone's): SEND refuses it, TXG_LOCKED (47 CFR 97.113) */
int vmem_send_rx_clip(int slot);

/* the 8 to 12 kHz resampler (the radio task; also the tests) */
struct vmem_up32 {
    int16_t hist[VMEM_SEND_FIR_N / 3];
    int ph;                             /* the next output, 24 kHz samples after the newest input: 0..2 */
    int16_t in[64];                     /* pulled, not yet in the filter */
    int in_n, in_at;
    int flush;                          /* the source ended: zeros still to push through */
    uint8_t started, ended;
};
void vmem_up32_init(struct vmem_up32 *r);
/* up to @n samples at 12 kHz into @out, pulling 8 kHz samples by @pull
 * (as vmem_send_pcm: fewer than asked at the end); fewer than @n once
 * the source has ended and the filter has emptied */
int vmem_up32(struct vmem_up32 *r, int16_t *out, int n, int (*pull)(int16_t *in, int n));

#endif
