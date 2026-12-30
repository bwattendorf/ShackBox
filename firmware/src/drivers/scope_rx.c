/* The band scope's data: the SHARC's sweeps on SSIF3, as the stock firmware
 * receives them (DSP.md, "Band scope").
 *
 *   - SSIF3 is a receiver in slave mode on the shared bit clock and frame
 *     (P2_8 BCLK, P2_9 FRM, from the FPGA). Its own clock pins are not
 *     wired: SCUX's SSICTRL lets it use SSIF0's [FW 0x200FEECC].
 *   - Each frame is two 32-bit words, 24-bit data at the top. One slot is
 *     audio, the other the scope stream [FW 0x20100030].
 *   - DMA channel 8 copies the receive register into a ring, two halves
 *     that the channel alternates between for ever (register sets N0/N1,
 *     REN and RSW) [FW 0x200FEF94]. The DMAC clears REN at each switch,
 *     so it has to be set again before the next half is full, as the
 *     stock handler does [FW 0x20100068]; scope_arm() does it, from
 *     scope_poll() every 10 ms and, in APP.BIN, from the power task too: a
 *     page being drawn holds the radio task up [HW 2026-12-29].
 *     If the DMA stopped anyway, the stream is started again.
 *   - APP.BIN lends a bigger ring (scope_ring): with the 85 ms of the one
 *     here a touch on the screen cut holes into a digital call.
 *
 * The ring is in cached RAM; the lines are invalidated before they are
 * read. The DMA has to stop before another program is loaded over it:
 * remote/restart.c stops every channel. */
#include "board.h"
#include "lib.h"
#include "pins.h"
#include "spin_wait.h"
#include "regs.h"
#include "scope_rx.h"
#include "fpga_link.h"
#include "call_rx.h"
#include "dma_ring.h"
#include "log.h"
#include "radio.h"

/* modules */
#define STBCR8      REG8(0xFCFE0434)
#define STBCR11     REG8(0xFCFE0440)
#define MSTP_SCUX   (1u << 1)           /* STBCR8 */
#define MSTP_SSIF0  (1u << 5)           /* STBCR11 */
#define MSTP_SSIF3  (1u << 2)
#define MSTP_SSIF5  (1u << 0)

/* SCUX: reset, and the SSIF clock sharing */
#define SWRSR_CIM   REG32(0xE8209700)
#define SSICTRL_CIM REG32(0xE820975C)

/* SSIF3, or SSIF5 (experiments: "scope ssif N") */
static uint32_t ssif = 0xE820C800u;
static uint8_t dmars = 0xEE;
#define SSICR       REG32(ssif + 0x00)
#define SSISR       REG32(ssif + 0x04)
#define SSIFCR      REG32(ssif + 0x10)
#define SSIFSR      REG32(ssif + 0x14)
#define SSIFRDR     (ssif + 0x1C)
#define SSICR_REN   (1u << 0)
#define SSIFCR_RIE  (1u << 2)           /* receive requests (to the DMA) */
#define SSIFCR_RST  0xC3u               /* both FIFOs reset, as stock */

/* DMA channel 8 (channels 8..15 from 0xE8200400, 0x40 each) */
#define DMA8        0xE8200400u
#define N0SA        REG32(DMA8 + 0x00)
#define N0DA        REG32(DMA8 + 0x04)
#define N0TB        REG32(DMA8 + 0x08)
#define N1SA        REG32(DMA8 + 0x0C)
#define N1DA        REG32(DMA8 + 0x10)
#define N1TB        REG32(DMA8 + 0x14)
#define CRDA        REG32(DMA8 + 0x1C)
#define CHSTAT      REG32(DMA8 + 0x24)
#define CHCTRL      REG32(DMA8 + 0x28)
#define CHCFG       REG32(DMA8 + 0x2C)
#define CHITVL      REG32(DMA8 + 0x30)
#define CHEXT       REG32(DMA8 + 0x34)
#define DMARS4      REG32(0xFCFE1010)   /* channels 8 (low half) and 9 */
#define CHCTRL_SETEN (1u << 0)
#define CHCTRL_CLREN (1u << 1)
#define CHCTRL_SWRST (1u << 3)
#define CHCTRL_CLREND (1u << 5)
#define CHCTRL_CLRTC (1u << 6)
#define CHSTAT_EN   (1u << 0)
#define CHCFG_REN   (1u << 30)
#define CHCFG_DEM   (1u << 24)
/* as stock: REN, RSW (both register sets, alternating), DEM (no end
 * interrupt), source fixed, 32-bit both sides, LVL, HIEN, SEL 0 */
