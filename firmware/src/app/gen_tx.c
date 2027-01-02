/* The shared path for program-made transmissions: see gen_tx.h */
#include "FreeRTOS.h"
#include "task.h"
#include "dsp.h"
#include "duplex.h"
#include "gen_tx.h"
#include "lib.h"
#include "log.h"
#include "modes.h"
#include "play_tx.h"
#include "radio.h"
#include "radio_band.h"
#include "remote.h"
#include "tx_guard.h"
#include "txfreq.h"

#undef LOG_TAG
#define LOG_TAG "gen_tx"

#define CHUNK    60                     /* AUDIO: 5 ms at 12 kHz a feed */
#define FEED_MAX 8                      /* chunks a poll at most */

/* open or locked: each kind's switch at power-on (gen_tx.h), then the
 * console's lock and unlock; not saved */
static volatile uint8_t unlocked[GEN_TX_KINDS] = {
    [GEN_TX_FT8] = GEN_TX_BENCH_FT8,
    [GEN_TX_WSPR] = GEN_TX_BENCH_WSPR,
    [GEN_TX_PSK] = GEN_TX_BENCH_PSK,
    [GEN_TX_RTTY] = GEN_TX_BENCH_RTTY,
    [GEN_TX_FSKHELL] = GEN_TX_BENCH_FSKHELL,
    [GEN_TX_APRS] = GEN_TX_BENCH_APRS,
    [GEN_TX_SWEEP] = GEN_TX_BENCH_SWEEP,
    [GEN_TX_BBS] = GEN_TX_BENCH_BBS,
    [GEN_TX_TBEACON] = GEN_TX_BENCH_TBEACON,
    [GEN_TX_FT4] = GEN_TX_BENCH_FT4,
    [GEN_TX_SSTV] = GEN_TX_BENCH_SSTV,
    [GEN_TX_JT65] = GEN_TX_BENCH_JT65,
    [GEN_TX_OLIVIA] = GEN_TX_BENCH_OLIVIA,
    [GEN_TX_JS8] = GEN_TX_BENCH_JS8,
    [GEN_TX_FELD] = GEN_TX_BENCH_FELD,
    [GEN_TX_DTMF] = GEN_TX_BENCH_DTMF,
    [GEN_TX_VMEM] = GEN_TX_BENCH_VMEM,
    [GEN_TX_ARDOP] = GEN_TX_BENCH_ARDOP,
    [GEN_TX_USBAUDIO] = GEN_TX_BENCH_USBAUDIO,
    [GEN_TX_XARA] = GEN_TX_BENCH_XARA,
    [GEN_TX_WEBPTT] = GEN_TX_BENCH_WEBPTT,
    [GEN_TX_FDV] = GEN_TX_BENCH_FDV,
    [GEN_TX_DIGI] = GEN_TX_BENCH_DIGI,
    [GEN_TX_JT9] = GEN_TX_BENCH_JT9,
};
static const char *const names[GEN_TX_KINDS] = {
    [GEN_TX_FT8] = "ft8",
    [GEN_TX_WSPR] = "wspr",
    [GEN_TX_PSK] = "psk",
    [GEN_TX_RTTY] = "rtty",
    [GEN_TX_FSKHELL] = "fskhell",
    [GEN_TX_APRS] = "aprs",
    [GEN_TX_SWEEP] = "sweep",
    [GEN_TX_BBS] = "bbs",
    [GEN_TX_TBEACON] = "tbeacon",
    [GEN_TX_FT4] = "ft4",
    [GEN_TX_SSTV] = "sstv",
    [GEN_TX_JT65] = "jt65",
    [GEN_TX_OLIVIA] = "olivia",
    [GEN_TX_JS8] = "js8",
    [GEN_TX_FELD] = "feld",
    [GEN_TX_DTMF] = "dtmf",
    [GEN_TX_VMEM] = "vmem",
    [GEN_TX_ARDOP] = "ardop",
    [GEN_TX_USBAUDIO] = "usbaudio",
    [GEN_TX_XARA] = "xara",
    [GEN_TX_WEBPTT] = "webptt",
    [GEN_TX_FDV] = "freedv",
    [GEN_TX_DIGI] = "digi",
    [GEN_TX_JT9] = "jt9",
};

