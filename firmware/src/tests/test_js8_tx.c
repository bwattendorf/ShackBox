/* js8_tx: JS8 transmit (app/js8_tx.c) on the shared path (app/gen_tx.c)
 * on the PC: locked by its bench switch, the refusals (Transmit OFF first,
 * before anything is kept, armed or asked; the bench lock; no touch; USB
 * only; HF only; the signal inside 300..2700 Hz; no UTC time; busy), its
 * own source and limits (TXG_SRC_JS8), a frame asked only at a slot's
 * start and one a slot, each frame's tones as the FREQ carrier's values
 * (Q15 of 4000 Hz), the message over after its last frame (disarmed), and
 * how it ends (STOP, Transmit OFF). With the host build of shackbox-modes
 * (SBX_MODES_HOST_LIB) its own frames and tones, the page's submode table
 * checked against the library's, and the frequency samples made audio and
 * read back by our JS8 receiver, frame for frame; without, a stand-in
 * (JS8_FAKE_LIB) for all but those checks. The dictionary (js8_dict.h; here
 * a small one of our own, js8_mini.h): text in every speed with it, refused
 * in Fast without it, one packing for a whole message whenever it is
 * loaded, and nothing sent when a read of it fails. A message the library
 * refuses keys nothing: it is made once, off the air (js8_tx_check, the
 * app's own task), before its first frame may be asked for. The bench lock is opened here,
 * in this test's own process only. Fixture: W1BAW, ocean grid JJ00. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "lib.h"
#include "FreeRTOS.h"
#include "radio.h"
#include "settings.h"
#include "tx_guard.h"
#include "modes.h"
#include "shackbox_js8.h"
#include "js8_dict.h"
#include "js8_mini.h"

struct radio_state radio;
struct radio_tx_state radio_tx;
volatile int radio_want_tx = -1, radio_tx_hold, radio_tx_end, radio_tx_digital;
volatile int radio_hold, radio_held, radio_want_dsp_flash;
int dsp_from_sd = 1;
int remote_local(void) { return 1; }
int same_text(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if ((*a | 0x20) != (*b | 0x20))
            return 0;
    return *a == *b;
}
static int asks, asked_s, asked_src = -1;

void radio_tx_ask(int seconds, int src)
{
    asks++;
    asked_s = seconds;
    asked_src = src;
    radio_want_tx = seconds;
}

int radio_tx_audio_source(int src) { (void)src; return -1; }       /* compiled off */
int radio_tx_audio_feed(const int16_t *s, int n) { (void)s; (void)n; return -1; }
int play_ahead_ms(void) { return 0; }

static int32_t utc = -1;
int32_t js8_utc_ms(void) { return utc; }
void gps_grid(char *out) { out[0] = 0; }
static struct settings set;
void settings_get(struct settings *s) { *s = set; }

/* js8_dict.c's part: the small dictionary, its reads counted and made to fail */
static uint8_t mini[1000];
static uint32_t mini_n;
static int dict_ready, dict_reads, dict_fail_at = -1;

int js8_dict_ready(void) { return dict_ready; }

int js8_dict_read(void *ctx, uint32_t offset, uint8_t *buf, uint32_t len)
{
    (void)ctx;
    if (dict_fail_at >= 0 && dict_reads >= dict_fail_at)
        return -1;
    dict_reads++;
    if (offset > mini_n || len > mini_n - offset)
        return -1;
    memcpy(buf, mini + offset, len);
    return 0;
}

#ifdef JS8_FAKE_LIB
/* the stand-in: two frames, tones counting up; Fast's text (all but the
   heartbeat) only through the dictionary, a failed read refused */
