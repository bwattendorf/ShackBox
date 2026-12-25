/* Digital voice frames to the speaker, for a card app (kit_voice.c): what
 * ShackBox's vocoder task does with modes.h's dv_voice, for AMBE+2 only
 * (codec 1: DMR's, YSF's, NXDN's; dPMR's untested). Another codec's
 * frames are dropped and counted. */
#ifndef KIT_VOICE_H
#define KIT_VOICE_H

#include <stdint.h>

struct kit_voice_stats {
    uint32_t frames, other;             /* played; of a codec not here */
    uint32_t max_us;                    /* the longest one took */
};

void kit_voice_start(void);             /* before the listener: dv_voice set. The frames are
                                         * decoded in the task that calls dv_voice */
void kit_voice_poll(void);              /* app_def.radio_poll: the sound to the DSP */
void kit_voice_stats(struct kit_voice_stats *s);

#endif
