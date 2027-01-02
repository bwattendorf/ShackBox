/* The vocoders on the ARM (src/vocoder): their task, and the console's
 * "voc" command.
 *
 * The task "voc" runs them: it has the VFP (portTASK_USES_FLOATING_POINT)
 * and a stack for the encoder (about 8 KB deep on the PC). Its work comes
 * in a queue:
 *   - the voice frames the DSP's digital voice machines pass on (callinfo
 *     CI_FRAME, drivers/call_rx.c): AMBE+2, D-STAR's AMBE, IMBE (P25) and
 *     Codec 2 (M17). The DSP decodes none of them any more: they are
 *     decoded here, timed and counted, and kept (the first RX_KEEP since
 *     "voc rx clear") for the PC to decode the same and compare. With
 *     "voc play on" (the default) the sound goes to the DSP (6 times up
 *     to 48 kHz, drivers/play_tx.c, DCR_PLAY), which plays it (its
 *     play_audio, DB000064, also on from its start);
 *   - the console's self-tests.
 *
 * "voc bench [N]": N frames (20 ms each; 250 by default) of a made-up
 * voice through the AMBE+2 encoder and decoder (vocoder/voc_bench.c).
 * The CRCs must be those of tests/voc_bench_pc.c on the PC for the same N
 * (N = 250: bits 344a0053, sound 0d2c807f): the ARM then computes what
 * was measured there. The times are a frame's, in microseconds; the task
 * shares the CPU with the others of its priority (the dsp task's), so the
 * longest can include theirs.
 *
 * "voc xbench [N]" (bench builds only: make XBENCH=1, else it says so):
 * the hotspot's transcoder (app/hs_xcode.h), each pair of
 * codecs (AMBE+2, D-STAR, IMBE, Codec 2: twelve) in turn: N frames (50 by
 * default) of a made-up voice encoded in the first codec (not timed), then
 * each frame decoded and encoded in the second, timed: microseconds a
 * frame, average and most (N at most 250). A transcoder's memory from the
 * heap for its pair's time (refused, and said so, without the room).
 * Both benches hold this task for seconds, when it feeds no transmitter:
 * they are refused while the radio transmits (or is asked to), a mode on
 * the ARM transmits, or the hotspot has a call on the air; while one runs
 * the hotspot asks for no transmission (voc_bench_on), and xbench stops
 * between pairs if one begins anyway. The console waits for a bench as
 * long as its frames could take (voc_wait_secs); a bench that ends after
 * the console gave up answers no later command (voc_wait.h).
 * "voc rx [clear]": the frames received: how many of each codec and kind,
 * the decoder's time, the CRC of all the sound since the last clear (the
 * decoder starts again there and when the codec changes).
 * "voc frames [FIRST [N]]": the frames kept, a line each (the codec's
 * digit first, then its bytes).
 * "voc test": IMBE and Codec 2 decode the three frames of the DSP's old
 * self-tests (dsp/dv imbe_play.c, c2_play.c); the sums of pcm[i] (i + 1)
 * must be what those gave on the SHARC and the PC: 000b60b9, 0050302f.
 * "voc play on|off": the sound to the DSP or not (on from the start).
 *
 * The console's tests and the frames kept are for debugging only, so their
 * memory is the heap's, taken when they need it: the bench's encoder and
 * decoder (22 KB) and "voc test"'s decoders (7 KB) for the test's time
 * (refused, and said so, without the room: heap_room.h), and the frames
 * kept (28 KB) from the first frame received, kept then (or none kept, and
 * "voc rx" says so, without the room).
 *
 * The modes on the ARM (src/modes, modes.h): the SHARC sends
 * their samples in the scope's link (drivers/scope_rx.c), the dsp task
 * hands them over (link_sample(), two rings); this task runs the mode's
 * receiver on the discriminator's, its transmitter on the transmit
 * audio's, and sends the transmitter's frequency to the SHARC
 * (play_tx_put()). The transmitter starts with the first audio sample
 * after a gap (TX_GAP_MS): the SHARC sends them only while it transmits.
 * It holds the transmitter on (radio.h radio_tx_hold) for the end: when
 * radio.c asks for it (radio_tx_end), the mode's tx_stop(); once the mode
 * has sent its terminator, the time play_tx.c's ring takes to send it on
 * and TX_DRAIN_MS more (the SHARC's own ring, txmod's filter), then the
 * hold is let go and radio.c switches the transmitter off.
 * "voc link [clear]": the samples, the mode's counters and its times. */
#include "dprs_tx.h"
#include "dv_send.h"
#include "mic_eq.h"
#include "FreeRTOS.h"
#include "heap_room.h"
#include "task.h"
#include "queue.h"
#include "board.h"
#include "lib.h"
#include "log.h"
#include "remote.h"
#include "watchdog.h"
#include "call_rx.h"
#include "ambe.h"
#include "imbe.h"
#include "c2dec.h"
#include "voc_bench.h"
#include "voc_up6.h"
#include "../modes/dmr_rptx.h"
#include "play_tx.h"
#include "dsp.h"
#include "voc_cmd.h"
#include "scope_rx.h"
#include "radio.h"
#include "modes.h"
#include "m17.h"
#include "dmr.h"
#include "p25.h"
#include "ysf.h"
#include "nxdn.h"
#include "dstar.h"
#include "ft8_tx.h"
#include "tx_guard.h"
#include "gen_tx.h"
#include "nt.h"
#include "net_audio.h"
#include "dv_feed.h"
#include "dv_call.h"
#include "hs_xcode.h"
#include "hotspot.h"
#include "voc_wait.h"
#include "voc_anew.h"
#include "alert_tone.h"
#include "fdv.h"

#define VOC_STACK   8192                /* words: 32 KB */
#define BENCH_MAX   3000                /* frames: 60 s of voice */
#define QUEUE_LEN   32                  /* jobs waiting: 0.6 s of frames */
#define RX_KEEP     1500                /* frames kept: 30 s */

enum { JOB_FRAME, JOB_BENCH, JOB_CLEAR, JOB_TEST, JOB_XBENCH };

#define FRAME_MAX   18                  /* bytes: IMBE's */
#define PCM_N       160                 /* samples a frame, every codec's */

struct job {
    uint8_t what, codec, n;
    uint8_t bits[FRAME_MAX];
    uint8_t seq;                        /* a waited-for job's number (voc_wait.h) */
    void *res;                          /* its result block (xbench), the waiter's or this task's */
};

