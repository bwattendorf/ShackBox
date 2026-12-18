/* Instant replay (replay.c, docs/REPLAY.md): the last seconds of the
 * receive audio, kept while SET > Function > Instant Replay is ON, played
 * again through the speaker or saved to the card. For the call sign just
 * missed.
 *
 * The store: replay_buf.h (8 kHz, IMA ADPCM, 4000 bytes a second). It is
 * taken from the FreeRTOS heap when the setting turns it on
 * (page_mem_take: refused, a note and nothing kept; the radio goes on),
 * given back when it is turned off; nothing is kept, and the DSP's audio
 * feed is not asked for, while it is OFF. The feed: radio_audio_use
 * RADIO_AUDIO_REPLAY; each sample from main.c audio_sample (replay_sample).
 *
 * Playing (replay_play): the DSP plays the ARM's sound (drivers/play_tx.h,
 * 48 kHz, through replay_up6) in place of the receive audio, at the AF
 * gain, on the speaker or the headset as the receive audio goes (the 69
 * word, radio_replay_audio; src/dsp/replay.c). The receive audio goes on
 * into the store meanwhile (the DSP's feed is taken before the replay
 * replaces it), so a replay played again later holds what came during the
 * first. It ends by itself, or at replay_stop (EXIT, the SPEECH key
 * again), and then the receive audio is heard again. It is refused, or
 * ended, while the radio transmits and in the digital voice modes (their
 * vocoders play through the same line); it keys nothing.
 *
 * Saving (replay_save): what a replay would play, as a RECORD recording
 * (rec.h rec_save): RECnnnnn.WAV where recordings go, 16-bit PCM at 8 kHz, its
 * directory entry dated from the GPS's clock. The store keeps going.
 *
 * replay_sample and replay_poll run in the radio's task (main.c dsp_task),
 * which owns the store; the rest from any task. */
#ifndef REPLAY_H
#define REPLAY_H

#include <stdint.h>

/* SET > Function > Instant Replay: the settings' byte (settings.h
 * replay_len), 0 OFF, else the seconds kept: one of these */
#define REPLAY_LENGTHS { 10, 20, 30, 60 }
int replay_seconds_of(int setting);     /* the seconds, 0 OFF (any other value: OFF) */
int replay_next_setting(int setting);   /* a touch on the row: OFF, 10, 20, 30, 60, OFF */
/* the row's value, "OFF" or "30 s" (with "no room" when refused) */
void replay_setting_text(int setting, char *t, int size);

enum { REPLAY_IDLE, REPLAY_PLAYING };

struct replay_status {
    int seconds;                        /* the length kept now; 0 none (OFF, or refused) */
    int refused;                        /* the length asked, refused (no room); 0 none */
    uint32_t bytes;                     /* taken from the heap */
    uint32_t heard_ms;                  /* audio in the store, at most the length */
    int state;                          /* REPLAY_IDLE, REPLAY_PLAYING */
    uint32_t play_ms, play_total_ms;    /* played so far, of */
    int saving;                         /* a save asked, not yet done */
    char note[48];                      /* what the last action came to */
    unsigned note_seq;                  /* moves on with each note (the screen shows it) */
};

void replay_sample(int16_t s);          /* the radio task: a 16 kHz sample of the feed */
/* the radio task, every 10 ms: @setting (the settings' replay_len) taken
 * up (the store taken or given back), playback fed */
void replay_poll(int setting);
/* any task. replay_play: 0 asked, or -1 refused now (the reason in the
 * note: OFF, nothing heard, transmitting, a digital voice mode) */
int replay_play(void);
void replay_stop(void);
int replay_playing(void);               /* playing, or asked to */
int replay_save(void);                  /* 0 asked, -1 refused (the note says why) */
void replay_status(struct replay_status *out);

#endif
