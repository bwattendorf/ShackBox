/* Digital voice frames to the speaker: see kit_voice.h */
#include <string.h>
#include "kit_voice.h"
#include "ambe.h"
#include "kit_time.h"
#include "modes.h"
#include "play_tx.h"
#include "voc_up6.h"

#define PCM_N 160                       /* 20 ms at 8 kHz */
#define PLAY_GAIN 179                   /* / 256, as ShackBox's (app/voc_cmd.c) */
#define AMBE2 1                         /* modes.h dv_voice's codecs */
#define AMBE2_BYTES 9

void (*dv_voice)(int codec, const uint8_t *b, int n);

static ambe_decoder dec;
static struct voc_up6 up;
static struct kit_voice_stats st;
static volatile int on;

static void voice_in(int codec, const uint8_t *b, int n)
{
    static int16_t s48[PCM_N * UP6];
    int16_t pcm[PCM_N];
    uint32_t t;

    if (codec != AMBE2 || n < AMBE2_BYTES) {
        st.other++;
        return;
    }
    t = ticks();
    ambe_dec_frame(&dec, b, pcm);
    for (int i = 0; i < PCM_N; i++)
        pcm[i] = (int16_t)(pcm[i] * PLAY_GAIN >> 8);
    play_audio_start();                 /* once */
    voc_up6(&up, pcm, PCM_N, s48);
    play_audio_put(s48, PCM_N * UP6);
    t = (ticks() - t) / (TICKS_PER_MS / 1000);
    if (t > st.max_us)
        st.max_us = t;
    st.frames++;
}

void kit_voice_start(void)
{
    ambe_dec_init(&dec);
    voc_up6_init(&up);
    memset(&st, 0, sizeof st);
    on = 1;
    dv_voice = voice_in;
}

void kit_voice_poll(void)
{
    if (on)
        play_poll();
}

void kit_voice_stats(struct kit_voice_stats *s)
{
    *s = st;
}