static TaskHandle_t voc_handle;         /* the task */
static QueueHandle_t voc_queue;
static TaskHandle_t voc_waiter;         /* who waits for the bench's end */
static struct voc_wait voc_wait;        /* which job's end answers it */
volatile int voc_bench_on;
static int bench_frames;
static struct voc_bench_result bench;
static int32_t test_sum[2];             /* "voc test": IMBE, Codec 2 */
static int test_no_room;                /* "voc test": its decoders not taken */
#if HS_XC_BENCH
/* "voc xbench": the pairs' results, in a block from the heap for the
   command's time (the job's res: voc_wait.h says whose) */
#define XB_PAIRS 12
#define XB_MAX   250                    /* frames a pair: 5 s of voice */
struct xb_res {
    int frames;
    int done;                           /* pairs run (a transmission stops the rest) */
    struct hs_xc_bench r[XB_PAIRS];
    uint8_t pair[XB_PAIRS][2];
};
#endif

void (*volatile voc_tick_hook)(void);

/* the frames received */
static struct {
    uint32_t frames[5];                 /* by codec (1 .. 4; 0 other) */
    uint32_t kinds[6];                  /* V R E T M, other */
    uint32_t dropped;                   /* the queue was full */
    uint32_t crc;                       /* of the sound since the clear */
    uint32_t dec_total, dec_max;        /* ticks */
    int codec;                          /* the decoder's now, 0 none */
    int kept;
} rx;
/* the frames kept (codec, its bytes), from the heap at the first frame and
 * kept from then on; keep_refused: there was not the room */
static uint8_t (*keep)[1 + FRAME_MAX];
static int keep_refused;
static ambe_decoder dec;
static imbe_decoder idec;
static c2dec_t c2;
static struct voc_up6 up;
static volatile int play = 1;           /* "voc play on" */
/* the vocoders' full scale to the DSP's audio, as the SHARC's vocoders
 * had it (DV_GAIN 0.7): 179 / 256 */
#define PLAY_GAIN 179

/* ---- the modes on the ARM: the samples, from the dsp task ---- */
#define LINK_RING 8192                  /* samples: 340 ms at 24 kHz */
#define TX_GAP_MS 100                   /* audio after a longer gap: a new transmission */
#define TX_DRAIN_MS 15                  /* after play_tx's ring: the SHARC's 5 ms, the filter's */
struct link_ring {
    int16_t x[LINK_RING];
    volatile uint32_t wr, rd;
};
static struct link_ring ring_rx, ring_mic;
static struct {
    uint32_t rx, mic, lost;             /* samples in; lost: a ring was full */
    uint32_t rx_busy, rx_max, tx_busy, tx_max;  /* ticks: a batch's time, the total and the most */
    uint32_t tx_out;                    /* frequency samples sent */
    const char *mode;
} link;
static const struct dv_mode *link_mode; /* the mode now on, 0 none */
/* a receive-only page's listener (voc_link_listen): asked, and the one
 * this task has started; 0 none */
static const struct dv_listen *volatile listen_want;
static const struct dv_listen *listen_on;
static uint32_t mic_last;               /* ticks at the last audio sample */
static int transmitting;
static int tx_stopping;                 /* tx_stop() called */
static int tx_sent;                     /* the mode has sent all: 1 in this batch, 2 the hold let go at tx_off_at */
static uint32_t tx_off_at;
static uint32_t tx_resets, tx_restarts; /* play_stats' at the start; the holes told at the end */

/* a receive sample's place in the ring and its time (scope_clock) */
static struct { volatile uint32_t t, at; } rx_mark;

/* scope_rx.c's hook (the dsp task) */
static void link_sample(int tag, int16_t s)
{
    struct link_ring *r = tag == SCOPE_TAG_RX ? &ring_rx : &ring_mic;

    if (r->wr - r->rd >= LINK_RING) {
        link.lost++;
        return;
    }
    r->x[r->wr & (LINK_RING - 1)] = s;
    __asm__ volatile("" ::: "memory");  /* the sample before the index */
    r->wr++;
    if (tag == SCOPE_TAG_RX && !(link.rx & 63)) {       /* when it came (DMR's slots) */
        rx_mark.t = scope_word_clock();
        __asm__ volatile("" ::: "memory");
        rx_mark.at = r->wr - 1;         /* this task runs above the voc task: never half read */
    }
    if (tag == SCOPE_TAG_RX)
        link.rx++;
    else
        link.mic++;
}

/* the mode for the radio's */
static const struct dv_mode *mode_of(int m)
{
    if (gen_tx_voc_mode() && !RADIO_MODE_DV(m))
        return gen_tx_voc_mode();       /* keyed for a mode on the shared path (gen_tx.c, FREQ) */
    switch (m) {
    case RADIO_M17: return &dv_m17;
    case RADIO_DMR: return &dv_dmr;
    case RADIO_P25: return &dv_p25;
    case RADIO_YSF: return &dv_ysf;
    case RADIO_NXDN48: return &dv_nxdn48;
    case RADIO_NXDN96: return &dv_nxdn96;
    case RADIO_DV: return &dv_dstar;
#ifdef SBX_FREEDV
    case RADIO_FDV: return &dv_fdv;     /* FREEDV=1 only; else FREEDV.BIN (docs/FREEDV.md) */
#endif
    default: return 0;
    }
}

void voc_link_listen(const struct dv_listen *l)
{
    if (l)
        tx_guard_set_rx_page(1);        /* every keying refused first, then the listener */
    listen_want = l;
    if (!l)
        tx_guard_set_rx_page(0);        /* the listener gone first, then allowed */
}

const struct dv_listen *voc_link_listener(void)
{
    return listen_want;
}

/* this task, a listener set: the discriminator to it, and nothing to the
 * transmitter (the transmit audio, if any, dropped: no mode's tx_start,
 * tx_sample or play_tx_put here). 1 if it ran, 0 if there is none. */
static int listen_run(void)
{
    const struct dv_listen *l = listen_want;
    int16_t x[256];
    uint32_t t0;
    int n;

    if (!l) {
        if (listen_on) {                /* let go: the radio mode's receiver from the start */
            listen_on = 0;
            link_mode = 0;
        }
        return 0;
    }
    if (l != listen_on) {               /* its receiver from the start; no mode's meanwhile */
        call_rx_left();
        listen_on = l;
        link_mode = 0;
        transmitting = 0;
        radio_tx_hold = 0;
        ring_rx.rd = ring_rx.wr;
        l->rx_start();
        link.mode = l->name;
    }
    ring_mic.rd = ring_mic.wr;          /* receive only: the transmit audio not used */
    while ((n = (int)(ring_rx.wr - ring_rx.rd)) > 0) {
        if (n > 256)
            n = 256;
        for (int i = 0; i < n; i++)
            x[i] = ring_rx.x[(ring_rx.rd + (uint32_t)i) & (LINK_RING - 1)];
        __asm__ volatile("" ::: "memory");
        ring_rx.rd += (uint32_t)n;
        t0 = ticks();
        l->rx_samples(x, n);
        t0 = ticks() - t0;
        link.rx_busy += t0;
        if (t0 > link.rx_max)
            link.rx_max = t0;
    }
    return 1;
}