int sbx_js8_frames(const char *mycall, const char *grid, const char *to, const char *text, int submode,
                   int flags, sbx_js8_read_fn read, void *ctx, char *frames, uint8_t *types, int max)
{
    (void)mycall, (void)grid, (void)to, (void)flags;
    uint8_t head[32];

    if (!text || !text[0] || submode < 0 || submode > 4 || max < 2)
        return -1;
    if (read ? read(ctx, 0, head, sizeof head) != 0 : submode == 1 && text[0] != 'H')
        return -1;
    memcpy(frames, "AAAAAAAAAAAA", 13);
    memcpy(frames + 13, "BBBBBBBBBBBB", 13);
    types[0] = SBX_JS8_FIRST;
    types[1] = SBX_JS8_LAST;
    return 2;
}
int sbx_js8_tones(int submode, const char *frame, int kind, uint8_t out[SBX_JS8_SYMBOLS])
{
    (void)submode, (void)kind;
    for (int i = 0; i < SBX_JS8_SYMBOLS; i++)
        out[i] = (uint8_t)((i + frame[0]) % 8);
    return 0;
}
#endif

#include "tx_at_dial.h"
#include "../app/gen_tx.c"
#include "../app/js8_tx.c"

/* js8_rx.c's table, which js8_tx.c uses (the receiver is the ft8 task's:
   not here); checked against the library's below */
const struct js8_sub js8_subs[JS8_SUBS] = {
    { SBX_JS8_NORMAL, 15, 500, 1920, "Normal" },
    { SBX_JS8_FAST,   10, 200, 1200, "Fast" },
    { SBX_JS8_TURBO,   6, 100,  600, "Turbo" },
    { SBX_JS8_SLOW,   30, 500, 3840, "Slow" },
};

#define HZ_20 14078000u                 /* 20 m JS8 */
#define SLOT0 (12 * 3600000)            /* noon UTC: a slot start for every submode */

static void reset(void)
{
    memset(&g, 0, sizeof g);
    memset(&t, 0, sizeof t);
    t.last_slot = -1;
    memset(&radio_tx, 0, sizeof radio_tx);
    memset((void *)unlocked, 0, sizeof unlocked);
    memset((void *)armed, 0, sizeof armed);
    radio_want_tx = -1;
    radio_tx_hold = radio_tx_end = radio_tx_digital = 0;
    radio_hold = radio_held = radio_want_dsp_flash = 0;
    radio.rx = 1;
    dsp_from_sd = 1;
    asks = 0;
    asked_src = -1;
    utc = SLOT0 - 4000;                 /* 4 s before a slot */
    memset(&set, 0, sizeof set);
    memcpy(set.ft8_call, "W1BAW", 6);
    memcpy(set.ft8_grid, "JJ00", 5);
    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_guard_operator();
    tx_guard_clock(0);
}

static void radio_takes(int keys)
{
    if (radio_want_tx > 0 && keys)
        radio_tx.on = 1;
    if (radio_want_tx == 0)
        radio_tx.on = 0;
    radio_want_tx = -1;
}

/* locked as every new mode, by its own switch; its own source's limits */
static void locked_and_rules(void)
{
    const struct tx_guard_rule *r = &tx_guard_rules[TXG_SRC_JS8];

    reset();
    CHECK_EQ(GEN_TX_BENCH_JS8, 0);
    CHECK_EQ(js8_tx_locked(), 1);
    CHECK_EQ(gen_tx_kind_of("js8"), GEN_TX_JS8);
    CHECK(host_same(gen_tx_kind_name(GEN_TX_JS8), "js8"));
    CHECK_EQ(js8_tx_send("CQ CQ", 0, 1500, HZ_20, RADIO_USB), TXG_LOCKED);
    CHECK_EQ(asks, 0);
    CHECK_EQ(gen_tx_armed(GEN_TX_JS8), 0);
    CHECK(TXG_SRC_AUTOMATIC(TXG_SRC_JS8));
    CHECK(TXG_SRC_JS8 < TXG_SRC_N);
    CHECK(r->key_s >= JS8_TX_ASK_S && r->key_s <= JS8_TX_ASK_S + 1);
    CHECK(JS8_TX_ASK_S <= tx_guard_ask_max(TXG_SRC_JS8));
    /* Slow's frame (79 symbols of 3840 samples at 12 kHz) and its start inside the ask */
    CHECK(79L * 3840 * 1000 / 12000 + 500 < JS8_TX_ASK_S * 1000L);
    CHECK(r->per_hour > 0 && r->gap_s >= 3);
    CHECK(r->gap_s < 6);                /* Turbo's frames come 6 s apart */
}

