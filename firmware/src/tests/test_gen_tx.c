/* gen_tx: the shared path for program-made transmissions (app/gen_tx.c)
 * on the PC: the locks (each mode's bench switch, the console's unlock),
 * arming only by a touch on the panel, every refusal of a start in its
 * order with nothing asked, the one way it asks (radio_tx_ask with the
 * mode's seconds and source), both carriers run to their end with
 * radio.c played by the test, and every other end: refused, cut,
 * stopped, Transmit OFF, the lock, disarmed, too long. The AUDIO
 * carrier's 12-to-48 kHz interpolator: gain, flatness, images. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "FreeRTOS.h"
#include "radio.h"
#include "tx_guard.h"
#include "modes.h"

struct radio_state radio;
struct radio_tx_state radio_tx;
volatile int radio_want_tx = -1, radio_tx_hold, radio_tx_end, radio_tx_digital;
volatile int radio_hold, radio_held, radio_want_dsp_flash;
int dsp_from_sd;
static int local = 1;
int remote_local(void) { return local; }
int same_text(const char *a, const char *b)       /* remote/console.c: case ignored */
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

/* the ARM's sound: refused unless the test turns it on (as
 * TX_AUDIO_ARM_ENABLED 0 does in the firmware) */
static int audio_enabled, audio_src = RADIO_TX_AUDIO_AUTO, src_calls;
static long fed;                        /* samples at 48 kHz */
static int ahead_ms;                    /* the ring's fill, as the test drains it */
static int16_t fed_buf[48000 * 4];

int radio_tx_audio_source(int src)
{
    src_calls++;
    if (!audio_enabled)
        return -1;
    audio_src = src;
    return 0;
}

int radio_tx_audio_feed(const int16_t *s, int n)
{
    if (!audio_enabled || audio_src != RADIO_TX_AUDIO_ARM)
        return -1;
    for (int i = 0; i < n; i++)
        if (fed + i < (long)(sizeof fed_buf / sizeof fed_buf[0]))
            fed_buf[fed + i] = s[i];
    fed += n;
    ahead_ms += n / 48;
    return n;
}

int play_ahead_ms(void)
{
    return ahead_ms;
}

#include "tx_at_dial.h"
#include "../app/gen_tx.c"

#define HZ_14 14095600u
#define HZ_FDV 14236000u                /* FreeDV is voice: in 20 m's phone segment (tx_guard_seg_why, #266) */

/* ---- the modes the tests use */
static int f_starts, f_stops, f_left;
static void f_start(void) { f_starts++; f_left = 30; }
static void f_stop(void) { f_stops++; f_left = 0; }
static int f_freq(int16_t mic, int16_t *out)
{
    (void)mic;
    for (int k = 0; k < LINK_TX_PER; k++)
        out[k] = 12288;                 /* 1500 Hz */
    return f_left-- > 0;
}

static const struct gen_tx_mode fm = {
    .name = "TESTF", .kind = GEN_TX_WSPR, .src = TXG_SRC_WSPR, .carrier = GEN_TX_FREQ,
    .modes = 1u << RADIO_USB, .ask_s = 116, .start = f_start, .stop = f_stop, .freq = f_freq,
};

static int a_starts, a_stops;
static long a_left, a_made;
static void a_start(void) { a_starts++; a_left = 1000; a_made = 0; }
static void a_stop(void) { a_stops++; }
static int a_audio(int16_t *out, int n)
{
    int k = 0;

    for (; k < n && a_left > 0; k++, a_left--, a_made++)
        out[k] = 1000;                  /* DC: the interpolator's output is 1000 too */
    return k;
}

static const struct gen_tx_mode am = {
    .name = "TESTA", .kind = GEN_TX_PSK, .src = TXG_SRC_AUTO, .carrier = GEN_TX_AUDIO,
    .modes = 1u << RADIO_USB | 1u << RADIO_LSB, .ask_s = 30, .lead_ms = 100, .tail_ms = 50,
    .start = a_start, .stop = a_stop, .audio = a_audio,
};

/* ---- radio.c, played by the test */
static void radio_takes(int keys)
{
    if (radio_want_tx > 0 && keys)
        radio_tx.on = 1;
    if (radio_want_tx == 0)
        radio_tx.on = 0;
    radio_want_tx = -1;
}

static void tick(int ms)
{
    host_rtos_ticks += (TickType_t)ms;
}

static void reset(void)
{
    gen_tx_poll();
    memset(&g, 0, sizeof g);
    memset(&radio_tx, 0, sizeof radio_tx);
    memset((void *)unlocked, 0, sizeof unlocked);
    memset((void *)armed, 0, sizeof armed);
    radio_want_tx = -1;
    radio_tx_hold = radio_tx_end = radio_tx_digital = 0;
    radio_hold = radio_held = radio_want_dsp_flash = 0;
    radio.rx = 1;
    radio.hz = HZ_14;
    radio.mode = RADIO_USB;
    dsp_from_sd = 1;
    local = 1;
    asks = 0;
    asked_s = 0;
    asked_src = -1;
    audio_enabled = 0;
    audio_src = RADIO_TX_AUDIO_AUTO;
    src_calls = 0;
    fed = 0;
    ahead_ms = 0;
    f_starts = f_stops = 0;
    a_starts = a_stops = 0;
    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_guard_operator();
    tx_guard_clock(0);
}