/* ---- the call alert's beep (voc_alert_beep) ---- */
#define TONE_ALONE_MS 130               /* no voice for this long (P25's frames come up to 100 ms apart): alone */
#define TONE_AHEAD_MS 30
#define TONE_N        80                /* 10 ms */
static volatile int tone_ask;
static struct alert_tone tone = { .at = ALERT_TONE_N };
static volatile int beep_ask;           /* voc_beep: kind << 4 | level, 0 none */
static uint32_t voice_last;             /* ticks at the last voice frame played */

void voc_alert_beep(void)
{
    tone_ask = 1;
}

void voc_beep(int kind, int level)
{
    beep_ask = kind << 4 | (level & 0xF);
}

/* this task, every turn: asked for, it starts; with no voice to go over, it
 * is played alone. The ring's words here are the speaker's (play_audio_put),
 * and none is put once the radio is asked to send */
static void tone_run(void)
{
    static int16_t pcm[TONE_N], s48[TONE_N * UP6];

    if (transmitting || radio_tx.on || radio_want_tx > 0 || !RADIO_MODE_DV(radio.mode) || !play) {
        tone_ask = beep_ask = 0;
        tone.at = ALERT_TONE_N;
        return;
    }
    if (tone_ask) {
        tone_ask = 0;
        beep_ask = 0;                   /* the call's goes first */
        alert_tone_start(&tone);
    } else if (beep_ask) {
        int b = beep_ask;

        beep_ask = 0;
        if (!alert_tone_on(&tone))
            alert_tone_start_kind(&tone, b >> 4, b & 0xF);
    }
    if (!alert_tone_on(&tone) || ticks() - voice_last < TONE_ALONE_MS * TICKS_PER_MS)
        return;
    play_audio_start();                 /* once */
    for (int k = 0; k < 4 && alert_tone_on(&tone) && play_ahead_ms() < TONE_AHEAD_MS; k++) {
        memset(pcm, 0, sizeof pcm);
        alert_tone_add(&tone, pcm, TONE_N);
        voc_up6(&up, pcm, TONE_N, s48);
        if (play_audio_put(s48, TONE_N * UP6) <= 0)
            tone.at = ALERT_TONE_N;
    }
}

static struct voc_anew rx_anew;

static uint32_t anew_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

void voc_rx_anew(uint32_t hz)
{
    voc_anew_ask(&rx_anew, anew_ms(), hz);
}

/* the decoder, or the transmitter, in use by more than a scan: the receiver
 * is not started again under it */
static int link_used(void)
{
    return transmitting || radio_tx.on || radio_want_tx > 0 || radio_tx_hold || ring_mic.wr != ring_mic.rd ||
           dmr_rptx_active() || hotspot_takes_rf() || hotspot_air_busy() || nt_is_on();
}