static void q15_and_band(void)
{
    CHECK_EQ(js8_tx_q15(0, 1000, 0), 8192);            /* 1000 Hz: a quarter of 4000 */
    CHECK_EQ(js8_tx_q15(0, 1500, 0), 12288);
    CHECK_EQ(js8_tx_q15(0, 1500, 7), (int)((1500.0 + 7 * 6.25) * 32768 / 4000));
    CHECK_EQ(js8_tx_q15(3, 1500, 1), (int)((1500.0 + 3.125) * 32768 / 4000));
    CHECK_EQ(js8_tx_q15(2, 1500, 7), (int)((1500.0 + 140) * 32768 / 4000));
    CHECK_EQ(js8_tx_q15(0, 1500, 8), -1);
    CHECK_EQ(js8_tx_q15(4, 1500, 0), -1);              /* Ultra not offered */
    CHECK_EQ(js8_tx_fits(0, 1500), 0);
    CHECK_EQ(js8_tx_fits(0, 299), -1);
    CHECK_EQ(js8_tx_fits(0, 2650), 0);                 /* 2650 + 8 * 6.25 = 2700 */
    CHECK_EQ(js8_tx_fits(0, 2651), -1);
    CHECK_EQ(js8_tx_fits(2, 2600), -1);                /* Turbo: 160 Hz wide */
    CHECK_EQ(js8_tx_fits(-1, 1500), -1);
}

static void refusals(void)
{
    reset();
    tx_guard_set_enabled(0);
    CHECK_EQ(js8_tx_send("CQ", 0, 1500, HZ_20, RADIO_USB), TXG_TX_OFF);
    CHECK_EQ(js8_tx_send("CQ", 0, 1500, HZ_20, RADIO_FM), TXG_TX_OFF);     /* OFF first */
    tx_guard_set_enabled(1);
    CHECK_EQ(js8_tx_send("CQ", 0, 1500, HZ_20, RADIO_USB), TXG_LOCKED);    /* the bench switch */
    CHECK_EQ(gen_tx_unlock(GEN_TX_JS8, 1, 1), 0);       /* this test's process only */
    tx_guard_clock(GEN_TX_PRESS_MS + 1);
    CHECK_EQ(js8_tx_send("CQ", 0, 1500, HZ_20, RADIO_USB), TXG_NO_OPERATOR);
    tx_guard_operator();
    CHECK_EQ(js8_tx_send("CQ", 0, 1500, HZ_20, RADIO_LSB), TXG_NO_MODE);
    CHECK_EQ(js8_tx_send("CQ", 0, 1500, HZ_20, RADIO_FM), TXG_NO_MODE);
    CHECK_EQ(js8_tx_send("CQ", 0, 1500, 50318000u, RADIO_USB), TXG_OUT_OF_BAND);
    CHECK_EQ(js8_tx_send("CQ", 0, 1500, 14400000u, RADIO_USB), TXG_OUT_OF_BAND);
    CHECK_EQ(js8_tx_send("CQ", 0, 2690, HZ_20, RADIO_USB), TXG_LOCKED);    /* over 2700 Hz */
    CHECK_EQ(js8_tx_send("CQ", 7, 1500, HZ_20, RADIO_USB), TXG_LOCKED);    /* no such submode */
    CHECK_EQ(js8_tx_send("", 0, 1500, HZ_20, RADIO_USB), TXG_LOCKED);
    CHECK_EQ(js8_tx_send(0, 0, 1500, HZ_20, RADIO_USB), TXG_LOCKED);
    CHECK_EQ(js8_tx_send("CQ\nDE", 0, 1500, HZ_20, RADIO_USB), TXG_LOCKED);
    {
        char longer[JS8_TX_TEXT + 1];

        memset(longer, 'E', JS8_TX_TEXT);
        longer[JS8_TX_TEXT] = 0;
        CHECK_EQ(js8_tx_send(longer, 0, 1500, HZ_20, RADIO_USB), TXG_LOCKED);
    }
    utc = -1;
    CHECK_EQ(js8_tx_send("CQ", 0, 1500, HZ_20, RADIO_USB), GEN_TX_NOT_READY);  /* no slots */
    utc = SLOT0 - 4000;
    set.ft8_call[0] = 0;
    CHECK_EQ(js8_tx_send("CQ", 0, 1500, HZ_20, RADIO_USB), TXG_LOCKED);    /* no call set */
    memcpy(set.ft8_call, "W1BAW", 6);
    radio_tx.on = 1;
    CHECK_EQ(js8_tx_send("CQ", 0, 1500, HZ_20, RADIO_USB), GEN_TX_BUSY);
    radio_tx.on = 0;
    dsp_from_sd = 0;
    CHECK_EQ(js8_tx_send("CQ", 0, 1500, HZ_20, RADIO_USB), GEN_TX_NOT_READY);
    dsp_from_sd = 1;
    CHECK_EQ(asks, 0);
    CHECK_EQ(gen_tx_armed(GEN_TX_JS8), 0);
    CHECK_EQ(js8_tx_busy(), 0);
}

