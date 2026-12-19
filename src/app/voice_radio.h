/* SET > Voice Modes (voice_set.h), the radio task's side: the saved AGC,
 * filters and NB / NR / notch put back at start, the page's requests
 * carried out, and the radio's state kept. main.c's dsp_task and the
 * simulator's loop. Receive side only. */
#ifndef VOICE_RADIO_H
#define VOICE_RADIO_H

#include "settings.h"

/* before the first radio_set: each mode's AGC and filter as saved */
void voice_radio_keep(const struct settings *s);
/* after it: NB, NR and notch as left (or OFF, as SET > Voice Modes says) */
void voice_radio_funcs(const struct settings *s);
/* each turn after radio_poll: the page's request, then the state kept */
void voice_radio_poll(void);

#endif