/* unlocked from the USB console and armed by a touch just now */
static void ready_to_go(int kind)
{
    CHECK_EQ(gen_tx_unlock(kind, 1, 1), 0);
    tx_guard_operator();
    CHECK_EQ(gen_tx_arm(kind), TXG_OK);
}

/* Each mode is locked by its bench switch until the bench check; the
 * console unlocks it only from USB, locks it from anywhere */
static void locks(void)
{
    reset();
    CHECK_EQ(GEN_TX_BENCH_FT8, 0);
    CHECK_EQ(GEN_TX_BENCH_WSPR, 0);
    CHECK_EQ(GEN_TX_BENCH_PSK, 0);
    CHECK_EQ(GEN_TX_BENCH_FT4, 0);
    CHECK_EQ(GEN_TX_BENCH_SSTV, 0);
    CHECK_EQ(GEN_TX_BENCH_JT65, 0);
    CHECK_EQ(GEN_TX_BENCH_OLIVIA, 0);
    CHECK_EQ(GEN_TX_BENCH_JS8, 0);                      /* JS8: locked until its bench check */
    CHECK_EQ(GEN_TX_BENCH_JT9, 0);                      /* JT9: the same, and as it ships (test_tx_open) */
    for (int k = -1; k <= GEN_TX_KINDS; k++)
        CHECK_EQ(gen_tx_locked(k), 1);
    CHECK_EQ(gen_tx_unlock(GEN_TX_WSPR, 1, 0), -1);     /* Wi-Fi, Bluetooth */
    CHECK_EQ(gen_tx_locked(GEN_TX_WSPR), 1);
    CHECK_EQ(gen_tx_unlock(GEN_TX_WSPR, 1, 1), 0);
    CHECK_EQ(gen_tx_locked(GEN_TX_WSPR), 0);
    CHECK_EQ(gen_tx_locked(GEN_TX_FT8), 1);             /* one mode at a time */
    CHECK_EQ(gen_tx_unlock(GEN_TX_KINDS, 1, 1), -1);
    CHECK_EQ(gen_tx_unlock(GEN_TX_WSPR, 0, 0), 0);      /* locking: from anywhere */
    CHECK_EQ(gen_tx_locked(GEN_TX_WSPR), 1);
    CHECK_EQ(gen_tx_kind_of("WSPR"), GEN_TX_WSPR);
    CHECK_EQ(gen_tx_kind_of("ft8"), GEN_TX_FT8);
    CHECK_EQ(gen_tx_kind_of("sstv"), GEN_TX_SSTV);
    CHECK_EQ(gen_tx_kind_of("jt65"), GEN_TX_JT65);
    CHECK_EQ(gen_tx_kind_of("Olivia"), GEN_TX_OLIVIA);
    CHECK_EQ(gen_tx_kind_of("JS8"), GEN_TX_JS8);
    CHECK_EQ(gen_tx_kind_of("jt9"), GEN_TX_JT9);
    CHECK_EQ(gen_tx_kind_of("q65"), -1);               /* no such mode on the path */
    CHECK_EQ(gen_tx_kind_of(0), -1);
    CHECK(host_same(gen_tx_kind_name(GEN_TX_PSK), "psk"));
    CHECK(host_same(gen_tx_kind_name(99), "?"));
    /* the antenna sweep: locked the same way, its own name */
    CHECK_EQ(GEN_TX_BENCH_SWEEP, 0);
    CHECK_EQ(gen_tx_locked(GEN_TX_SWEEP), 1);
    CHECK_EQ(gen_tx_kind_of("sweep"), GEN_TX_SWEEP);
    CHECK(host_same(gen_tx_kind_name(GEN_TX_SWEEP), "sweep"));
    CHECK_EQ(gen_tx_unlock(GEN_TX_SWEEP, 1, 0), -1);    /* not from Wi-Fi or Bluetooth */
    CHECK_EQ(gen_tx_locked(GEN_TX_SWEEP), 1);
    CHECK_EQ(gen_tx_unlock(GEN_TX_SWEEP, 1, 1), 0);
    CHECK_EQ(gen_tx_locked(GEN_TX_SWEEP), 0);
    CHECK_EQ(gen_tx_locked(GEN_TX_APRS), 1);
    tx_guard_operator();
    CHECK_EQ(gen_tx_arm(GEN_TX_SWEEP), TXG_OK);
    CHECK_EQ(gen_tx_armed(GEN_TX_SWEEP), 1);
    CHECK_EQ(gen_tx_unlock(GEN_TX_SWEEP, 0, 0), 0);     /* locked again: disarmed */
    CHECK_EQ(gen_tx_armed(GEN_TX_SWEEP), 0);
    CHECK_EQ(gen_tx_locked(GEN_TX_SWEEP), 1);
    /* FreeDV: its lock is tx_guard's refusal in FreeDV, opened only from
     * the USB console, closed from anywhere (test_fdv_tx: what it refuses) */
    reset();
    CHECK_EQ(GEN_TX_BENCH_FDV, 0);
    CHECK_EQ(gen_tx_kind_of("freedv"), GEN_TX_FDV);
    CHECK(host_same(gen_tx_kind_name(GEN_TX_FDV), "freedv"));
    CHECK_EQ(gen_tx_locked(GEN_TX_FDV), 1);
    CHECK_EQ(tx_guard_fdv_locked(), 1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, HZ_FDV, RADIO_FDV, 0), TXG_LOCKED);
    CHECK_EQ(gen_tx_unlock(GEN_TX_FDV, 1, 0), -1);      /* not from Wi-Fi or Bluetooth */
    CHECK_EQ(gen_tx_locked(GEN_TX_FDV), 1);
    CHECK_EQ(tx_guard_fdv_locked(), 1);
    CHECK_EQ(gen_tx_unlock(GEN_TX_FDV, 1, 1), 0);
    CHECK_EQ(gen_tx_locked(GEN_TX_FDV), 0);
    CHECK_EQ(tx_guard_fdv_locked(), 0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, HZ_FDV, RADIO_FDV, 0), TXG_OK);
    CHECK_EQ(gen_tx_locked(GEN_TX_WSPR), 1);            /* one mode at a time */
    CHECK_EQ(gen_tx_unlock(GEN_TX_FDV, 0, 0), 0);
    CHECK_EQ(gen_tx_locked(GEN_TX_FDV), 1);
    CHECK_EQ(tx_guard_fdv_locked(), 1);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, HZ_FDV, RADIO_FDV, 0), TXG_LOCKED);
    CHECK_EQ(gen_tx_unlock(GEN_TX_FDV, 1, 1), 0);
    tx_guard_set_enabled(0);                            /* Transmit OFF still first */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, HZ_FDV, RADIO_FDV, 0), TXG_TX_OFF);
}