/* the voc task's part of one frame: the values kept, their count */
#define KEEP_N (24000L * 27)
static int16_t kept[KEEP_N];

static long run_out(void)
{
    const struct dv_mode *m;
    int16_t out[LINK_TX_PER];
    long n = 0;

    radio_takes(1);
    gen_tx_poll();
    m = gen_tx_voc_mode();
    CHECK(m != 0);
    if (!m)
        return 0;
    m->tx_start();
    radio_tx_hold = 1;
    gen_tx_poll();
    while (n < KEEP_N - LINK_TX_PER) {
        int r = m->tx_sample(0, out);

        if (!r)
            break;
        memcpy(&kept[n], out, sizeof out);
        n += LINK_TX_PER;
    }
    radio_tx_hold = 0;
    gen_tx_poll();
    radio_takes(0);
    gen_tx_poll();
    return n;
}

/* the frame's tones back from its values: -1 not one of the submode's */
static int tones_of(int sub, int base, long n, uint8_t *tones)
{
    long per = js8_subs[sub].sym * 2L;

    if (n < per * SBX_JS8_SYMBOLS)
        return -1;
    for (int s = 0; s < SBX_JS8_SYMBOLS; s++) {
        int v = kept[s * per], k;

        for (long j = 0; j < per; j++)
            if (kept[s * per + j] != v)
                return -1;              /* one value a symbol */
        for (k = 0; k < 8 && js8_tx_q15(sub, base, k) != v; k++)
            ;
        if (k == 8)
            return -1;
        tones[s] = (uint8_t)k;
    }
    return 0;
}

#ifndef JS8_FAKE_LIB
/* the values made audio (12 kHz, every other sample of the 24 kHz phase)
   at its slot's start, and our receiver reading it */
static int16_t audio[12000 * 30];
static uint8_t rxmem[1000000];

static int heard(int sub, const int16_t *v, long n, int start_ms, char frames[][13], int nf)
{
    double ph = 0;
    long at = (long)start_ms * 12;
    int got, match = 0;
    uint32_t len = sizeof rxmem;

    memset(audio, 0, sizeof audio);
    for (long i = 0; i < n && at + i / 2 < (long)(sizeof audio / sizeof audio[0]); i++) {
        ph += 2 * M_PI * (v[i] * 4000.0 / 32768) / 24000;
        if (i % 2 == 0)
            audio[at + i / 2] = (int16_t)(8000 * sin(ph));
    }
    CHECK(sbx_js8_size(js8_subs[sub].lib, 100, 3100, 0) <= len);
    CHECK_EQ(sbx_js8_init(rxmem, len, js8_subs[sub].lib, 100, 3100, 0), 0);
    CHECK_EQ(sbx_js8_start(rxmem, 0), 0);
    sbx_js8_push(rxmem, audio, (uint32_t)js8_subs[sub].slot_s * 12000u);
    got = sbx_js8_finish(rxmem, 1);
    for (int i = 0; i < got; i++) {
        struct sbx_js8_decode d;

        if (sbx_js8_decode(rxmem, i, &d) == 0)
            for (int f = 0; f < nf; f++)
                match += strcmp(d.frame, frames[f]) == 0;
    }
    sbx_js8_done(rxmem);
    return match;
}
#endif

