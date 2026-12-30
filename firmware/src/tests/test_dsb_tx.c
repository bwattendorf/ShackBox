/* dsb_tx: the SHARC's DSB transmitter on the host (src/dsp/tx.c, with
 * filt.c, txlim.c and the parts tx.c calls, as test_ssb_tx builds it):
 * double sideband, suppressed carrier (#115), in the receive code DSB
 * has (rx.h RX_DSB, 0x30, which radio.c sends in LSB and USB with DSB
 * chosen in the QUICK MENU).
 *
 * The modulator: USB's (the Weaver stages, the TBW's passband), its real
 * part as I and Q = 0. A tone at f is then cos at +f and -f, half the
 * amplitude each; a full-scale tone's |z| reaches the peak (the 6F word,
 * the ALC's), as SSB's does, so DSB's PEP is SSB's. The limiter as SSB's
 * (|z| at most the peak); COMP as SSB's (speech only).
 *
 * Before (bench-1223): tx.c had no case for RX_DSB (its default made
 * nothing), and tx_guard refused DSB (TXG_RX_ONLY).
 *
 * Measured from the transmit IF (the true baseband: the FPGA gets its
 * conjugate) with a Blackman-Harris windowed DFT, 2 Hz bins. */
#include "host.h"
#include <math.h>
#include <stdio.h>
#include "../dsp/filt.c"
#include "../dsp/txlim.c"
#include "../dsp/txsrc.c"
#include "../dsp/cwkey.c"
#include "../dsp/fmath.c"
#include "../dsp/txeq.c"
#include "../dsp/tx.c"

/* the seams: the digital voice modes' transmitter (armlink.c) */
void link_tx_start(void) {}
int link_tx_on;
float link_tx(float mic) { return 0.0f; }
float link_tx_audio(float mic) { return 0.0f; }

#define N_SETTLE 9600                   /* 200 ms: the ramp, the filters, the limiter */
#define N_DFT 24000                     /* 0.5 s: 2 Hz bins */
static double zr[N_DFT], zj[N_DFT], win[N_DFT];
static double win_sum;
static double other_hz, other_a = 1.0;  /* the PC's sound (tx_other): a tone; 0 none */
static double q_most;                   /* the largest |Q| sent while keyed */

static void window_make(void)
{
    int n;

    win_sum = 0.0;
    for (n = 0; n < N_DFT; n++) {
        double x = 2.0 * M_PI * n / N_DFT;

        win[n] = 0.35875 - 0.48829 * cos(x) + 0.14128 * cos(2 * x) - 0.01168 * cos(3 * x);
        win_sum += win[n];
    }
}

/* the amplitude of e^(j 2 pi f t) in zr + j zj */
static double amp(double f)
{
    double c = 1.0, s = 0.0, dc = cos(-2.0 * M_PI * f / 48000.0), ds = sin(-2.0 * M_PI * f / 48000.0);
    double ar = 0.0, aj = 0.0;
    int n;

    for (n = 0; n < N_DFT; n++) {
        double t;

        ar += win[n] * (zr[n] * c - zj[n] * s);
        aj += win[n] * (zr[n] * s + zj[n] * c);
        t = c * dc - s * ds;
        s = c * ds + s * dc;
        c = t;
    }
    return sqrt(ar * ar + aj * aj) / win_sum;
}

static double db(double x)
{
    return 20.0 * log10(x + 1e-30);
}

static void tx_off(int mode)
{
    float i, q;
    int k;

    for (k = 0; k < 2 * RAMP_N; k++)
        tx_frame(0, mode, 0.0f, &i, &q);
}

/* @mode keyed with the test word @test (7E tt LLLL), the tone @hz (7D),
 * or the microphone's @mic_hz at @mic_a when @test is 7E000000; after
 * N_SETTLE samples, N_DFT of z into zr, zj. Returns the largest |z|. */
static double run(int mode, int test, int hz, double mic_a, double mic_hz)
{
    double top = 0.0;
    float i, q;
    int t;

    tx_off(mode);
    tx_test(test);
    tx_tone(hz);
    q_most = 0.0;
    for (t = 0; t < N_SETTLE + N_DFT; t++) {
        float mic = (float)(mic_a * cos(2.0 * M_PI * mic_hz * t / 48000.0));
        double m;

        tx_other(other_hz != 0.0 ? (float)(other_a * cos(2.0 * M_PI * other_hz * t / 48000.0)) : 0.0f);
        tx_frame(1, mode, mic, &i, &q);
        m = sqrt((double)i * i + (double)q * q);
        if (m > top)
            top = m;
        if (fabs(q) > q_most)
            q_most = fabs(q);
        if (t >= N_SETTLE) {
            zr[t - N_SETTLE] = i;
            zj[t - N_SETTLE] = -q;
        }
    }
    tx_off(mode);
    tx_test(0x7E000000);
    return top;
}

