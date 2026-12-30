/* TX EQ (#165): the operator's ten-band equaliser on the microphone in SSB
 * and DSB. The filters are our DSP's (dsp/txeq.h); here are the settings, the
 * profiles and the words. The ranges and the N6MUD profile are Craig N6MUD's
 * (705-ESSB-DSP, MIT), with thanks.
 *
 * It shapes the audio only: the TX bandwidth's filter, the ALC's limiter and
 * tx_guard come after it and are unchanged. Nothing here keys.
 *
 * TX_EQ_BENCHED 0: not yet measured into a dummy load, so tx_eq_words gives
 * the OFF word whatever the page says, and the 4 and 5 kHz TX bandwidths are
 * not offered (app/voice_set.c). */
#ifndef TX_EQ_H
#define TX_EQ_H
#include <stdint.h>

#ifndef TX_EQ_BENCHED
#define TX_EQ_BENCHED 0
#endif

/* Controlled-envelope SSB (dsp/cessb.h): more average power at the same peak.
 * TX_CESSB_BENCHED 0: not yet measured into a dummy load: its bit is never
 * sent, whatever the page says. */
#ifndef TX_CESSB_BENCHED
#define TX_CESSB_BENCHED 0
#endif
extern volatile int tx_cessb_on;        /* the page's; settings.h tx_cessb 1 */
int tx_cessb_bit(int on);               /* the 6A word's bit 9, or 0 */

struct settings;

#define TX_EQ_BANDS 10
#define TX_EQ_GAIN  36                  /* half dB: -18 .. +18 dB */
#define TX_EQ_HZ_LO 40
#define TX_EQ_HZ_HI 6000
#define TX_EQ_Q_HI  200                 /* twentieths: 0.05 .. 10 */
#define TX_EQ_WORDS (1 + 3 * TX_EQ_BANDS)

enum { TX_EQ_USER, TX_EQ_N6MUD, TX_EQ_PROFILES };       /* settings.h tx_eq_prof */
enum { TX_EQ_F_GAIN, TX_EQ_F_HZ, TX_EQ_F_Q };           /* a band's three values */

struct tx_eq {
    uint8_t on, prof;
    struct tx_eq_band { uint16_t hz; int8_t gain; uint8_t q; } b[TX_EQ_BANDS];
};

/* as saved: 0 or out of range is the band's own default, 0 dB; on only if 1 */
void tx_eq_get(const struct settings *s, struct tx_eq *e);
void tx_eq_put(struct settings *s, const struct tx_eq *e);      /* on, prof; the bands only of TX_EQ_USER */
int tx_eq_flat(const struct tx_eq *e);
void tx_eq_profile(struct tx_eq *e, const struct settings *s, int prof);        /* N6MUD's bands, or the user's */
/* one step of a band's value (@by -1, 1), within its range; 1: changed. The
 * N6MUD profile stays as it is: a step copies it to USER when USER is flat,
 * else -1 (USER holds something: the operator's to choose) */
int tx_eq_step(struct tx_eq *e, const struct settings *s, int band, int field, int by);

/* the DSP's 5E words for @e into @w[TX_EQ_WORDS]; how many. OFF is one word */
int tx_eq_words(const struct tx_eq *e, uint32_t *w);
/* the page and the start: what the next key-ups send (radio.c eq_words) */
void tx_eq_use(const struct tx_eq *e);
extern volatile uint32_t tx_eq_word[TX_EQ_WORDS];
extern volatile int tx_eq_n;

#endif