/* a message: a frame at each slot's start, one a slot, its tones the
   library's; disarmed after the last */
static void message(int sub)
{
    const struct js8_sub *s = &js8_subs[sub];
    int32_t slot_ms = s->slot_s * 1000;
    static char frames[JS8_TX_FRAMES][13];
    uint8_t types[JS8_TX_FRAMES], want[SBX_JS8_SYMBOLS], got[SBX_JS8_SYMBOLS];
    const char *text = sub == 0 ? "HELLO FROM THE BENCH" : "HEARTBEAT";
    int nf;

    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_JS8, 1, 1), 0);
    nf = sbx_js8_frames("W1BAW", "JJ00", "", text, s->lib, 0, 0, 0, frames[0], types, JS8_TX_FRAMES);
    CHECK(nf >= 1 && nf <= JS8_TX_FRAMES);
    if (nf < 1)
        return;
    CHECK_EQ(js8_tx_send(sub == 0 ? "hello from the bench" : text, sub, 1500, HZ_20, RADIO_USB), TXG_OK);
    CHECK_EQ(js8_tx_busy(), 1);
    CHECK_EQ(gen_tx_armed(GEN_TX_JS8), 1);
    CHECK_EQ(js8_tx_send("CQ", sub, 1500, HZ_20, RADIO_USB), GEN_TX_BUSY);   /* one at a time */
    js8_tx_poll();
    CHECK_EQ(asks, 0);                  /* not before the slot */
    utc = SLOT0 + s->start_ms - 1;
    js8_tx_poll();
    CHECK_EQ(asks, 0);                  /* nor before its start into the slot */
    utc++;
    js8_tx_poll();
    CHECK_EQ(asks, 0);                  /* nor before the message has been made once */
    CHECK_EQ(js8_tx_busy(), 1);
    js8_tx_check();
    for (int f = 0; f < nf; f++) {
        long n;
        int32_t at = SLOT0 + f * slot_ms + s->start_ms;

        utc = at + 20;
        tx_guard_clock((uint32_t)(f * slot_ms + 1000));
        js8_tx_poll();
        CHECK_EQ(asks, f + 1);
        CHECK_EQ(asked_src, TXG_SRC_JS8);
        CHECK_EQ(asked_s, JS8_TX_ASK_S);
        CHECK_EQ(js8_tx_frame(), f);
        n = run_out();
        CHECK_EQ(js8_tx_refused(), 0);
        CHECK_EQ(js8_tx_frames(), nf);
        CHECK_EQ(n, 2L * s->sym * SBX_JS8_SYMBOLS);    /* 79 symbols at 24 kHz, no more */
        CHECK_EQ(tones_of(sub, 1500, n, got), 0);
        CHECK_EQ(sbx_js8_tones(s->lib, frames[f], types[f], want), 0);
        CHECK(memcmp(got, want, sizeof want) == 0);
#ifndef JS8_FAKE_LIB
        {
            char one[1][13];

            memcpy(one[0], frames[f], 13);
            CHECK_EQ(heard(sub, kept, n, s->start_ms, one, 1), 1);  /* our receiver reads it back */
        }
#endif
        CHECK_EQ(gen_tx_result(), GEN_TX_DONE);
        utc = at + 5000 > SLOT0 + (f + 1) * slot_ms ? at + 200 : at + 5000;
        js8_tx_poll();
        CHECK_EQ(asks, f + 1);          /* the same slot: not again */
    }
    CHECK_EQ(js8_tx_busy(), 0);          /* over after the last */
    CHECK_EQ(gen_tx_armed(GEN_TX_JS8), 0);
    utc = SLOT0 + nf * slot_ms + s->start_ms + 10;
    js8_tx_poll();
    CHECK_EQ(asks, nf);
    printf("%s: \"%s\" as %d frame(s), each slot at +%d ms\n", s->name, text, nf, s->start_ms);
}

/* a text of the small dictionary's words in submode @sub, sent to its end:
   the frames that came out, or -1 the library refused it (nothing out).
   @late: the dictionary loaded only after the line's OK. @fail_at: the
   dictionary's read that fails, -1 none, while the message is made before
   it is keyed, or with @keyed only once it is on the air */