/* Arming: Transmit OFF first, then the lock, then a touch on the panel
 * in the last GEN_TX_PRESS_MS; one mode armed at a time */
static void arming(void)
{
    reset();
    tx_guard_set_enabled(0);
    CHECK_EQ(gen_tx_arm(GEN_TX_WSPR), TXG_TX_OFF);      /* OFF first, locked or not */
    CHECK_EQ(gen_tx_unlock(GEN_TX_WSPR, 1, 1), 0);
    CHECK_EQ(gen_tx_arm(GEN_TX_WSPR), TXG_TX_OFF);
    tx_guard_set_enabled(1);
    CHECK_EQ(gen_tx_arm(GEN_TX_FT8), TXG_LOCKED);
    CHECK_EQ(gen_tx_arm(-1), TXG_LOCKED);
    tx_guard_clock(GEN_TX_PRESS_MS + 1);                /* nobody touched it lately */
    CHECK_EQ(gen_tx_arm(GEN_TX_WSPR), TXG_NO_OPERATOR);
    CHECK_EQ(gen_tx_armed(GEN_TX_WSPR), 0);
    tx_guard_operator();                                /* a key on the page */
    CHECK_EQ(gen_tx_arm(GEN_TX_WSPR), TXG_OK);
    CHECK_EQ(gen_tx_armed(GEN_TX_WSPR), 1);
    CHECK_EQ(gen_tx_unlock(GEN_TX_FT8, 1, 1), 0);
    CHECK_EQ(gen_tx_arm(GEN_TX_FT8), TXG_OK);
    CHECK_EQ(gen_tx_armed(GEN_TX_FT8), 1);
    CHECK_EQ(gen_tx_armed(GEN_TX_WSPR), 0);             /* the other disarmed */
    CHECK_EQ(gen_tx_unlock(GEN_TX_FT8, 0, 0), 0);       /* locking disarms */
    CHECK_EQ(gen_tx_armed(GEN_TX_FT8), 0);
    CHECK_EQ(asks, 0);                                  /* arming keys nothing */
}

