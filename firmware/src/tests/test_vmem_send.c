/* vmem_send: voice memory SEND (app/vmem_send.c) on the shared path's
 * AUDIO carrier (app/gen_tx.c) on the PC, vmem.c stood in for (its SEND
 * part is tests/test_vmem.c's): the 8 to 12 kHz resampler (flat in the
 * speech band, its images 60 dB down, every sample out and the filter
 * emptied at the end); every refusal (Transmit OFF first, the bench lock,
 * no touch, no page, something else on the air) with nothing asked; one
 * SEND = one clip (the clip asked for, then gen_tx started once it is
 * ready: asked once, VMEM_SEND_ASK_S, TXG_SRC_VMEM; disarmed and vmem
 * back to idle after); refused at the start (the ARM's sound compiled
 * off, CW, out of band) and a clip that never comes ready, each with
 * vmem told to stop; STOP while it is read and while it is sent; the
 * longest clip inside what radio.c is asked for. A clip of received
 * audio (not the microphone's) refused at the key, nothing asked
 * (97.113). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "lib.h"
#include "FreeRTOS.h"
#include "task.h"
#include "radio.h"
#include "tx_guard.h"
#include "modes.h"
#include "vmem.h"

struct radio_state radio;
struct radio_tx_state radio_tx;
volatile int radio_want_tx = -1, radio_tx_hold, radio_tx_end, radio_tx_digital;
volatile int radio_hold, radio_held, radio_want_dsp_flash;
int dsp_from_sd;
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

static int audio_enabled, audio_src = RADIO_TX_AUDIO_AUTO;
static long fed;
static int ahead_ms;

int radio_tx_audio_source(int src)
{
    if (!audio_enabled)
        return -1;
    audio_src = src;
    return 0;
}

int radio_tx_audio_feed(const int16_t *s, int n)
{
    (void)s;
    if (!audio_enabled || audio_src != RADIO_TX_AUDIO_ARM)
        return -1;
    fed += n;
    ahead_ms += n / 48;
    return n;
}

int play_ahead_ms(void) { return ahead_ms; }

/* ---- vmem.c stood in for: what was asked, its state, the clip's samples */
struct vmem_mem *volatile vmem_m;
static struct vmem_mem page;            /* only its address is looked at */
static int asked_what = -1, asked_slot = -1, vm_state = VM_IDLE, vm_slot;
static int vm_rx_slot = -1, vm_mic_slot = -1;   /* a slot holding received audio; the microphone's */
static long clip_left;                  /* 8 kHz samples still to give */

void vmem_ask(int what, int slot)
{
    asked_what = what;
    asked_slot = slot;
    if (what == VMW_STOP)
        vm_state = VM_IDLE;
    if (what == VMW_SEND)
        vm_state = VM_LOADING;          /* the card's read, until the test says */
}

void vmem_status(struct vmem_status *out)
{
    memset(out, 0, sizeof *out);
    out->state = vm_state;
    out->slot = vm_slot;
    out->play_total_ms = 3000;
    if (vm_rx_slot >= 0)
        out->ms[vm_rx_slot] = 3000;     /* mic[] 0: received audio */
    if (vm_mic_slot >= 0) {
        out->ms[vm_mic_slot] = 3000;
        out->mic[vm_mic_slot] = 1;
    }
}

int vmem_send_pcm(int16_t *out, int n)
{
    int k = 0;

    if (vm_state != VM_SEND)
        return 0;
    for (; k < n && clip_left > 0; k++, clip_left--)
        out[k] = (int16_t)(clip_left & 1 ? 8000 : -8000);
    return k;
}

/* ---- dv_send.c stood in for (its own test: test_dv_send.c) */
#include "../app/dv_send.h"
static int dv_locked, dv_kind = -1, dv_starts, dv_stops, dv_room, dv_why;
static uint32_t dv_total;
static long dv_got;
int dv_send_locked(int kind) { return kind != DVS_MEM || dv_locked; }
int dv_send_busy(void) { return dv_kind; }
void dv_send_stop(void) { dv_stops++; dv_kind = -1; }
int dv_send_mem_start(uint32_t samples)
{
    if (dv_why != TXG_OK)
        return dv_why;
    dv_starts++;
    dv_total = samples;
    dv_kind = DVS_MEM;
    return TXG_OK;
}
int dv_send_mem_put(const int16_t *pcm, int n)
{
    int k = 0;

    for (; k < n && dv_room > 0; k++, dv_room--, dv_got++)
        if (pcm[k] != ((3000L * 8 - dv_got) & 1 ? 8000 : -8000))        /* in order, none twice */
            CHECK(0);
    return k;
}