static int text_made(int sub, int have, int late, int fail_at, int keyed, char frames[][13], int nf,
                     const uint8_t *types)
{
    const struct js8_sub *s = &js8_subs[sub];
    int f = 0;

    reset();
    dict_ready = have;
    CHECK_EQ(gen_tx_unlock(GEN_TX_JS8, 1, 1), 0);
    CHECK_EQ(js8_tx_send("world world hello", sub, 1500, HZ_20, RADIO_USB), TXG_OK);
    CHECK_EQ(js8_tx_near(), 1);         /* the dictionary's file left alone from now */
    if (late)
        dict_ready = 1;
    dict_reads = 0;
    dict_fail_at = keyed ? -1 : fail_at;
    js8_tx_check();
    dict_reads = 0;
    dict_fail_at = keyed ? fail_at : -1;
    for (; js8_tx_busy() && f < JS8_TX_FRAMES; f++) {
        uint8_t want[SBX_JS8_SYMBOLS], got[SBX_JS8_SYMBOLS];
        long n;

        utc = SLOT0 + f * s->slot_s * 1000 + s->start_ms + 20;
        tx_guard_clock((uint32_t)(f * s->slot_s * 1000 + 1000));
        js8_tx_poll();
        if (js8_tx_refused()) {         /* refused before it was keyed: nothing asked, not a block out */
            CHECK_EQ(asks, 0);
            CHECK_EQ(gen_tx_state(), GEN_TX_IDLE);
            CHECK_EQ(radio_tx_digital, 0);
            CHECK_EQ(js8_tx_busy(), 0);
            CHECK_EQ(gen_tx_armed(GEN_TX_JS8), 0);
            CHECK_EQ(js8_tx_near(), 0);
            CHECK_EQ(keyed, 0);
            return -1;
        }
        CHECK_EQ(asks, f + 1);
        n = run_out();
        js8_tx_poll();
        if (js8_tx_refused()) {
            CHECK_EQ(keyed, 1);         /* what the first making can tell never gets this far */
            CHECK_EQ(n, 0);             /* no tone of it */
            CHECK_EQ(js8_tx_busy(), 0);
            CHECK_EQ(gen_tx_armed(GEN_TX_JS8), 0);
            CHECK_EQ(js8_tx_near(), 0);
            return -1;
        }
        CHECK(f < nf);
        if (f >= nf)
            break;
        CHECK_EQ(tones_of(sub, 1500, n, got), 0);
        CHECK_EQ(sbx_js8_tones(s->lib, frames[f], types[f], want), 0);
        CHECK(memcmp(got, want, sizeof want) == 0);
    }
    CHECK_EQ(js8_tx_busy(), 0);
    return f;
}

static int text_out(int sub, int have, int late, char frames[][13], int nf, const uint8_t *types)
{
    return text_made(sub, have, late, -1, 0, frames, nf, types);
}