/* Every refusal of a start, in order; nothing asked, nothing changed */
static void refusals(void)
{
    reset();
    tx_guard_set_enabled(0);
    CHECK_EQ(gen_tx_start(&fm, HZ_14, RADIO_USB), TXG_TX_OFF);     /* locked, not armed: OFF first */
    tx_guard_set_enabled(1);
    CHECK_EQ(gen_tx_start(&fm, HZ_14, RADIO_USB), TXG_LOCKED);     /* locked */
    CHECK_EQ(gen_tx_start(0, HZ_14, RADIO_USB), TXG_LOCKED);
    CHECK_EQ(gen_tx_unlock(GEN_TX_WSPR, 1, 1), 0);
    CHECK_EQ(gen_tx_start(&fm, HZ_14, RADIO_USB), GEN_TX_NOT_ARMED);     /* not armed: no press */
    tx_guard_operator();
    CHECK_EQ(gen_tx_arm(GEN_TX_WSPR), TXG_OK);
    /* not ready: starting, loading, held, stock's DSP */
    radio.rx = 0;
    CHECK_EQ(gen_tx_start(&fm, HZ_14, RADIO_USB), GEN_TX_NOT_READY);
    radio.rx = 1;
    dsp_from_sd = 0;
    CHECK_EQ(gen_tx_start(&fm, HZ_14, RADIO_USB), GEN_TX_NOT_READY);
    dsp_from_sd = 1;
    radio_hold = 1;
    CHECK_EQ(gen_tx_start(&fm, HZ_14, RADIO_USB), GEN_TX_NOT_READY);
    radio_hold = 0;
    radio_held = 1;
    CHECK_EQ(gen_tx_start(&fm, HZ_14, RADIO_USB), GEN_TX_NOT_READY);
    radio_held = 0;
    radio_want_dsp_flash = 1;
    CHECK_EQ(gen_tx_start(&fm, HZ_14, RADIO_USB), GEN_TX_NOT_READY);
    radio_want_dsp_flash = 0;
    /* busy: anything on or asked */
    radio_tx.on = 1;
    CHECK_EQ(gen_tx_start(&fm, HZ_14, RADIO_USB), GEN_TX_BUSY);
    radio_tx.on = 0;
    radio_tx_digital = 1;               /* FT8's or RTTY's own */
    CHECK_EQ(gen_tx_start(&fm, HZ_14, RADIO_USB), GEN_TX_BUSY);
    radio_tx_digital = 0;
    radio_want_tx = 5;                  /* the console's "tx on 5", not taken yet */
    CHECK_EQ(gen_tx_start(&fm, HZ_14, RADIO_USB), GEN_TX_BUSY);
    radio_want_tx = -1;
    /* the radio's mode, then the band plan */
    CHECK_EQ(gen_tx_start(&fm, HZ_14, RADIO_LSB), TXG_NO_MODE);
    CHECK_EQ(gen_tx_start(&fm, HZ_14, RADIO_FM), TXG_NO_MODE);
    CHECK_EQ(gen_tx_start(&fm, HZ_14, -1), TXG_NO_MODE);
    CHECK_EQ(gen_tx_start(&fm, HZ_14, 99), TXG_NO_MODE);
    CHECK_EQ(gen_tx_start(&fm, 14400000u, RADIO_USB), TXG_OUT_OF_BAND);
    CHECK_EQ(gen_tx_start(&fm, 7000000u, RADIO_USB), TXG_OUT_OF_BAND);   /* both sidebands: 7 MHz - 3 kHz */
    /* the US plan's segments (#266): WSPR is data, 14.200 MHz is for phone and image */
    CHECK_EQ(gen_tx_start(&fm, 14200000u, RADIO_USB), TXG_SEG_DATA);
    CHECK_EQ(gen_tx_start(&fm, 50050000u, RADIO_USB), TXG_SEG_CW);
    CHECK_EQ(asks, 0);
    CHECK_EQ(radio_tx_digital, 0);
    CHECK(gen_tx_now() == 0);
    CHECK(gen_tx_voc_mode() == 0);
    /* AUDIO while the ARM's sound is compiled off: refused, nothing set */
    CHECK_EQ(gen_tx_unlock(GEN_TX_PSK, 1, 1), 0);
    tx_guard_operator();
    CHECK_EQ(gen_tx_arm(GEN_TX_PSK), TXG_OK);
    CHECK_EQ(gen_tx_start(&am, 14070000u, RADIO_USB), GEN_TX_NO_SOUND);
    CHECK_EQ(src_calls, 1);
    CHECK_EQ(audio_src, RADIO_TX_AUDIO_AUTO);
    CHECK_EQ(a_starts, 0);
    CHECK_EQ(asks, 0);
    CHECK(gen_tx_now() == 0);
    /* and the path's claim let go: idle, another start not held off */
    CHECK_EQ(gen_tx_state(), GEN_TX_IDLE);
    CHECK_EQ(gen_tx_start(&am, 14070000u, RADIO_USB), GEN_TX_NO_SOUND);
    CHECK_EQ(src_calls, 2);             /* refused by the sound again, not by a claim left */
    CHECK_EQ(gen_tx_state(), GEN_TX_IDLE);
}

/* #109 A4: gen_tx_check says what arming and starting would refuse,
 * in their order, without arming, disarming or asking anything: so a
 * mode's press that cannot send leaves another mode armed (the BBS's
 * AUTO, the timed beacon) */