#define CHCFG_SSIF  0x61122260u

#define RING_WORDS  8192                /* two halves of 16 KB, about 40 ms each */
#define WORDS_MS    96                  /* 48 kHz, two slots */
#define SLACK       1024                /* the DMA goes on while the oldest are read */
#define CHUNK       16384               /* read at a time: 170 ms, half of voc_cmd.c's ring */
static uint32_t own_ring[RING_WORDS] __attribute__((aligned(32)));
static uint32_t *ring = own_ring;
static uint32_t ring_words = RING_WORDS;
static int slot = -1;                   /* the scope's slot (word index & 1) */
static int collecting;                  /* in a sweep's data (word() below) */

struct scope_stats scope_stats;
static uint32_t done;                   /* the words read since the start (dma_ring.h) */
static volatile uint32_t halves;        /* finished by the DMA, as counted by scope_arm() */

/* invalidate the cache lines over @p..@p+@n words, so that what the DMA
 * wrote is read and not what the cache held */
static void invalidate(const uint32_t *p, int n)
{
    uintptr_t a = (uintptr_t)p & ~31u, end = (uintptr_t)(p + n);

    for (; a < end; a += 32)
        __asm__ volatile("mcr p15, 0, %0, c7, c6, 1" :: "r"(a));    /* DCIMVAC */
    __asm__ volatile("dsb" ::: "memory");
}

/* wait for @level on the frame clock P2_9, at most @us */
static int wait_frm(int level, uint32_t us)
{
    return SPIN_UNTIL(!!(PPR(2) & (1u << 9)) == level, us * (TICKS_PER_MS / 1000), ticks());
}

static void stream_start(void);
static uint32_t irqs_off(void);
static void irqs_back(uint32_t cpsr);
static uint32_t clk_at, clk_epoch;      /* clk_at: the DMA's count (dma_ring.h) at the last asking */

void scope_ring(uint32_t *p, uint32_t words)
{
    ring = p;
    ring_words = words;
}

void scope_start(void)
{
    /* modules: SSIF0 (whose clock pins SSIF3 shares), SSIF3, SSIF5 as stock;
     * SCUX for the sharing */
    STBCR11 &= (uint8_t)~(MSTP_SSIF0 | MSTP_SSIF3 | MSTP_SSIF5);
    STBCR8 &= (uint8_t)~MSTP_SCUX;
    (void)STBCR8;

    /* pins as stock [FW 0x200FEDC4]: P2_8 BCLK, P2_9 FRM, P2_6 data (mode
     * 4), P7_10 data (mode 2). P2_10/P2_11 (SSIF0's data) are left alone */
    pins_function(2, 1u << 6 | 1u << 8 | 1u << 9, 4);
    pins_function(7, 1u << 10, 2);

    /* SCUX out of reset, SSIF3 (and 5) on SSIF0's clock [FW 0x200FEEE0] */
    SWRSR_CIM = 0;
    SWRSR_CIM = 1;
    SSICTRL_CIM = 0x4101;

    stream_start();
    scope_stats.on = 1;
}

