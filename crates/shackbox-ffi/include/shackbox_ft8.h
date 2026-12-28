/* FT8 receive, transmit and symbol encoding for ShackBox (shackbox-modes,
 * crates/ft8 and crates/shackbox-ffi/src/ft8_if.rs). Feed 12 kHz signed
 * 16-bit mono audio from the start of each 15 s UTC slot (seconds 0, 15,
 * 30, 45); a moment after the slot ends call finish and read the messages.
 * The receiver (750 kB: the slot's audio and its spectrogram) is in the
 * receivers' shared work area: sbx_rxmode_claim(SBX_RXMODE_FT8) first
 * (shackbox_rxmode.h); without it start and finish return -1.
 * Decoding is heavy on the ARM (not measured there): call finish
 * from a low-priority task. Not tested on a radio, and the audio tap it
 * needs is not in the ShackBox firmware yet. Integers and pointers only.
 *
 * Decodes standard messages, free text and CQ forms; hashed calls show as
 * <...>. It finds fewer weak signals than WSJT-X. */
#ifndef SHACKBOX_FT8_H
#define SHACKBOX_FT8_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_FT8_MAX_SPOTS 40

struct sbx_ft8_spot {
    char     text[41];      /* NUL-terminated */
    uint8_t  pad;
    int16_t  snr_db;        /* in 2500 Hz */
    int32_t  freq_dhz;      /* audio Hz * 10 of the lowest tone */
    int16_t  dt_ds;         /* start vs the nominal 0.5 s into the slot, tenths of a second */
};

int      sbx_ft8_start(void);                           /* at the start of a 15 s slot: 0, -1 area not held */
void     sbx_ft8_push(const int16_t *samples, uint32_t n);
uint32_t sbx_ft8_ms(void);                              /* audio taken so far, rounded down to 40 ms */
int      sbx_ft8_finish(void);                          /* number of messages, all rounds; -1 area not held */
/* all rounds, but no longer than go_on allows: called after each new message
 * and often in between with the count so far (those may be read with
 * sbx_ft8_spot), 1 to go on, 0 to stop with what there is. The first round
 * always ends. -1 as finish */
int      sbx_ft8_finish_while(int (*go_on)(int n));
int      sbx_ft8_finish_fast(void);                     /* one round: a third of the work, about 70% of the decodes.
                                                            Call this or finish, once per slot, not both */
int      sbx_ft8_finish_early(void);                    /* an early look part way through the slot (feed ~11.8 s first):
                                                            one round, never subtracts, so keep feeding and call
                                                            finish at the slot's end as usual */
int      sbx_ft8_spot(int i, struct sbx_ft8_spot *out);   /* 0, or -1 */

/* Message text to the 79 channel symbols (0..7). Tone = f0 + 6.25 Hz * symbol,
 * 0.16 s each. Returns 0, or -1 if the text is not a sendable message. */
int      sbx_ft8_encode(const char *text, uint8_t *symbols79);

/* Transmit: the shapes of struct dv_mode's transmit side. The frequency is
 * smoothed (Gaussian, BT 2) so it does not splatter. Start 0.5 s after the
 * slot starts. NOT bench tested: nothing goes on the air until deviation
 * and spectrum are checked at low power on a dummy load. */
int      sbx_ft8_set_message(const char *text);          /* 0, or -1 */
void     sbx_ft8_set_offset_hz(int hz);                 /* lowest tone, 0..3000 */
uint32_t sbx_ft8_seconds_to_slot(uint32_t unix_seconds);
int      sbx_ft8_symbols_sent(void);
int      sbx_ft8_tx_pending(void);
void     sbx_ft8_tx_start(void);
int      sbx_ft8_tx_sample(int16_t mic, int16_t *out3);   /* 1 while sending */
void     sbx_ft8_tx_stop(void);

#ifdef __cplusplus
}
#endif
#endif