static void prechecks(void)
{
    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_BBS, 1, 1), 0);
    tx_guard_operator();
    CHECK_EQ(gen_tx_arm(GEN_TX_BBS), TXG_OK);
    /* the arming's: OFF first, the lock, a touch just now */
    tx_guard_set_enabled(0);
    CHECK_EQ(gen_tx_check(&am, 14070000u, RADIO_USB), TXG_TX_OFF);
    tx_guard_set_enabled(1);
    CHECK_EQ(gen_tx_check(&am, 14070000u, RADIO_USB), TXG_LOCKED);
    CHECK_EQ(gen_tx_check(0, 14070000u, RADIO_USB), TXG_LOCKED);
    CHECK_EQ(gen_tx_unlock(GEN_TX_PSK, 1, 1), 0);
    CHECK_EQ(gen_tx_unlock(GEN_TX_WSPR, 1, 1), 0);
    tx_guard_clock(GEN_TX_PRESS_MS + 1000);
    CHECK_EQ(gen_tx_check(&am, 14070000u, RADIO_USB), TXG_NO_OPERATOR);
    tx_guard_operator();
    /* then the start's: ready, busy, mode, band plan, the sound */
    radio.rx = 0;
    CHECK_EQ(gen_tx_check(&am, 14070000u, RADIO_USB), GEN_TX_NOT_READY);
    radio.rx = 1;
    radio_tx.on = 1;
    CHECK_EQ(gen_tx_check(&am, 14070000u, RADIO_USB), GEN_TX_BUSY);
    radio_tx.on = 0;
    CHECK_EQ(gen_tx_check(&am, 14070000u, RADIO_FM), TXG_NO_MODE);
    CHECK_EQ(gen_tx_check(&am, 14400000u, RADIO_USB), TXG_OUT_OF_BAND);
    src_calls = 0;
    CHECK_EQ(gen_tx_check(&am, 14070000u, RADIO_USB), GEN_TX_NO_SOUND);    /* compiled off */
    CHECK_EQ(src_calls, 1);
    CHECK_EQ(audio_src, RADIO_TX_AUDIO_AUTO);   /* asked for nothing but AUTO */
    CHECK_EQ(gen_tx_check(&fm, HZ_14, RADIO_USB), TXG_OK);     /* FREQ: no sound needed */
    CHECK_EQ(gen_tx_check(&fm, 14200000u, RADIO_USB), TXG_SEG_DATA);   /* data in 20 m's phone segment (#266) */
    CHECK_EQ(gen_tx_check(&fm, 50050000u, RADIO_USB), TXG_SEG_CW);
    CHECK_STR(gen_tx_why_text(TXG_SEG_DATA), "data is not allowed here: CW or voice only");
    CHECK_EQ(src_calls, 1);
    audio_enabled = 1;
    CHECK_EQ(gen_tx_check(&am, 14070000u, RADIO_USB), TXG_OK);
    CHECK_EQ(audio_src, RADIO_TX_AUDIO_AUTO);
    /* nothing of that armed, disarmed or asked */
    CHECK_EQ(gen_tx_armed(GEN_TX_BBS), 1);
    CHECK_EQ(gen_tx_armed(GEN_TX_PSK), 0);
    CHECK_EQ(gen_tx_armed(GEN_TX_WSPR), 0);
    CHECK_EQ(asks, 0);
    CHECK_EQ(gen_tx_state(), GEN_TX_IDLE);
    /* while a mode's own transmission is on, its own press is not "busy"
       (and the sound is not asked again); another mode's is */
    tx_guard_operator();
    CHECK_EQ(gen_tx_arm(GEN_TX_PSK), TXG_OK);
    CHECK_EQ(gen_tx_armed(GEN_TX_BBS), 0);      /* arming does disarm the others */
    CHECK_EQ(gen_tx_start(&am, 14070000u, RADIO_USB), TXG_OK);
    CHECK_EQ(audio_src, RADIO_TX_AUDIO_ARM);
    src_calls = 0;
    CHECK_EQ(gen_tx_check(&am, 14070000u, RADIO_USB), TXG_OK);
    CHECK_EQ(src_calls, 0);
    CHECK_EQ(audio_src, RADIO_TX_AUDIO_ARM);    /* the one on keeps its sound */
    CHECK_EQ(gen_tx_check(&fm, HZ_14, RADIO_USB), GEN_TX_BUSY);
    gen_tx_stop();
    gen_tx_poll();
}

/* A Technician's PSK, Feld Hell, ARDOP and XARA on 10 m (#281): the check
 * before arming, the start's, the key-up's and radio.c's while keyed give
 * one answer, so nothing is begun and then cut; and FT8's kind (FREQ), a
 * picture and a voice memory as they were */
static void one_answer(void)
{
    enum { DATA, VOICE, NOWHERE };      /* where the dial may be: 28.003-28.297, 28.303-28.497 MHz, no place */
    static const struct { int src, carrier, where; } k[] = {
        { TXG_SRC_PSK, GEN_TX_AUDIO, DATA }, { TXG_SRC_FELD, GEN_TX_AUDIO, DATA }, { TXG_SRC_ARDOP, GEN_TX_AUDIO, DATA },
        { TXG_SRC_XARA, GEN_TX_AUDIO, DATA }, { TXG_SRC_FT8, GEN_TX_FREQ, DATA }, { TXG_SRC_HELL, GEN_TX_FREQ, DATA },
        { TXG_SRC_SSTV, GEN_TX_FREQ, NOWHERE }, { TXG_SRC_VMEM, GEN_TX_AUDIO, VOICE },
        { TXG_SRC_USBAUDIO, GEN_TX_AUDIO, VOICE },
    };

    for (unsigned i = 0; i < sizeof k / sizeof k[0]; i++) {
        struct gen_tx_mode m = am;
        int digital = k[i].carrier == GEN_TX_FREQ, keyed = 0;

        m.src = k[i].src;
        m.carrier = k[i].carrier;
        m.freq = f_freq;
        for (uint32_t hz = 27990000; hz <= 28510000; hz += hz < 28010000 || (hz >= 28290000 && hz < 28310000) ? 100 : 5000)
            for (int lsb = 0; lsb < 2; lsb++) {
                int mode = lsb ? RADIO_LSB : RADIO_USB, before, start, key;

                reset();
                tx_guard_set_class(TXG_CLASS_TECH);
                audio_enabled = 1;
                CHECK_EQ(gen_tx_unlock(GEN_TX_PSK, 1, 1), 0);
                tx_guard_operator();
                before = gen_tx_check(&m, hz, mode);
                CHECK_EQ(gen_tx_arm(GEN_TX_PSK), TXG_OK);
                start = gen_tx_start(&m, hz, mode);
                CHECK_EQ(asks, start == TXG_OK);        /* refused: nothing asked */
                key = tx_guard_may_key(k[i].src, hz, mode, digital);
                CHECK_EQ(before, key);
                CHECK_EQ(start, key);
                CHECK_EQ(key == TXG_OK, k[i].where == DATA ? hz >= 28003000 && hz <= 28297000
                                        : k[i].where == VOICE ? hz >= 28303000 && hz <= 28497000 : 0);
                if (key != TXG_OK)
                    continue;
                tx_guard_keyed(1);                      /* as radio.c, then its check while keyed */
                CHECK_EQ(tx_guard_keyed_src(), k[i].src);
                CHECK_EQ(tx_guard_freq_src(tx_guard_keyed_src(), hz, mode, digital), TXG_OK);
                tx_guard_keyed(0);
                keyed++;
            }
        CHECK(k[i].where == NOWHERE ? keyed == 0 : keyed > 50);
    }
    reset();
}