/* SSIF3 and the DMA from the beginning (also after a stop) */
static void stream_start(void)
{
    /* SSIF3: slave, 32-bit system word, 24-bit data, I2S [FW 0x200FEDA8] */
    SSICR = 0x002B0030;
    SSIFCR = SSIFCR_RST;
    SSISR = 0;
    slot = -1;
    collecting = 0;

    /* no dirty line of the ring may be written back over what the DMA
     * writes: clean and invalidate it once (DCCIMVAC) */
    for (uintptr_t a = (uintptr_t)ring; a < (uintptr_t)(ring + ring_words); a += 32)
        __asm__ volatile("mcr p15, 0, %0, c7, c14, 1" :: "r"(a));
    __asm__ volatile("dsb" ::: "memory");

    /* DMA: the receive register into the ring, half after half */
    CHCTRL = CHCTRL_CLREN | CHCTRL_SWRST;
    N0SA = SSIFRDR;
    N0DA = (uint32_t)ring;
    N0TB = ring_words * 4 / 2;
    N1SA = SSIFRDR;
    N1DA = (uint32_t)(ring + ring_words / 2);
    N1TB = ring_words * 4 / 2;
    CHCFG = CHCFG_SSIF;
    CHITVL = 0;
    CHEXT = 0;
    DMARS4 = (DMARS4 & 0xFFFF0000u) | dmars;
    done = 0;
    halves = 0;
    {
        uint32_t s = irqs_off();

        clk_at = 0;
        clk_epoch++;
        irqs_back(s);
    }
    CHCTRL = CHCTRL_SETEN;

    /* start on a frame edge, as stock does [FW 0x200FF194] */
    wait_frm(1, 2000);
    wait_frm(0, 2000);
    SSIFCR = SSIFCR_RIE;
    SSICR = 0x002B0030 | SSICR_REN;
}

/* where the DMA writes next, as a ring index; -1 between two halves */
static int dma_index(void)
{
    uint32_t a = CRDA;

    if (a < (uint32_t)ring || a >= (uint32_t)(ring + ring_words))
        return -1;
    return (int)((a - (uint32_t)ring) / 4);
}

/* the words counted (scope_rx.h scope_clock) */
static uint64_t clk_words;

static uint32_t irqs_off(void)
{
    uint32_t cpsr;

    __asm__ volatile("mrs %0, cpsr" : "=r"(cpsr));
    __asm__ volatile("cpsid i" ::: "memory");
    return cpsr;
}

static void irqs_back(uint32_t cpsr)
{
    if (!(cpsr & 0x80))
        __asm__ volatile("cpsie i" ::: "memory");
}

uint32_t scope_clock(uint32_t *epoch)
{
    uint32_t c = irqs_off(), t;
    int i = dma_index();

    if (i >= 0) {                       /* between two halves: the next asking counts them */
        uint32_t d = dma_ring_at(halves, (uint32_t)i, ring_words / 2);

        clk_words += d - clk_at;
        clk_at = d;
    }
    t = (uint32_t)(clk_words >> 2);
    *epoch = clk_epoch;
    irqs_back(c);
    return t;
}

uint32_t scope_word_clock(void)
{
    uint32_t c = irqs_off();
    uint32_t t = (uint32_t)((clk_words - (uint64_t)(int64_t)(int32_t)(clk_at - done)) >> 2);

    irqs_back(c);
    return t;
}

int scope_newest(uint32_t *out, int n)
{
    int at = dma_index();
    uint32_t end = at < 0 ? done : (uint32_t)at;

    if (n > RING_WORDS / 2)
        n = RING_WORDS / 2;
    invalidate(ring, (int)ring_words);
    for (int i = 0; i < n; i++)
        out[i] = ring[(end + ring_words - (uint32_t)n + (uint32_t)i) % ring_words];
    return n;
}

/* "scope dv N": the words of the DSP's probe (top bits 11, in the slot
 * the scope does not use; its 7C word, src/dsp/main.c probe_word()) */
uint32_t scope_dv[SCOPE_DV];
volatile int scope_dv_n = -1;           /* -1 idle, else filling */