#include "tx_at_dial.h"
#include "../app/gen_tx.c"
#include "../app/vmem_send.c"

#define HZ_20 14200000u

/* ------------------------------------------------------------ the resampler */

static double tone_hz;
static long tone_n, tone_at;
static int pull_tone(int16_t *in, int n)
{
    int k = 0;

    for (; k < n && tone_at < tone_n; k++, tone_at++)
        in[k] = (int16_t)lround(16000 * sin(2 * M_PI * tone_hz * (double)tone_at / 8000));
    return k;
}

static int16_t out12[12000 * 3];

/* the amplitude of @hz in out12[a..b), Goertzel through a Hann window */
static double level_at(long a, long b, double hz)
{
    double w = 2 * M_PI * hz / 12000, c = 2 * cos(w), s1 = 0, s2 = 0, sum = 0;

    for (long i = a; i < b; i++) {
        double h = 0.5 - 0.5 * cos(2 * M_PI * (double)(i - a) / (double)(b - a - 1)), s0 = h * out12[i] + c * s1 - s2;

        sum += h;
        s2 = s1;
        s1 = s0;
    }
    return sqrt(s1 * s1 + s2 * s2 - c * s1 * s2) / sum * 2;
}

static void resampler(void)
{
    static const double fs[] = { 300, 1000, 2000, 2700, 3000 };
    struct vmem_up32 r;
    double worst_flat = 0, worst_image = -200;

    for (int i = 0; i < (int)(sizeof fs / sizeof fs[0]); i++) {
        long n = 0;
        int k;
        double at, img[3] = { 4000 - fs[i], 4000 + fs[i], 8000 - fs[i] };

        tone_hz = fs[i];
        tone_n = 16000;                 /* 2 s at 8 kHz */
        tone_at = 0;
        vmem_up32_init(&r);
        while ((k = vmem_up32(&r, out12 + n, 60, pull_tone)) > 0) {
            n += k;
            if (k < 60)
                break;
        }
        /* every input sample out (3 for 2), and the filter emptied */
        CHECK(n >= 24000 && n <= 24000 + VMEM_SEND_FIR_N / 2);
        CHECK_EQ(vmem_up32(&r, out12, 60, pull_tone), 0);
        at = level_at(2000, 22000, fs[i]);
        if (fs[i] <= 2700 && fabs(20 * log10(at / 16000)) > worst_flat)
            worst_flat = fabs(20 * log10(at / 16000));
        for (int j = 0; j < 3; j++)
            /* 8 kHz audio's images (8000 -+ f at 24 kHz), folded by the
               12 kHz output to 4000 +- f; one on the tone itself (f 2 kHz)
               can not be told from it */
            if (img[j] > 0 && img[j] < 6000 && fabs(img[j] - fs[i]) > 100) {
                double l = 20 * log10(level_at(2000, 22000, img[j]) / at);

                if (l > worst_image)
                    worst_image = l;
            }
    }
    printf("vmem 8 to 12 kHz: flat to %.2f dB 300..2700 Hz; images at most %.1f dB\n", worst_flat, worst_image);
    CHECK(worst_flat < 0.2);
    CHECK(worst_image < -60);
}

/* ------------------------------------------------------------ SEND on gen_tx */

static void radio_takes(int keys)
{
    if (radio_want_tx > 0 && keys)
        radio_tx.on = 1;
    if (radio_want_tx == 0)
        radio_tx.on = 0;
    radio_want_tx = -1;
}

static void reset(void)
{
    memset(&g, 0, sizeof g);
    memset(&s, 0, sizeof s);
    memset(&radio_tx, 0, sizeof radio_tx);
    memset((void *)unlocked, 0, sizeof unlocked);
    memset((void *)armed, 0, sizeof armed);
    radio_want_tx = -1;
    radio_tx_hold = radio_tx_end = radio_tx_digital = 0;
    radio_hold = radio_held = radio_want_dsp_flash = 0;
    radio.rx = 1;
    radio.hz = HZ_20;
    radio.mode = RADIO_USB;
    dsp_from_sd = 1;
    asks = 0;
    asked_src = -1;
    audio_enabled = 1;
    audio_src = RADIO_TX_AUDIO_AUTO;
    fed = 0;
    ahead_ms = 0;
    vmem_m = &page;
    asked_what = asked_slot = -1;
    vm_state = VM_IDLE;
    vm_rx_slot = vm_mic_slot = -1;
    clip_left = 8000L * 5;
    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_guard_operator();
    tx_guard_clock(0);
}

