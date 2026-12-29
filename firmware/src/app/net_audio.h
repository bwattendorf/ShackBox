/* The operator's microphone, PTT and loudspeaker lent to ONE voice network
 * that is spoken to over Wi-Fi: AllStar (as_run.c) or EchoLink (el_run.c).
 *
 * One at a time, and that is the point: na_take() gives them to an owner
 * only while nobody else has them, and there is no way here from one
 * network's sound to another's. What is heard goes to the loudspeaker; what
 * goes out comes from the microphone. EchoLink's access policy (item 4)
 * forbids joining it to another voice network, and this is where that is
 * kept (docs/ECHOLINK_RESEARCH.md; tests/test_net_audio.c).
 *
 * NOTHING HERE KEYS THE TRANSMITTER: while an owner has the PTT its edges
 * come here and not to the transmitter (drivers/radio.h radio_net_ptt), from
 * na_take() to na_give(), also when the link is down in between.
 *
 * Who does what:
 *   - the radio task: the PTT's edges, the DSP's microphone probe on and
 *     off, its samples to 8 kHz (nt_mic.h) into a ring;
 *   - the owner's task: takes them out, 20 ms at a time; puts in what was
 *     heard;
 *   - the voc task: what was heard, to the loudspeaker (na_voc_pull). */
#ifndef NET_AUDIO_H
#define NET_AUDIO_H

#include <stdint.h>

#define NA_FRAME 160                    /* 20 ms of 8 kHz */

enum na_owner { NA_NONE, NA_ALLSTAR, NA_ECHOLINK };

/* the gui task (or the console's). na_take: 1, or 0: another has them,
 * Network Terminal has the PTT, or no memory (about 13 KB, the first time;
 * kept). @gather: samples heard before the first is played: the network's
 * jitter, at most NA_GATHER_MAX */
#define NA_GATHER_MAX 2400
int na_take(enum na_owner who, int gather);
void na_give(enum na_owner who);        /* the PTT the transmitter's again; nothing if @who has them not */
enum na_owner na_owner(void);           /* any task */
int na_other_has(enum na_owner who);    /* 1: somebody else than @who has the PTT */

/* the owner's task */
int na_ptt(void);                       /* 1: held down */
void na_talk(int on);                   /* a talk is on: the microphone runs (never without the PTT) */
int na_talking(void);                   /* ... still: the radio task ends it at the PTT's release */
int na_mic(int16_t *pcm);               /* NA_FRAME samples of the operator's: 1, or 0 not yet */
void na_mic_flush(void);
void na_play(enum na_owner who, const int16_t *pcm, int n);    /* heard; dropped if @who has them not */
uint32_t na_lost(void);                 /* samples thrown away */

/* the radio task: a sample of the DSP's probe, 48 kHz */
void na_mic_sample(int16_t s);
/* the voc task: NA_FRAME samples heard when it is time for them: 1, else 0 */
int na_voc_pull(int16_t *pcm, int ahead_ms);

#endif