/* "scope cap": the next burst, from its first 01 word, both slots */
uint32_t scope_cap[SCOPE_CAP];
volatile int scope_cap_n = -1;          /* -1 idle, 0 armed, then filling */

/* The sweeps [FW 0x201204D8, 0x201203B4; HW 2026-12-10]. In the scope's
 * slot (the other is audio, or 0):
 *   - 36 header words, bits 31..30 = 01: bits 19..16 the tag of the `30`
 *     word the sweep was made with, bits 15..8 counting down 36 .. 1, the
 *     frames left before the data;
 *   - then 238 data words, bits 31..30 = 10, two 9-bit bins each: bits
 *     16..8 bin 2k, bits 25..17 bin 2k + 1. The first 475 bins are a sweep,
 *     the lowest frequency first;
 *   - then nothing (0) until the next sweep, about 30 a second.
 * A bin is in the units of the stock screen's pixels: the stock firmware
 * shows bin - 80 (at REF 0 dB) as 0 .. 160 pixels high. */
#define DATA_WORDS  238

static int got, sweep_tag;
static int want_tag = -1;               /* -1: any */
static uint16_t bins[2 * DATA_WORDS];
static uint8_t lines[2][SCOPE_BINS];
static volatile int newest;             /* lines[newest] is the last sweep */
volatile uint32_t scope_sweeps;

static uint16_t sum[SCOPE_BINS];        /* the sweeps being averaged */
static int summed;                      /* how many */
static uint32_t asked, last_sweep;      /* ticks(): the span sent; the last sweep */

void scope_expect_tag(int tag)
{
    want_tag = tag;
    collecting = 0;
    memset(sum, 0, sizeof sum);         /* none of the old span in the next line */
    summed = 0;
    asked = ticks();
    scope_stats.settle_ms = 0;
}

const uint8_t *scope_line(void)
{
    return lines[newest];
}

/* A whole sweep. The SHARC sends about 30 a second; the mean of every
 * SCOPE_AVERAGE goes to the screen, to 0 .. 255 (bin - 80, 160 steps high):
 * a calmer line, and a waterfall that holds a few seconds. */
#define SCOPE_AVERAGE 3

static void sweep_done(void)
{
    int back = !newest, first = !scope_stats.settle_ms;
    uint32_t now = ticks();

    if (first)
        scope_stats.settle_ms = (now - asked) / TICKS_PER_MS + 1;
    scope_stats.sweep_ms = (now - last_sweep) / TICKS_PER_MS;
    last_sweep = now;
    for (int i = 0; i < SCOPE_BINS; i++)
        sum[i] = (uint16_t)(sum[i] + bins[i]);
    /* the first sweep of a new span goes out alone, not after two more:
     * the SPAN key answers sooner */
    if (++summed < SCOPE_AVERAGE && !first)
        return;
    for (int i = 0; i < SCOPE_BINS; i++) {
        int v = (sum[i] / summed - 80) * 255 / 160;

        lines[back][i] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
        sum[i] = 0;
    }
    summed = 0;
    newest = back;
    scope_sweeps++;
}

void (*scope_rx_sample)(int tag, int16_t s);
void (*scope_fcal_sample)(int tag, int16_t s);
void (*scope_audio_sample)(int16_t s);
void (*scope_audio_right)(int16_t s);
void (*scope_probe_sample)(int16_t s);
void (*scope_rds_sample)(int tag, int16_t s);

struct scope_check scope_check;

/* "fpga check" (scope_rx.h): one word of patterns.sv's SPORT4A */
static void check_word(uint32_t w, int par)
{
    struct scope_check *c = &scope_check;

    if (c->id_slot < 0) {
        if (w != c->id)
            return;                     /* not yet in step: wait for the ID */
        c->id_slot = par;
    }
    if (par == c->id_slot) {
        if (w == c->id)
            c->ids++;
        else
            c->bad_id++;
        return;
    }
    uint32_t v = w >> 8;
    uint32_t want = (c->last + 1) & 0xFFFFFF;

    if (c->have_last && (v != want || (w & 0xFF))) {
        if (!c->bad_count) {
            c->first_want = want << 8;
            c->first_got = w;
            c->first_at = c->frames;
        }
        c->bad_count++;
    }
    c->last = v;
    c->have_last = 1;
    c->frames++;
}