static volatile uint8_t armed[GEN_TX_KINDS];

static struct {
    const struct gen_tx_mode *volatile m;   /* asked, on or ending; 0 idle */
    volatile uint8_t state;             /* enum gen_tx_state */
    uint8_t result;                     /* enum gen_tx_result */
    uint8_t held;
    volatile uint8_t stop_req;          /* gen_tx_stop(): for the poll */
    TickType_t at;                      /* asked */
    /* AUDIO */
    struct gen_tx_up up;
    uint32_t lead_left, tail_left;      /* samples at 12 kHz */
    uint8_t audio_done, draining;
    uint8_t audio_start;                /* the mode's start, for the poll (a VFP task) */
    int16_t pcm[CHUNK];
    int16_t s48[CHUNK * GEN_TX_UP];
} g;

/* ------------------------------------------------------------ the locks */

static int kind_ok(int kind)
{
    return kind >= 0 && kind < GEN_TX_KINDS;
}

int gen_tx_locked(int kind)
{
    return !kind_ok(kind) || !unlocked[kind];
}

const char *gen_tx_kind_name(int kind)
{
    return kind_ok(kind) ? names[kind] : "?";
}

int gen_tx_kind_of(const char *name)
{
    for (int k = 0; k < GEN_TX_KINDS; k++)
        if (name && same_text(name, names[k]))
            return k;
    return -1;
}

int gen_tx_unlock(int kind, int on, int local)
{
    if (!kind_ok(kind))
        return -1;
    if (!on) {                          /* locking: from anywhere, at once */
        unlocked[kind] = 0;
        if (kind == GEN_TX_FDV)
            tx_guard_set_fdv_open(0);   /* FreeDV: tx_guard refuses (and radio.c cuts) from now */
        gen_tx_disarm(kind);
        return 0;
    }
    if (!tx_guard_console_ok("unlock", local))
        return -1;
    if (kind == GEN_TX_FDV)
        tx_guard_set_fdv_open(1);
    unlocked[kind] = 1;
    LOGW("%s TX unlocked from the console", names[kind]);
    return 0;
}

/* ------------------------------------------------------------ arming */

int gen_tx_arm(int kind)
{
    if (!tx_guard_enabled())
        return TXG_TX_OFF;              /* the master switch first */
    if (gen_tx_locked(kind))
        return TXG_LOCKED;
    if (!tx_guard_touched_within(GEN_TX_PRESS_MS))
        return TXG_NO_OPERATOR;         /* a hand on the panel, just now */
    for (int k = 0; k < GEN_TX_KINDS; k++)
        if (k != kind)
            gen_tx_disarm(k);
    armed[kind] = 1;
    return TXG_OK;
}

void gen_tx_disarm(int kind)
{
    if (kind_ok(kind))
        armed[kind] = 0;                /* transmitting: the poll ends it */
}

int gen_tx_armed(int kind)
{
    return kind_ok(kind) && armed[kind] && !gen_tx_locked(kind);
}

/* ------------------------------------------------------------ one transmission */

const char *gen_tx_why_text(int why)
{
    static const char *const own[GEN_TX_WHY_END - TXG_WHY_N] = {
        [GEN_TX_NOT_ARMED - TXG_WHY_N] = "not armed: press the mode's TX key",
        [GEN_TX_NOT_READY - TXG_WHY_N] = "the radio is not ready (starting, or the DSP program loading)",
        [GEN_TX_BUSY - TXG_WHY_N] = "another transmission is on",
        [GEN_TX_NO_SOUND - TXG_WHY_N] = "no transmit audio from the ARM in this build",
    };

    if (why >= TXG_WHY_N && why < GEN_TX_WHY_END)
        return own[why - TXG_WHY_N];
    return tx_guard_why_text(why);
}

/* the radio started, our SHARC program running, nothing loading */
static int ready(void)
{
    return radio.rx && dsp_from_sd && !radio_hold && !radio_held && !radio_want_dsp_flash;
}

static int busy(void)
{
    return g.m || g.state != GEN_TX_IDLE || radio_tx.on || radio_want_tx > 0 || radio_tx_digital;
}