/* this task: the samples come in */
static void link_run(void)
{
    const struct dv_mode *m;
    int16_t x[256];
    uint32_t t0;
    int n;

    /* Network Terminal mode talking (nt.h): the microphone to its
       encoder in dv_area; no mode's receiver or transmitter meanwhile,
       and each starts again from nothing afterwards. Never while an RF
       transmission is on (nt_core refuses and ends a talk then). */
    if (!transmitting && nt_voc_run()) {
        ring_rx.rd = ring_rx.wr;
        ring_mic.rd = ring_mic.wr;
        link_mode = 0;
        listen_on = 0;
        return;
    }
    if (listen_run())                   /* a receive-only page has the discriminator */
        return;
    m = mode_of(radio.mode);
    if (m != link_mode) {               /* another mode: its receiver from the start */
        call_rx_left();
        link_mode = m;
        transmitting = 0;
        radio_tx_hold = 0;
        dv_feed = 0;
        ring_rx.rd = ring_rx.wr;
        ring_mic.rd = ring_mic.wr;
        if (m) {
            m->rx_start();
            link.mode = m->name;
        }
    }
    if (!m) {
        ring_rx.rd = ring_rx.wr;
        ring_mic.rd = ring_mic.wr;
        return;
    }
    if (voc_anew_take(&rx_anew, anew_ms(), radio.hz, link_used())) {    /* a scan, on another channel: the receiver alone */
        call_rx_left();
        ring_rx.rd = ring_rx.wr;
        m->rx_start();
    }
    while ((n = (int)(ring_rx.wr - ring_rx.rd)) > 0) {
        if (n > 256)
            n = 256;
        for (int i = 0; i < n; i++)
            x[i] = ring_rx.x[(ring_rx.rd + (uint32_t)i) & (LINK_RING - 1)];
        __asm__ volatile("" ::: "memory");
        ring_rx.rd += (uint32_t)n;
        if (m == &dv_dmr) {             /* when the last of them came: a mark at most 64 back */
            uint32_t c0;

            do {
                c0 = rx_mark.at;
                t0 = rx_mark.t + (ring_rx.rd - 1 - c0);
            } while (c0 != rx_mark.at);
            dmr_rx_clock(t0);
        }
        t0 = ticks();
        m->rx_samples(x, n);
        t0 = ticks() - t0;
        link.rx_busy += t0;
        if (t0 > link.rx_max)
            link.rx_max = t0;
    }
    if (ring_mic.wr != ring_mic.rd) {
        static int16_t out[256 * LINK_TX_PER];
        static uint8_t on[256 * LINK_TX_PER];
        static int slots;               /* DMR through a repeater: our timeslot alone */
        static uint32_t keyup;          /* the key-up the modulator was started for */
        int per = m->tx_per ? m->tx_per : LINK_TX_PER;  /* FreeDV: 1 */
        int step = m->tx_step ? m->tx_step : LINK_STEP;

        if (transmitting && keyup == tx_guard_keyups() && ticks() - mic_last > TX_GAP_MS * TICKS_PER_MS)
            LOGW("DV TX: held up for %lu ms, begun again", (unsigned long)((ticks() - mic_last) / TICKS_PER_MS));
        if (!transmitting)
            tx_resets = play_stats.resets, tx_restarts = play_stats.restarts;
        /* another key-up is another transmission, however soon: a PTT right
           after the hotspot's call never sends what is left of it */
        if (!transmitting || keyup != tx_guard_keyups() || ticks() - mic_last > TX_GAP_MS * TICKS_PER_MS) {
            keyup = tx_guard_keyups();
            transmitting = 1;
            tx_stopping = tx_sent = 0;
            radio_tx_hold = 1;          /* the transmitter on until the terminator is out */
            /* the hotspot's frames (dv_feed.h) only when tx_guard says the
               hotspot keyed this one; every other transmission its own */
            dv_feed = tx_guard_keyed_src() == TXG_SRC_HOTSPOT ? dv_feed_hotspot : 0;
            slots = m == &dv_dmr && !dv_feed && dmr_rptx_kind() != DMR_RPTX_DIRECT;
            m->tx_start();
            mic_eq_reset();             /* a new transmission: no EQ ring-over from the last */
            play_audio_start();
        }
        if (radio_tx_end && !tx_stopping) {     /* the end asked: the mode's terminator */
            tx_stopping = 1;
            m->tx_stop();
        }
        while ((n = (int)(ring_mic.wr - ring_mic.rd)) > 0) {
            static int16_t mic[256];
            if (n > 256)
                n = 256;
            t0 = ticks();
            for (int i = 0; i < n; i++)
                mic[i] = dv_send_mic(ring_mic.x[(ring_mic.rd + (uint32_t)i) & (LINK_RING - 1)]);
            /* the transmit microphone EQ (mic_eq.h): shapes the 24 kHz
               microphone block before the vocoder; nothing when Flat/off */
            mic_eq_run(mic, n);
            for (int i = 0; i < n; i++) {
                if (!m->tx_sample(mic[i], out + i * per) && !tx_sent)
                    tx_sent = 1;
                if (slots)
                    memcpy(on + i * per, dmr_tx_on, (size_t)per);
            }
            ring_mic.rd += (uint32_t)n;
            t0 = ticks() - t0;
            link.tx_busy += t0;
            if (t0 > link.tx_max)
                link.tx_max = t0;
            if (slots) {
                uint32_t epoch;

                if (play_tx_put_on(out, on, n * per, step))
                    dmr_tx_clock(scope_clock(&epoch) + play_ahead_words() / 4);
            } else {
                play_tx_put(out, n * per, step);
            }
            link.tx_out += (uint32_t)(n * per);
            if (tx_sent == 1) {         /* the terminator put: on the air once the rings pass it */
                tx_sent = 2;
                tx_off_at = ticks() + (uint32_t)(play_ahead_ms() + TX_DRAIN_MS) * TICKS_PER_MS;
            }
        }
        mic_last = ticks();
        if (tx_sent == 2 && (int32_t)(ticks() - tx_off_at) >= 0)
            radio_tx_hold = 0;
    } else if (transmitting && (ticks() - mic_last > TX_GAP_MS * TICKS_PER_MS ||
                                (dmr_rptx_active() && !radio_tx.on && !radio_tx_hold))) {    /* the repeater's answer is awaited */
        transmitting = 0;
        if (play_stats.resets != tx_resets || play_stats.restarts != tx_restarts)
            LOGW("DV TX: %lu holes, %lu restarts (the samples came too late)",
                 (unsigned long)(play_stats.resets - tx_resets), (unsigned long)(play_stats.restarts - tx_restarts));
        radio_tx_hold = 0;
        dv_feed = 0;
        m->rx_start();                  /* receiving again */
    }
}

static uint32_t voc_ticks(void)
{
    return ticks();
}

/* a codec's frame, bytes */
static int frame_bytes(int codec)
{
    return codec == 3 ? 18 : codec == 4 ? 9 : 9;
}

static void rx_frame(const struct job *j)
{
    static const char kinds[] = "VRETM";
    int16_t pcm[PCM_N];
    uint32_t t0, t;
    int k;

    if (j->n < frame_bytes(j->codec))
        return;
    if (j->codec != rx.codec) {         /* another codec: from the start */
        ambe_dec_init(&dec);
        imbe_dec_init(&idec);
        c2dec_init(&c2);
        rx.codec = j->codec;
    }
    t0 = ticks();
    switch (j->codec) {
    case 1:
        k = ambe_dec_frame(&dec, j->bits, pcm);
        break;
    case 2:
        k = ambe_dec_frame_dstar(&dec, j->bits, pcm);
        break;
    case 3:
        k = imbe_dec_frame(&idec, j->bits, pcm);
        break;
    case 4:                             /* 8 bytes, then 1: play it */
        if (j->bits[C2DEC_BYTES]) {
            c2dec_decode(&c2, j->bits, pcm);
            k = 'V';
        } else {
            memset(pcm, 0, sizeof pcm);
            k = 'M';
        }
        break;
    default:
        return;
    }
    t = ticks() - t0;
    rx.dec_total += t;
    if (t > rx.dec_max)
        rx.dec_max = t;
    rx.frames[j->codec <= 4 ? j->codec : 0]++;
    {
        int i = 0;

        while (kinds[i] && kinds[i] != k)
            i++;
        rx.kinds[i]++;                  /* 5: none of them */
    }
    rx.crc = crc32_more(rx.crc, pcm, sizeof pcm);
    if (play) {
        static int16_t s48[PCM_N * UP6];

        for (int i = 0; i < PCM_N; i++)
            pcm[i] = (int16_t)(pcm[i] * PLAY_GAIN >> 8);
        alert_tone_add(&tone, pcm, PCM_N);      /* the call alert's beep over the voice, if on */
        voice_last = ticks();
        play_audio_start();             /* once */
        voc_up6(&up, pcm, PCM_N, s48);
        play_audio_put(s48, PCM_N * UP6);
    }
    if (!keep && !keep_refused) {
        size_t n = (size_t)RX_KEEP * sizeof *keep;

        if (heap_room(n))
            keep = pvPortMalloc(n);
        keep_refused = !keep;
    }
    if (keep && rx.kept < RX_KEEP) {
        keep[rx.kept][0] = j->codec;
        memcpy(&keep[rx.kept][1], j->bits, (size_t)frame_bytes(j->codec));
        rx.kept++;
    }
}

/* "voc test": the DSP's old self-tests' frames (dsp/dv imbe_play.c,
 * c2_play.c), from fresh decoders; the sums of pcm[i] (i + 1) */
