/* JT9.BIN's work: see weak_run.h */
#include <string.h>
#include "shackbox_jt9.h"
#include "shackbox_rxmode.h"
#include "rx_feed.h"
#include "weak_run.h"
#if WEAK_OWN_CODES
#include "shackbox_fst4w.h"
#include "shackbox_msk144.h"
#endif

#define MSK_SAMPLES (WEAK_MSK_SLOT_S * WEAK_RATE)
#define JT9_FMIN    1000                /* the sync tone searched, Hz: 1778 Hz from here */
#define JT9_FMAX    2778
#define JT9_END_MS  53000               /* JT9's 49 s signal from second 1 is in: decoded from here, so that an answer
                                           can go in the next minute (the receiver looks for starts to 5.8 s; one
                                           more than 3 s late loses its end) */
#define LATE_MS     1000                /* begun later than this: not decoded */

#if WEAK_OWN_CODES
static int16_t msk_slot[MSK_SAMPLES];   /* MSK144's slot: decoded whole at its end */
#endif
static struct weak_line lines[WEAK_LINES];

static struct {
    int mode, in_slot, late, busy, jt9_held, last_n, had_slot;
    uint32_t slot_utc, taken, n_lines, head, slots, decodes;
} w = { WEAK_JT9, 0, 0, 0, 0, -1, 0, 0, 0, 0, 0, 0, 0 };

uint32_t weak_run_period_s(int mode)
{
    return mode == WEAK_JT9 ? 60u : mode == WEAK_FST4W ? 120u : (uint32_t)WEAK_MSK_SLOT_S;
}

const char *weak_run_name(int mode)
{
    return mode == WEAK_MSK144 ? "MSK144" : mode == WEAK_JT9 ? "JT9" : mode == WEAK_FST4W ? "FST4W" : "?";
}

static int offered(int mode)
{
    return mode == WEAK_JT9 || (WEAK_OWN_CODES && (mode == WEAK_MSK144 || mode == WEAK_FST4W));
}

int weak_run_next_mode(int mode)
{
#if WEAK_OWN_CODES
    return mode == WEAK_JT9 ? WEAK_MSK144 : mode == WEAK_MSK144 ? WEAK_FST4W : WEAK_JT9;
#else
    (void)mode;
    return WEAK_JT9;                    /* the only one */
#endif
}

uint32_t weak_run_slot_of(int mode, uint64_t utc_ms, uint32_t *into_ms)
{
    uint64_t p = (uint64_t)weak_run_period_s(mode) * 1000u;

    *into_ms = (uint32_t)(utc_ms % p);
    return (uint32_t)((utc_ms - utc_ms % p) / 1000u);
}

static void jt9_let_go(void)
{
    if (w.jt9_held)
        sbx_rxmode_release(SBX_RXMODE_JT9);
    w.jt9_held = 0;
}

int weak_run_set_mode(int mode)
{
    if (!offered(mode))
        return -1;
    w.in_slot = 0;
    if (mode == WEAK_JT9 && !w.jt9_held) {
        if (sbx_rxmode_claim(SBX_RXMODE_JT9) != 0) {
            w.busy = -1;
            return -1;
        }
        w.jt9_held = 1;
    }
    if (mode != WEAK_JT9)
        jt9_let_go();
    w.busy = 0;
    w.mode = mode;
    w.last_n = -1;
    w.had_slot = 0;                     /* the next slot boundary from this mode's clock */
    return 0;
}

void weak_run_begin(uint32_t slot_utc, uint32_t late_ms)
{
    w.slot_utc = slot_utc;
    w.taken = 0;
    w.late = late_ms > LATE_MS;
    w.in_slot = 1;
    if (w.late)
        return;
    if (w.mode == WEAK_JT9)
        w.in_slot = sbx_jt9_start(JT9_FMIN, JT9_FMAX) == 0;
#if WEAK_OWN_CODES
    else if (w.mode == WEAK_FST4W)
        sbx_fst4w_start();
#endif
}

void weak_run_audio(const int16_t *x, int n)
{
    if (!w.in_slot || !x || n <= 0)
        return;
    if (!w.late) {
        if (w.mode == WEAK_JT9) {
            sbx_jt9_push(x, (uint32_t)n);
#if WEAK_OWN_CODES
        } else if (w.mode == WEAK_MSK144) {
            uint32_t room = MSK_SAMPLES - w.taken, k = (uint32_t)n < room ? (uint32_t)n : room;

            memcpy(&msk_slot[w.taken], x, k * sizeof x[0]);
        } else {
            sbx_fst4w_push(x, (uint32_t)n);
#endif
        }
    }
    w.taken += (uint32_t)n;
    if (w.mode == WEAK_MSK144 && w.taken > MSK_SAMPLES)
        w.taken = MSK_SAMPLES;
}

