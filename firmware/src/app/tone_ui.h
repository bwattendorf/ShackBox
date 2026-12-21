/* The TONE CONTROL/TBW page (tone_ui.c), SET > Tone Control/TBW.
 *
 *                        TONE CONTROL/TBW
 *   SSB RX HPF        [ - ]   300 Hz  [ + ]
 *   SSB RX LPF        [ - ]  2400 Hz  [ + ]
 *   Passband now      USB: 300 .. 2400 Hz
 *   RX Bass/Treble    not yet: no EQ in the audio path
 *   AM/FM HPF/LPF     not yet: SSB only
 *   TX Bass/Treble    not yet: TX not bench-checked
 *   TX Bandwidth      in SET > Voice Modes
 *                                               [ return ]
 *
 * The HPF and LPF narrow SSB's receive passband, the 20 word the DSP
 * filters with (drivers/passband.h): OFF, 100 .. 2000 Hz and 500 .. 2400
 * Hz, OFF, 100 Hz a touch. "Passband now" is the word last sent to the
 * DSP (radio_passband), read back. Kept in the settings (ssb_hpf,
 * ssb_lpf). */
#ifndef TONE_UI_H
#define TONE_UI_H

#include "lvgl.h"

void tone_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void tone_ui_update(void);              /* often, while it is open */
void tone_ui_closed(void);              /* @root deleted */

#endif