static void voc_test(void)
{
    struct test_decoders {
        imbe_decoder d1;
        c2dec_t d2;
    } *t;
    static const uint8_t im[3][18] = {
        {0x4B, 0xC7, 0x1B, 0xA8, 0x4C, 0x56, 0xD0, 0xDB, 0x0B, 0x5A, 0x99, 0x17, 0xD0, 0x91, 0x55, 0x8D, 0xCF, 0xA6},
        {0x4B, 0xC7, 0x1B, 0xA8, 0x7D, 0x83, 0x64, 0xCA, 0xD1, 0x85, 0x12, 0xC7, 0xD0, 0x85, 0xCB, 0xA2, 0x37, 0x46},
        {0x4B, 0xC7, 0x1B, 0xA8, 0x4C, 0x57, 0xDF, 0xC8, 0x0B, 0xDA, 0xA4, 0xB7, 0xD0, 0x92, 0x50, 0x9D, 0xC8, 0xB6},
    };
    static const uint8_t c2f[3][C2DEC_BYTES] = {
        {0xD4, 0x45, 0xEE, 0x7B, 0x5A, 0xE4, 0xE3, 0x3B},
        {0xD5, 0xCD, 0xEE, 0x63, 0x5A, 0xAC, 0xA3, 0x09},
        {0xD7, 0xC5, 0xCD, 0x7B, 0xD8, 0xEF, 0xA5, 0x5E},
    };
    int16_t pcm[PCM_N];

    test_sum[0] = test_sum[1] = 0;
    test_no_room = !heap_room(sizeof *t) || !(t = pvPortMalloc(sizeof *t));
    if (test_no_room)
        return;
    memset(t, 0, sizeof *t);            /* as the statics they were */
    imbe_dec_init(&t->d1);
    c2dec_init(&t->d2);
    for (int f = 0; f < 3; f++) {
        imbe_dec_frame(&t->d1, im[f], pcm);
        for (int i = 0; i < PCM_N; i++)
            test_sum[0] += pcm[i] * (i + 1);
        c2dec_decode(&t->d2, c2f[f], pcm);
        for (int i = 0; i < PCM_N; i++)
            test_sum[1] += pcm[i] * (i + 1);
    }
    vPortFree(t);
}

/* "voc bench": its encoder and decoder from the heap for its time; frames
 * -1 if there was not the room */
static void voc_bench_run(void)
{
    struct voc_bench_work *w;

    if (!heap_room(sizeof *w) || !(w = pvPortMalloc(sizeof *w))) {
        memset(&bench, 0, sizeof bench);
        bench.frames = -1;
        return;
    }
    memset(w, 0, sizeof *w);            /* as the statics they were */
    voc_bench(bench_frames, voc_ticks, w, &bench);
    vPortFree(w);
}

#if HS_XC_BENCH
/* "voc xbench": the transcoder's memory from the heap, a pair at a time */
static void *xb_alloc(size_t n)
{
    return heap_room(n) ? pvPortMalloc(n) : 0;
}

static uint32_t xb_us(void)
{
    return ticks();
}

static void voc_xbench_run(struct xb_res *x)
{
    static const struct hs_xc_env env = { xb_alloc, vPortFree, xb_us, TICKS_PER_MS / 1000 };
    int k = 0;

    for (int from = HSC_AMBE2; from <= HSC_C2; from++)
        for (int to = HSC_AMBE2; to <= HSC_C2; to++) {
            if (from == to || k >= XB_PAIRS)
                continue;
            if (radio_tx.on || radio_want_tx > 0)
                return;                 /* something transmits: the rest not run (x->done says) */
            x->pair[k][0] = (uint8_t)from;
            x->pair[k][1] = (uint8_t)to;
            hs_xc_bench_pair(&env, from, to, x->frames, &x->r[k]);
            watchdog_feed();
            x->done = ++k;
        }
}

#endif

/* a waited-for job's end: its command told, or (given up) its block freed */
static void job_done(const struct job *j)
{
    int mine;

    taskENTER_CRITICAL();
    mine = voc_wait_done(&voc_wait, j->seq);
    taskEXIT_CRITICAL();
    if (mine)
        xTaskNotifyGive(voc_waiter);
    else if (j->res)
        vPortFree(j->res);
}

static void pcm_in(const int16_t *s, int n);

static void voc_task(void *arg)
{
    struct job j;

    portTASK_USES_FLOATING_POINT();
    voc_up6_init(&up);
    for (;;) {
        /* the frames and jobs, and every 5 ms the modes' samples */
        int got = xQueueReceive(voc_queue, &j, pdMS_TO_TICKS(5)) == pdTRUE;

        link_run();
        if (!transmitting && !radio_tx.on && radio_want_tx <= 0)
            mic_eq_poll();              /* a new curve is made while receiving (mic_eq.h) */
        tone_run();
        {
            static int16_t heard[NA_FRAME];

            while (!transmitting && na_voc_pull(heard, play_ahead_ms()))
                pcm_in(heard, NA_FRAME);
        }
        if (voc_tick_hook)
            voc_tick_hook();            /* the hotspot's transcoders (hs_xcode.h) */
        if (!got)
            continue;
        switch (j.what) {
        case JOB_FRAME:
            rx_frame(&j);
            break;
        case JOB_CLEAR:
            memset(&rx, 0, sizeof rx);
            keep_refused = 0;           /* asked again at the next frame */
            break;
        case JOB_BENCH:
            voc_bench_on = 1;
            if (!radio_tx.on)
                voc_bench_run();
            voc_bench_on = 0;
            job_done(&j);
            break;
        case JOB_TEST:
            voc_test();
            job_done(&j);
            break;
        case JOB_XBENCH:
#if HS_XC_BENCH
            voc_bench_on = 1;
            if (j.res)
                voc_xbench_run(j.res);
            voc_bench_on = 0;
#endif
            job_done(&j);
            break;
        }
    }
}

/* speech that comes as samples (AllStar's and EchoLink's, net_audio.h; a mode's that decodes
 * it itself, modes.h dv_pcm, FreeDV): 8 kHz, at most 256 samples, to the DSP
 * as the vocoders' */
static void pcm_in(const int16_t *s, int n)
{
    static int16_t pcm[256], s48[256 * UP6];

    if (!play || n > 256)
        return;
    for (int i = 0; i < n; i++)
        pcm[i] = (int16_t)(s[i] * PLAY_GAIN >> 8);
    play_audio_start();                 /* once */
    voc_up6(&up, pcm, n, s48);
    play_audio_put(s48, n * UP6);
}

