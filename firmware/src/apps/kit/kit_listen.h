/* A receiver in a card app (docs/MAKE_AN_APP.md): the main receiver's audio
 * to a decoder, in a task of its own, so that a slow decoder never holds
 * the page or the radio.
 *
 *     static const struct kit_listener rx = { 8000, start, push, turn };
 *
 *     build():   kit_listen(&rx);
 *     closed():  kit_listen_stop();
 *
 * start(), push() and turn() run in the listening task; the page's
 * functions run in another one. What both use (the text read, a count) is
 * touched between kit_lock() and kit_unlock(), for a few lines only:
 * nothing else runs meanwhile, so no drawing, no decoder and no waiting
 * there. The library's receivers (shackbox_*.h) are called from the
 * listening task alone. Receive only.
 *
 * A decoder of an FM data signal (a pager, AIS, a telemetry burst) needs the
 * raw FM discriminator: no de-emphasis, no squelch, no audio filter. It asks
 * for the rate KIT_LISTEN_DISC, and tunes to one of the two receive paths
 * that give it:
 *
 *     static const struct kit_listener rx = { KIT_LISTEN_DISC, start, push, turn };
 *
 *     build():   kit_rx_get(KIT_RX_MAIN, &was);     where the radio was
 *                kit_listen(&rx);
 *                kit_rx_tune(KIT_RX_MAIN, hz, KIT_DISC_12K5);     or _6K25
 *     closed():  kit_rx_tune(KIT_RX_MAIN, was.hz, was.mode);
 *                kit_listen_stop();
 *
 * In any other mode no samples come. While such a listener is set the radio
 * refuses every keying, whoever asks. */
#ifndef KIT_LISTEN_H
#define KIT_LISTEN_H

#include <stdint.h>

#define KIT_LISTEN_MAX 256              /* the most samples of one push() */

#define KIT_LISTEN_DISC 24000           /* a rate: the raw FM discriminator, 24000 samples a second */

struct kit_listener {
    int rate;                           /* 8000, 12000 or 16000 samples a second, or KIT_LISTEN_DISC */
    int (*start)(void);                 /* the decoder made ready; 0, or it is given up. May be 0 */
    void (*push)(const int16_t *x, int n);  /* the audio, 16 bits, as it comes */
    void (*turn)(void);                 /* about 25 times a second, after the pushes: what
                                           was decoded read out. May be 0 */
};

enum {
    KIT_LISTEN_OFF,
    KIT_LISTEN_WAIT,                    /* asked for: the radio is not up yet */
    KIT_LISTEN_ON,
    KIT_LISTEN_FAILED,                  /* start() refused, or the radio did not start */
};

/* The gui task. @l stays the app's (a static const). Asked again, it starts
 * afresh, with start(). 0, or -1: another rate, no push, or no memory. */
int kit_listen(const struct kit_listener *l);
/* No more pushes. The one that runs at that moment still ends. */
void kit_listen_stop(void);
int kit_listen_state(void);             /* KIT_LISTEN_* */
uint32_t kit_listen_lost(void);         /* samples thrown away: the decoder was too slow */

void kit_lock(void);
void kit_unlock(void);

#endif
