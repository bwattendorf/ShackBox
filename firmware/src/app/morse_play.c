/* The Morse trainer's side tone and keys: see morse_play.h. NEVER
 * TRANSMITS: nothing here names a transmit entry point
 * (tools/test_tx_paths.py checks), and the paddle is kept from the DSP's
 * keyer while practising (morse_play_paddle). */
#include "lib.h"
#include "lang.h"
#include "morse_play.h"
#include "play_tx.h"
#include "radio.h"
#include "replay.h"
#include "shackbox_cw.h"

#define CHUNK     (MORSE_PLAY_RATE / 100)   /* 10 ms of sound a step */
#define AHEAD_MS  30                    /* kept this far ahead of the DSP: the keyed tone's lag */
#define FEED_MAX  6                     /* chunks a poll at most */
#define IDLE_MS   400                   /* silent this long: the receive audio back */
#define PER_MS    (MORSE_PLAY_RATE / 1000)
#define BARRIER() __asm__ volatile("" ::: "memory")

struct morse_play_stats morse_play_stats;

/* a quarter of a sine, 0..32767 */
static const int16_t quarter[65] = {
    0, 804, 1608, 2410, 3212, 4011, 4808, 5602, 6393, 7179, 7962, 8739, 9512,
    10278, 11039, 11793, 12539, 13279, 14010, 14732, 15446, 16151, 16846, 17530, 18204, 18868,
    19519, 20159, 20787, 21403, 22005, 22594, 23170, 23731, 24279, 24811, 25329, 25832, 26319,
    26790, 27245, 27683, 28105, 28510, 28898, 29268, 29621, 29956, 30273, 30571, 30852, 31113,
    31356, 31580, 31785, 31971, 32137, 32285, 32412, 32521, 32609, 32678, 32728, 32757, 32767,
};

/* ---- shared: written by one task, read by the other */
static volatile int practice;           /* GUI */
static struct morse_tone want = { 20, 0, 50, 0, 0, 700, 5, 4 };     /* GUI */
static volatile uint32_t want_seq;      /* GUI: want changed */
static char mail[MORSE_PLAY_TEXT + 1];  /* GUI writes while !mail_full */
static volatile int mail_full;          /* GUI sets, radio clears */
static volatile uint32_t stop_seq;      /* GUI: stop asked */
static volatile int sounding;           /* radio: text queued or sounding */
static volatile int touch;              /* GUI */
static volatile int paddle;             /* radio */
static uint8_t contacts[MORSE_PLAY_RING];
static volatile uint32_t c_in, c_out;   /* radio writes c_in, GUI c_out */
static uint8_t tones[MORSE_PLAY_RING];
static volatile uint32_t t_in, t_out;   /* GUI writes t_in, radio t_out */
/* the start-up greeting (morse_play_greet): on while greet_seq is neither
 * greet_end (the GUI stopped it) nor greet_over (the radio task ended it:
 * played, cut, refused) */
static struct morse_tone greet_tone;    /* GUI */
static volatile uint32_t greet_seq, greet_end;  /* GUI */
static volatile uint32_t greet_over;    /* radio */

/* ---- the radio task's own */
static struct {
    int line;                           /* the DSP plays our sound */
    int started;                        /* sbx_cw_sidetone_start done */
    int greet;                          /* started with greet_tone (1), the trainer's want (0) */
    uint32_t seq, stop, gseq;           /* want_seq, stop_seq, greet_seq as taken */
    struct morse_tone t;
    int idle_ms;
    uint32_t phase, step;               /* the keyed tone's sine */
    int env, env_max, env_step;         /* its edge: 0..env_max */
    int key_on, sub;                    /* the tone step being played, samples into it */
    int16_t buf[CHUNK];
} r;

/* ------------------------------------------------------------ the GUI task */

void morse_play_open(int on)
{
    if (!on) {
        practice = 0;
        morse_play_stop();
        touch = 0;
        return;
    }
    c_out = c_in;                       /* what came before is not the trainer's */
    t_in = t_out;
    greet_end = greet_seq;              /* the trainer takes the line from the greeting */
    BARRIER();
    practice = 1;
}

static int greeting(void)
{
    uint32_t g = greet_seq;

    return g != greet_end && g != greet_over;
}