struct scope_snap scope_snap;

/* "fpga snap" (scope_rx.h): one word of adc_snap.sv's bursts */
static void snap_word(uint32_t w)
{
    struct scope_snap *s = &scope_snap;
    unsigned tag = w >> 24;

    if (tag == FPGA_LINK_SNAP_FIRST) {                  /* a burst starts: from here */
        s->n = 0;
        s->state = 2;
    } else if (s->state != 2 || tag != FPGA_LINK_SNAP_NEXT) {
        if (s->state == 2)              /* broken off: wait for the next */
            s->state = 1;
        return;
    }
    s->s[s->n++] = (uint16_t)(w >> 8);
    if (s->n == SCOPE_SNAP)
        s->state = 3;
}

/* every word as it came, @par its slot */
static void word(uint32_t w, int par)
{
    unsigned top = w >> 30;

    if (scope_check.on) {               /* "fpga check": nothing else then */
        check_word(w, par);
        return;
    }
    if (scope_snap.state == 1 || scope_snap.state == 2) {   /* "fpga snap" */
        snap_word(w);
        return;
    }

    if ((w >> 24) == SCOPE_TAG_RX || (w >> 24) == SCOPE_TAG_MIC) {
        if (scope_rx_sample)            /* a digital mode's sample (scope_rx.h) */
            scope_rx_sample((int)(w >> 24), (int16_t)(w >> 8));
        return;
    }
    if ((w >> 24) == SCOPE_TAG_AUDIO) {
        if (scope_audio_sample)         /* the receive audio, for the web page */
            scope_audio_sample((int16_t)(w >> 8));
        return;
    }
    if ((w >> 24) == SCOPE_TAG_AUDIO_R) {
        if (scope_audio_right)          /* its right channel, in stereo */
            scope_audio_right((int16_t)(w >> 8));
        return;
    }
    if ((w >> 24) == SCOPE_TAG_RDS_I || (w >> 24) == SCOPE_TAG_RDS_Q) {
        if (scope_rds_sample)           /* WFM's RDS (modes/rds.c) */
            scope_rds_sample((int)(w >> 24), (int16_t)(w >> 8));
        return;
    }
    if ((w >> 24) == SCOPE_TAG_FCAL_I || (w >> 24) == SCOPE_TAG_FCAL_Q) {
        if (scope_fcal_sample)          /* the calibration's IQ (scope_rx.h) */
            scope_fcal_sample((int)(w >> 24), (int16_t)(w >> 8));
        return;
    }
    if ((w >> 29) == 1) {               /* 001: a call's information (call_rx.h) */
        call_rx_word(w);
        return;
    }
    if (top == 1)
        scope_stats.marked01++;
    else if (top == 2)
        scope_stats.marked10++;
    if (scope_cap_n == 0 && top == 1)
        scope_cap[scope_cap_n++] = w;
    else if (scope_cap_n > 0 && scope_cap_n < SCOPE_CAP)
        scope_cap[scope_cap_n++] = w;

    if (top == 3 && scope_probe_sample)
        scope_probe_sample((int16_t)(w >> 8));      /* the probe's sample (a voice memory from the mic) */
    if (top == 3 && scope_dv_n >= 0 && scope_dv_n < SCOPE_DV)
        scope_dv[scope_dv_n++] = w;     /* the capture's (scope dv) */
    if (top == 1 && slot < 0)
        slot = par;                     /* the first header says which */
    if (par != slot)
        return;
    if (top == 1) {
        collecting = (w >> 8 & 0xFF) == 1;     /* the last header: data next */
        sweep_tag = (int)(w >> 16 & 0xF);
        got = 0;
    } else if (top == 2 && collecting) {
        bins[2 * got] = (uint16_t)(w >> 8 & 0x1FF);
        bins[2 * got + 1] = (uint16_t)(w >> 17 & 0x1FF);
        if (++got == DATA_WORDS) {
            collecting = 0;
            if (want_tag < 0 || sweep_tag == want_tag)
                sweep_done();
            else
                scope_stats.stale++;
        }
    } else if (collecting) {            /* the sweep broke off */
        collecting = 0;
        scope_stats.broken++;
    }
}