/* back to idle: the carrier's settings as they were, the mode told */
static void finish(int result)
{
    const struct gen_tx_mode *m = g.m;

    if (m && m->carrier == GEN_TX_FREQ)
        radio_tx_digital = 0;
    if (m && (m->carrier == GEN_TX_AUDIO || m->carrier == GEN_TX_PC))
        radio_tx_audio_source(RADIO_TX_AUDIO_AUTO);
    g.m = 0;
    g.state = GEN_TX_IDLE;
    g.result = (uint8_t)result;
    if (m && m->stop)
        m->stop();
    if (m)
        LOGI("%s: %s", m->name, result == GEN_TX_DONE ? "sent" : result == GEN_TX_REFUSED ? "refused" :
                                result == GEN_TX_CUT ? "cut" : "stopped");
}

/* The dial *@hz and the mode *@mode into where and in what mode a key-up by
 * @src would transmit, as radio.c tx_poll works it out at the key-up (dTX,
 * SPLIT, DUP; the other sideband over an inverting satellite), so that what
 * is judged before it is what goes out (#284). TXG_OK, or the refusal
 * tx_poll has for the frequency itself. tx_poll judges again, and its word
 * is the last one. The dial moved since the caller looked at it: as it was
 * given, for tx_poll to judge where it is now. */
static int goes_out(int src, uint32_t *hz, int *mode)
{
    struct duplex_tx dup = { .dir = DUP_SIMPLEX };
    uint32_t tx;

    if (*hz != radio.hz || *mode != radio.mode)
        return TXG_OK;
    if (radio_tx_freq(src, &tx, &dup) != TXF_OK)
        return TXG_TX_FREQ;             /* SPLIT without its frequency, or in another band */
    if (dup.dir != DUP_SIMPLEX && (!dup.ok || radio_band_of(tx) != radio.band))
        return TXG_OUT_OF_BAND;
    *mode = txfreq_tx_mode(*mode, *hz, tx);
    *hz = tx;
    return TXG_OK;
}

int gen_tx_check(const struct gen_tx_mode *m, uint32_t hz, int mode)
{
    int why, mute;

    /* gen_tx_arm's checks, in its order */
    if (!tx_guard_enabled())
        return TXG_TX_OFF;              /* the master switch first */
    if (!m || gen_tx_locked(m->kind))
        return TXG_LOCKED;
    if (!tx_guard_touched_within(GEN_TX_PRESS_MS))
        return TXG_NO_OPERATOR;
    /* then gen_tx_start's after the arming, in its order (busy: a
       transmission of @m's own kind counts as none) */
    if (!ready())
        return GEN_TX_NOT_READY;
    if (busy() && !(g.m && g.m->kind == m->kind))
        return GEN_TX_BUSY;
    if (mode < 0 || mode > 15 || !(m->modes & (1u << mode)))
        return TXG_NO_MODE;
    why = goes_out(m->src, &hz, &mode); /* from here on where it transmits, not the dial */
    if (why != TXG_OK)
        return why;
    why = tx_guard_freq_src(m->src, hz, mode, m->carrier == GEN_TX_FREQ);
    if (why == TXG_OK)                  /* the US plan: data, a picture or voice where it may go (tx_guard.h) */
        why = tx_guard_seg_why(m->src, hz, mode, m->carrier == GEN_TX_FREQ);
    if (why != TXG_OK)
        return why;
    if (m->carrier == GEN_TX_FREQ ? !m->freq : m->carrier == GEN_TX_PC ? !m->live : !m->audio)
        return TXG_LOCKED;
    if (m->carrier != GEN_TX_AUDIO && m->carrier != GEN_TX_PC)
        return TXG_OK;
    /* the sound: radio_tx_audio_source refuses every source while it is
       compiled off (TX_AUDIO_ARM_ENABLED 0). Asked for RADIO_TX_AUDIO_AUTO
       only while nothing of ours transmits (busy() 0), in a critical
       section: then AUTO is what finish() left, so asking changes nothing.
       While one is on (its own kind, above) its source already passed */
    taskENTER_CRITICAL();
    mute = !busy() && radio_tx_audio_source(RADIO_TX_AUDIO_AUTO);
    taskEXIT_CRITICAL();
    return mute ? GEN_TX_NO_SOUND : TXG_OK;
}