static void put(const char *text, int16_t snr, int16_t dt_ds, int32_t freq_dhz, int frames)
{
    struct weak_line *l = &lines[w.head];

    memset(l, 0, sizeof *l);
    l->slot_utc = w.slot_utc;
    l->mode = (uint8_t)w.mode;
    for (int i = 0; i < WEAK_TEXT - 1 && text[i]; i++)  /* no strncpy here: lib.h's own */
        l->text[i] = text[i];
    l->snr_db = snr;
    l->dt_ds = dt_ds;
    l->freq_dhz = freq_dhz;
    l->frames = (uint8_t)(frames > 255 ? 255 : frames < 0 ? 0 : frames);
    w.head = (w.head + 1) % WEAK_LINES;
    if (w.n_lines < WEAK_LINES)
        w.n_lines++;
    w.decodes++;
}

#if WEAK_OWN_CODES
static void two(char *o, int v)
{
    o[0] = (char)('0' + v / 10 % 10);
    o[1] = (char)('0' + v % 10);
}
#endif

int weak_run_end(void)
{
    int n = 0;

    if (!w.in_slot)
        return -1;
    w.in_slot = 0;
    if (w.late)
        return -1;
    if (0) {
#if WEAK_OWN_CODES
    } else if (w.mode == WEAK_MSK144) {
        struct sbx_msk144_decode d[SBX_MSK144_MAX_DECODES];

        n = sbx_msk144_decode(msk_slot, (int)w.taken, d, SBX_MSK144_MAX_DECODES);
        for (int i = 0; i < n; i++)
            put(d[i].text, d[i].snr_db, (int16_t)(d[i].start_sample / (WEAK_RATE / 10)),
                (1500 + d[i].freq_off_hz) * 10, d[i].frames);
#endif
    } else if (w.mode == WEAK_JT9) {
        struct sbx_jt9_decode d;
        int got = sbx_jt9_finish();

        for (int i = 0; i < got; i++)
            if (!sbx_jt9_decode(i, &d)) {
                put(d.text, d.snr_db, (int16_t)(d.dt_cs / 10), d.freq_dhz, 0);
                n++;
            }
#if WEAK_OWN_CODES
    } else {
        struct sbx_fst4w_spot s;
        int got = sbx_fst4w_finish();

        for (int i = 0; i < got; i++)
            if (!sbx_fst4w_spot(i, &s)) {
                char t[WEAK_TEXT];
                size_t a = 0, b = 0;

                while (a < sizeof s.call && s.call[a])
                    a++;
                while (b < sizeof s.grid && s.grid[b])
                    b++;

                memcpy(t, s.call, a);
                t[a] = ' ';
                memcpy(t + a + 1, s.grid, b);
                t[a + 1 + b] = ' ';
                two(t + a + 2 + b, s.dbm < 0 ? 0 : s.dbm);
                t[a + 4 + b] = 0;
                put(t, s.snr_db, s.dt_ds, s.freq_dhz, 0);
                n++;
            }
#endif
    }
    w.slots++;
    w.last_n = n;
    return n;
}

void weak_run_abort(void)
{
    w.in_slot = 0;
}

int weak_run_step(uint64_t utc_ms, uint32_t written)
{
    uint32_t into, s, b, at, per_16k = 16u;
    int r = 0;

    if (!utc_ms) {                      /* no time: no slots */
        weak_run_abort();
        rx_feed_seek(written);
        return 0;
    }
    s = weak_run_slot_of(w.mode, utc_ms, &into);
    b = written - into * per_16k;       /* the slot's first sample (16 kHz) */
    if (!w.had_slot || (int32_t)(s - w.slot_utc) > 0) {
        if (w.in_slot) {                /* the last slot's audio, then it decoded */
            if ((int32_t)(b - rx_feed_read_at()) > 0)
                rx_feed_pump(b);
            r = weak_run_end() >= 0 ? 1 : 0;
        }
        at = rx_feed_read_at();
        if ((int32_t)(b - at) >= 0 && rx_feed_seek(b) == 0)
            weak_run_begin(s, 0);
        else
            weak_run_begin(s, (int32_t)(b - at) >= 0 ? into : (at - b) / per_16k);
        w.had_slot = 1;
    }
    if (w.mode == WEAK_JT9 && w.in_slot && into >= JT9_END_MS) {
        rx_feed_pump(written);
        if (weak_run_end() >= 0)        /* the rest of the minute is dropped */
            r = 1;
    }
    rx_feed_pump(written);
    return r;
}

void weak_run_stop(void)
{
    w.in_slot = 0;
    jt9_let_go();
}

void weak_run_status(struct weak_status *s)
{
    memset(s, 0, sizeof *s);
    s->mode = w.mode;
    s->in_slot = w.in_slot && !w.late;
    s->slot_utc = w.slot_utc;
    s->slot_ms = (uint32_t)((uint64_t)w.taken * 1000u / WEAK_RATE);
    s->slots = w.slots;
    s->decodes = w.decodes;
    s->last_n = w.last_n;
    s->busy = w.busy;
}

int weak_run_lines(struct weak_line *out, int max)
{
    int n = 0;

    for (uint32_t i = 0; i < w.n_lines && n < max; i++)
        out[n++] = lines[(w.head + WEAK_LINES - 1 - i) % WEAK_LINES];
    return n;
}

void weak_run_clear(void)
{
    w.n_lines = 0;
    w.head = 0;
}
