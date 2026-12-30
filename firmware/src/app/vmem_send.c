/* Voice memory SEND: see vmem_send.h */
#include "FreeRTOS.h"
#include "task.h"
#include "dv_send.h"
#include "gen_tx.h"
#include "lib.h"
#include "radio.h"
#include "tx_guard.h"
#include "vmem.h"
#include "vmem_send.h"

#define H (VMEM_SEND_FIR_N / 3)         /* taps a phase */

/* 8 to 12 kHz: Kaiser-windowed sinc (beta 6) over 60 taps at 24 kHz,
 * cut-off 3700 Hz, gain 3 (each phase sums to 32768), Q15:
 * h[n] = 3 w[n] sinc(2 fc (n - 29.5) / fs) 2 fc / fs / sum, rounded, each
 * phase's rounding put on its middle tap. 0.00 dB to 2.7 kHz, -0.05 at
 * 3 kHz, -1.7 at 3.4 kHz, -15 at 4 kHz, -45 at 4.4 kHz, -63 at 4.6 kHz,
 * -74 dB or less from 5 kHz (8 kHz audio's images start at 4 kHz). */
static const int16_t up_fir[VMEM_SEND_FIR_N] = {
    -5, 17, 43, 33, -38, -121, -113, 41, 247, 285, 16, -411,
    -590, -204, 574, 1065, 619, -663, -1749, -1415, 543, 2712, 2898, 55,
    -4220, -6118, -2117, 8090, 20565, 29109, 29110, 20571, 8091, -2117, -6118, -4220,
    55, 2898, 2712, 543, -1415, -1749, -663, 619, 1065, 574, -204, -590,
    -411, 16, 285, 247, 41, -113, -121, -38, 33, 43, 17, -5,
};

void vmem_up32_init(struct vmem_up32 *r)
{
    memset(r, 0, sizeof *r);
}

/* the next 8 kHz sample into the filter: 1, or 0 once the source and the
 * flush are over */
static int push(struct vmem_up32 *r, int (*pull)(int16_t *in, int n))
{
    int16_t x = 0;

    if (r->in_at >= r->in_n && !r->ended) {
        r->in_n = pull(r->in, (int)(sizeof r->in / sizeof r->in[0]));
        r->in_at = 0;
        if (r->in_n <= 0) {
            r->in_n = 0;
            r->ended = 1;
            r->flush = H;               /* the filter emptied with zeros */
        }
    }
    if (r->in_at < r->in_n) {
        x = r->in[r->in_at++];
    } else if (r->flush > 0) {
        r->flush--;
    } else {
        return 0;
    }
    memmove(r->hist + 1, r->hist, (H - 1) * sizeof r->hist[0]);
    r->hist[0] = x;
    return 1;
}

int vmem_up32(struct vmem_up32 *r, int16_t *out, int n, int (*pull)(int16_t *in, int n))
{
    int j;

    for (j = 0; j < n; j++) {
        int32_t acc = 0;

        if (!r->started) {              /* output 0 at the first input */
            if (!push(r, pull))
                break;
            r->started = 1;
        } else {
            r->ph += 2;                 /* 12 kHz out: every second 24 kHz sample */
            while (r->ph >= 3) {
                if (!push(r, pull))
                    return j;
                r->ph -= 3;
            }
        }
        for (int k = 0; k < H; k++)
            acc += (int32_t)up_fir[3 * k + r->ph] * r->hist[k];
        acc = (acc + (1 << 14)) >> 15;
        out[j] = (int16_t)(acc > 32767 ? 32767 : acc < -32768 ? -32768 : acc);
    }
    return j;
}

/* ------------------------------------------------------------ the gen_tx mode */

static struct vmem_up32 up;             /* the radio task's, from start */

static void start(void)
{
    vmem_up32_init(&up);
}

static void stop(void)
{
}

static int audio(int16_t *out, int n)
{
    return vmem_up32(&up, out, n, vmem_send_pcm);
}

static const struct gen_tx_mode vmem_mode = {
    .name    = "voice memory",
    .kind    = GEN_TX_VMEM,
    .src     = TXG_SRC_VMEM,
    .carrier = GEN_TX_AUDIO,
    .modes   = 1u << RADIO_USB | 1u << RADIO_LSB | 1u << RADIO_AM | 1u << RADIO_FM,
    .ask_s   = VMEM_SEND_ASK_S,
    .lead_ms = VMEM_SEND_LEAD_MS,
    .tail_ms = VMEM_SEND_TAIL_MS,
    .start   = start,
    .stop    = stop,
    .audio   = audio,
};