static void dictionary(void)
{
    static char with[JS8_TX_FRAMES][13], without[JS8_TX_FRAMES][13];
    uint8_t tw[JS8_TX_FRAMES], to[JS8_TX_FRAMES];
    const char *text = "WORLD WORLD HELLO";
    int nw, no, all;

    mini_n = js8_mini(mini);
    /* Fast: no text without it (as before), text with it */
    CHECK_EQ(sbx_js8_frames("W1BAW", "JJ00", "", text, SBX_JS8_FAST, 0, 0, 0, without[0], to, JS8_TX_FRAMES), -1);
    CHECK_EQ(text_out(1, 0, 0, without, 0, to), -1);
    for (int sub = 1; sub < JS8_SUBS; sub++) {
        dict_reads = 0;
        nw = sbx_js8_frames("W1BAW", "JJ00", "", text, js8_subs[sub].lib, 0, js8_dict_read, 0, with[0], tw,
                            JS8_TX_FRAMES);
        all = dict_reads;
        CHECK(nw >= 1 && all >= 1);
        CHECK_EQ(text_out(sub, 1, 0, with, nw, tw), nw);
        /* loaded after the OK: this message as it was at the OK */
        if (sub == 1)
            CHECK_EQ(text_out(sub, 0, 1, with, 0, tw), -1);
        /* any read failing: nothing of it sent */
        for (int k = 0; k < all; k += all > 40 ? 7 : 1) {
            CHECK_EQ(text_made(sub, 1, 0, k, 0, with, 0, tw), -1);
            CHECK_EQ(text_made(sub, 1, 0, k, 1, with, 0, tw), -1);
            dict_fail_at = -1;
        }
    }
    /* Normal: Huffman without it, whole, also when it is loaded in between */
    no = sbx_js8_frames("W1BAW", "JJ00", "", text, SBX_JS8_NORMAL, 0, 0, 0, without[0], to, JS8_TX_FRAMES);
    nw = sbx_js8_frames("W1BAW", "JJ00", "", text, SBX_JS8_NORMAL, 0, js8_dict_read, 0, with[0], tw, JS8_TX_FRAMES);
    CHECK(no >= 2 && nw >= 1);
#ifndef JS8_FAKE_LIB
    CHECK(strcmp(with[0], without[0]) != 0);    /* the packings differ */
#endif
    CHECK_EQ(text_out(0, 0, 0, without, no, to), no);
    CHECK_EQ(text_out(0, 0, 1, without, no, to), no);
    CHECK_EQ(text_out(0, 1, 0, with, nw, tw), nw);
    CHECK_EQ(text_made(0, 1, 0, 0, 0, with, 0, tw), -1);        /* not Huffman instead */
    CHECK_EQ(text_made(0, 1, 0, 0, 1, with, 0, tw), -1);
    dict_fail_at = -1;
    dict_ready = 0;
    printf("text with the dictionary: %d frame(s) in Normal (%d without)\n", nw, no);
}

/* the answer about one message is never another's: stopped while its answer
   is out, the next one waits for its own */
static void own_answer(void)
{
    mini_n = js8_mini(mini);
    dict_fail_at = -1;
    dict_ready = 0;
    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_JS8, 1, 1), 0);
    CHECK_EQ(js8_tx_send("HEARTBEAT", 1, 1500, HZ_20, RADIO_USB), TXG_OK);
    js8_tx_check();                     /* this one can be sent */
    js8_tx_stop();
    js8_tx_poll();
    CHECK_EQ(js8_tx_busy(), 0);
    CHECK_EQ(js8_tx_send("WORLD WORLD HELLO", 1, 1500, HZ_20, RADIO_USB), TXG_OK);  /* Fast, no dictionary: not */
    utc = SLOT0 + 210;
    js8_tx_poll();
    CHECK_EQ(asks, 0);
    CHECK_EQ(js8_tx_refused(), 0);      /* not known yet */
    js8_tx_check();
    js8_tx_poll();
    CHECK_EQ(asks, 0);
    CHECK_EQ(js8_tx_refused(), 1);
    CHECK_EQ(js8_tx_busy(), 0);
    CHECK_EQ(js8_tx_send("HEARTBEAT", 1, 1500, HZ_20, RADIO_USB), TXG_OK);
    CHECK_EQ(js8_tx_refused(), 0);
    js8_tx_poll();
    CHECK_EQ(asks, 0);
    js8_tx_check();
    js8_tx_poll();                      /* the same slot, still inside its start */
    CHECK_EQ(asks, 1);
    CHECK_EQ(js8_tx_near(), 1);
}