/* the largest component more than 3.5 kHz from the carrier (50 Hz steps) */
static double beyond(double hz)
{
    double worst = 0.0, f;

    for (f = -24000.0; f < 24000.0; f += 50.0)
        if (fabs(f) > hz && amp(f) > worst)
            worst = amp(f);
    return worst;
}

int main(void)
{
    double top, up, lo, car, far, ssb_top;

    window_make();
    tx_peak(0x6F000000);                /* the default peak */

    /* a 1 kHz tone at full scale (7E 01 7FFF): both sidebands, equal; no
     * carrier; nothing past 3.5 kHz; |z| up to the peak, as SSB's */
    top = run(RX_DSB, 0x7E017FFF, 1000, 0.0, 0.0);
    up = amp(1000.0);
    lo = amp(-1000.0);
    car = amp(0.0);
    far = beyond(3500.0);
    printf("DSB, 1 kHz at full scale: +1 kHz %.2f dBFS, -1 kHz %.2f dBFS (%.3f dB apart), "
           "carrier %.1f dBc, beyond 3.5 kHz %.1f dBc, peak |z| %.4f (the peak %.4f), |Q| at most %.1e\n",
           db(up), db(lo), db(up / lo), db(car / up), db(far / up), top, (double)PEAK, q_most);
    CHECK(up > 0.0 && lo > 0.0);
    CHECK(fabs(db(up / lo)) < 0.5);
    CHECK(db(car / up) < -40.0);
    CHECK(db(far / up) < -40.0);
    /* each line half the peak (a cosine's two halves), within the TBW
     * filter's ripple (0.5 dB) */
    CHECK(fabs(db(up / (0.5 * PEAK))) < 0.6);
    CHECK(top <= PEAK * (1.0 + 1e-5));
    CHECK(top > 0.9 * PEAK);
    /* the IF is real: I alone, Q = 0 */
    CHECK(q_most == 0.0);

    /* the same tone in USB: DSB's PEP is SSB's (the ALC's peak) */
    ssb_top = run(RX_USB, 0x7E017FFF, 1000, 0.0, 0.0);
    printf("USB, the same tone: peak |z| %.4f; DSB / USB %.3f dB\n", ssb_top, db(top / ssb_top));
    CHECK(fabs(db(top / ssb_top)) < 0.5);

    /* overdriven, 18 dB over (7E 04 7FFF): the limiter holds |z| at the
     * peak, and its products stay inside the 3 kHz either side */
    top = run(RX_DSB, 0x7E047FFF, 1000, 0.0, 0.0);
    up = amp(1000.0);
    lo = amp(-1000.0);
    far = beyond(3500.0);
    printf("DSB, 1 kHz at 8 x full scale: peak |z| %.4f, +-1 kHz %.3f dB apart, beyond 3.5 kHz %.1f dBc\n",
           top, db(up / lo), db(far / up));
    CHECK(top <= PEAK * (1.0 + 1e-5));
    CHECK(fabs(db(up / lo)) < 0.5);
    CHECK(db(far / up) < -40.0);
    CHECK(q_most == 0.0);

    /* the TBW's passband (MID 300 .. 2700 Hz) on both sides: 2.5 kHz in,
     * 3.3 kHz out (the Weaver low-pass, 80 dB down from 1.31 x 1200 Hz
     * about the centre) */
    run(RX_DSB, 0x7E014000, 2500, 0.0, 0.0);
    up = amp(2500.0);
    lo = amp(-2500.0);
    printf("DSB, 2.5 kHz at half scale: +%.2f -%.2f dBFS\n", db(up), db(lo));
    CHECK(fabs(db(up / lo)) < 0.5);
    CHECK(fabs(db(up / (0.25 * PEAK))) < 0.6);
    run(RX_DSB, 0x7E014000, 3300, 0.0, 0.0);
    printf("DSB, 3.3 kHz at half scale: %.1f dB under the passband's\n", db(amp(3300.0) / up));
    CHECK(db(amp(3300.0) / up) < -40.0);
    CHECK(db(amp(-3300.0) / up) < -40.0);

    /* the microphone with COMP on: COMP works in DSB as in SSB (its
     * meter shows), the peak still the ALC's */
    tx_comp(0x6A000105);                /* on, 10 dB */
    top = run(RX_DSB, 0x7E000000, 0, 0.01, 1000.0);
    printf("DSB, the microphone at 0.01 with COMP 10 dB: peak |z| %.4f, COMP meter %d (dB x 10)\n",
           top, tx_comp_meter());
    CHECK(top <= PEAK * (1.0 + 1e-5));
    tx_comp(0x6A000000);
    CHECK(fabs(db(amp(1000.0) / amp(-1000.0))) < 0.5);
    CHECK(q_most == 0.0);
    {
        float i, q;
        int k, m = -1;

        tx_comp(0x6A000105);
        tx_off(RX_DSB);
        for (k = 0; k < 4800; k++)
            tx_frame(1, RX_DSB, (float)(0.01 * cos(2.0 * M_PI * 1000.0 * k / 48000.0)), &i, &q);
        m = tx_comp_meter();
        tx_off(RX_DSB);
        tx_comp(0x6A000000);
        CHECK(m >= 0);                  /* COMP's meter runs in DSB */
    }

    /* ISB locked (the 7B word's bit 5 clear): nothing comes out in its codes */
    {
        static const int isb[] = { RX_ISB, RX_ISB_U, RX_ISB_L };
        unsigned k;

        for (k = 0; k < sizeof isb / sizeof isb[0]; k++) {
            top = run(isb[k], 0x7E017FFF, 1000, 0.0, 0.0);
            CHECK(top == 0.0);
        }
    }
    /* ISB unlocked (the 7B word's bit 5): the voice on one sideband, the
     * PC's sound on the other, neither on the wrong one */
    {
        static const int code[] = { RX_ISB, RX_ISB_U, RX_ISB_L };
        double on, off, pc, pc_off;

        for (int k = 0; k < 3; k++) {           /* whichever side is heard */
            tx_source(0x20);
            top = run(code[k], 0x7E017FFF, 1000, 0.0, 0.0);
            on = amp(1000.0), off = amp(-1000.0);
            CHECK(fabs(db(on / PEAK)) < 0.6);   /* the other side silent: SSB */
            CHECK(db(off / on) < -70.0);
            CHECK(top <= PEAK * (1.0 + 1e-5));
        }
        other_hz = 1700.0;
        for (int low = 0; low < 2; low++) {
            int s = low ? -1 : 1;

            tx_source(0x28 | low << 4);
            top = run(RX_ISB, 0x7E017FFF, 1000, 0.0, 0.0);
            on = amp(s * 1000.0), off = amp(-s * 1000.0), pc = amp(-s * 1700.0), pc_off = amp(s * 1700.0);
            car = amp(0.0), far = beyond(3500.0);
            printf("ISB, voice %s: %.2f dBFS (other side %.1f dB), PC %.2f dBFS (other side %.1f dB), carrier %.1f dBc, "
                   "beyond 3.5 kHz %.1f dBc, peak |z| %.4f\n", low ? "lower" : "upper", db(on), db(off / on), db(pc),
                   db(pc_off / pc), db(car / on), db(far / on), top);
            CHECK(fabs(db(on / (0.5 * PEAK))) < 0.6);
            CHECK(fabs(db(pc / (0.5 * PEAK))) < 0.6);
            CHECK(db(off / on) < -70.0);
            CHECK(db(pc_off / pc) < -70.0);
            CHECK(db(car / on) < -60.0);
            CHECK(db(far / on) < -50.0);
            CHECK(top <= PEAK * (1.0 + 1e-5));
            CHECK(top > 0.9 * PEAK);
        }
        /* both overdriven: the limiter holds the sum */
        other_a = 3.0;
        top = run(RX_ISB, 0x7E047FFF, 1000, 0.0, 0.0);
        CHECK(top <= PEAK * (1.0 + 1e-5));
        CHECK(db(beyond(3500.0) / amp(-1000.0)) < -40.0);
        other_a = 1.0;
        /* the microphone on the lower with COMP: its meter runs */
        tx_comp(0x6A000105);
        run(RX_ISB, 0x7E000000, 0, 0.01, 1000.0);
        CHECK(amp(-1000.0) > 100.0 * amp(1000.0));
        tx_comp(0x6A000000);
        /* SSB with ISB's bits set: none of it, the PC's sound nowhere */
        run(RX_USB, 0x7E017FFF, 1000, 0.0, 0.0);
        CHECK(db(amp(1700.0) / amp(1000.0)) < -80.0 && db(amp(-1700.0) / amp(1000.0)) < -80.0);
        /* a digital mode forced: not ISB */
        tx_force(RX_DMR);
        tx_source(0x28);
        run(RX_ISB, 0x7E000000, 0, 0.0, 0.0);
        CHECK(isb == 0);
        tx_force(0);
        tx_source(0);
        CHECK(run(RX_ISB, 0x7E017FFF, 1000, 0.0, 0.0) == 0.0);
        other_hz = 0.0;
    }
    return check_done("test_dsb_tx");
}