/* a mode's voice frame (modes.h dv_voice): this task's, decoded at once */
static void voice_in(int codec, const uint8_t *b, int n)
{
    struct job j = { JOB_FRAME, (uint8_t)codec, 0, { 0 }, 0, 0 };

    if (n > FRAME_MAX)
        n = FRAME_MAX;
    dv_call_voice(codec, b, n);         /* the hotspot's relay: a copy (hs_relay.h), if it may have it */
    j.n = (uint8_t)n;
    memcpy(j.bits, b, (size_t)n);
    rx_frame(&j);
}

/* call_rx.c's hook (the dsp task): a frame from the DSP */
static void frame_in(int codec, const uint8_t *b, int n)
{
    struct job j = { JOB_FRAME, (uint8_t)codec, 0, { 0 }, 0, 0 };

    if (n > FRAME_MAX)
        n = FRAME_MAX;
    j.n = (uint8_t)n;
    memcpy(j.bits, b, (size_t)n);
    if (xQueueSend(voc_queue, &j, 0) != pdTRUE)
        rx.dropped++;
}

void voc_start(void)
{
    voc_queue = xQueueCreate(QUEUE_LEN, sizeof(struct job));
    xTaskCreate(voc_task, "voc", VOC_STACK, 0, 1, &voc_handle);
    call_rx_frame = frame_in;
    dv_voice = voice_in;
    scope_rx_sample = link_sample;
#ifdef SBX_FREEDV
    dv_pcm = pcm_in;
    radio_fdv_here = 1;                 /* FreeDV's modem here (mode_of): RADIO_FDV may be chosen */
#endif
    dstar_tx_pos = dprs_tx_line;        /* our position, SET > DV My Station (dprs_tx.c) */
    dstar_tx_ur = dv_send_ur;           /* a D-STAR auto reply's header (dv_send.c) */
    dstar_tx_data = dv_send_frame;      /* a picture's frames */
}

/* ticks (6 MHz) to microseconds */
static unsigned long us(uint32_t t)
{
    return (unsigned long)(t / (TICKS_PER_MS / 1000));
}

static int run_job(int what, void *res, int secs);

/* the benches hold this task for seconds: none of its transmitters fed then */
static int voc_tx_busy(void)
{
    return radio_tx.on || radio_want_tx > 0 || transmitting || hotspot_air_busy();
}

static int cmd_bench(int argc, char **argv)
{
    int ok = 1, n = 250;

    if (argc >= 2)
        n = parse_number(argv[1], 10, &ok);
    if (!ok || n < 1 || n > BENCH_MAX)
        return CMD_USAGE;
    if (voc_tx_busy()) {
        say("not while transmitting (or the hotspot's call on the air)\n");
        return CMD_OK;
    }
    bench_frames = n;
    memset(&bench, 0, sizeof bench);
    if (!run_job(JOB_BENCH, 0, voc_wait_secs(n, 2)))
        return CMD_OK;
    if (bench.frames < 1) {
        say("%s\n", bench.frames < 0 ? HEAP_NO_ROOM : "no frames");
        return CMD_OK;
    }
    say("%d frames: bits %08lx, sound %08lx; encoder %lu us a frame (most %lu), decoder %lu (most %lu)\n",
        bench.frames, (unsigned long)bench.crc_bits, (unsigned long)bench.crc_pcm,
        us(bench.enc_total / bench.frames), us(bench.enc_max),
        us(bench.dec_total / bench.frames), us(bench.dec_max));
    return CMD_OK;
}

static int cmd_rx(int argc, char **argv)
{
    uint32_t n = rx.frames[0] + rx.frames[1] + rx.frames[2] + rx.frames[3] + rx.frames[4];

    if (argc >= 2 && same_text(argv[1], "clear")) {
        struct job j = { JOB_CLEAR, 0, 0, { 0 }, 0, 0 };

        xQueueSend(voc_queue, &j, portMAX_DELAY);
        say("cleared\n");
        return CMD_OK;
    }
    say("frames: %lu AMBE+2, %lu D-STAR, %lu IMBE, %lu Codec 2, %lu other; %lu dropped; kept %d\n",
        (unsigned long)rx.frames[1], (unsigned long)rx.frames[2], (unsigned long)rx.frames[3],
        (unsigned long)rx.frames[4], (unsigned long)rx.frames[0], (unsigned long)rx.dropped, rx.kept);
    if (keep_refused)
        say("frames not kept: %s\n", HEAP_NO_ROOM);
    say("kinds: V %lu, R %lu, E %lu, T %lu, M %lu, ? %lu\n",
        (unsigned long)rx.kinds[0], (unsigned long)rx.kinds[1], (unsigned long)rx.kinds[2],
        (unsigned long)rx.kinds[3], (unsigned long)rx.kinds[4], (unsigned long)rx.kinds[5]);
    say("decoder %lu us a frame (most %lu); sound CRC %08lx\n",
        n ? us(rx.dec_total / n) : 0, us(rx.dec_max), (unsigned long)rx.crc);
    return CMD_OK;
}

static int cmd_frames(int argc, char **argv)
{
    int ok = 1, first = 0, n = 50;

    if (argc >= 2)
        first = parse_number(argv[1], 10, &ok);
    if (argc >= 3 && ok)
        n = parse_number(argv[2], 10, &ok);
    if (!ok || first < 0 || n < 0)
        return CMD_USAGE;
    for (int i = first; keep && i < first + n && i < rx.kept; i++) {
        say("%d", keep[i][0]);
        for (int b = 1; b <= frame_bytes(keep[i][0]); b++)
            say(" %02x", keep[i][b]);
        say("\n");
        if (i % 100 == 99)
            watchdog_feed();
    }
    return CMD_OK;
}

