/* kit_voice: a card app's digital voice (apps/kit/kit_voice.c): AMBE+2
 * frames made here by our own encoder come out as 48 kHz sound to the DSP,
 * bit for bit what ShackBox's own task gives for them (the decoder,
 * PLAY_GAIN, voc_up6), and another codec's frames are not played. */
#include <math.h>
#include <stddef.h>
#include "host.h"
#include "../apps/kit/kit_voice.c"

static int started, polls, put_n;
static int16_t heard[20 * PCM_N * UP6];
void play_audio_start(void) { started++; }
void play_poll(void) { polls++; }
int play_audio_put(const int16_t *s, int n)
{
    if (put_n + n <= (int)(sizeof heard / sizeof heard[0]))
        memcpy(heard + put_n, s, (size_t)n * sizeof *s);
    put_n += n;
    return n;
}

int main(void)
{
    static ambe_encoder enc;
    static ambe_decoder ref;
    static struct voc_up6 rup;
    static int16_t want[PCM_N * UP6];
    struct kit_voice_stats s;
    int16_t in[PCM_N], pcm[PCM_N];
    uint8_t b[20][AMBE2_BYTES];
    int differ = 0, loud = 0;

    ambe_enc_init(&enc);
    for (int f = 0; f < 20; f++) {
        for (int i = 0; i < PCM_N; i++) {       /* 150 Hz and its harmonics: a voiced sound */
            double t = (f * PCM_N + i) / 8000.0, v = 0;

            for (int h = 1; h <= 10; h++)
                v += sin(2 * 3.14159265358979 * 150 * h * t) / h;
            in[i] = (int16_t)(6000 * v);
        }
        ambe_enc_frame(&enc, in, b[f]);
    }
    kit_voice_poll();
    CHECK_EQ(polls, 0);                 /* not started: the sound line left alone */
    CHECK(dv_voice == 0);
    kit_voice_start();
    CHECK(dv_voice != 0);
    kit_voice_poll();
    CHECK_EQ(polls, 1);
    dv_voice(2, b[0], 9);               /* D-STAR's: not here */
    dv_voice(AMBE2, b[0], 8);           /* cut short */
    CHECK_EQ(put_n, 0);
    CHECK_EQ(started, 0);
    ambe_dec_init(&ref);
    voc_up6_init(&rup);
    for (int f = 0; f < 20; f++) {
        dv_voice(AMBE2, b[f], AMBE2_BYTES);
        ambe_dec_frame(&ref, b[f], pcm);
        for (int i = 0; i < PCM_N; i++)
            pcm[i] = (int16_t)(pcm[i] * PLAY_GAIN >> 8);
        voc_up6(&rup, pcm, PCM_N, want);
        for (int i = 0; i < PCM_N * UP6; i++) {
            differ += want[i] != heard[f * PCM_N * UP6 + i];
            loud += want[i] > 500 || want[i] < -500;
        }
    }
    CHECK_EQ(put_n, 20 * PCM_N * UP6);
    CHECK_EQ(differ, 0);
    CHECK(loud > 1000);
    kit_voice_stats(&s);
    CHECK_EQ(s.frames, 20u);
    CHECK_EQ(s.other, 2u);
    return check_done("kit_voice");
}