int morse_play_greet(const char *text, const struct morse_tone *t)
{
    unsigned n;

    if (practice || mail_full || !text || !t)
        return -1;
    n = strlen(text);
    if (n > MORSE_PLAY_TEXT)
        n = MORSE_PLAY_TEXT;
    greet_tone = *t;
    memcpy(mail, text, n);
    mail[n] = 0;
    BARRIER();
    greet_seq++;                        /* on before the text is there to take */
    BARRIER();
    mail_full = 1;
    sounding = 1;
    return 0;
}

int morse_play_greeting(void)
{
    return !practice && greeting();
}

int morse_play_practice(void)
{
    return practice;
}

void morse_play_set(const struct morse_tone *t)
{
    want = *t;
    BARRIER();
    want_seq++;
}

int morse_play_text(const char *text)
{
    unsigned n;

    if (!practice || mail_full || !text)
        return -1;
    n = strlen(text);
    if (n > MORSE_PLAY_TEXT)
        n = MORSE_PLAY_TEXT;
    memcpy(mail, text, n);
    mail[n] = 0;
    BARRIER();
    mail_full = 1;
    sounding = 1;                       /* busy at once, not at the radio task's turn */
    return 0;
}

void morse_play_stop(void)
{
    mail_full = 0;
    t_in = t_out;                       /* (the reader may take one more: harmless) */
    greet_end = greet_seq;              /* the greeting too */
    BARRIER();
    stop_seq++;
    sounding = 0;
}

int morse_play_busy(void)
{
    return mail_full || sounding;
}

void morse_play_touch(int c)
{
    touch = c & 3;
}

int morse_play_contacts(uint8_t *out, int max)
{
    int n = 0;
    uint32_t in = c_in;

    BARRIER();
    while (c_out != in && n < max) {
        out[n++] = contacts[c_out % MORSE_PLAY_RING];
        c_out++;
    }
    return n;
}

void morse_play_tone(const uint8_t *on, int n)
{
    for (int i = 0; i < n; i++) {
        if (t_in - t_out >= MORSE_PLAY_RING) {
            morse_play_stats.tone_lost++;
            continue;
        }
        tones[t_in % MORSE_PLAY_RING] = on[i] ? 1 : 0;
        BARRIER();
        t_in++;
    }
}

int morse_play_refused(void)
{
    if (radio_tx.on)
        return STR_MPLAY_NOT_TRANSMITTING;
    if (replay_playing())
        return STR_MPLAY_REPLAY_PLAYING;
    return 0;
}

/* ------------------------------------------------------------ the radio task */

int morse_play_paddle(int raw, int p)
{
    if (!practice) {
        paddle = 0;
        if (raw & 3)
            morse_play_cut();           /* the operator's paddle ends the greeting */
        return p;
    }
    paddle = raw & 3;
    return 0;                           /* the DSP's keyer: nothing, so no BK-IN either */
}

void morse_play_tick(void)
{
    if (!practice)
        return;
    if (c_in - c_out >= MORSE_PLAY_RING) {
        morse_play_stats.contacts_lost++;
        return;
    }
    contacts[c_in % MORSE_PLAY_RING] = (uint8_t)((paddle | touch) & 3);
    BARRIER();
    c_in++;
}

static int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

void morse_play_cut(void)
{
    uint32_t g = greet_seq;

    if (g != greet_over)
        greet_over = g;                 /* morse_play_poll goes quiet at its next turn */
}

/* the settings taken: the side tone (re)started with them; the greeting's
 * (@greet 1) or the trainer's */
static void take_settings(int greet)
{
    struct morse_tone *t = &r.t;
    int level;

    r.greet = greet;
    if (greet) {
        r.gseq = greet_seq;
        BARRIER();
        *t = greet_tone;
    } else {
        r.seq = want_seq;
        BARRIER();
        *t = want;
    }
    t->wpm = clampi(t->wpm, 5, 60);
    t->char_wpm = t->char_wpm ? clampi(t->char_wpm, t->wpm, 60) : t->wpm;
    t->pitch = clampi(t->pitch, 200, 1500);
    t->volume = clampi(t->volume, 0, 10);
    t->rise_ms = clampi(t->rise_ms, 1, 20);
    level = t->volume * MORSE_PLAY_LEVEL;
    r.started = sbx_cw_sidetone_start(MORSE_PLAY_RATE, t->pitch, t->wpm, level) == 0;
    if (r.started)
        sbx_cw_sidetone_set_rise_ms(t->rise_ms);
    if (r.started)
        sbx_cw_sidetone_set_timing(t->wpm, t->char_wpm, clampi(t->weight, 25, 75), clampi(t->extra_char, 0, 42),
                                   clampi(t->extra_word, 0, 98));
    r.step = (uint32_t)(((uint64_t)t->pitch << 32) / MORSE_PLAY_RATE);
    r.env_max = level;
    r.env_step = level / (t->rise_ms * PER_MS) + 1;
}