int gen_tx_start(const struct gen_tx_mode *m, uint32_t hz, int mode)
{
    int why;

    if (!tx_guard_enabled())
        return TXG_TX_OFF;              /* the master switch first */
    if (!m || gen_tx_locked(m->kind))
        return TXG_LOCKED;
    if (!armed[m->kind])
        return GEN_TX_NOT_ARMED;
    if (!ready())
        return GEN_TX_NOT_READY;
    if (busy())
        return GEN_TX_BUSY;
    if (mode < 0 || mode > 15 || !(m->modes & (1u << mode)))
        return TXG_NO_MODE;
    why = goes_out(m->src, &hz, &mode); /* from here on where it transmits, not the dial */
    if (why != TXG_OK)
        return why;
    why = tx_guard_freq_src(m->src, hz, mode, m->carrier == GEN_TX_FREQ);
    if (why == TXG_OK)                  /* the US plan: data, a picture or voice where it may go (tx_guard.h) */
        why = tx_guard_seg_why(m->src, hz, mode, m->carrier == GEN_TX_FREQ);
    if (why != TXG_OK)
        return why;
    if (m->carrier == GEN_TX_FREQ ? !m->freq : m->carrier == GEN_TX_PC ? !m->live : !m->audio)
        return TXG_LOCKED;
    if (m->carrier == GEN_TX_AUDIO && radio_tx_audio_source(RADIO_TX_AUDIO_ARM))
        return GEN_TX_NO_SOUND;         /* the ARM's sound compiled off (TX_AUDIO_ARM_ENABLED 0) */
    if (m->carrier == GEN_TX_PC && radio_tx_audio_source(RADIO_TX_AUDIO_USB))
        return GEN_TX_NO_SOUND;         /* the transmit source compiled off (TX_AUDIO_ARM_ENABLED 0) */
    /* the claim: tested again and taken in one critical section, so two
       tasks starting at once (the gui task's pages, ARDOP's own task)
       cannot both pass busy(); the poll does nothing until g.m is set below */
    taskENTER_CRITICAL();
    if (!armed[m->kind] || busy()) {
        why = !armed[m->kind] ? GEN_TX_NOT_ARMED : GEN_TX_BUSY;
        taskEXIT_CRITICAL();
        return why;
    }
    memset(&g, 0, sizeof g);
    g.state = GEN_TX_ASKED;
    taskEXIT_CRITICAL();
    g.at = xTaskGetTickCount();
    if (m->carrier == GEN_TX_FREQ) {
        radio_tx_digital = 1;           /* the voc task runs m->freq once keyed */
    } else if (m->carrier == GEN_TX_PC) {
        g.audio_start = 1;              /* the poll starts it (the SHARC takes the codec's sound: nothing
                                           to feed); a mode's callbacks run in the VFP tasks only */
    } else {
        gen_tx_up_init(&g.up);
        g.lead_left = (uint32_t)m->lead_ms * (GEN_TX_RATE / 1000);
        g.audio_start = 1;              /* the poll starts it: the library has the VFP there, not here */
    }
    __asm__ volatile("" ::: "memory");  /* all set before the poll and the voc task see it */
    g.m = m;
    radio_tx_ask(m->ask_s, m->src);     /* tx_guard.h: the source's limits */
    LOGI("%s: asked, %d s at most", m->name, m->ask_s);
    return TXG_OK;
}

void gen_tx_stop(void)
{
    if (g.m)
        g.stop_req = 1;                 /* the poll ends it */
}

/* the poll: end it now, whatever it was doing */
static void stop_now(void)
{
    radio_want_tx = 0;                  /* a bare write: to stop only (an ask not yet taken too) */
    g.state = GEN_TX_ENDING;
    g.result = GEN_TX_STOPPED;
}

/* AUDIO: keep the SHARC's sound GEN_TX_AHEAD_MS ahead: the lead's
 * silence, the mode's audio, the tail's silence; then drained, done.
 * 1 while there is more, 0 done, -1 the sound line refused it */
