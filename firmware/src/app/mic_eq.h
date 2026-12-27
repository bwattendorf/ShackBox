/* The transmit microphone equalizer (app/mic_eq.c): a few named tone
 * curves on the microphone before the digital-voice vocoder, built from
 * the audio EQ library (crates/eq through sbx_eq_design_mic,
 * include/shackbox_eq.h). The microphone curve is lowered as a whole so
 * NO frequency is above 0 dB: its loudest point is at most the level that
 * went in, so it never raises the level, overdrives the modulator or
 * widens the signal. Flat (off) by default.
 *
 * Names on the screen are neutral (no product name: that permission is
 * still asked). The library keeps its own internal names; the page and
 * this file show only Flat / Presence / Warm / Custom.
 *
 * The setting is mic_eq (rtos/settings.h, SET > Voice Modes). 0 is
 * Flat and the safe default; a damaged value is Flat. Custom's five band
 * gains are not an on-radio setting in this release (they need a card
 * file and a band editor; the library and this module already carry
 * them for a later editor).
 *
 * Threads: the GUI / radio task chooses a preset (mic_eq_set, no floating
 * point); the voc task, which does the vocoding and has a floating-point
 * context, builds the curve once when it changed (the design uses float)
 * and runs the microphone block through it (mic_eq_run, integer only).
 * So no other task ever runs the float design.
 *
 * Audio only: nothing here keys the radio, changes power or touches
 * tx_guard. It only shapes the microphone while a transmission the
 * operator started is already going out. */
#ifndef MIC_EQ_H
#define MIC_EQ_H

#include <stdint.h>

enum {
    MIC_EQ_FLAT = 0,                    /* off: the microphone unchanged */
    MIC_EQ_PRESENCE = 1,                /* cut the lows, lift the 1.5-3 kHz presence (cut to 0 dB) */
    MIC_EQ_WARM = 2,                    /* fuller lows for a local chat (cut to 0 dB) */
    MIC_EQ_CUSTOM = 3,                  /* the operator's own band gains (a later editor) */
    MIC_EQ_PRESETS = 4,
};

#define MIC_EQ_RATE  24000              /* the vocoder's microphone rate (voc_cmd.c ring_mic) */
#define MIC_EQ_BANDS 5                  /* Custom's bands (SBX_EQ_USER_BANDS) */

/* the preset's neutral button text (Flat for an unknown value) */
const char *mic_eq_name(int preset);

/* the preset the operator chose (0..3) */
int mic_eq_preset(void);

/* Choose @preset (0..3; out of range becomes Flat) with Custom's five
 * band gains @gains (tenths of a dB; NULL = all 0). Any task: it only
 * records the choice; the voc task builds the curve at its next block.
 * Until then, and whenever the curve is Flat or cannot be built, the
 * microphone passes through unchanged. */
void mic_eq_set(int preset, const int16_t *gains);

/* The voc task, while it does not transmit: build a curve chosen since
 * the last call, so that its floating-point sums do not come in the first
 * block of a transmission. */
void mic_eq_poll(void);

/* The voc task: @n microphone samples at MIC_EQ_RATE through the curve,
 * in place; nothing while off or Flat. Integer only, no allocation. It
 * also builds the curve here (float) after a change mic_eq_poll() has not
 * seen yet: one made while transmitting. */
void mic_eq_run(int16_t *buf, int n);

/* The voc task, at the start of a transmission: clear the filter memory
 * so one transmission does not ring into the next. */
void mic_eq_reset(void);

/* The biquad sections in the curve now (0 when off): the cost is five
 * 32-bit-by-64-bit multiply-accumulates a sample a section. For the
 * CPU-cost measurement (docs/cloud/rc1-13-mic-eq.md). */
int mic_eq_sections(void);

#endif