/* FREQ, to its end: asked once with the mode's seconds and source; the
 * voc task runs the mode; let go once the voc task has sent it all */
static void freq_run(void)
{
    const struct dv_mode *d;
    int16_t out[LINK_TX_PER];

    reset();
    ready_to_go(GEN_TX_WSPR);
    CHECK_EQ(gen_tx_start(&fm, HZ_14, RADIO_USB), TXG_OK);
    CHECK_EQ(asks, 1);
    CHECK_EQ(asked_s, 116);
    CHECK_EQ(asked_src, TXG_SRC_WSPR);
    CHECK_EQ(radio_tx_digital, 1);
    CHECK_EQ(src_calls, 0);             /* FREQ leaves the audio source alone */
    CHECK_EQ(gen_tx_state(), GEN_TX_ASKED);
    CHECK_EQ(gen_tx_start(&fm, HZ_14, RADIO_USB), GEN_TX_BUSY);     /* not twice */
    CHECK_EQ(asks, 1);
    d = gen_tx_voc_mode();
    CHECK(d != 0);
    if (!d)
        return;
    radio_takes(1);
    tick(100);
    gen_tx_poll();
    CHECK_EQ(gen_tx_state(), GEN_TX_ON);
    /* the voc task */
    d->tx_start();
    radio_tx_hold = 1;
    CHECK_EQ(f_starts, 1);
    for (int i = 0; i < 10; i++) {
        CHECK_EQ(d->tx_sample(0, out), 1);
        CHECK_EQ(out[0], 12288);
    }
    tick(50000);
    gen_tx_poll();
    CHECK_EQ(radio_want_tx, -1);        /* still sending: nothing asked of radio.c */
    while (d->tx_sample(0, out))
        ;
    radio_tx_hold = 0;                  /* the voc task: all out */
    gen_tx_poll();
    CHECK_EQ(radio_want_tx, 0);         /* let go */
    CHECK_EQ(gen_tx_state(), GEN_TX_ENDING);
    gen_tx_poll();
    CHECK_EQ(gen_tx_state(), GEN_TX_ENDING);   /* until radio.c has taken it */
    radio_takes(0);
    gen_tx_poll();
    CHECK_EQ(gen_tx_state(), GEN_TX_IDLE);
    CHECK_EQ(gen_tx_result(), GEN_TX_DONE);
    CHECK_EQ(radio_tx_digital, 0);
    CHECK(gen_tx_now() == 0);
    CHECK(gen_tx_voc_mode() == 0);
    CHECK(f_stops >= 1);
    CHECK_EQ(asks, 1);
    CHECK_EQ(gen_tx_armed(GEN_TX_WSPR), 1);     /* the mode's to disarm (WSPR: after each) */
}