/* ------------------------------------------------------------ the gui task */

enum { S_IDLE, S_LOADING, S_ON };
static struct {
    uint8_t st;
    uint8_t slot;
    volatile uint8_t dv;                /* in D-STAR: dv_send.h's DV memory, not gen_tx */
    TickType_t at;                      /* asked */
} s;

/* over: the arming gone, vmem.c back to idle */
static void over(void)
{
    if (s.st != S_IDLE)
        vmem_ask(VMW_STOP, s.slot);
    s.st = S_IDLE;
    gen_tx_disarm(GEN_TX_VMEM);
}

int vmem_send_key(int slot)
{
    struct vmem_status vs;
    int why;

    if (!tx_guard_enabled())
        return TXG_TX_OFF;              /* the master switch first */
    vmem_send_poll();                   /* the last one over */
    if (s.st != S_IDLE || slot < 0 || slot >= SBX_VM_SLOTS || !vmem_m || gen_tx_now() || radio_tx.on)
        return TXG_LOCKED;              /* arming now would stop another mode's transmission */
    vmem_status(&vs);
    if (vs.ms[slot] && !vs.mic[slot])
        return TXG_LOCKED;              /* received audio (97.113): the page says (vmem_send_rx_clip) */
    s.dv = radio.mode == RADIO_DV;
    if (s.dv) {
        if (dv_send_locked(DVS_MEM) || dv_send_busy() >= 0)
            return TXG_LOCKED;
    } else {
        why = gen_tx_arm(GEN_TX_VMEM);
        if (why != TXG_OK)
            return why;
    }
    s.slot = (uint8_t)slot;
    s.at = xTaskGetTickCount();
    s.st = S_LOADING;
    vmem_ask(VMW_SEND, slot);           /* read, checked; then VM_SEND */
    return TXG_OK;
}

int vmem_send_poll(void)
{
    struct vmem_status vs;
    int why;

    if (s.st == S_LOADING) {
        vmem_status(&vs);
        if (s.dv ? !tx_guard_enabled() || dv_send_locked(DVS_MEM) : !gen_tx_armed(GEN_TX_VMEM)) {
            over();                     /* locked or disarmed meanwhile */
        } else if (vs.state == VM_SEND && vs.slot == s.slot) {
            why = s.dv ? dv_send_mem_start(vs.play_total_ms * (DV_SEND_RATE / 1000))
                       : gen_tx_start(&vmem_mode, radio.hz, radio.mode);
            if (why != TXG_OK) {
                over();
                return why;
            }
            s.st = S_ON;
        } else if (vs.state == VM_IDLE || vs.state == VM_NONE || xTaskGetTickCount() - s.at > pdMS_TO_TICKS(VMEM_SEND_LOAD_MS)) {
            over();                     /* not read, damaged or silent: vmem's note says */
            return VMEM_SEND_UNREADABLE;
        }
    } else if (s.st == S_ON && (s.dv ? dv_send_busy() != DVS_MEM : gen_tx_now() != &vmem_mode)) {
        over();                         /* one SEND, one clip */
    }
    return TXG_OK;
}

void vmem_send_stop(void)
{
    if (s.st == S_LOADING)
        over();
    else if (s.st == S_ON && s.dv)
        dv_send_stop();                 /* the same, by dv_send_poll */
    else if (s.st == S_ON)
        gen_tx_disarm(GEN_TX_VMEM);     /* gen_tx ends it at its next poll; vmem_send_poll the rest */
}

int vmem_send_busy(void)
{
    return s.st != S_IDLE;
}

int vmem_send_rx_clip(int slot)
{
    struct vmem_status vs;

    if (slot < 0 || slot >= SBX_VM_SLOTS)
        return 0;
    vmem_status(&vs);
    return vs.ms[slot] && !vs.mic[slot];
}

int vmem_send_locked(void)
{
    return radio.mode == RADIO_DV ? dv_send_locked(DVS_MEM) : gen_tx_locked(GEN_TX_VMEM);
}

void vmem_send_dv_feed(void)
{
    static int16_t b[VMEM_CHUNK];
    static int n, at;

    if (!s.dv || dv_send_busy() != DVS_MEM) {
        n = at = 0;                     /* nothing of this one into the next */
        return;
    }
    for (;;) {
        if (at >= n) {
            n = vmem_send_pcm(b, VMEM_CHUNK);
            at = 0;
            if (n <= 0)
                return;
        }
        at += dv_send_mem_put(b + at, n - at);
        if (at < n)                     /* 256 ms ahead: the rest at the next poll */
            return;
    }
}
