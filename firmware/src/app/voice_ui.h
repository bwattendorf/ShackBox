/* The VOICE MODES page (voice_ui.c), SET > Voice Modes.
 *
 *                          VOICE MODES
 *   Mode   AGC           Filter
 *   LSB    [ MID  ]      [ FIL4 ]
 *   USB    [ SLOW ]      [ FIL4 ]   < now
 *   AM     [ MID  ]      [ FIL2 ]
 *   FM     FAST (fixed)  [ FIL1 ]
 *   NB/NR/Notch at start [ AS LEFT ]     Mic EQ  [ Flat     ]
 *   WFM on phones                 [ STEREO ]
 *   SSB TX bandwidth              [ MID    ]
 *   Monitor              not yet: kept, no DSP path reads it
 *   Tones, offset, VOX    not yet: TX not bench-checked
 *   Digital voice        SET > DV Modes, DV Set, DV My Station
 *                                                [ return ]
 *
 * A touch on AGC steps FAST -> MID -> SLOW, on Filter the next filter the
 * mode can take (FIL n as the scope's flag names it: 1 the widest); both
 * go to the radio task as a request (voice_set.h), which saves them and,
 * for the mode the radio is in, sets the radio. NB/NR/Notch at start: AS
 * LEFT (the default) or OFF. WFM on the phones: STEREO (the default) or
 * MONO. SSB TX bandwidth: WIDE, MID (the default, what was always sent),
 * NAR: the transmit audio's passband only, inside the transmit path; it
 * keys nothing. Mic EQ (mic_eq.h): the transmit microphone's tone curve,
 * Flat -> Presence -> Warm (neutral names), saved in pad_j13[0]; a curve
 * only ever cuts (never above the input level) and keys nothing. */
#ifndef VOICE_UI_H
#define VOICE_UI_H

#include "lvgl.h"

void voice_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void voice_ui_update(void);             /* often, while it is open */
void voice_ui_closed(void);             /* @root deleted */

#endif