static int cmd_link(int argc, char **argv)
{
    if (argc >= 2 && same_text(argv[1], "clear")) {
        memset(&link, 0, sizeof link);
        memset(&m17_stats, 0, sizeof m17_stats);
        memset(&dmr_stats, 0, sizeof dmr_stats);
        memset(&p25_stats, 0, sizeof p25_stats);
        memset(&ysf_stats, 0, sizeof ysf_stats);
        memset(&nxdn_stats, 0, sizeof nxdn_stats);
        memset(&dstar_stats, 0, sizeof dstar_stats);
#ifdef SBX_FREEDV
        memset(&fdv_stats, 0, sizeof fdv_stats);
#endif
        say("cleared\n");
        return CMD_OK;
    }
    say("mode %s%s; samples: %lu received, %lu audio, %lu lost; %lu sent\n",
        listen_on ? listen_on->name : link_mode ? link_mode->name : "none", transmitting ? ", transmitting" : "",
        (unsigned long)link.rx, (unsigned long)link.mic, (unsigned long)link.lost,
        (unsigned long)link.tx_out);
    say("receiver %lu us a second of samples (batch most %lu), transmitter %lu (most %lu)\n",
        link.rx ? us((uint32_t)((uint64_t)link.rx_busy * (link_mode && link_mode->tx_per == 1 ? 8000 : LINK_RATE) / link.rx)) : 0,
        us(link.rx_max),
        link.mic ? us((uint32_t)((uint64_t)link.tx_busy * LINK_AUDIO_RATE / link.mic)) : 0, us(link.tx_max));
    say("M17: syncs %lu, LSFs %lu, stream frames %lu (%lu bad), calls %lu; tx %lu starts, %lu frames, "
        "%lu underruns, audio peak %d\n",
        (unsigned long)m17_stats.syncs, (unsigned long)m17_stats.lsfs, (unsigned long)m17_stats.streams,
        (unsigned long)m17_stats.stream_bad, (unsigned long)m17_stats.calls, (unsigned long)m17_stats.tx_starts,
        (unsigned long)m17_stats.tx_frames, (unsigned long)m17_stats.underruns, m17_stats.tx_peak);
    say("DMR: syncs %lu, bursts %lu, lost %lu, headers %lu, voice %lu (bad EMB %lu, last mse %ld), calls %lu; "
        "tx %lu starts, %lu bursts, %lu underruns, audio peak %d\n",
        (unsigned long)dmr_stats.syncs, (unsigned long)dmr_stats.bursts, (unsigned long)dmr_stats.lost,
        (unsigned long)dmr_stats.headers, (unsigned long)dmr_stats.voice, (unsigned long)dmr_stats.bad_emb,
        (long)dmr_stats.last_mse, (unsigned long)dmr_stats.calls, (unsigned long)dmr_stats.tx_starts,
        (unsigned long)dmr_stats.tx_bursts, (unsigned long)dmr_stats.underruns, dmr_stats.tx_peak);
    say("P25: syncs %lu, lost %lu, units %lu, LDUs %lu (LC bad %lu), voice %lu, calls %lu, NAC %03lx; "
        "tx %lu starts, %lu LDUs, %lu underruns, audio peak %d\n",
        (unsigned long)p25_stats.syncs, (unsigned long)p25_stats.lost, (unsigned long)p25_stats.units,
        (unsigned long)p25_stats.ldus, (unsigned long)p25_stats.lc_bad, (unsigned long)p25_stats.voice,
        (unsigned long)p25_stats.calls, (unsigned long)p25_stats.last_nac, (unsigned long)p25_stats.tx_starts,
        (unsigned long)p25_stats.tx_ldus, (unsigned long)p25_stats.underruns, p25_stats.tx_peak);
    say("YSF: syncs %lu, lost %lu, FICHs %lu (%lu bad, last %03lx), voice %lu (%lu bad), "
        "Voice FR %lu (%lu bits corrected), calls %lu; tx %lu starts, %lu frames, %lu underruns, audio peak %d\n",
        (unsigned long)ysf_stats.syncs, (unsigned long)ysf_stats.lost, (unsigned long)ysf_stats.fichs,
        (unsigned long)ysf_stats.fich_bad, (unsigned long)ysf_stats.last_fich, (unsigned long)ysf_stats.voice,
        (unsigned long)ysf_stats.voice_bad, (unsigned long)ysf_stats.vfr, (unsigned long)ysf_stats.vfr_err,
        (unsigned long)ysf_stats.calls, (unsigned long)ysf_stats.tx_starts,
        (unsigned long)ysf_stats.tx_frames, (unsigned long)ysf_stats.underruns, ysf_stats.tx_peak);
    say("NXDN: frames %lu (LICH bad %lu), SACCHs %lu, FACCH1s %lu, voice %lu, calls %lu, lost %lu, hunts %lu; "
        "tx %lu starts, %lu frames, %lu underruns, audio peak %d\n",
        (unsigned long)nxdn_stats.frames, (unsigned long)nxdn_stats.lich_bad, (unsigned long)nxdn_stats.sacchs,
        (unsigned long)nxdn_stats.facchs, (unsigned long)nxdn_stats.voice, (unsigned long)nxdn_stats.calls,
        (unsigned long)nxdn_stats.lost, (unsigned long)nxdn_stats.hunts, (unsigned long)nxdn_stats.tx_starts,
        (unsigned long)nxdn_stats.tx_frames, (unsigned long)nxdn_stats.underruns, nxdn_stats.tx_peak);
    say("D-STAR: syncs %lu, lost %lu, headers %lu (%lu bad), data syncs missed %lu, voice %lu, calls %lu; "
        "tx %lu starts, %lu frames, %lu underruns, audio peak %d\n",
        (unsigned long)dstar_stats.syncs, (unsigned long)dstar_stats.lost, (unsigned long)dstar_stats.headers,
        (unsigned long)dstar_stats.headers_bad, (unsigned long)dstar_stats.syncs_missed,
        (unsigned long)dstar_stats.voice, (unsigned long)dstar_stats.calls, (unsigned long)dstar_stats.tx_starts,
        (unsigned long)dstar_stats.tx_frames, (unsigned long)dstar_stats.underruns, dstar_stats.tx_peak);
    {
        const dprs_rx *g = dstar_dprs();

        say("D-STAR GPS data: lines %lu, CRC bad %lu, NMEA sum bad %lu, no position %lu, gaps %lu, "
            "positions %lu\n",
            (unsigned long)g->lines, (unsigned long)g->crc_bad, (unsigned long)g->sum_bad,
            (unsigned long)g->no_pos, (unsigned long)g->gaps, (unsigned long)dstar_pos_seq());
    }
#ifdef SBX_FREEDV
    {
    char heard[FDV_TEXT_LEN];

    fdv_text_copy(&fdv_status, heard, 0);
    say("FreeDV %s: %s, SNR %d dB, text \"%s\"; %lu samples, %lu blocks (most %lu us), %lu speech, "
        "%lu syncs, %lu texts, %lu dry\n",
        radio_fdv_name(radio_fdv_mode()), fdv_status.sync ? "sync" : "no sync", fdv_status.snr,
        heard, (unsigned long)fdv_stats.rx_samples, (unsigned long)fdv_stats.rx_frames,
        (unsigned long)fdv_stats.rx_max_us, (unsigned long)fdv_stats.speech, (unsigned long)fdv_stats.syncs,
        (unsigned long)fdv_stats.texts, (unsigned long)fdv_stats.play_under);
    say("  tx %lu frames (most %lu us), peak %d, text \"%s\"; %d open failures, %lu blocks refused (no heap room)\n",
        (unsigned long)fdv_stats.tx_frames, (unsigned long)fdv_stats.tx_max_us, fdv_stats.tx_peak,
        fdv_stats.tx_text, fdv_stats.open_fail, (unsigned long)fdv_stats.alloc_refused);
    }
    fdv_stats.tx_peak = 0;
#else
    say("FreeDV: not in this build (FREEDV.BIN, MENU > TOOLS > APPS)\n");
#endif
    m17_stats.tx_peak = 0;
    dmr_stats.tx_peak = 0;
    p25_stats.tx_peak = 0;
    ysf_stats.tx_peak = 0;
    nxdn_stats.tx_peak = 0;
    dstar_stats.tx_peak = 0;
    return CMD_OK;
}