static int pump(const struct gen_tx_mode *m)
{
    for (int k = 0; k < FEED_MAX && play_ahead_ms() < GEN_TX_AHEAD_MS; k++) {
        int n = 0;

        if (g.draining)
            break;
        if (g.lead_left) {
            n = 0;
            g.lead_left = g.lead_left > CHUNK ? g.lead_left - CHUNK : 0;
        } else if (!g.audio_done) {
            n = m->audio(g.pcm, CHUNK);
            if (n < 0)
                n = 0;
            if (n < CHUNK) {
                g.audio_done = 1;
                g.tail_left = (uint32_t)m->tail_ms * (GEN_TX_RATE / 1000);
            }
        } else if (g.tail_left) {
            g.tail_left = g.tail_left > CHUNK ? g.tail_left - CHUNK : 0;
        } else {
            g.draining = 1;
            break;
        }
        if (n < CHUNK)
            memset(g.pcm + n, 0, (size_t)(CHUNK - n) * sizeof g.pcm[0]);
        gen_tx_up4(&g.up, g.pcm, CHUNK, g.s48);
        if (radio_tx_audio_feed(g.s48, CHUNK * GEN_TX_UP) <= 0)
            return -1;
    }
    if (g.draining && play_ahead_ms() <= 0)
        return 0;
    return 1;
}

void gen_tx_poll(void)
{
    const struct gen_tx_mode *m = g.m;
    TickType_t on;

    if (!m)
        return;
    on = xTaskGetTickCount() - g.at;
    if (g.state != GEN_TX_ENDING &&
        (g.stop_req || !tx_guard_enabled() || !gen_tx_armed(m->kind) ||
         on > pdMS_TO_TICKS((uint32_t)(m->ask_s + 1) * 1000u)))
        stop_now();                     /* the operator, Transmit OFF, the lock, too long */
    if (g.audio_start) {                /* AUDIO: the mode's signal from its start, before anything is fed */
        g.audio_start = 0;
        if (g.state != GEN_TX_ENDING && m->start)
            m->start();
    }
    if (g.state == GEN_TX_ENDING) {
        /* off, and our stop taken by radio.c (no request left that could
           key it again); or long past anything it could still be doing */
        if ((!radio_tx.on && radio_want_tx < 0) || on > pdMS_TO_TICKS((uint32_t)(m->ask_s + 3) * 1000u))
            finish(g.result == GEN_TX_NONE ? GEN_TX_DONE : g.result);
        return;
    }
    if (g.state == GEN_TX_ASKED) {
        if (radio_tx.on) {
            g.state = GEN_TX_ON;
        } else if (on > pdMS_TO_TICKS(GEN_TX_REFUSED_MS)) {
            radio_want_tx = 0;          /* an ask never taken can not key later */
            finish(GEN_TX_REFUSED);     /* tx_guard's note says why */
            return;
        } else {
            return;
        }
    }
    /* GEN_TX_ON */
    if (!radio_tx.on) {                 /* radio.c ended it: SWR, TOT, its limit */
        finish(GEN_TX_CUT);
        return;
    }
    if (m->carrier == GEN_TX_FREQ) {
        if (radio_tx_hold)
            g.held = 1;
        if (g.held && !radio_tx_hold) { /* all out (the voc task let go) */
            radio_want_tx = 0;          /* a bare write: to stop only */
            g.state = GEN_TX_ENDING;
            g.result = GEN_TX_DONE;
        }
        return;
    }
    if (m->carrier == GEN_TX_PC) {
        if (!m->live()) {               /* the PC done, or its level wrong: let go */
            radio_want_tx = 0;          /* a bare write: to stop only */
            g.state = GEN_TX_ENDING;
            g.result = GEN_TX_DONE;
        }
        return;
    }
    switch (pump(m)) {
    case 0:
        radio_want_tx = 0;
        g.state = GEN_TX_ENDING;
        g.result = GEN_TX_DONE;
        break;
    case -1:
        LOGW("%s: no sound line to the DSP", m->name);
        stop_now();
        break;
    }
}

int gen_tx_state(void)
{
    return g.state;
}

int gen_tx_result(void)
{
    return g.result;
}

const struct gen_tx_mode *gen_tx_now(void)
{
    return g.m;
}