static void ending(void)
{
    /* STOP while a frame is on the air: the message ends */
    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_JS8, 1, 1), 0);
    CHECK_EQ(js8_tx_send("HELLO FROM THE BENCH", 0, 1500, HZ_20, RADIO_USB), TXG_OK);
    js8_tx_check();
    utc = SLOT0 + 510;
    js8_tx_poll();
    CHECK_EQ(asks, 1);
    radio_takes(1);
    gen_tx_poll();
    js8_tx_stop();
    gen_tx_poll();
    CHECK_EQ(radio_want_tx, 0);
    radio_takes(0);
    gen_tx_poll();
    js8_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_STOPPED);
    CHECK_EQ(js8_tx_busy(), 0);
    utc = SLOT0 + 15510;
    js8_tx_poll();
    CHECK_EQ(asks, 1);                  /* no next frame */
    /* Transmit OFF while waiting for the slot: nothing asked */
    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_JS8, 1, 1), 0);
    CHECK_EQ(js8_tx_send("HEARTBEAT", 1, 1500, HZ_20, RADIO_USB), TXG_OK);
    js8_tx_check();
    tx_guard_set_enabled(0);
    utc = SLOT0 + 210;
    js8_tx_poll();
    CHECK_EQ(asks, 0);
    CHECK_EQ(js8_tx_busy(), 0);
    tx_guard_set_enabled(1);
    /* the time lost while waiting: the message ends, nothing asked */
    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_JS8, 1, 1), 0);
    CHECK_EQ(js8_tx_send("HEARTBEAT", 1, 1500, HZ_20, RADIO_USB), TXG_OK);
    utc = -1;
    js8_tx_poll();
    CHECK_EQ(asks, 0);
    CHECK_EQ(js8_tx_busy(), 0);
    CHECK_EQ(js8_tx_last_why(), GEN_TX_NOT_READY);
    /* locked again (the console's "gen_tx lock js8") while waiting */
    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_JS8, 1, 1), 0);
    CHECK_EQ(js8_tx_send("HEARTBEAT", 1, 1500, HZ_20, RADIO_USB), TXG_OK);
    js8_tx_check();
    CHECK_EQ(gen_tx_unlock(GEN_TX_JS8, 0, 0), 0);
    utc = SLOT0 + 210;
    js8_tx_poll();
    CHECK_EQ(asks, 0);
    CHECK_EQ(js8_tx_busy(), 0);
}

#ifndef JS8_FAKE_LIB
static void table(void)
{
    for (int i = 0; i < JS8_SUBS; i++) {
        CHECK_EQ(sbx_js8_slot_seconds(js8_subs[i].lib), js8_subs[i].slot_s);
        CHECK_EQ(sbx_js8_start_ms(js8_subs[i].lib), js8_subs[i].start_ms);
        CHECK_EQ(sbx_js8_symbol_samples(js8_subs[i].lib), js8_subs[i].sym);
    }
}
#endif

/* the time's source changes while a transmission is out (rtos/ontime.h: the
 * GPS, the network, the PC, or none any more): the clock steps, and nothing
 * moves: not asked again, not stopped */
static void clock_steps(void)
{
    static const int32_t step[] = { 400, -400, 1000, -1000, 7000, -7000, 60000 };
    int32_t at;

    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_JS8, 1, 1), 0);
    CHECK_EQ(js8_tx_send("HEARTBEAT", 0, 1500, HZ_20, RADIO_USB), TXG_OK);
    js8_tx_check();
    for (int i = 0; i < 13000 && !asks; i++) {
        utc += 10;
        js8_tx_poll();
    }
    CHECK_EQ(asks, 1);
    radio_takes(1);
    gen_tx_poll();
    radio_tx_hold = 1;                  /* the voc task: sending */
    gen_tx_poll();
    at = utc;
    for (unsigned i = 0; i <= sizeof step / sizeof step[0]; i++) {
        utc = i < sizeof step / sizeof step[0] ? at + step[i] : -1;
        js8_tx_poll();
        gen_tx_poll();
        CHECK_EQ(asks, 1);
        CHECK_EQ(radio_want_tx, -1);
        CHECK_EQ(gen_tx_state(), GEN_TX_ON);
        CHECK_EQ(radio_tx.on, 1);
    }
}

int main(void)
{
#ifdef JS8_FAKE_LIB
    printf("frames and tones: the test's stand-in (no host build of shackbox-modes)\n");
#else
    printf("frames, tones and receiver: shackbox-modes' own (its host build)\n");
    table();
#endif
    locked_and_rules();
    q15_and_band();
    refusals();
    for (int sub = 0; sub < JS8_SUBS; sub++)
        message(sub);
    dictionary();
    own_answer();
    ending();
    clock_steps();
    return check_done("test_js8_tx");
}