static void unlock_vmem(void)
{
    CHECK_EQ(gen_tx_unlock(GEN_TX_VMEM, 1, 1), 0);
    tx_guard_operator();                /* SEND: a touch just now */
}

static void nothing_asked(void)
{
    CHECK_EQ(asks, 0);
    CHECK_EQ(radio_want_tx, -1);
    CHECK(!gen_tx_armed(GEN_TX_VMEM));
    CHECK(!vmem_send_busy());
    CHECK(gen_tx_now() == 0);
}

static void refusals(void)
{
    reset();
    unlock_vmem();
    tx_guard_set_enabled(0);
    CHECK_EQ(vmem_send_key(-1), TXG_TX_OFF);    /* first */
    CHECK_EQ(vmem_send_key(2), TXG_TX_OFF);
    nothing_asked();
    CHECK_EQ(asked_what, -1);

    reset();
    unlock_vmem();
    CHECK_EQ(vmem_send_key(-1), TXG_LOCKED);
    CHECK_EQ(vmem_send_key(SBX_VM_SLOTS), TXG_LOCKED);
    vmem_m = 0;                         /* the page's memory not there */
    CHECK_EQ(vmem_send_key(2), TXG_LOCKED);
    vmem_m = &page;
    radio_tx.on = 1;                    /* something else on the air */
    CHECK_EQ(vmem_send_key(2), TXG_LOCKED);
    radio_tx.on = 0;
    nothing_asked();
    CHECK_EQ(asked_what, -1);

    reset();
    CHECK_EQ(GEN_TX_BENCH_VMEM, 0);
    CHECK(vmem_send_locked());
    CHECK_EQ(vmem_send_key(2), TXG_LOCKED);
    nothing_asked();

    reset();
    unlock_vmem();
    tx_guard_clock(GEN_TX_PRESS_MS + 1000);
    CHECK_EQ(vmem_send_key(2), TXG_NO_OPERATOR);
    nothing_asked();
    CHECK_EQ(asked_what, -1);

    /* received audio (97.113): refused, said so, nothing asked; the
       microphone's clip in the next slot is not */
    reset();
    unlock_vmem();
    vm_rx_slot = 2;
    vm_mic_slot = 3;
    CHECK(vmem_send_rx_clip(2));
    CHECK(!vmem_send_rx_clip(3));
    CHECK(!vmem_send_rx_clip(4));       /* empty: vmem.c says so */
    CHECK(!vmem_send_rx_clip(-1));
    CHECK_EQ(vmem_send_key(2), TXG_LOCKED);
    nothing_asked();
    CHECK_EQ(asked_what, -1);
    CHECK_EQ(vmem_send_key(3), TXG_OK);
    CHECK_EQ(asked_what, VMW_SEND);
    CHECK_EQ(asked_slot, 3);
    vmem_send_stop();
}

/* SEND, the clip ready: gen_tx started at the next poll */
static void keyed(int slot)
{
    reset();
    unlock_vmem();
    CHECK_EQ(vmem_send_key(slot), TXG_OK);
    CHECK_EQ(asked_what, VMW_SEND);
    CHECK_EQ(asked_slot, slot);
    CHECK(vmem_send_busy());
    CHECK_EQ(asks, 0);                  /* not before the clip is ready */
    CHECK_EQ(vmem_send_poll(), TXG_OK);
    CHECK_EQ(asks, 0);
    CHECK_EQ(vmem_send_key(slot), TXG_LOCKED);  /* a second SEND while it is read */
    vm_state = VM_SEND;
    vm_slot = slot;
    CHECK_EQ(vmem_send_poll(), TXG_OK);
    CHECK_EQ(asks, 1);
    CHECK_EQ(asked_s, VMEM_SEND_ASK_S);
    CHECK_EQ(asked_src, TXG_SRC_VMEM);
    CHECK_EQ(audio_src, RADIO_TX_AUDIO_ARM);
}