void scope_arm(void)
{
    uint32_t c;

    if (!scope_stats.on || (CHCFG & CHCFG_REN))
        return;
    c = irqs_off();
    if (!(CHCFG & CHCFG_REN) && (CHSTAT & CHSTAT_EN)) { /* switched halves: arm the next */
        CHCTRL = CHCTRL_CLREND | CHCTRL_CLRTC;
        CHCFG |= CHCFG_REN | CHCFG_DEM;
        halves++;
    }
    irqs_back(c);
}

/* how long the reader was away, into the log: what the small ring would
 * have lost, at most a line a second */
static void pauses(int left_out)
{
    static uint32_t last, said, longest, n, lost;
    static int begun;
    uint32_t now = ticks(), ms = begun ? (now - last) / TICKS_PER_MS : 0;

    last = now;
    begun = 1;
    lost += (uint32_t)left_out;
    if (ms > RING_WORDS / WORDS_MS) {
        n++;
        if (ms > longest)
            longest = ms;
        if (ms > scope_stats.pause_ms)
            scope_stats.pause_ms = ms;
    }
    if ((!n && !lost) || now - said < 1000 * TICKS_PER_MS)
        return;
    LOGI("the DSP's stream read late: %lu times, %lu ms at most; %lu times left out", (unsigned long)n,
         (unsigned long)longest, (unsigned long)lost);
    said = now;
    longest = n = lost = 0;
}

void scope_poll(void)
{
    /* sending, nothing older than it ever was: the microphone's samples
     * must not pile up in front of the transmitter */
    uint32_t most = radio_tx.on || radio_want_tx > 0 ? RING_WORDS : ring_words - SLACK, at, i;
    int n;

    if (!scope_stats.on)
        return;
    if (!(CHSTAT & CHSTAT_EN)) {        /* too late: both halves full */
        scope_stats.restarts++;
        stream_start();
        pauses(1);
        return;
    }
    scope_arm();
    scope_clock(&i);                    /* counted on (i: not used yet) */
    n = dma_index();
    if (n < 0)
        return;
    at = dma_ring_at(halves, (uint32_t)n, ring_words / 2);
    n = dma_ring_take(done, at, most > ring_words - SLACK ? ring_words - SLACK : most, CHUNK);
    pauses(n < 0);
    if (n < 0) {
        scope_stats.restarts++;
        collecting = 0;
        done = at;
        return;
    }
    scope_stats.words += (uint32_t)n;
    i = done % ring_words;
    if (i + (uint32_t)n > ring_words) { /* the tail, then the head */
        invalidate(ring + i, (int)(ring_words - i));
        invalidate(ring, (int)(i + (uint32_t)n - ring_words));
    } else {
        invalidate(ring + i, n);
    }
    for (; n > 0; n--, done++)
        word(ring[done % ring_words], (int)(done & 1));
    scope_stats.ssisr = SSISR;
    scope_stats.chstat = CHSTAT;
}

/* experiments: take the DMA from SSIF @n (3 or 5) */
int scope_use_ssif(int n)
{
    if (n != 3 && n != 5)
        return -1;
    SSICR = 0x002B0030;                 /* the old one stops */
    ssif = n == 3 ? 0xE820C800u : 0xE820D800u;
    dmars = n == 3 ? 0xEE : 0xF6;       /* as stock: SSIF3 RX ch8, SSIF5 RX ch12 */
    stream_start();
    return 0;
}