/* the other ends of a FREQ transmission */
static void freq_ends(void)
{
    /* refused by radio.c: not on within GEN_TX_REFUSED_MS */
    reset();
    ready_to_go(GEN_TX_WSPR);
    CHECK_EQ(gen_tx_start(&fm, HZ_14, RADIO_USB), TXG_OK);
    radio_takes(0);
    tick(GEN_TX_REFUSED_MS - 10);
    gen_tx_poll();
    CHECK_EQ(gen_tx_state(), GEN_TX_ASKED);
    tick(20);
    gen_tx_poll();
    CHECK_EQ(gen_tx_state(), GEN_TX_IDLE);
    CHECK_EQ(gen_tx_result(), GEN_TX_REFUSED);
    CHECK_EQ(radio_tx_digital, 0);
    CHECK_EQ(asks, 1);                  /* not asked again */
    gen_tx_poll();
    CHECK_EQ(asks, 1);

    /* the longest key-up there is, retuned for SPLIT or dTX, about 580 ms:
       waited for, not called a refusal and let go while it comes on */
    reset();
    ready_to_go(GEN_TX_WSPR);
    CHECK_EQ(gen_tx_start(&fm, HZ_14, RADIO_USB), TXG_OK);
    for (int ms = 0; ms < 600; ms += 10) {
        tick(10);
        gen_tx_poll();
        CHECK_EQ(gen_tx_state(), GEN_TX_ASKED);
    }
    radio_takes(1);
    gen_tx_poll();
    CHECK_EQ(gen_tx_state(), GEN_TX_ON);

    /* an ask radio.c never took is taken back */
    reset();
    ready_to_go(GEN_TX_WSPR);
    CHECK_EQ(gen_tx_start(&fm, HZ_14, RADIO_USB), TXG_OK);
    tick(GEN_TX_REFUSED_MS + 10);
    gen_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_REFUSED);
    CHECK_EQ(radio_want_tx, 0);

    /* cut by radio.c (SWR, TOT, the source's key-down) */
    reset();
    ready_to_go(GEN_TX_WSPR);
    CHECK_EQ(gen_tx_start(&fm, HZ_14, RADIO_USB), TXG_OK);
    radio_takes(1);
    gen_tx_poll();
    radio_tx.on = 0;
    gen_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_CUT);
    CHECK_EQ(radio_tx_digital, 0);

    /* Transmit OFF, the lock, disarming, the operator's stop, too long:
     * each lets go at the next poll */
    for (int why = 0; why < 5; why++) {
        reset();
        ready_to_go(GEN_TX_WSPR);
        CHECK_EQ(gen_tx_start(&fm, HZ_14, RADIO_USB), TXG_OK);
        radio_takes(1);
        gen_tx_poll();
        CHECK_EQ(gen_tx_state(), GEN_TX_ON);
        switch (why) {
        case 0: tx_guard_set_enabled(0); break;
        case 1: gen_tx_unlock(GEN_TX_WSPR, 0, 0); break;
        case 2: gen_tx_disarm(GEN_TX_WSPR); break;
        case 3: gen_tx_stop(); break;
        case 4: tick((fm.ask_s + 1) * 1000 + 1); break;
        }
        gen_tx_poll();
        CHECK_EQ(radio_want_tx, 0);
        CHECK_EQ(gen_tx_state(), GEN_TX_ENDING);
        radio_takes(0);
        gen_tx_poll();
        CHECK_EQ(gen_tx_state(), GEN_TX_IDLE);
        CHECK_EQ(gen_tx_result(), GEN_TX_STOPPED);
        CHECK_EQ(radio_tx_digital, 0);
    }

    /* stopped before radio.c took the ask: the ask is overwritten */
    reset();
    ready_to_go(GEN_TX_WSPR);
    CHECK_EQ(gen_tx_start(&fm, HZ_14, RADIO_USB), TXG_OK);
    gen_tx_stop();
    gen_tx_poll();
    CHECK_EQ(radio_want_tx, 0);
    radio_takes(1);                     /* takes the 0: never keyed */
    CHECK_EQ(radio_tx.on, 0);
    gen_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_STOPPED);

    /* the voc task with no mode left: the carrier's offset 0, done */
    reset();
    {
        int16_t out[LINK_TX_PER] = { 1, 1, 1 };

        CHECK_EQ(dv_gen.tx_sample(0, out), 0);
        CHECK_EQ(out[0], 0);
    }
}

/* AUDIO, to its end: the source set, the lead's silence, every sample
 * of the mode's audio, the tail, drained, let go, the source back */
static void audio_run(void)
{
    long lead, body_n, i;

    reset();
    audio_enabled = 1;
    ready_to_go(GEN_TX_PSK);
    CHECK_EQ(gen_tx_start(&am, 14070000u, RADIO_LSB), TXG_OK);
    CHECK_EQ(audio_src, RADIO_TX_AUDIO_ARM);
    CHECK_EQ(radio_tx_digital, 0);      /* not the FREQ modulator */
    CHECK(gen_tx_voc_mode() == 0);
    CHECK_EQ(a_starts, 0);              /* not in the caller's (gui) task: no VFP there */
    CHECK_EQ(asks, 1);
    CHECK_EQ(asked_s, 30);
    gen_tx_poll();
    CHECK_EQ(a_starts, 1);              /* the poll's (the radio loop's, with the VFP) */
    CHECK_EQ(fed, 0);                   /* nothing fed before the transmitter is on */
    gen_tx_poll();
    CHECK_EQ(a_starts, 1);              /* once */
    radio_takes(1);
    for (i = 0; i < 2000 && gen_tx_state() != GEN_TX_ENDING; i++) {
        tick(10);
        gen_tx_poll();
        CHECK(ahead_ms <= GEN_TX_AHEAD_MS + 5 * FEED_MAX);
        ahead_ms = ahead_ms > 10 ? ahead_ms - 10 : 0;   /* the SHARC takes 10 ms */
    }
    CHECK_EQ(gen_tx_state(), GEN_TX_ENDING);
    CHECK_EQ(radio_want_tx, 0);
    CHECK_EQ(a_made, 1000);
    /* what was fed: silence for the lead, then 1000 (DC through the
     * filter, its edges aside), then silence for the tail */
    for (lead = 0; lead < fed && fed_buf[lead] == 0; lead++)
        ;
    CHECK(lead >= 100 * 48 - 48 && lead <= 100 * 48 + 240);
    body_n = 0;
    for (i = lead; i < fed; i++)
        if (abs(fed_buf[i] - 1000) <= 2)
            body_n++;
    CHECK(labs(body_n - 4000) < 60);
    CHECK(fed >= lead + 4000 + 50 * 48);
    CHECK_EQ(fed_buf[fed - 1], 0);
    radio_takes(0);
    gen_tx_poll();
    CHECK_EQ(gen_tx_state(), GEN_TX_IDLE);
    CHECK_EQ(gen_tx_result(), GEN_TX_DONE);
    CHECK_EQ(audio_src, RADIO_TX_AUDIO_AUTO);   /* the microphone again */
    CHECK_EQ(a_stops, 1);

    /* the sound line refusing: stopped */
    reset();
    audio_enabled = 1;
    ready_to_go(GEN_TX_PSK);
    CHECK_EQ(gen_tx_start(&am, 14070000u, RADIO_USB), TXG_OK);
    radio_takes(1);
    audio_src = RADIO_TX_AUDIO_AUTO;    /* someone took the source away */
    gen_tx_poll();
    CHECK_EQ(radio_want_tx, 0);
    radio_takes(0);
    gen_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_STOPPED);

    /* stopped before the first poll: the mode never started, only stopped */
    reset();
    audio_enabled = 1;
    ready_to_go(GEN_TX_PSK);
    CHECK_EQ(gen_tx_start(&am, 14070000u, RADIO_USB), TXG_OK);
    gen_tx_stop();
    gen_tx_poll();
    radio_takes(0);
    gen_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_STOPPED);
    CHECK_EQ(a_starts, 0);
    CHECK_EQ(a_stops, 1);
}

