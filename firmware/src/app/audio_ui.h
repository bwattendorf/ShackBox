/* The AUDIO page (audio_ui.c), MENU > RADIO > AUDIO: an audio scope of the
 * receive audio, as stock's.
 *
 *   USB                       AUDIO
 *   PEAK -12 dBFS  RMS -21 dBFS  [=====----]      [ SPAN 4 kHz ]
 *   +--------------------------------------+      [ REF  0 dB  ]
 *   |  spectrum, 10 dB a division          |      [ TIME 48 ms ]
 *   +--------------------------------------+      [ NOTCH OFF  ]
 *   0        1        2        3       4 kHz
 *   |  waterfall                           |
 *   |  oscilloscope                        |      [  return    ]
 *
 * The audio is the DSP's 16 kHz feed (radio_audio_use, RADIO_AUDIO_SCOPE),
 * what the speaker gets before its volume: squelched, so nothing while the
 * squelch is closed (the title line says so). Its spectrum is audio_spec's
 * 512-point FFT, 31.25 Hz bins, every 100 ms.
 *   SPAN   0-4 kHz or 0-8 kHz (the feed's whole band)
 *   REF    the level at the top of the spectrum and the waterfall's
 *          white, 0 to -40 dBFS; 60 dB under it shown. The oscilloscope's
 *          height follows: REF's level fills it.
 *   TIME   the oscilloscope's width: 24, 48, 96 or 192 ms, started on a
 *          rising zero crossing
 *   NOTCH  the receiver's auto notch (radio_want_notch, the 00 40 dd 06
 *          word's 0x10), in LSB, USB, AM and FM; as the FUNCTION popup's
 * The page sends the radio nothing else. Its pictures and audio copies
 * (about 155 kB) are taken from the heap when it opens and given back when
 * it closes (page_mem.h); refused, the page says so and draws nothing. */
#ifndef AUDIO_UI_H
#define AUDIO_UI_H

#include <stdint.h>
#include "lvgl.h"

void audio_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void audio_ui_update(void);             /* often, while the page is open */
void audio_ui_closed(void);             /* the page's @root deleted: the feed let go */
void audio_ui_sample(int16_t s);        /* the radio task: a sample of the feed */

#endif