/* ------------------------------------------------------------ the voc task */

static void voc_rx_start(void) {}
static void voc_rx_samples(const int16_t *x, int n) { (void)x; (void)n; }

static void voc_tx_start(void)
{
    const struct gen_tx_mode *m = g.m;

    if (m && m->start)
        m->start();
}

static int voc_tx_sample(int16_t mic, int16_t *out)
{
    const struct gen_tx_mode *m = g.m;

    if (!m || !m->freq) {               /* gone: the carrier at the dial's offset 0, done */
        for (int k = 0; k < LINK_TX_PER; k++)
            out[k] = 0;
        return 0;
    }
    return m->freq(mic, out);
}

static void voc_tx_stop(void)
{
    const struct gen_tx_mode *m = g.m;

    if (m && m->stop)
        m->stop();
}

static const struct dv_mode dv_gen = {
    .name       = "gen_tx",
    .rx_start   = voc_rx_start,
    .rx_samples = voc_rx_samples,
    .tx_start   = voc_tx_start,
    .tx_sample  = voc_tx_sample,
    .tx_stop    = voc_tx_stop,
};

const struct dv_mode *gen_tx_voc_mode(void)
{
    const struct gen_tx_mode *m = g.m;

    return m && m->carrier == GEN_TX_FREQ && radio_tx_digital ? &dv_gen : 0;
}

/* ------------------------------------------------------------ 12 to 48 kHz */

/* Blackman-windowed sinc, 48 taps at 48 kHz, cut-off 6 kHz, gain 4 (each
 * phase sums to 1.0), Q14: h[n] = 4 w[n] sinc(2 fc (n - 23.5)) / sum,
 * fc = 6000 / 48000, w the Blackman window over 48 points, rounded.
 * Flat to 0.1 dB up to 4 kHz, -38 dB at 8 kHz, -77 dB or less from 9 kHz
 * (the first image of 3 kHz audio). */
static const int16_t fir[GEN_TX_FIR_N] = {
    0, -1, -6, -6, 12, 48, 77, 48, -70, -240, -332, -186,
    248, 785, 1019, 544, -697, -2163, -2799, -1527, 2084, 7362, 12637, 15935,
    15935, 12637, 7362, 2084, -1527, -2799, -2163, -697, 544, 1019, 785, 248,
    -186, -332, -240, -70, 48, 77, 48, 12, -6, -6, -1, 0,
};

void gen_tx_up_init(struct gen_tx_up *u)
{
    memset(u, 0, sizeof *u);
}

void gen_tx_up4(struct gen_tx_up *u, const int16_t *in, int n, int16_t *out)
{
    enum { H = GEN_TX_FIR_N / GEN_TX_UP };

    for (int i = 0; i < n; i++) {
        memmove(u->hist + 1, u->hist, (H - 1) * sizeof u->hist[0]);
        u->hist[0] = in[i];
        for (int p = 0; p < GEN_TX_UP; p++) {
            int32_t acc = 0;

            for (int k = 0; k < H; k++)
                acc += (int32_t)fir[k * GEN_TX_UP + p] * u->hist[k];
            acc = (acc + (1 << 13)) >> 14;
            out[i * GEN_TX_UP + p] = (int16_t)(acc > 32767 ? 32767 : acc < -32768 ? -32768 : acc);
        }
    }
}

/* ------------------------------------------------------------ the console */

int gen_tx_cmd(int argc, char **argv)
{
    if (argc >= 2 && (same_text(argv[0], "unlock") || same_text(argv[0], "lock"))) {
        int k = gen_tx_kind_of(argv[1]), on = same_text(argv[0], "unlock");

        if (k < 0)
            return CMD_USAGE;
        if (gen_tx_unlock(k, on, remote_local()))
            say("gen_tx unlock: refused; the USB console only (not Wi-Fi or Bluetooth)\n");
    } else if (argc) {
        return CMD_USAGE;
    }
    for (int k = 0; k < GEN_TX_KINDS; k++)
        say("%5s %s%s%s\n", names[k], unlocked[k] ? "open" : "locked",
            armed[k] ? ", armed" : "", g.m && g.m->kind == k ? ", transmitting" : "");
    return CMD_OK;
}