/* 12 to 48 kHz: DC gain 1, a 1 kHz tone at its level, images of 1 and
 * 3 kHz (at 11, 13, 9, 15 kHz ...) more than 70 dB down */
static double tone_db(const int16_t *x, int n, double f, double rate)
{
    double re = 0, im = 0;

    for (int i = 0; i < n; i++) {
        double w = 0.5 - 0.5 * cos(2 * M_PI * i / (n - 1));    /* Hann */

        re += w * x[i] * cos(2 * M_PI * f * i / rate);
        im += w * x[i] * sin(2 * M_PI * f * i / rate);
    }
    return 20 * log10(hypot(re, im) / (n * 0.25) / 16384.0 + 1e-12);
}

static void interpolator(void)
{
    static int16_t in[12000], out[48000];
    struct gen_tx_up u;

    gen_tx_up_init(&u);
    for (int i = 0; i < 1200; i++)
        in[i] = 10000;
    gen_tx_up4(&u, in, 1200, out);
    for (int i = 400; i < 4800; i++)
        CHECK(abs(out[i] - 10000) <= 2);
    for (int fi = 0; fi < 2; fi++) {
        double f = fi ? 3000.0 : 1000.0, lvl;

        gen_tx_up_init(&u);
        for (int i = 0; i < 12000; i++)
            in[i] = (int16_t)lround(16384 * sin(2 * M_PI * f * i / 12000.0));
        gen_tx_up4(&u, in, 12000, out);
        lvl = tone_db(out + 4800, 38400, f, 48000.0);
        CHECK(fabs(lvl) < 0.2);
        for (int k = 1; k <= 3; k++) {
            CHECK(tone_db(out + 4800, 38400, 12000.0 * k - f, 48000.0) < lvl - 70);
            CHECK(tone_db(out + 4800, 38400, 12000.0 * k + f, 48000.0) < lvl - 70);
        }
    }
    /* a full-scale step overshoots: clipped at full scale, never wrapped */
    gen_tx_up_init(&u);
    for (int i = 0; i < 64; i++)
        in[i] = (int16_t)(i < 32 ? -32768 : 32767);
    gen_tx_up4(&u, in, 64, out);
    {
        int top = 0;

        for (int i = 32 * GEN_TX_UP + GEN_TX_FIR_N; i < 64 * GEN_TX_UP; i++) {
            CHECK(out[i] > 30000);
            top += out[i] == 32767;
        }
        CHECK(top > 0);
        for (int i = GEN_TX_FIR_N; i < 32 * GEN_TX_UP - GEN_TX_FIR_N / 2; i++)
            CHECK(out[i] < -30000);    /* (the start from silence aside) */
    }
}

/* every refusal has its own reason and its own words: a radio merely not
 * ready is not "locked until bench-checked" */
static void why_texts(void)
{
    for (int a = TXG_OK + 1; a < GEN_TX_WHY_END; a++) {
        CHECK(gen_tx_why_text(a) != 0 && strlen(gen_tx_why_text(a)) > 3);
        for (int b = a + 1; b < GEN_TX_WHY_END; b++)
            CHECK(strcmp(gen_tx_why_text(a), gen_tx_why_text(b)) != 0);
    }
    CHECK(host_same(gen_tx_why_text(TXG_LOCKED), tx_guard_why_text(TXG_LOCKED)));
    CHECK(host_same(gen_tx_why_text(-1), "?"));
    CHECK(host_same(gen_tx_why_text(GEN_TX_WHY_END), "?"));
}

#ifndef TX_OPEN_TEST
int main(void)
{
    why_texts();
    locks();
    arming();
    refusals();
    prechecks();
    one_answer();
    freq_run();
    freq_ends();
    audio_run();
    interpolator();
    return check_done("test_gen_tx");
}
#endif