/* one sample of the sine at the phase */
static int sine(uint32_t ph)
{
    uint32_t q = ph >> 30, i = (ph >> 24) & 63;     /* the quarter, 64 steps in it */

    switch (q) {
    case 0: return quarter[i];
    case 1: return quarter[64 - i];
    case 2: return -quarter[i];
    default: return -quarter[64 - i];
    }
}

/* the keyed tone added to @b (@n samples): 1 if it sounded */
static int keyed(int16_t *b, int n)
{
    int any = 0;

    for (int k = 0; k < n; k++) {
        int v;

        if (r.sub == 0) {               /* a new 1 ms step */
            if (t_out != t_in) {
                r.key_on = tones[t_out % MORSE_PLAY_RING];
                BARRIER();
                t_out++;
            } else {
                r.key_on = 0;
            }
        }
        r.sub = (r.sub + 1) % PER_MS;
        if (r.key_on)
            r.env = r.env + r.env_step > r.env_max ? r.env_max : r.env + r.env_step;
        else
            r.env = r.env > r.env_step ? r.env - r.env_step : 0;
        if (!r.env) {
            r.phase = 0;
            continue;
        }
        any = 1;
        r.phase += r.step;
        v = b[k] + (int)(((int64_t)sine(r.phase) * r.env) >> 15);
        b[k] = (int16_t)clampi(v, -32767, 32767);
    }
    return any;
}

static void sound_line(int on)
{
    if (on == r.line)
        return;
    r.line = on;
    if (on) {
        play_audio_start();             /* the sound line, from silence */
        radio_replay_audio(1);          /* the DSP plays it in place of the receive audio */
        morse_play_stats.starts++;
    } else {
        radio_replay_audio(0);          /* the receive audio again */
        morse_play_stats.ends++;
    }
}

static void quiet(void)
{
    if (r.started)
        sbx_cw_sidetone_stop();
    t_out = t_in;
    r.env = 0;
    r.key_on = 0;
    r.sub = 0;
    mail_full = 0;
    sounding = 0;
    sound_line(0);
}

void morse_play_poll(void)
{
    int want_line, greet = !practice && greeting();

    if ((!practice && !greet) || morse_play_refused()) {
        if ((practice || greet) && (mail_full || t_out != t_in || r.line))
            morse_play_stats.refusals++;
        if (greet)
            greet_over = greet_seq;     /* refused (transmitting): over, not put off */
        quiet();
        return;
    }
    /* new settings once the text before them has played (a start drops
     * the queue); the greeting's at once, with its text */
    if (!r.started || r.greet != greet || (greet && r.gseq != greet_seq) ||
        (!greet && r.seq != want_seq && !sbx_cw_sidetone_busy()))
        take_settings(greet);
    if (r.stop != stop_seq) {
        r.stop = stop_seq;
        if (r.started)
            sbx_cw_sidetone_stop();
    }
    if (mail_full) {
        if (r.started && sbx_cw_sidetone_send(mail) >= 0)
            morse_play_stats.texts++;
        BARRIER();
        mail_full = 0;
    }
    want_line = (r.started && sbx_cw_sidetone_busy()) || t_out != t_in || r.env;
    if (want_line) {
        r.idle_ms = 0;
        sound_line(1);
    } else if (r.line && (r.idle_ms += 10) >= IDLE_MS) {
        sound_line(0);
    }
    if (r.line) {
        for (int k = 0; k < FEED_MAX && play_ahead_ms() < AHEAD_MS; k++) {
            int n = r.started ? sbx_cw_sidetone_read(r.buf, CHUNK) : 0;

            if (n <= 0)
                memset(r.buf, 0, sizeof r.buf);
            keyed(r.buf, CHUNK);
            if (play_audio_put(r.buf, CHUNK) <= 0) {
                quiet();
                return;
            }
            morse_play_stats.samples += CHUNK;
        }
    }
    sounding = (r.started && sbx_cw_sidetone_busy()) || mail_full;
    if (greet && !sounding && !r.line)
        greet_over = r.gseq;            /* played, and the receive audio back */
}