static int cmd_play(int argc, char **argv)
{
    if (argc >= 2 && (same_text(argv[1], "on") || same_text(argv[1], "off"))) {
        play = same_text(argv[1], "on");
        dsp_word(play ? 0xDB000064 : 0xDB000065);       /* the DSP's play_audio */
        if (!play)
            play_stop();
    }
    say("play %s: %lu samples, %lu overs, %lu writer resets, %lu DMA restarts\n", play ? "on" : "off",
        (unsigned long)play_stats.samples, (unsigned long)play_stats.overs,
        (unsigned long)play_stats.resets, (unsigned long)play_stats.restarts);
    return CMD_OK;
}

/* the voc task's job @what with result block @res (0 none), waited for
 * up to @secs (feeding the watchdog): 1 done (@res the caller's to free),
 * 0 no answer (@res the voc task's: voc_wait.h) */
static int run_job(int what, void *res, int secs)
{
    struct job j = { (uint8_t)what, 0, 0, { 0 }, 0, res };
    int got;

    voc_waiter = xTaskGetCurrentTaskHandle();
    ulTaskNotifyTake(pdTRUE, 0);        /* a late end's notify of an earlier command: not this one's */
    taskENTER_CRITICAL();
    j.seq = voc_wait_begin(&voc_wait);
    taskEXIT_CRITICAL();
    xQueueSend(voc_queue, &j, portMAX_DELAY);
    for (int i = 0; i < secs; i++) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
        taskENTER_CRITICAL();
        got = voc_wait_got(&voc_wait, j.seq);
        taskEXIT_CRITICAL();
        if (got)
            return 1;
        watchdog_feed();                /* it wants food every 5 s (watchdog.h) */
    }
    taskENTER_CRITICAL();
    got = voc_wait_give_up(&voc_wait, j.seq);
    taskEXIT_CRITICAL();
    if (got)
        return 1;
    say("no answer from the voc task\n");
    return 0;
}

static int cmd_test(void)
{
    if (!run_job(JOB_TEST, 0, 30))
        return CMD_OK;
    if (test_no_room)
        say("%s\n", HEAP_NO_ROOM);
    else
        say("IMBE %08lx (000b60b9), Codec 2 %08lx (0050302f)\n",
            (unsigned long)(uint32_t)test_sum[0], (unsigned long)(uint32_t)test_sum[1]);
    return CMD_OK;
}

#if HS_XC_BENCH
static int cmd_xbench(int argc, char **argv)
{
    static const char *const name[5] = { "?", "AMBE+2", "D-STAR", "IMBE", "Codec 2" };
    int ok = 1, n = 50;
    struct xb_res *x;

    if (argc >= 2)
        n = parse_number(argv[1], 10, &ok);
    if (!ok || n < 1 || n > XB_MAX)
        return CMD_USAGE;
    if (voc_tx_busy()) {
        say("not while transmitting (or the hotspot's call on the air)\n");
        return CMD_OK;
    }
    if (!heap_room(sizeof *x) || !(x = pvPortMalloc(sizeof *x))) {
        say("%s\n", HEAP_NO_ROOM);
        return CMD_OK;
    }
    memset(x, 0, sizeof *x);
    x->frames = n;
    /* each pair: the frames encoded, then decoded and encoded again */
    if (!run_job(JOB_XBENCH, x, voc_wait_secs(n, 3 * XB_PAIRS)))
        return CMD_OK;                  /* the block is the voc task's now */
    if (x->done < XB_PAIRS)
        say("stopped: a transmission began (%d of %d pairs run)\n", x->done, XB_PAIRS);
    for (int k = 0; k < x->done; k++) {
        const struct hs_xc_bench *b = &x->r[k];
        int f = x->pair[k][0], t = x->pair[k][1];

        if (f > 4 || t > 4)
            continue;
        if (b->why || b->frames < 1)
            say("%7s -> %7s: %s\n", name[f], name[t], b->why == HSX_MEM ? HEAP_NO_ROOM : "no frames");
        else
            say("%7s -> %7s: %lu us a frame (most %lu), %d frames in, %d out\n", name[f], name[t],
                (unsigned long)(b->total_us / (uint32_t)b->frames), (unsigned long)b->max_us, b->frames, b->out);
    }
    say("a frame is 20000 us; the guard stops a call over %d us a frame (average of %d) or %d once\n",
        HS_XC_AVG_US, HS_XC_AVG_N, HS_XC_HARD_US);
    vPortFree(x);
    return CMD_OK;
}
#else
static int cmd_xbench(int argc, char **argv)
{
    say("not in this build (make XBENCH=1)\n");
    return CMD_OK;
}
#endif

int cmd_voc(int argc, char **argv)
{
    if (!voc_handle) {
        say("no voc task\n");
        return CMD_OK;
    }
    if (same_text(argv[0], "bench"))
        return cmd_bench(argc, argv);
    if (same_text(argv[0], "rx"))
        return cmd_rx(argc, argv);
    if (same_text(argv[0], "frames"))
        return cmd_frames(argc, argv);
    if (same_text(argv[0], "play"))
        return cmd_play(argc, argv);
    if (same_text(argv[0], "test"))
        return cmd_test();
    if (same_text(argv[0], "xbench"))
        return cmd_xbench(argc, argv);
    if (same_text(argv[0], "link"))
        return cmd_link(argc, argv);
#ifdef SBX_FREEDV
    if (same_text(argv[0], "fdv")) {          /* "voc fdv [700D|700E|1600]": FreeDV's mode */
        for (int m = 0; argc >= 2 && m < RADIO_FDV_MODES; m++)
            if (same_text(argv[1], radio_fdv_name(m)))
                radio_set_fdv_mode(m);
        say("FreeDV %s\n", radio_fdv_name(radio_fdv_mode()));
        return CMD_OK;
    }
#endif
    return CMD_USAGE;
}