static void one_clip(long samples8)
{
    long i, want = samples8 * 6;

    keyed(3);
    clip_left = samples8;
    radio_takes(1);
    for (i = 0; i < 4000 && gen_tx_state() != GEN_TX_ENDING; i++) {
        host_rtos_ticks += 10;
        gen_tx_poll();
        CHECK_EQ(vmem_send_poll(), TXG_OK);
        ahead_ms = ahead_ms > 10 ? ahead_ms - 10 : 0;
    }
    CHECK_EQ(gen_tx_state(), GEN_TX_ENDING);
    printf("vmem SEND: %.2f s of clip out in %.2f s\n", samples8 / 8000.0, i / 100.0);
    CHECK(i * 10L < (VMEM_SEND_ASK_S - 1) * 1000L);
    /* the clip at 48 kHz, the lead and tail of silence, the filter emptied */
    CHECK(fed >= want + (VMEM_SEND_LEAD_MS + VMEM_SEND_TAIL_MS) * 48L);
    CHECK(fed <= want + (VMEM_SEND_LEAD_MS + VMEM_SEND_TAIL_MS) * 48L + 2 * 60 * 4 + VMEM_SEND_FIR_N * 4);
    radio_takes(0);
    gen_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_DONE);
    CHECK_EQ(vmem_send_poll(), TXG_OK);
    CHECK(!vmem_send_busy());
    CHECK(!gen_tx_armed(GEN_TX_VMEM));  /* one SEND, one clip */
    CHECK_EQ(asked_what, VMW_STOP);     /* vmem back to idle */
    CHECK_EQ(audio_src, RADIO_TX_AUDIO_AUTO);
    for (i = 0; i < 300; i++) {
        host_rtos_ticks += 10;
        gen_tx_poll();
        vmem_send_poll();
    }
    CHECK_EQ(asks, 1);
}

static void at_the_start(void)
{
    /* the ARM's sound compiled off, as the firmware is built */
    keyed(1);                           /* (a first, to see a good one) */
    reset();
    unlock_vmem();
    audio_enabled = 0;
    CHECK_EQ(vmem_send_key(1), TXG_OK);
    vm_state = VM_SEND;
    vm_slot = 1;
    CHECK_EQ(vmem_send_poll(), GEN_TX_NO_SOUND);
    nothing_asked();
    CHECK_EQ(asked_what, VMW_STOP);

    /* CW; out of the band */
    reset();
    unlock_vmem();
    radio.mode = RADIO_CW;
    CHECK_EQ(vmem_send_key(1), TXG_OK);
    vm_state = VM_SEND;
    vm_slot = 1;
    CHECK_EQ(vmem_send_poll(), TXG_NO_MODE);
    nothing_asked();
    CHECK_EQ(asked_what, VMW_STOP);
    reset();
    unlock_vmem();
    radio.hz = 14400000u;
    CHECK_EQ(vmem_send_key(1), TXG_OK);
    vm_state = VM_SEND;
    vm_slot = 1;
    CHECK_EQ(vmem_send_poll(), TXG_OUT_OF_BAND);
    nothing_asked();

    /* the clip not read (vmem idle again: its note says why) */
    reset();
    unlock_vmem();
    CHECK_EQ(vmem_send_key(1), TXG_OK);
    vm_state = VM_LOADING;
    CHECK_EQ(vmem_send_poll(), TXG_OK);
    vm_state = VM_IDLE;
    CHECK_EQ(vmem_send_poll(), VMEM_SEND_UNREADABLE);
    nothing_asked();
    /* never ready: given up */
    reset();
    unlock_vmem();
    CHECK_EQ(vmem_send_key(1), TXG_OK);
    vm_state = VM_LOADING;
    host_rtos_ticks += VMEM_SEND_LOAD_MS + 10;
    CHECK_EQ(vmem_send_poll(), VMEM_SEND_UNREADABLE);
    nothing_asked();
    CHECK_EQ(asked_what, VMW_STOP);
    /* another slot ready (not ours): not started */
    reset();
    unlock_vmem();
    CHECK_EQ(vmem_send_key(1), TXG_OK);
    vm_state = VM_SEND;
    vm_slot = 4;
    CHECK_EQ(vmem_send_poll(), TXG_OK);
    CHECK_EQ(asks, 0);
    /* locked from the console meanwhile */
    CHECK_EQ(gen_tx_unlock(GEN_TX_VMEM, 0, 1), 0);
    vm_slot = 1;
    CHECK_EQ(vmem_send_poll(), TXG_OK);
    nothing_asked();
}

