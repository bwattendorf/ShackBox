/* FreeDV on the ARM (fdv.c): the mode dv_fdv (modes.h), its state for the
 * screen.
 *
 * FreeDV is an audio modem on the upper sideband, not an FM mode: the
 * SHARC's SSB receiver sends its audio (8 kHz), and while transmitting
 * takes the modem's audio back for its USB modulator (src/dsp/armlink.h
 * rx_fdv). codec2 (third_party/codec2, LGPL-2.1, at tag 1.3.0, its last
 * with the voice modes) does the modem and the vocoder; fdv.c feeds it,
 * paces its speech to the speaker and sends the call sign in its text
 * channel (codec2's reliable_text, as freedv-gui). */
#ifndef FDV_H
#define FDV_H
#include <stdint.h>
#include "modes.h"
#include "radio.h"

/* the modes we have, in the order of the FIL popup (radio.h, settings.h fdv_mode) */
#define FDV_700D  RADIO_FDV_700D
#define FDV_700E  RADIO_FDV_700E
#define FDV_1600  RADIO_FDV_1600
#define FDV_MODES RADIO_FDV_MODES

/* what the screen shows (call_ui.c), written by the voc task */
struct fdv_status {
    int mode;                           /* FDV_* open now; -1 none */
    int sync;                           /* the modem in sync */
    int snr;                            /* dB, the modem's estimate (in sync) */
    char text[16];                      /* the last call sign received; "" none */
    uint32_t text_ms;                   /* when, ms (FreeRTOS's ticks) */
    uint32_t text_seq;                  /* odd while the voc task writes text (fdv_text_copy) */
};
extern volatile struct fdv_status fdv_status;

#define FDV_TEXT_LEN 16                 /* fdv_status.text's room, its NUL in it */

/* fdv_status.text read by another task (#107: the screen read it while the
 * voc task wrote it): copied whole into @out (FDV_TEXT_LEN bytes), NUL-
 * ended, its time into *@ms (may be 0); the copy's length. A copy torn by
 * a write (text_seq odd, or changed under it) is tried again, then given
 * as "" (the next refresh shows it): never half of two call signs. */
static inline int fdv_text_copy(const volatile struct fdv_status *s, char *out, uint32_t *ms)
{
    for (int tries = 0; tries < 3; tries++) {
        uint32_t seq = s->text_seq, t;
        int n = 0;

        __asm__ volatile("" ::: "memory");
        if (seq & 1)
            continue;
        while (n < FDV_TEXT_LEN - 1 && s->text[n]) {
            out[n] = s->text[n];
            n++;
        }
        out[n] = 0;
        t = s->text_ms;
        __asm__ volatile("" ::: "memory");
        if (s->text_seq == seq) {
            if (ms)
                *ms = t;
            return n;
        }
    }
    out[0] = 0;
    if (ms)
        *ms = 0;
    return 0;
}

struct fdv_stats {
    uint32_t rx_samples, rx_frames, speech, syncs, texts;
    uint32_t play_under;                /* the speech ran out while playing */
    uint32_t rx_max_us, tx_max_us;      /* the longest freedv_rx() / freedv_tx() */
    uint32_t tx_frames;
    int tx_peak;                        /* the modem's output peak (Q15) */
    int open_fail;
    uint32_t alloc_refused;             /* codec2's blocks refused: no heap room (fdv_port.c) */
    char tx_text[10];                   /* what the text channel sends; "" nothing */
};
extern struct fdv_stats fdv_stats;

#endif