static void stopped(void)
{
    /* STOP while it is read */
    reset();
    unlock_vmem();
    CHECK_EQ(vmem_send_key(2), TXG_OK);
    vmem_send_stop();
    CHECK(!vmem_send_busy());
    CHECK_EQ(asked_what, VMW_STOP);
    vm_state = VM_SEND;
    vm_slot = 2;
    CHECK_EQ(vmem_send_poll(), TXG_OK);
    nothing_asked();

    /* STOP while it is sent */
    keyed(2);
    radio_takes(1);
    host_rtos_ticks += 10;
    gen_tx_poll();
    vmem_send_stop();
    gen_tx_poll();
    CHECK_EQ(radio_want_tx, 0);
    radio_takes(0);
    gen_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_STOPPED);
    vmem_send_poll();
    CHECK(!vmem_send_busy());
    CHECK_EQ(asked_what, VMW_STOP);

    /* Transmit OFF while it is sent */
    keyed(2);
    radio_takes(1);
    tx_guard_set_enabled(0);
    gen_tx_poll();
    CHECK_EQ(radio_want_tx, 0);
    radio_takes(0);
    gen_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_STOPPED);
    vmem_send_poll();
    CHECK(!vmem_send_busy());
}

/* in D-STAR: the clip to dv_send.h, whole and in order; gen_tx never */
static void in_dstar(void)
{
    int asked = asks;

    vmem_send_poll();
    radio_want_tx = -1;
    radio.mode = RADIO_DV;
    vm_mic_slot = 2;
    vm_rx_slot = 4;
    tx_guard_set_enabled(0);
    CHECK_EQ(vmem_send_key(2), TXG_TX_OFF);
    tx_guard_set_enabled(1);
    tx_guard_operator();
    CHECK_EQ(vmem_send_key(4), TXG_LOCKED);     /* received audio */
    dv_locked = 1;
    CHECK_EQ(vmem_send_key(2), TXG_LOCKED);
    CHECK_EQ(vmem_send_locked(), 1);
    dv_locked = 0;
    CHECK_EQ(vmem_send_locked(), 0);
    dv_kind = DVS_REPLY;                        /* a reply going out */
    CHECK_EQ(vmem_send_key(2), TXG_LOCKED);
    dv_kind = -1;
    CHECK(!vmem_send_busy());

    CHECK_EQ(vmem_send_key(2), TXG_OK);
    CHECK_EQ(asked_what, VMW_SEND);
    CHECK_EQ(vmem_send_poll(), TXG_OK);
    CHECK_EQ(dv_starts, 0);                     /* not read yet */
    vm_state = VM_SEND;
    vm_slot = 2;
    clip_left = 3000L * 8;
    CHECK_EQ(vmem_send_poll(), TXG_OK);
    CHECK_EQ(dv_starts, 1);
    CHECK_EQ((int)dv_total, 3000 * 8);
    CHECK(gen_tx_now() == 0 && !gen_tx_armed(GEN_TX_VMEM));
    for (int i = 0; i < 1000 && dv_got < 3000L * 8; i++) {
        dv_room += 37;                          /* the encoder takes some */
        vmem_send_dv_feed();
        CHECK(vmem_send_busy());
    }
    CHECK_EQ((int)dv_got, 3000 * 8);
    dv_kind = -1;                               /* out */
    CHECK_EQ(vmem_send_poll(), TXG_OK);
    CHECK(!vmem_send_busy());
    CHECK_EQ(asked_what, VMW_STOP);

    CHECK_EQ(vmem_send_key(2), TXG_OK);         /* STOP on the air */
    vm_state = VM_SEND;
    vmem_send_poll();
    vmem_send_stop();
    CHECK_EQ(dv_stops, 1);
    vmem_send_poll();
    CHECK(!vmem_send_busy());

    CHECK_EQ(vmem_send_key(2), TXG_OK);         /* Transmit OFF while it is read */
    tx_guard_set_enabled(0);
    vm_state = VM_SEND;
    vmem_send_poll();
    CHECK(!vmem_send_busy());
    tx_guard_set_enabled(1);

    dv_why = TXG_NO_MODE;                       /* refused at the start */
    CHECK_EQ(vmem_send_key(2), TXG_OK);
    vm_state = VM_SEND;
    CHECK_EQ(vmem_send_poll(), TXG_NO_MODE);
    CHECK(!vmem_send_busy());
    CHECK_EQ(dv_starts, 2);
    CHECK_EQ(asks, asked);                      /* nothing asked but through dv_send */
}

int main(void)
{
    resampler();
    refusals();
    one_clip(8000L * 3);
    one_clip(8000L * VMEM_SECONDS);     /* the longest clip there is */
    at_the_start();
    stopped();
    in_dstar();
    return check_done("test_vmem_send");
}
